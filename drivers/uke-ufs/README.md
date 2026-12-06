# uke-ufs

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** UFS StorPort miniport  
**Device IDs:** `ACPI\UKE0001`, `ACPI\QCOM24A5`

## Verification

v1.0.0.3: Microsoft boot-drive & dump-mode compliant (dump=1/hiber=1, <=12 KiB dump pool, pure storport.sys imports, zero registry in dump mode) plus strictly read-only UFS WLUN `0xC4` RPMB bridge (`IOCTL_SCSI_MINIPORT` `"UKERPMB0"`, hard-blocking write/key-program frames); live-verified HS-G4 Rate-B 2-Lane boot with `dump_uke_ufs.sys` and `uke-qtee` RPMB reads.

## Limits

Boot-critical storage driver. The write window is restricted to the Windows partition; it does not write GPT, ESP, or boot partitions.

## Build

Prerequisites: MSVC 14.51, WDK/SDK 10.0.26100, Python 3.11+.

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_WDK_ROOT = "C:\path\to\wdk-toolchain"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # optional
python build.py
```

Outputs: `out/x64` (host tests), `out/arm64` (driver), `out/pkg` (INF/CAT).

## Scope

SM7675 UFS host controller miniport used as the Windows boot storage path.

## 中文摘要

SM7675 UFS 主机控制器 miniport，Windows 启动存储路径。
