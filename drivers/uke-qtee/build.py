#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build, host-test, and package standalone uke_qtee.sys (ARM64 KMDF 1.33)."""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMMON = ROOT.parent / "common"
OUT_HOST = ROOT / "out" / "host"
OUT_ARM64 = ROOT / "out" / "arm64"
OUT_PKG = ROOT / "out" / "pkg"


def find_msvc() -> Path:
    env = os.environ.get("UKE_MSVC_DIR", "").strip()
    if env and Path(env).is_dir():
        return Path(env).resolve()
    vswhere = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio/Installer/vswhere.exe"
    )
    res = subprocess.run([str(vswhere), "-latest", "-products", "*", "-property", "installationPath"], capture_output=True, text=True, check=False)
    vers = sorted((Path(res.stdout.strip()) / "VC/Tools/MSVC").iterdir(), reverse=True)
    return vers[0].resolve()


def find_sdk() -> tuple[Path, str]:
    sdk = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10")).resolve()
    vers = sorted([p.name for p in (sdk / "Include").iterdir() if p.is_dir() and p.name.startswith("10.0.")], reverse=True)
    return sdk, ("10.0.26100.0" if "10.0.26100.0" in vers else vers[0])


def find_wdk() -> Path:
    env = os.environ.get("UKE_WDK_ROOT", "").strip()
    if env and Path(env).is_dir():
        return Path(env).resolve()
    raise SystemExit("UKE_WDK_ROOT is not set")


