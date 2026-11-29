# uke-bt

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** WCN6750 Bluetooth UART BTHX bus  
**Device IDs:** `ACPI\UKEB0002`

## Verification

Host tests pass; PnP status 0; a Bluetooth headset enumerated. Audio latency and input stability remain open.

## Limits

Requires msbtfw12 and msnv12 firmware from the user's own device; firmware is not in this repository.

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

WCN6750 Bluetooth UART transport driver.

## 中文摘要

WCN6750 蓝牙 UART 传输驱动。
