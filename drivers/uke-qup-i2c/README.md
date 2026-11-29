# uke-qup-i2c

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** QUPv3 GENI I2C controller  
**Device IDs:** `ACPI\UKEI0000`, `ACPI\UKEI0003`, `ACPI\UKEI0009`, `ACPI\UKEI000A`

## Verification

Host tests pass; bus instances enumerate with PnP status 0 in the golden baseline.

## Limits

Uses the ACPI _CRS resources for each SE instance; no dynamic reconfiguration.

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

QUPv3 GENI I2C host controller driver.

## 中文摘要

QUPv3 GENI I2C 主机控制器驱动。
