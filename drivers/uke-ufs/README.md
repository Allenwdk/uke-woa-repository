# uke-ufs

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** UFS StorPort miniport  
**Device IDs:** `ACPI\UKE0001`, `ACPI\QCOM24A5`

## Verification

v1.0.0.4: Microsoft boot-drive & dump-mode compliant, strictly read-only UFS WLUN `0xC4` RPMB bridge (`"UKERPMB0"`), plus surgical GPT-metadata-only A/B slot switch & `bBootLunEn` miniport IOCTL (`"UKEGPT00"`, restricted to Primary LBA 1..5 / Backup last 16 LBAs on LUN 0/1/2/4); live-verified Slot B Windows <-> Slot A Android round-trip.

## Limits

Boot-critical storage driver. Standard SCSI writes remain restricted to the Windows write window (LUN 1..5 stay Read-Only); only authenticated `"UKEGPT00"` miniport IOCTLs can update GPT metadata LBAs and `bBootLunEn`.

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
