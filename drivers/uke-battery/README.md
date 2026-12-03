# uke-battery

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** PM7550BA BCL battery  
**Device IDs:** `UKE\SPMI_BATTERY`

## Verification

Host tests pass (314 assertions); PnP status 0 (1.0.0.9); capacity/SOC and magnetic pen-dock charger/MAC/SOC properties verified on device. Independent VBUS/current verification is still open.

## Limits

OCV-to-SOC fallback is board-calibrated; charging-path measurements are not independently verified.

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

PM7550BA battery class driver with SPMI and GLINK power-supply data.

## 中文摘要

PM7550BA 电池类驱动，使用 SPMI 与 GLINK 电源数据。
