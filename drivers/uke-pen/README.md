# uke-pen

**Status:** `ACCEPTED` (M80p baseline on device; P81c native stack offline-built & host-verified, pending device test)  
**License:** MIT  
**Role:** Integrated native Windows 11 stylus digitizer (Focus Pen Pro P81c `0022:5081` & Focus Pen M80p `0022:4D80`)  
**Device IDs:** `ACPI\UKEP0001`, `BTHLEDEVICE\{00001812-0000-1000-8000-00805F9B34FB}_DEV_VID&010022_PID&5081`

## Verification

- Host tests pass under MSVC `/W4 /WX` (0 failures):
  - `uke_pen_host_test` (876 assertions: 444B composite HID descriptor structural check, 23B Report 1, onset history, confirmed lift, edge deferral, native gestures, radial dial, haptics queue)
  - `uke_pen_hand_test` (135 assertions incl. centi-degree tilt & CSOT/Tianma edge calibration)
  - `uke_pen_hidfix_test` (16 assertions)
  - `uke_bridge_host_test` (76 assertions)
  - `autopair_host_test` (480 assertions incl. P81c `0xFEF5` & dynamic dock MAC swap)
- ARM64 KMDF 1.33 drivers (`uke_pen.sys` 1.0.0.11, `uke_pen_hidfix.sys` 1.0.0.8) & helpers (`UkePenBridge.exe`, `UkePanelCapture.exe`, `UkePenAutoPair.exe`, `UkePenProRadio.exe`) compiled, `InfVerif /v` passed, test-signed & catalog-verified offline. Physical P81c hardware validation on Windows 11 26H2 pending.

## Architecture (Native Focus Pen Pro P81c + M80p)

- **`uke_pen_hidfix.sys` (1.0.0.8)**: Lower filter between `mshidumdf` and `WUDFRd` (`HidOverGatt`) for `VID 0x0022 / PID 0x5081` & `0x4D80`. Patches P81c's 137-byte Report Map and forwards Report 5 (pressure), Report 2 (body gestures), and Report 6 (motion) in-kernel directly to `\\.\UkePen` while suppressing raw Report 2/5 keyboard pollution.
- **`uke_pen.sys` (1.0.0.11)**: Exposes a 444-byte Windows 11 native Pen (`0x0D/0x02`, 23-byte Input Report 1 w/ 16-bit centi-degree tilt, Twist, ScanTime, TransducerSerial, TransducerVendorID, BatteryStrength, Invert/Eraser/SecondaryBarrel), nested Simple Haptics Controller (`0x0E/0x01`, Feature 4 + Output 5), Shortcut Keyboard (`0x01/0x06`, Report 2), and Radial Controller (`0x01/0x0E`, Report 3); auto-syncs panel mode & palm rejection with `uke_touch_hid`.
- **`UkePenProRadio.exe` & `UkePenAutoPair.exe`**: Resident WinRT BLE FE10/FE11/FE12 radio initializer, inverted-call `IOCTL_UKE_PEN_WAIT_HAPTIC` haptic bridge, dock/BLE battery & display-power sync, and `0xFEF5`/dock-assisted zero-hardcoded-MAC auto-pairing.
- **`Install-UkePenPro.ps1`**: Elevated Windows installer staging all 4 drivers (`uke_touch_hid`, `uke_battery`, `uke_pen`, `uke_pen_hidfix`), registry defaults (`PenSwitchState=3`, `PenPalmReject=1`), and logon helper tasks.

## Limits

Consumes 0x1D panel hand frames from uke-touch-hid and BLE pressure reports via UkePenBridge; requires ACPI\UKEP0001 and a paired Xiaomi Focus Pen.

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

Integrated stylus HID driver combining Novatek panel hand frames and BLE pressure via UkePenBridge.

## 中文摘要

集成手写笔 HID 驱动，融合 Novatek 触控面板手笔帧与 BLE 压感上报。
