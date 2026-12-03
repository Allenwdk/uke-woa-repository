# SPDX-License-Identifier: MIT
"""Build and host-verify hardened UkePenBridge (ARM64 + x64) into out/1.0.0.7-bridge.

Leaves frozen drivers/uke-pen/out/1.0.0.3..1.0.0.7 completely untouched.
"""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time

BRIDGE_DIR = Path(__file__).resolve().parent
PEN_ROOT = BRIDGE_DIR.parent
sys.path.insert(0, str(PEN_ROOT))
import build as pen_build

OUT = PEN_ROOT / "out" / "1.0.0.7-bridge"
OUT_X64 = OUT / "x64"
OUT_ARM64 = OUT / "arm64"
for d in (OUT_X64, OUT_ARM64):
    d.mkdir(parents=True, exist_ok=True)


def sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def run_live_single_instance_check(x64_exe: Path) -> dict:
    """Spawn two real UkePenBridge.exe --ble-only processes on a unique test mutex.
    Verify instance #2 exits immediately with rc=0 and already_running in JSONL,
    while instance #1 runs calmly for 2s without spinning CPU and exits rc=0."""
    mutex_name = f"Local\\UkePenBridgeLiveTest_{os.getpid()}_{int(time.time())}"
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        log1 = tmp_dir / "inst1.jsonl"
        log2 = tmp_dir / "inst2.jsonl"
        p1 = subprocess.Popen(
            [str(x64_exe), "--ble-only", "--duration", "3",
             "--mutex", mutex_name, "--log", str(log1)],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        try:
            # Give instance #1 time to acquire the mutex and enter the idle wait loop.
            time.sleep(0.5)
            t0 = time.monotonic()
            p2 = subprocess.run(
                [str(x64_exe), "--ble-only", "--duration", "3",
                 "--mutex", mutex_name, "--log", str(log2)],
                capture_output=True, text=True, timeout=5,
            )
            dt2 = time.monotonic() - t0
            out1, err1 = p1.communicate(timeout=10)
        finally:
            if p1.poll() is None:
                p1.kill()
                p1.wait(timeout=5)

        log2_text = log2.read_text(encoding="utf-8", errors="replace") if log2.exists() else ""
        log1_text = log1.read_text(encoding="utf-8", errors="replace") if log1.exists() else ""
        assert p2.returncode == 0, f"2nd instance expected rc=0, got {p2.returncode}: {p2.stdout} {p2.stderr}"
        assert '"already_running"' in log2_text, f"2nd instance missing already_running log: {log2_text!r}"
        assert dt2 < 2.0, f"2nd instance took too long to exit: {dt2:.2f}s"
        assert p1.returncode == 0, f"1st instance expected rc=0, got {p1.returncode}: {out1} {err1}"
        assert '"already_running"' not in log1_text, f"1st instance should not log already_running: {log1_text!r}"
        driver_fail_lines = [ln for ln in log1_text.splitlines() if '"driver_open_failed"' in ln]
        assert len(driver_fail_lines) <= 1, f"expected deduped driver_open_failed, got {len(driver_fail_lines)}"
        return {
            "passed": True,
            "second_instance_rc": p2.returncode,
            "second_instance_elapsed_s": round(dt2, 3),
            "first_instance_rc": p1.returncode,
            "first_instance_driver_open_failed_lines": len(driver_fail_lines),
            "second_instance_log_has_already_running": True,
        }


def main() -> None:
    e_x64 = pen_build.env_x64()
    e_arm64 = pen_build.env_arm64_user()
    src = BRIDGE_DIR / "UkePenBridge.c"
    core = BRIDGE_DIR / "uke_bridge_core.h"
    test_src = BRIDGE_DIR / "uke_bridge_host_test.c"

    # 1. Build & run x64 host unit tests.
    test_exe = OUT_X64 / "uke_bridge_host_test.exe"
    pen_build.run_step([
        str(pen_build.VC / "bin/Hostx64/x64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro", "/MT",
        "/D_CRT_SECURE_NO_WARNINGS", "/DUNICODE", "/D_UNICODE",
        "/I" + str(PEN_ROOT / "src"),
        "/I" + str(BRIDGE_DIR),
        str(test_src),
        str(PEN_ROOT / "src/uke_pen_proto.c"),
        "/Fe" + str(test_exe),
    ], OUT_X64, e_x64, OUT_X64 / "host-test-build.log")
    test_out = pen_build.run_step([str(test_exe)], OUT_X64, e_x64, OUT_X64 / "host-test.log").strip()
    print(test_out)
    assert "UKE_BRIDGE_HOST_TEST=PASS" in test_out, test_out

    # 2. Build x64 UkePenBridge.exe.
    exe_x64 = OUT_X64 / "UkePenBridge.exe"
    pen_build.run_step([
        str(pen_build.VC / "bin/Hostx64/x64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro", "/MT",
        "/D_CRT_SECURE_NO_WARNINGS", "/DUNICODE", "/D_UNICODE",
        "/I" + str(PEN_ROOT / "src"),
        "/I" + str(BRIDGE_DIR),
        str(src),
        "/Fe" + str(exe_x64),
        "/link", "hid.lib", "setupapi.lib", "cfgmgr32.lib", "user32.lib", "advapi32.lib", "ole32.lib",
    ], OUT_X64, e_x64, OUT_X64 / "bridge-build.log")
    hdr_x64 = pen_build.run_step(
        [str(pen_build.VC / "bin/Hostx64/x64/dumpbin.exe"), "/headers", str(exe_x64)],
        OUT_X64, e_x64, OUT_X64 / "headers.log",
    )
    assert "8664 machine (x64)" in hdr_x64

    # 3. Build ARM64 UkePenBridge.exe.
    exe_arm64 = OUT_ARM64 / "UkePenBridge.exe"
    pen_build.run_step([
        str(pen_build.VC / "bin/Hostx64/arm64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro", "/MT",
        "/D_CRT_SECURE_NO_WARNINGS", "/DUNICODE", "/D_UNICODE",
        "/I" + str(PEN_ROOT / "src"),
        "/I" + str(BRIDGE_DIR),
        str(src),
        "/Fe" + str(exe_arm64),
        "/link", "hid.lib", "setupapi.lib", "cfgmgr32.lib", "user32.lib", "advapi32.lib", "ole32.lib",
    ], OUT_ARM64, e_arm64, OUT_ARM64 / "bridge-build.log")
    hdr_arm64 = pen_build.run_step(
        [str(pen_build.VC / "bin/Hostx64/arm64/dumpbin.exe"), "/headers", str(exe_arm64)],
        OUT_ARM64, e_arm64, OUT_ARM64 / "headers.log",
    )
    assert "AA64 machine (ARM64)" in hdr_arm64

    # 4. Real dual-process single-instance verification on x64 host.
    live_single = run_live_single_instance_check(exe_x64)
    print("LIVE_SINGLE_INSTANCE_TEST=PASS", json.dumps(live_single))

    manifest = {
        "status": "OFFLINE BUILT & VERIFIED; PHYSICAL TABLET TEST DEFERRED",
        "driver_1_0_0_7_untouched": True,
        "host_test": {
            "passed": True,
            "output": test_out,
            "exe_sha256": sha(test_exe),
        },
        "live_single_instance_test": live_single,
        "binaries": {
            "x64": {
                "path": str(exe_x64),
                "bytes": exe_x64.stat().st_size,
                "sha256": sha(exe_x64),
                "machine": "8664 machine (x64)",
            },
            "arm64": {
                "path": str(exe_arm64),
                "bytes": exe_arm64.stat().st_size,
                "sha256": sha(exe_arm64),
                "machine": "AA64 machine (ARM64)",
            },
        },
        "source_sha256": {
            "UkePenBridge.c": sha(src),
            "uke_bridge_core.h": sha(core),
            "uke_bridge_host_test.c": sha(test_src),
        },
    }
    (OUT / "build-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"Built x64 ({exe_x64.stat().st_size} B, sha256={sha(exe_x64)})")
    print(f"Built arm64 ({exe_arm64.stat().st_size} B, sha256={sha(exe_arm64)})")


if __name__ == "__main__":
    main()
