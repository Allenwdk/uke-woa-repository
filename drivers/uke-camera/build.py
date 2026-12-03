# SPDX-License-Identifier: MIT
"""Build and offline-verify UKE Camera v1.0.0.5 (Rear OV13B10 + Front OV08D10) in an isolated dir."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parent
VC = Path(os.environ.get("UKE_MSVC_DIR", ""))
if not VC.is_dir():
    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")
SDK = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10"))
WDK_ROOT = Path(os.environ.get("UKE_WDK_ROOT", ""))
WDK_ARM64 = WDK_ROOT / "microsoft.windows.wdk.arm64/c"
WDK_X64 = WDK_ROOT / "microsoft.windows.wdk.x64/c"
if not WDK_ROOT.is_dir():
    raise SystemExit("UKE_WDK_ROOT must point to the extracted WDK toolchain root")
VERSION = "10.0.26100.0"

OUT = ROOT / "out"
OUT_X64 = OUT / "x64"
OUT_ARM64 = OUT / "arm64"
OUT_PKG = OUT / "pkg-1.0.0.6-unsigned"
OUT_SYM = OUT / "symbols"
for d in (OUT_X64, OUT_ARM64, OUT_PKG, OUT_SYM):
    d.mkdir(parents=True, exist_ok=True)


def run_step(cmd, cwd, env, log_path):
    res = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True)
    text = (res.stdout + res.stderr).decode("utf-8", errors="replace")
    log_path.write_text(text, encoding="utf-8")
    if res.returncode != 0:
        print(text.encode("ascii", "backslashreplace").decode("ascii"))
        raise SystemExit(res.returncode)
    return text


def sha(p: Path) -> str:
    return hashlib.file_digest(p.open("rb"), "sha256").hexdigest()


def verify_wdf_bind(sys_path: Path) -> dict:
    data = sys_path.read_bytes()
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    num_sec = struct.unpack_from("<H", data, e_lfanew + 6)[0]
    opt_sz = struct.unpack_from("<H", data, e_lfanew + 20)[0]
    image_base = struct.unpack_from("<Q", data, e_lfanew + 24 + 24)[0]
    sec_off = e_lfanew + 24 + opt_sz
    secs = []
    for i in range(num_sec):
        s = data[sec_off + i * 40 : sec_off + (i + 1) * 40]
        secs.append((s[:8].rstrip(b"\x00").decode(errors="ignore"),
                     *struct.unpack_from("<IIII", s, 8)))

    def raw_to_va(r: int):
        for _, _vs, va, _rs, ra in secs:
            if ra <= r < ra + _rs:
                return image_base + va + (r - ra)
        return None

    kmdf_res = None
    for m in re.finditer(re.escape("KmdfLibrary".encode("utf-16le")), data):
        va = raw_to_va(m.start())
        if va:
            for p in re.finditer(re.escape(struct.pack("<Q", va)), data):
                poff = p.start() - 8
                if poff >= 0:
                    sz, _pad, _ptr, maj, minv, bld, fc = struct.unpack_from("<IIQIIII", data, poff)
                    if sz in (0x50, 0x58):
                        kmdf_res = {"size": sz, "major": maj, "minor": minv,
                                    "build": bld, "func_count": fc}
    assert kmdf_res and kmdf_res["major"] == 1 and kmdf_res["minor"] == 33, \
        f"Bad WdfBindInfo: {kmdf_res}"
    min_ver_ok = False
    for sname, _vs, _va, rs, ra in secs:
        if ra and rs and sname == ".data":
            sec_bytes = data[ra : ra + rs]
            for off in range(0, len(sec_bytes) - 4, 4):
                if struct.unpack_from("<I", sec_bytes, off)[0] == 0x21:
                    min_ver_ok = True
                    break
    assert min_ver_ok, "WdfMinimumVersionRequired (0x21) missing in .data"
    return {"kmdf": kmdf_res, "min_ver_0x21_present": min_ver_ok}


def env_x64() -> dict:
    e = os.environ.copy()
    e["PATH"] = str(VC / "bin/Hostx64/x64") + os.pathsep + e["PATH"]
    e["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(SDK / f"Include/{VERSION}/ucrt"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/um"),
    ])
    e["LIB"] = os.pathsep.join([
        str(VC / "lib/x64"),
        str(SDK / f"Lib/{VERSION}/ucrt/x64"),
        str(SDK / f"Lib/{VERSION}/um/x64"),
    ])
    return e


def env_arm64() -> dict:
    e = os.environ.copy()
    e["PATH"] = str(VC / "bin/Hostx64/arm64") + os.pathsep + e["PATH"]
    e["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(WDK_ARM64 / f"Include/{VERSION}/km"),
        str(WDK_ARM64 / "Include/wdf/kmdf/1.33"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/ucrt"),
    ])
    e["LIB"] = os.pathsep.join([
        str(WDK_ARM64 / f"Lib/{VERSION}/km/ARM64"),
        str(WDK_ARM64 / "Lib/wdf/kmdf/ARM64/1.33"),
    ])
    return e


def env_arm64_user() -> dict:
    e = os.environ.copy()
    e["PATH"] = str(VC / "bin/Hostx64/arm64") + os.pathsep + e["PATH"]
    e["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(SDK / f"Include/{VERSION}/ucrt"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/um"),
    ])
    e["LIB"] = os.pathsep.join([
        str(VC / "lib/arm64"),
        str(SDK / f"Lib/{VERSION}/ucrt/arm64"),
        str(SDK / f"Lib/{VERSION}/um/arm64"),
    ])
    return e


def main() -> None:
    e64 = env_x64()
    test_exe = OUT_X64 / "uke_camera_host_test.exe"
    run_step([
        str(VC / "bin/Hostx64/x64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro",
        "/D_CRT_SECURE_NO_WARNINGS",
        "/I" + str(ROOT / "src"),
        str(ROOT / "tests/uke_camera_host_test.c"),
        str(ROOT / "src/uke_camera_model.c"),
        str(ROOT / "src/uke_camera_hw.c"),
        "/Fe" + str(test_exe),
    ], OUT_X64, e64, OUT_X64 / "build.log")
    test_out = run_step([str(test_exe)], OUT_X64, e64, OUT_X64 / "test.log").strip()
    print(test_out)
    assert "UKE_CAMERA_HOST_TEST=PASS" in test_out, "Host tests failed!"

    probe_x64 = OUT_X64 / "UkeCameraProbe.exe"
    run_step([
        str(VC / "bin/Hostx64/x64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro", "/MT",
        "/D_CRT_SECURE_NO_WARNINGS",
        "/I" + str(ROOT / "src"),
        str(ROOT / "src/UkeCameraProbe.c"),
        "/Fe" + str(probe_x64),
    ], OUT_X64, e64, OUT_X64 / "probe-x64-build.log")

    probe_arm64 = OUT_ARM64 / "UkeCameraProbe.exe"
    run_step([
        str(VC / "bin/Hostx64/arm64/cl.exe"),
        "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/Brepro", "/MT",
        "/D_CRT_SECURE_NO_WARNINGS",
        "/I" + str(ROOT / "src"),
        str(ROOT / "src/UkeCameraProbe.c"),
        "/Fe" + str(probe_arm64),
    ], OUT_ARM64, env_arm64_user(), OUT_ARM64 / "probe-build.log")

    e = env_arm64()
    sys_unsigned = OUT_ARM64 / "uke_camera_unsigned.sys"
    run_step([
        str(VC / "bin/Hostx64/arm64/cl.exe"),
        "/nologo", "/TC", "/W4", "/WX", "/wd4324", "/O2", "/Brepro", "/Zi", "/kernel", "/GS-", "/Zl",
        "/D_ARM64_", "/DARM64", "/DUKE_KERNEL_BUILD=1",
        "/DKMDF_VERSION_MAJOR=1", "/DKMDF_VERSION_MINOR=33",
        "/DKMDF_MINIMUM_VERSION_REQUIRED=33",
        "/DNTDDI_VERSION=0x0A00000C", "/D_WIN32_WINNT=0x0A00",
        "/I" + str(ROOT / "src"),
        str(ROOT / "src/uke_camera_model.c"),
        str(ROOT / "src/uke_camera_hw.c"),
        str(ROOT / "src/uke_camera.c"),
        "/Fe" + str(sys_unsigned),
        "/link", "/driver", "/subsystem:native", "/entry:FxDriverEntry", "/DEBUG",
        "/nodefaultlib", "/incremental:no", "/integritycheck",
        "bufferoverflowfastfailk.lib",
        "wdfdriverentry.lib", "wdfldr.lib", "libcntpr.lib",
        "ntoskrnl.lib", "hal.lib",
    ], OUT_ARM64, e, OUT_ARM64 / "build.log")

    run_step([str(VC / "bin/Hostx64/arm64/dumpbin.exe"), "/headers", str(sys_unsigned)],
             OUT_ARM64, e, OUT_ARM64 / "headers.log")
    run_step([str(VC / "bin/Hostx64/arm64/dumpbin.exe"), "/imports", str(sys_unsigned)],
             OUT_ARM64, e, OUT_ARM64 / "imports.log")
    binds = verify_wdf_bind(sys_unsigned)
    pdb_dst = OUT_SYM / "uke_camera.pdb"
    pdb_src = OUT_ARM64 / "uke_camera_unsigned.pdb"
    if pdb_src.exists():
        shutil.copy2(pdb_src, pdb_dst)

    pkg_sys = OUT_PKG / "uke_camera.sys"
    pkg_inf = OUT_PKG / "uke_camera.inf"
    shutil.copy2(sys_unsigned, pkg_sys)
    shutil.copy2(ROOT / "uke_camera.inf", pkg_inf)

    infverif = WDK_X64 / f"tools/{VERSION}/x64/infverif.exe"
    run_step([str(infverif), "/v", str(pkg_inf)], OUT_PKG,
             os.environ.copy(), OUT_PKG / "infverif.log")

    inf2cat = WDK_X64 / f"bin/{VERSION}/x86/Inf2Cat.exe"
    run_step([str(inf2cat), f"/driver:{OUT_PKG}", "/os:10_VB_ARM64"],
             OUT_PKG, os.environ.copy(), OUT_PKG / "inf2cat.log")
    pkg_cat = OUT_PKG / "uke_camera.cat"
    assert pkg_cat.exists(), "Inf2Cat did not produce uke_camera.cat"

    headers = (OUT_ARM64 / "headers.log").read_text(encoding="utf-8", errors="replace")
    manifest = {
        "version": "1.0.0.5",
        "status": "OFFLINE BUILT & VERIFIED (UNSIGNED CANDIDATE — READY FOR SIGNING & LIVE WINDOWS TEST)",
        "physical_verified": False,
        "x64_unit_test_passed": "UKE_CAMERA_HOST_TEST=PASS" in test_out,
        "x64_unit_test_output": test_out,
        "binds": binds,
        "arm64_machine_aa64": "AA64" in headers,
        "pkg_dir": str(OUT_PKG),
        "arm64_sys_bytes": sys_unsigned.stat().st_size,
        "arm64_sys_sha256": sha(sys_unsigned),
        "pdb_sha256": sha(pdb_dst) if pdb_dst.exists() else None,
        "inf_sha256": sha(pkg_inf),
        "cat_bytes": pkg_cat.stat().st_size,
        "cat_sha256": sha(pkg_cat),
        "probe_arm64_bytes": probe_arm64.stat().st_size,
        "probe_arm64_sha256": sha(probe_arm64),
        "probe_x64_bytes": probe_x64.stat().st_size,
        "probe_x64_sha256": sha(probe_x64),
        "infverif_passed": True,
        "inf2cat_passed": True,
    }
    (OUT / "build-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"Built {pkg_sys} ({pkg_sys.stat().st_size} B, sha256={sha(pkg_sys)})")
    print(f"Built {pkg_cat} ({pkg_cat.stat().st_size} B, sha256={sha(pkg_cat)})")
    print(f"Built {probe_arm64} ({probe_arm64.stat().st_size} B, sha256={sha(probe_arm64)})")


if __name__ == "__main__":
    main()
