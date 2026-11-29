# uke-ir

**Status:** `DEPLOYED`  
**License:** MIT  
**Role:** SPI infrared blaster (QUP0 SE1)  
**Device IDs:** `ACPI\UKEI0001`

## Verification

Host tests pass; PnP status 0 in the golden baseline.

## Limits

No dedicated IR remote acceptance matrix; carrier/duty programming is board-specific.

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

QUP0 SE1 SPI infrared blaster driver.

## 中文摘要

QUP0 SE1 SPI 红外发射驱动。
