# uke-gpio

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** GPIOClx client driver  
**Device IDs:** `ACPI\UKEG0001`

## Verification

Host tests pass; PnP status 0 in the golden baseline.

## Limits

TLMM pin window mapping is board-specific; bank/pin numbering follows the ACPI resources.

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

SM7675 TLMM GPIO controller driver.

## 中文摘要

SM7675 TLMM GPIO 控制器驱动。
