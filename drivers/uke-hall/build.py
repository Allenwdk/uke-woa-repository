# SPDX-License-Identifier: MIT
import hashlib
import json
import os
import shutil
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "out"
X64_OUT = OUT / "x64"
ARM64_OUT = OUT / "arm64"
PKG_OUT = OUT / "pkg"

VC = Path(os.environ.get("UKE_MSVC_DIR", ""))
if not VC.is_dir():
    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")
SDK = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10"))
TOOLCHAIN_ROOT = Path(os.environ.get("UKE_WDK_ROOT", ""))
WDK_ARM64 = TOOLCHAIN_ROOT / "microsoft.windows.wdk.arm64/c"
WDK_X64 = TOOLCHAIN_ROOT / "microsoft.windows.wdk.x64/c"
if not TOOLCHAIN_ROOT.is_dir():
    raise SystemExit("UKE_WDK_ROOT must point to the extracted WDK toolchain root")
VERSION = "10.0.26100.0"

HOST_CL = VC / "bin/Hostx64/x64/cl.exe"
ARM64_CL = VC / "bin/Hostx64/arm64/cl.exe"
DUMPBIN = VC / "bin/Hostx64/x64/dumpbin.exe"
INF2CAT = WDK_X64 / "bin" / VERSION / "x86/Inf2Cat.exe"
INFVERIF = WDK_X64 / "tools" / VERSION / "x64/infverif.exe"


def make_env(arch: str) -> dict[str, str]:
    env = os.environ.copy()
    vc_inc = [str(VC / "include")]
    if arch == "x64":
        inc_paths = vc_inc + [
            str(SDK / "Include" / VERSION / "ucrt"),
            str(SDK / "Include" / VERSION / "shared"),
            str(SDK / "Include" / VERSION / "um"),
        ]
        lib_paths = [
            str(VC / "lib/x64"),
            str(SDK / "Lib" / VERSION / "ucrt/x64"),
            str(SDK / "Lib" / VERSION / "um/x64"),
        ]
        path_pre = [str(VC / "bin/Hostx64/x64")]
    elif arch == "arm64":
        inc_paths = [
            str(WDK_ARM64 / "Include" / VERSION / "km"),
            str(WDK_ARM64 / "Include" / VERSION / "km/crt"),
            str(WDK_ARM64 / "Include" / VERSION / "shared"),
            str(WDK_ARM64 / "Include/wdf/kmdf/1.33"),
            str(SDK / "Include" / VERSION / "shared"),
        ] + vc_inc
        lib_paths = [
            str(WDK_ARM64 / "Lib" / VERSION / "km/ARM64"),
            str(WDK_ARM64 / "Lib/wdf/kmdf/ARM64/1.33"),
        ]
        path_pre = [str(VC / "bin/Hostx64/arm64"), str(VC / "bin/Hostx64/x64")]
    else:
        raise ValueError(arch)

    env["INCLUDE"] = ";".join(inc_paths)
    env["LIB"] = ";".join(lib_paths)
    env["PATH"] = ";".join(path_pre) + ";" + env.get("PATH", "")
    return env


