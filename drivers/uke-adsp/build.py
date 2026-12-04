# SPDX-License-Identifier: MIT
"""Build and offline-verify UKE clean-room SM7675 ADSP Core Subsystem driver."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parent
WPSS_SRC = ROOT.parent / "uke-wpss/src"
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
PKG_VERSION = re.search(r"(?im)^DriverVer[ \t]*=[ \t]*[^,\s]+,([\d.]+)", (ROOT / "uke_adsp.inf").read_text())[1]
OUT_PKG = OUT / f"unsigned-{PKG_VERSION}"
for d in (OUT_X64, OUT_ARM64, OUT_PKG):
    d.mkdir(parents=True, exist_ok=True)


def run_step(cmd, cwd, env, log_path):
    res = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True)
    text = (res.stdout + res.stderr).decode("utf-8", errors="replace")
    log_path.write_text(text, encoding="utf-8")
    if res.returncode != 0:
        print(text)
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
        secs.append((s[:8].rstrip(b"\x00").decode(errors="ignore"), *struct.unpack_from("<IIII", s, 8)))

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
                        kmdf_res = {"size": sz, "major": maj, "minor": minv, "build": bld, "func_count": fc}
    assert kmdf_res and kmdf_res["major"] == 1 and kmdf_res["minor"] == 33, f"Bad WdfBindInfo: {kmdf_res}"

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


def main() -> None:
    env_x64 = os.environ.copy()
    env_x64["PATH"] = str(VC / "bin/Hostx64/x64") + os.pathsep + env_x64["PATH"]
    env_x64["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(SDK / f"Include/{VERSION}/ucrt"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/um"),
    ])
    env_x64["LIB"] = os.pathsep.join([
        str(VC / "lib/x64"),
        str(SDK / f"Lib/{VERSION}/ucrt/x64"),
        str(SDK / f"Lib/{VERSION}/um/x64"),
    ])
    test_exe = OUT_X64 / "uke_adsp_host_test.exe"
    run_step(
        [
            str(VC / "bin/Hostx64/x64/cl.exe"),
            "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/D_CRT_SECURE_NO_WARNINGS",
            "/I" + str(ROOT / "src"),
            str(ROOT / "tests/uke_adsp_host_test.c"),
            str(ROOT / "src/uke_adsp_proto.c"),
            str(ROOT / "src/uke_adsp_fastrpc.c"),
            str(ROOT / "src/uke_adsp_recovery.c"),
            "/Fe" + str(test_exe),
        ],
        OUT_X64, env_x64, OUT_X64 / "build.log",
    )
    test_out = run_step([str(test_exe)], OUT_X64, env_x64, OUT_X64 / "test.log").strip()
    print(test_out)

    env_arm64 = os.environ.copy()
    env_arm64["PATH"] = str(VC / "bin/Hostx64/arm64") + os.pathsep + env_arm64["PATH"]
    env_arm64["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(WDK_ARM64 / f"Include/{VERSION}/km"),
        str(WDK_ARM64 / f"Include/wdf/kmdf/1.33"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/ucrt"),
    ])
    env_arm64["LIB"] = os.pathsep.join([
        str(WDK_ARM64 / f"Lib/{VERSION}/km/arm64"),
        str(WDK_ARM64 / "Lib/wdf/kmdf/arm64/1.33"),
        str(VC / "lib/arm64"),
    ])

    # Assemble ARM64 SMCCC SMC & D-cache PoC clean+invalidate helper from uke-wpss
    smc_obj = OUT_ARM64 / "uke_wpss_smc.obj"
    run_step(
        [
            str(VC / "bin/Hostx64/arm64/armasm64.exe"),
            "-nologo",
            str(ROOT.parent / "common/tier2_arch/uke_arm64_smc.asm"),
            "-o", str(smc_obj),
        ],
        OUT_ARM64, env_arm64, OUT_ARM64 / "uke_wpss_smc.log",
    )

    cflags = [
        str(VC / "bin/Hostx64/arm64/cl.exe"),
        "/nologo", "/c", "/TC", "/W4", "/WX", "/O2", "/kernel", "/GS", "/Zl",
        "/D_ARM64_", "/DARM64", "/DUKE_KERNEL_BUILD=1",
        "/DKMDF_VERSION_MAJOR=1", "/DKMDF_VERSION_MINOR=33",
        "/DKMDF_MINIMUM_VERSION_REQUIRED=33",
        "/DWINNT=1", "/DNTDDI_VERSION=0x0A00000C", "/D_WIN32_WINNT=0x0A00",
        "/I" + str(ROOT / "src"),
        "/I" + str(WPSS_SRC),
    ]
    objs = [str(smc_obj)]
    for src_path in [
        ROOT / "src/uke_adsp.c",
        ROOT / "src/uke_adsp_proto.c",
        ROOT / "src/uke_adsp_fastrpc.c",
        ROOT / "src/uke_adsp_recovery.c",
        WPSS_SRC / "uke_wpss_hw.c",
        WPSS_SRC / "uke_wpss_power.c",
        WPSS_SRC / "uke_wpss_smmu.c",
    ]:
        obj = OUT_ARM64 / (src_path.stem + ".obj")
        run_step(cflags + [str(src_path), "/Fo" + str(obj)], OUT_ARM64, env_arm64, OUT_ARM64 / f"{src_path.stem}.log")
        objs.append(str(obj))

    sys_out = OUT_ARM64 / "uke_adsp.sys"
    run_step(
        [
            str(VC / "bin/Hostx64/arm64/link.exe"),
            "/nologo", "/DRIVER", "/SUBSYSTEM:NATIVE,10.00", "/MACHINE:ARM64",
            "/ENTRY:FxDriverEntry", "/MERGE:_TEXT=.text", "/INTEGRITYCHECK",
            "/OPT:REF", "/OPT:ICF", "/NODEFAULTLIB",
            *objs,
            "WdfDriverEntry.lib", "WdfLdr.lib", "wdmsec.lib", "libcntpr.lib", "ntoskrnl.lib", "hal.lib", "BufferOverflowFastFailK.lib",
            "/OUT:" + str(sys_out),
        ],
        OUT_ARM64, env_arm64, OUT_ARM64 / "link.log",
    )
    bind = verify_wdf_bind(sys_out)
    print("Bind verification:", bind)

    shutil.copy2(sys_out, OUT_PKG / "uke_adsp.sys")
    shutil.copy2(ROOT / "uke_adsp.inf", OUT_PKG / "uke_adsp.inf")

    infverif = WDK_X64 / f"tools/{VERSION}/x64/infverif.exe"
    run_step([str(infverif), "/v", str(OUT_PKG / "uke_adsp.inf")], OUT_PKG, os.environ.copy(), OUT_PKG / "infverif.log")
    inf2cat = WDK_X64 / f"bin/{VERSION}/x86/Inf2Cat.exe"
    run_step([str(inf2cat), f"/driver:{OUT_PKG}", "/os:10_VB_ARM64"], OUT_PKG, os.environ.copy(), OUT_PKG / "inf2cat.log")
    assert (OUT_PKG / "uke_adsp.cat").exists(), "Inf2Cat did not produce uke_adsp.cat"

    manifest = {
        "driver": "uke_adsp",
        "version": PKG_VERSION,
        "host_test": test_out,
        "bind": bind,
        "sys_sha256": sha(sys_out),
        "sys_bytes": sys_out.stat().st_size,
    }
    (OUT / "build-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"Built uke_adsp.sys ({sys_out.stat().st_size} B, sha256={manifest['sys_sha256']})")


if __name__ == "__main__":
    main()