def run(cmd: list[str], env: dict[str, str], label: str) -> str:
    res = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(f"[uke-qtee] {label} FAILED (rc={res.returncode})\n{res.stdout}\n{res.stderr}\n")
        raise SystemExit(res.returncode)
    return res.stdout


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-package", action="store_true", help="stop after host tests and ARM64 link")
    opts = parser.parse_args()
    vc = find_msvc()
    sdk, sdk_ver = find_sdk()
    wdk = find_wdk()

    OUT_HOST.mkdir(parents=True, exist_ok=True)
    OUT_ARM64.mkdir(parents=True, exist_ok=True)

    # 1. Host unit tests (x64)
    cl_x64 = vc / "bin/Hostx64/x64/cl.exe"
    env_x64 = os.environ.copy()
    env_x64["PATH"] = str(cl_x64.parent) + os.pathsep + env_x64.get("PATH", "")
    env_x64["INCLUDE"] = os.pathsep.join([
        str(vc / "include"),
        str(sdk / f"Include/{sdk_ver}/ucrt"),
        str(sdk / f"Include/{sdk_ver}/shared"),
        str(sdk / f"Include/{sdk_ver}/um"),
    ])
    env_x64["LIB"] = os.pathsep.join([
        str(vc / "lib/x64"),
        str(sdk / f"Lib/{sdk_ver}/ucrt/x64"),
        str(sdk / f"Lib/{sdk_ver}/um/x64"),
    ])
    test_exe = OUT_HOST / "uke_qtee_host_test.exe"
    run(
        [
            str(cl_x64), "/nologo", "/W4", "/WX", "/O2",
            f"/Fo{OUT_HOST}\\", f"/Fe{test_exe}",
            str(ROOT / "test/uke_qtee_host_test.c"),
            str(ROOT / "src/uke_qtee_proto.c"),
        ],
        env_x64,
        "compile host test",
    )
    print(run([str(test_exe)], env_x64, "run host test").strip())

    # 2. ARM64 KMDF 1.33 driver build (/GS enabled)
    wdk_a64 = wdk / "microsoft.windows.wdk.arm64/c"
    wdk_x64 = wdk / "microsoft.windows.wdk.x64/c"
    cl_a64 = vc / "bin/Hostx64/arm64/cl.exe"
    armasm64 = vc / "bin/Hostx64/arm64/armasm64.exe"
    link_a64 = vc / "bin/Hostx64/arm64/link.exe"
    wdk_ver = sorted([p.name for p in (wdk_a64 / "Include").iterdir() if p.is_dir() and p.name.startswith("10.0.")], reverse=True)[0]

    env_a64 = os.environ.copy()
    env_a64["PATH"] = os.pathsep.join([str(cl_a64.parent), str(vc / "bin/Hostx64/x64"), env_a64.get("PATH", "")])
    env_a64["INCLUDE"] = os.pathsep.join([
        str(vc / "include"),
        str(wdk_a64 / f"Include/{wdk_ver}/km"),
        str(wdk_a64 / "Include/wdf/kmdf/1.33"),
        str(sdk / f"Include/{sdk_ver}/shared"),
        str(sdk / f"Include/{sdk_ver}/ucrt"),
    ])
    env_a64["LIB"] = os.pathsep.join([
        str(wdk_a64 / f"Lib/{wdk_ver}/km/arm64"),
        str(wdk_a64 / "Lib/wdf/kmdf/arm64/1.33"),
        str(vc / "lib/arm64"),
    ])

    smc_obj = OUT_ARM64 / "uke_arm64_smc.obj"
    run([str(armasm64), "-nologo", str(COMMON / "tier2_arch/uke_arm64_smc.asm"), "-o", str(smc_obj)], env_a64, "assemble uke_arm64_smc.asm")

    cflags = [
        "/nologo", "/c", "/TC", "/utf-8", "/kernel", "/W4", "/WX", "/wd4324", "/O2", "/GS", "/Zl", "/guard:cf", "/Brepro",
        "/D_ARM64_", "/DARM64", "/DUKE_KERNEL_BUILD=1",
        "/DKMDF_VERSION_MAJOR=1", "/DKMDF_VERSION_MINOR=33", "/DKMDF_MINIMUM_VERSION_REQUIRED=33",
        "/DWINNT=1", "/DNTDDI_VERSION=0x0A00000C", "/D_WIN32_WINNT=0x0A00",
        f"/Fo{OUT_ARM64}\\",
    ]
    run([str(cl_a64), *cflags, str(ROOT / "src/uke_qtee.c"), str(ROOT / "src/uke_qtee_proto.c")], env_a64, "compile uke_qtee")

    sys_path = OUT_ARM64 / "uke_qtee.sys"
    run(
        [
            str(link_a64), "/nologo", "/DRIVER", "/SUBSYSTEM:NATIVE,10.00", "/MACHINE:ARM64",
            "/ENTRY:FxDriverEntry", "/MERGE:_TEXT=.text", "/INTEGRITYCHECK", "/OPT:REF", "/OPT:ICF",
            "/NODEFAULTLIB", "/Brepro", "/GUARD:CF",
            f"/OUT:{sys_path}",
            str(OUT_ARM64 / "uke_qtee.obj"),
            str(OUT_ARM64 / "uke_qtee_proto.obj"),
            str(smc_obj),
            "WdfDriverEntry.lib", "WdfLdr.lib", "wdmsec.lib", "libcntpr.lib", "ntoskrnl.lib", "hal.lib", "BufferOverflowFastFailK.lib",
        ],
        env_a64,
        "link uke_qtee.sys",
    )

    if opts.no_package:
        print(f"[uke-qtee] PASS: {sys_path} ({sys_path.stat().st_size} bytes; not packaged)")
        return 0

    OUT_PKG.mkdir(parents=True, exist_ok=True)
    shutil.copy2(sys_path, OUT_PKG / "uke_qtee.sys")
    shutil.copy2(ROOT / "inf/uke_qtee.inf", OUT_PKG / "uke_qtee.inf")

    infverif = wdk_x64 / f"tools/{wdk_ver}/x64/infverif.exe"
    if infverif.is_file():
        run([str(infverif), "/v", str(OUT_PKG / "uke_qtee.inf")], env_a64, "infverif")
    inf2cat = wdk_x64 / f"bin/{wdk_ver}/x86/inf2cat.exe"
    if inf2cat.is_file():
        run([str(inf2cat), f"/driver:{OUT_PKG}", "/os:10_VB_ARM64", "/uselocaltime"], env_a64, "inf2cat")
    print(f"[uke-qtee] PASS: {sys_path} ({sys_path.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
