# uke-pmic-rtc

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** PMK8550 SPMI PMIC RTC  
**Device IDs:** `UKE\SPMI_RTC`

## Verification

Host tests pass; PnP status 0 in the golden baseline.

## Limits

RTC only; alarm/wake behavior depends on the PMIC configuration.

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

PMK8550 SPMI PMIC real-time clock driver.

## 中文摘要

PMK8550 SPMI PMIC 实时时钟驱动。
