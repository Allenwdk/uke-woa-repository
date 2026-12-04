#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build drivers/common Tier-1 static library (ARM64) + Tier-2 ARM64 SMC obj and run host tests."""
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
OUT_HOST = ROOT / "out" / "host"
OUT_ARM64 = ROOT / "out" / "arm64"


def find_msvc() -> Path:
    env = os.environ.get("UKE_MSVC_DIR", "").strip()
    if env and Path(env).is_dir():
        return Path(env).resolve()
    vswhere = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio/Installer/vswhere.exe"
    )
    if vswhere.is_file():
        res = subprocess.run(
            [str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
            capture_output=True,
            text=True,
            check=False,
        )
        msvc_root = Path(res.stdout.strip()) / "VC/Tools/MSVC"
        if msvc_root.is_dir():
            vers = sorted([p for p in msvc_root.iterdir() if p.is_dir()], reverse=True)
            if vers:
                return vers[0].resolve()
    raise SystemExit("Unable to locate MSVC (set UKE_MSVC_DIR)")


def find_sdk() -> tuple[Path, str]:
    sdk = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10")).resolve()
    vers = sorted([p.name for p in (sdk / "Include").iterdir() if p.is_dir() and p.name.startswith("10.0.")], reverse=True)
    ver = "10.0.26100.0" if "10.0.26100.0" in vers else vers[0]
    return sdk, ver


def run(cmd: list[str], env: dict[str, str], label: str) -> None:
    res = subprocess.run(cmd, env=env, capture_output=True, text=True)
    if res.returncode != 0:
        sys.stderr.write(f"[uke-common] {label} FAILED (rc={res.returncode})\n{res.stdout}\n{res.stderr}\n")
        raise SystemExit(res.returncode)


def main() -> int:
    vc = find_msvc()
    sdk, sdk_ver = find_sdk()
    OUT_HOST.mkdir(parents=True, exist_ok=True)
    OUT_ARM64.mkdir(parents=True, exist_ok=True)

    tier1_srcs = [
        ROOT / "tier1_proto/uke_rpmh_agg.c",
        ROOT / "tier1_proto/uke_smmu_alloc.c",
        ROOT / "tier1_proto/uke_clk_agg.c",
    ]

    # 1. Build & run x64 host unit tests for Tier 0 + Tier 1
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
    test_exe = OUT_HOST / "uke_common_host_test.exe"
    run(
        [
            str(cl_x64), "/nologo", "/W4", "/WX", "/O2",
            f"/Fo{OUT_HOST}\\", f"/Fe{test_exe}",
            str(ROOT / "test/uke_common_host_test.c"),
            *(str(s) for s in tier1_srcs),
        ],
        env_x64,
        "compile host test",
    )
    res = subprocess.run([str(test_exe)], capture_output=True, text=True)
    print(res.stdout.strip())
    if res.returncode != 0:
        sys.stderr.write(res.stderr)
        return res.returncode

    # 2. Build ARM64 freestanding libuke_proto.lib + libuke_arm64.lib
    cl_arm64 = vc / "bin/Hostx64/arm64/cl.exe"
    armasm64 = vc / "bin/Hostx64/arm64/armasm64.exe"
    lib_exe = vc / "bin/Hostx64/x64/lib.exe"
    env_a64 = os.environ.copy()
    env_a64["PATH"] = str(cl_arm64.parent) + os.pathsep + env_a64.get("PATH", "")

    arm64_objs: list[Path] = []
    for src in tier1_srcs:
        obj = OUT_ARM64 / (src.stem + ".obj")
        run(
            [
                str(cl_arm64), "/nologo", "/c", "/W4", "/WX", "/O2", "/kernel", "/GS",
                "/D_ARM64_", "/DARM64",
                f"/I{vc / 'include'}",
                f"/Fo{obj}",
                str(src),
            ],
            env_a64,
            f"compile {src.name} (arm64)",
        )
        arm64_objs.append(obj)

    run(
        [str(lib_exe), "/nologo", f"/OUT:{OUT_ARM64 / 'libuke_proto.lib'}", *(str(o) for o in arm64_objs)],
        env_a64,
        "archive libuke_proto.lib",
    )

    smc_obj = OUT_ARM64 / "uke_arm64_smc.obj"
    run(
        [str(armasm64), "-nologo", "-o", str(smc_obj), str(ROOT / "tier2_arch/uke_arm64_smc.asm")],
        env_a64,
        "assemble uke_arm64_smc.asm",
    )
    run(
        [str(lib_exe), "/nologo", f"/OUT:{OUT_ARM64 / 'libuke_arm64.lib'}", str(smc_obj)],
        env_a64,
        "archive libuke_arm64.lib",
    )
    print(f"Built ARM64 static libs: {OUT_ARM64 / 'libuke_proto.lib'}, {OUT_ARM64 / 'libuke_arm64.lib'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
