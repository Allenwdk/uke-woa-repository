# uke-kbd

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** Nanosic Pogo keyboard and touchpad  
**Device IDs:** `ACPI\UKEK0001`

## Verification

Host tests pass; PnP status 0; Pogo hot-plug works. The ~32 ms low-pulse recovery path is still under test.

## Limits

Requires the Nanosic MCU firmware from the user's own device; firmware is not in this repository.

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

Nanosic Pogo keyboard/touchpad VHF driver.

## 中文摘要

Nanosic Pogo 键盘/触控板 VHF 驱动。