def run_step(cmd: list[str], env: dict[str, str], log_path: Path, cwd: Path = ROOT) -> str:
    proc = subprocess.run(
        cmd,
        cwd=str(cwd),
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    log_path.write_text(proc.stdout, encoding="utf-8", errors="replace")
    if proc.returncode != 0:
        raise RuntimeError(f"Command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stdout}")
    return proc.stdout


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(65536):
            h.update(chunk)
    return h.hexdigest()


def verify_wdf_bind(sys_path: Path) -> dict:
    data = sys_path.read_bytes()
    has_kmdf_str = ("KmdfLibrary\x00".encode("utf-16le") in data) or (b"KmdfLibrary" in data)
    info = {"kmdf_string": has_kmdf_str, "min_ver_0x21_present": False}

    # Scan for WDF_BIND_INFO (64-bit): Size(88), Component(ptr), Major(1), Minor(33), Build(0), FuncCount
    ver_pat = struct.pack("<III", 1, 33, 0)
    idx = 0
    while True:
        p = data.find(ver_pat, idx)
        if p < 0:
            break
        if p >= 16:
            size, comp_va = struct.unpack_from("<QQ", data, p - 16)
            maj, minv, bld, fc = struct.unpack_from("<4I", data, p)
            if size == 88 and comp_va != 0 and 100 <= fc <= 2000:
                info["kmdf"] = {
                    "size": size,
                    "major": maj,
                    "minor": minv,
                    "build": bld,
                    "func_count": fc,
                }
                if p >= 24 and struct.unpack_from("<I", data, p - 24)[0] == 0x21:
                    info["min_ver_0x21_present"] = True
                elif p >= 20 and struct.unpack_from("<I", data, p - 20)[0] == 0x21:
                    info["min_ver_0x21_present"] = True
                break
        idx = p + 4

    if (
        not has_kmdf_str
        or info.get("kmdf", {}).get("major") != 1
        or info.get("kmdf", {}).get("minor") != 33
        or not info["min_ver_0x21_present"]
    ):
        raise RuntimeError(f"Unexpected KMDF bind info: {info}")
    return info


def main() -> None:
    if OUT.exists():
        shutil.rmtree(OUT)
    X64_OUT.mkdir(parents=True)
    ARM64_OUT.mkdir(parents=True)
    PKG_OUT.mkdir(parents=True)

    # 1. Host unit test (x64 user-mode protocol verification)
    x64_env = make_env("x64")
    host_exe = X64_OUT / "uke_hall_host_test.exe"
    run_step(
        [
            str(HOST_CL),
            "/nologo",
            "/TC",
            "/std:c11",
            "/W4",
            "/WX",
            "/O2",
            "/I",
            str(ROOT / "src"),
            f"/Fo{X64_OUT}\\",
            str(ROOT / "tests/uke_hall_host_test.c"),
            str(ROOT / "src/uke_hall_proto.c"),
            f"/Fe{host_exe}",
        ],
        x64_env,
        X64_OUT / "build.log",
    )
    host_out = run_step([str(host_exe)], x64_env, X64_OUT / "test.log").strip()
    if "UKE_HALL_HOST_TEST=PASS" not in host_out:
        raise RuntimeError(f"Host test failed: {host_out}")
    print(host_out)

    # 2. ARM64 KMDF 1.33 + VHF driver build
    arm64_env = make_env("arm64")
    sys_path = ARM64_OUT / "uke_hall.sys"
    run_step(
        [
            str(ARM64_CL),
            "/nologo",
            "/TC",
            "/W4",
            "/WX",
            "/O2",
            "/kernel",
            "/GS-",
            "/Zl",
            "/D_ARM64_",
            "/DARM64",
            "/DUKE_KERNEL_BUILD=1",
            "/DKMDF_VERSION_MAJOR=1",
            "/DKMDF_VERSION_MINOR=33",
            "/DKMDF_MINIMUM_VERSION_REQUIRED=33",
            "/DNTDDI_VERSION=0x0A00000C",
            "/D_WIN32_WINNT=0x0A00",
            "/I",
            str(ROOT / "src"),
            f"/Fo{ARM64_OUT}\\",
            str(ROOT / "src/uke_hall.c"),
            str(ROOT / "src/uke_hall_proto.c"),
            f"/Fe{sys_path}",
            "/link",
            "/driver",
            "/subsystem:native",
            "/entry:FxDriverEntry",
            "/nodefaultlib",
            "/incremental:no",
            "/integritycheck",
            "bufferoverflowfastfailk.lib",
            "wdfdriverentry.lib",
            "wdfldr.lib",
            "vhfkm.lib",
            "libcntpr.lib",
            "ntoskrnl.lib",
            "hal.lib",
        ],
        arm64_env,
        ARM64_OUT / "build.log",
    )

    run_step([str(DUMPBIN), "/imports", str(sys_path)], x64_env, ARM64_OUT / "imports.log")
    bind_info = verify_wdf_bind(sys_path)
    print(f"Bind verification: {bind_info}")
    print(f"Built {sys_path.name} ({sys_path.stat().st_size} B, sha256={sha256_file(sys_path)})")

    # 3. INF verify & CAT package
    pkg_sys = PKG_OUT / "uke_hall.sys"
    pkg_inf = PKG_OUT / "uke_hall.inf"
    shutil.copy2(sys_path, pkg_sys)
    shutil.copy2(ROOT / "uke_hall.inf", pkg_inf)
    inf_out = run_step([str(INFVERIF), "/v", str(pkg_inf)], x64_env, PKG_OUT / "infverif.log")
    print(inf_out.strip())
    cat_out = run_step(
        [str(INF2CAT), f"/driver:{PKG_OUT}", "/os:10_VB_ARM64"],
        x64_env,
        PKG_OUT / "inf2cat.log",
    )
    print(cat_out.strip())

    pkg_cat = PKG_OUT / "uke_hall.cat"
    manifest = {
        "driver": "uke_hall.sys",
        "size": pkg_sys.stat().st_size,
        "sha256": sha256_file(pkg_sys),
        "inf_sha256": sha256_file(pkg_inf),
        "cat_sha256": sha256_file(pkg_cat),
        "bind": bind_info,
    }
    (OUT / "build-manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
