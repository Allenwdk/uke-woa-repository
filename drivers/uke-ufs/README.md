# uke-ufs

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** UFS StorPort miniport  
**Device IDs:** `ACPI\UKE0001`, `ACPI\QCOM24A5`

## Verification

v1.0.0.5: Fixed DIRQL `UkeUfsInterrupt` W1C ordering (`UFS_REG_IS` cleared with full `__dsb(_ARM64_BARRIER_SY)` barrier before sampling `UFS_REG_UTRLDBR`, plus bounded drain loop), added `StorPortSynchronizeAccess` slot synchronization across `HwStorStartIo`/`Abort`/`ResetLun`/`ResetBus`, and moved slot release after response decode; live-verified on Pad 7 under concurrent 4-worker random 4K/64K write/flush/read + DVFS stress with 0 Event ID 129/153 stalls. Builds cleanly on v1.0.0.4 boot-drive & dump-mode compliance, strictly read-only WLUN `0xC4` RPMB bridge (`"UKERPMB0"`), and surgical GPT-metadata-only A/B slot switch (`"UKEGPT00"`).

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
