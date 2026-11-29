# uke-usb-phy

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** USB Type-C PHY and switch companion  
**Device IDs:** `ACPI\UKEU0001`

## Verification

Host tests pass; USB host gate passed; PnP status 0 in the golden baseline.

## Limits

Companion driver only; the USB host controller stack is inbox Windows.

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

SM7675 USB Type-C PHY and switch companion driver.

## 中文摘要

SM7675 USB Type-C PHY 与切换 companion 驱动。
