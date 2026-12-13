# uke-touch-hid

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Novatek NT36532 touchscreen (SPI + VHF)  
**Device IDs:** `ACPI\UKET0001`

## Verification

v1.0.0.15: Host tests pass (375 assertions); PnP status 0; multi-touch input, 0x1D hand-frame capture IOCTL for integrated pen handoff, and hardened SPI transfer pacing verified on device.

## Resume diagnostics

Version 1.0.0.24 publishes `ScanReady` only after the LCD GPIO, chip ID,
memory map, firmware reset acknowledgement, scan commands and SPI event
page are valid. A failed probe keeps the read path closed. A transient bus
failure outside the firmware loader can cause one complete retry. The
loader retains its own three-attempt limit. A display-on transition or a
new D0 session can start a fresh probe after failure.

Check the device parameters for `D0Generation`, `ProbeAttempts`,
`LastProbeStatus`, `ScanReady`, `LastSpiFailureD0` and `LastSpiFailure`.
Service parameters `ProbeFailStep` and `ProbeLastError` retain the last
failed stage even after a successful retry. Stages 10, 11 and 12 cover
firmware, scanning and restoring the event page. `FwScanning` alone
does not verify the page. Compare `ThpFramesValid` over time, then
`ContactsTotal` and `HidReportsSent` during an actual touch.

## Limits

Requires the panel firmware from the user's own device; firmware is not in this repository. Pen/hover is not part of this driver.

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

Novatek NT36532 SPI touchscreen driver with a VHF HID report path.

## 中文摘要

Novatek NT36532 SPI 触摸屏驱动，提供 VHF HID 上报。
