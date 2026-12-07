# uke-usb-phy

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** USB Type-C PHY and switch companion  
**Device IDs:** `ACPI\UKEU0001`

## Verification

v1.0.0.2: Host tests pass; USB host gate passed; PnP status 0; live-verified `UkeUsbTuneDwc31RxThreshold()` clearing DWC3.1 `GRXTHRCFG` (`0xC10C`) on `GSNPSID 0x3331xxxx` to restore full USB 3.2 Gen2 throughput on Pad 7.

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
