# uke-hall

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Dual hall sensor HID  
**Device IDs:** `ACPI\UKEH0001`

## Verification

Host tests pass (47 assertions); PnP status 0 and problem CM_PROB_NONE in the golden baseline (device-resources.log:95).

## Limits

Expects two GPIO interrupts and two GPIO I/O resources (GPIO99/100) from the ACPI node; the ASL is not part of this repository.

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

Dual hall sensor driver for lid and tablet-mode state, exposed as HID.

## 中文摘要

双霍尔传感器驱动，上报翻盖与平板模式状态（HID）。
