# SPDX-License-Identifier: MIT
"""Build and offline-verify UKE clean-room SM7675 ADSP SSC -> SensorsCx UMDF 2.33 driver."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent
COMMON_INC = ROOT.parent / "common/include"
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
PKG_VERSION = re.search(r"(?im)^DriverVer[ \t]*=[ \t]*[^,\s]+,([\d.]+)", (ROOT / "uke_sensors.inf").read_text())[1]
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


def main() -> None:
    # 1. Host unit tests under /O2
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
    test_exe = OUT_X64 / "uke_ssc_host_test.exe"
    run_step(
        [
            str(VC / "bin/Hostx64/x64/cl.exe"),
            "/nologo", "/TC", "/std:c11", "/W4", "/WX", "/O2", "/D_CRT_SECURE_NO_WARNINGS",
            "/I" + str(ROOT / "src"),
            str(ROOT / "tests/uke_ssc_host_test.c"),
            str(ROOT / "src/uke_ssc_proto.c"),
            str(ROOT / "src/uke_tftp.c"),
            str(ROOT / "src/uke_fastrpc.c"),
            "/Fe" + str(test_exe),
        ],
        OUT_X64, env_x64, OUT_X64 / "build.log",
    )
    test_out = run_step([str(test_exe)], OUT_X64, env_x64, OUT_X64 / "test.log").strip()
    print(test_out)

    # 2. ARM64 UMDF 2.33 SensorsCx DLL build
    env_arm64 = os.environ.copy()
    env_arm64["PATH"] = str(VC / "bin/Hostx64/arm64") + os.pathsep + env_arm64["PATH"]
    env_arm64["INCLUDE"] = os.pathsep.join([
        str(VC / "include"),
        str(WDK_ARM64 / f"Include/{VERSION}/um/sensors/1.1"),
        str(WDK_ARM64 / f"Include/wdf/umdf/2.33"),
        str(WDK_ARM64 / f"Include/{VERSION}/um"),
        str(SDK / f"Include/{VERSION}/um"),
        str(SDK / f"Include/{VERSION}/shared"),
        str(SDK / f"Include/{VERSION}/ucrt"),
    ])
    env_arm64["LIB"] = os.pathsep.join([
        str(WDK_ARM64 / f"Lib/{VERSION}/um/arm64/sensors/1.1"),
        str(WDK_ARM64 / "Lib/wdf/umdf/arm64/2.33"),
        str(WDK_ARM64 / f"Lib/{VERSION}/um/arm64"),
        str(SDK / f"Lib/{VERSION}/um/arm64"),
        str(SDK / f"Lib/{VERSION}/ucrt/arm64"),
        str(VC / "lib/arm64"),
    ])

    cflags = [
        str(VC / "bin/Hostx64/arm64/cl.exe"),
        "/nologo", "/c", "/TC", "/W4", "/WX", "/O2", "/MT",
        "/D_ARM64_", "/DARM64", "/DUMDF_VERSION_MAJOR=2", "/DUMDF_VERSION_MINOR=33",
        "/DUMDF_MINIMUM_VERSION_REQUIRED=33",
        "/DUMDF_USING_NTSTATUS", "/DUNICODE", "/D_UNICODE",
        "/DNTDDI_VERSION=0x0A00000C", "/D_WIN32_WINNT=0x0A00",
        "/I" + str(ROOT / "src"),
        "/I" + str(COMMON_INC),
    ]

    objs = []
    for src in [ROOT / "src/uke_ssc_proto.c", ROOT / "src/uke_tftp.c", ROOT / "src/uke_fastrpc.c", ROOT / "src/uke_sensors.c"]:
        obj = OUT_ARM64 / (src.stem + ".obj")
        run_step(cflags + [str(src), "/Fo" + str(obj)], OUT_ARM64, env_arm64, OUT_ARM64 / f"{src.stem}.log")
        objs.append(str(obj))

    dll_out = OUT_ARM64 / "uke_sensors.dll"
    run_step(
        [
            str(VC / "bin/Hostx64/arm64/link.exe"),
            "/nologo", "/DLL", "/SUBSYSTEM:WINDOWS,10.00", "/MACHINE:ARM64",
            "/OPT:NOREF", "/OPT:NOICF", "/MERGE:.kmdfclassbind=.data",
            *objs,
            "WdfDriverStubUm.lib", "sensorscxstub.lib", "SensorsUtils.lib", "ntdll.lib", "kernel32.lib", "advapi32.lib", "ole32.lib",
            "/OUT:" + str(dll_out),
        ],
        OUT_ARM64, env_arm64, OUT_ARM64 / "link.log",
    )

    shutil.copy2(dll_out, OUT_PKG / "uke_sensors.dll")
    shutil.copy2(ROOT / "uke_sensors.inf", OUT_PKG / "uke_sensors.inf")

    infverif = WDK_X64 / f"tools/{VERSION}/x64/infverif.exe"
    run_step([str(infverif), "/v", str(OUT_PKG / "uke_sensors.inf")], OUT_PKG, os.environ.copy(), OUT_PKG / "infverif.log")
    inf2cat = WDK_X64 / f"bin/{VERSION}/x86/Inf2Cat.exe"
    run_step([str(inf2cat), f"/driver:{OUT_PKG}", "/os:10_VB_ARM64"], OUT_PKG, os.environ.copy(), OUT_PKG / "inf2cat.log")
    assert (OUT_PKG / "uke_sensors.cat").exists(), "Inf2Cat did not produce uke_sensors.cat"

    manifest = {
        "driver": "uke_sensors",
        "version": PKG_VERSION,
        "host_test": test_out,
        "dll_sha256": sha(dll_out),
        "dll_bytes": dll_out.stat().st_size,
    }
    (OUT / "build-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"Built uke_sensors.dll ({dll_out.stat().st_size} B, sha256={manifest['dll_sha256']})")


if __name__ == "__main__":
    main()
