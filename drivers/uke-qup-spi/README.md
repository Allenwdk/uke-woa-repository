# uke-qup-spi

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** QUPv3 GENI SPI controller  
**Device IDs:** `ACPI\UKES0004`

## Verification

Host tests pass; PnP status 0 in the golden baseline.

## Limits

GSI/SE resources are taken from ACPI; board-specific clock votes are validated at start.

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

QUPv3 GENI SPI host controller driver.

## 中文摘要

QUPv3 GENI SPI 主机控制器驱动。
