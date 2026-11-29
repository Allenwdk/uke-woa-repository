# uke-backlight

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Dual KTZ8866 I2C backlight controller  
**Device IDs:** `ACPI\UKEL0001`

## Verification

Host tests pass; WMI brightness control verified on device (68 -> 40 -> 68); PnP status 0.

## Limits

Panel-specific init sequence; brightness curve is device-tuned.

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

Dual KTZ8866 I2C backlight driver with WMI brightness control.

## 中文摘要

双 KTZ8866 I2C 背光驱动，提供 WMI 亮度控制。
