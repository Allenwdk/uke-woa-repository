# uke-kbd

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Nanosic Pogo keyboard and touchpad  
**Device IDs:** `ACPI\UKEK0001`, `ACPI\UKES0060` (inbox `msgpiowin32.inf` binding)

## Verification

### S4 recovery on Pad 7

Version 1.0.0.29 gates host activation on firmware startup. With 1.0.0.28,
an I²C timeout after 3 of 100 MCU data packets left the device in ROM.
All ten application activation attempts then failed. The driver now
checks SPB transfer lengths and resets the MCU before replaying a failed
upload from offset zero. The per-start budget is three attempts. A D0
exit stops the replay, and a new D0 entry starts with a fresh budget.

Run the host tests and check `FwD0Attempt`, `FwAttemptStatus`,
`FwChunksSent`, `FwUploadDone` and `HostInitDone` under the service
Parameters key after each S4. With the keyboard attached, check typing
and touchpad movement, then verify `AuthCompleted=1`, `LastAuthStep=5`
and a stable `AuthFailCount` with uke-qtee 1.0.0.6. Input can work
while the authentication exchange is still failing.

On 2026-12-12, the Pad completed two consecutive S4 cycles on the same
Windows boot with this pair. Each wake transferred all 100 packets in
one attempt and completed authentication once. The keyboard and touchpad
both worked after each wake. The MCU transfer timeout was exercised in
a host simulation only. Neither wake required a hardware retry.

### Earlier verification

v1.0.0.21: Host tests pass (49 assertions); PnP status 0; Pogo hot-plug, cold boot, typing, touchpad, one-shot clean-room 5-step Nanosic mutual authentication via `uke-qtee` (`AuthCompleted=1`, `LastAuthStep=5`, `WatchdogPowerCycleCount=0`, `WatchdogFullResetCount=0`, zero idle re-auths/restarts), Laptop/Slate posture sync via `ACPI\UKES0060` (`PNP0C60` -> `msgpiowin32`, `ConvertibleSlateMode` `1`/`0`), and native Windows 11 HID Keyboard Backlight (`0x0C/0x07`, Dynamic Lighting / `BacklightServer` slider + default `Win+Ctrl+Up/Down` with user-mode hotkey handoff via `\DosDevices\UkeKbd`) verified on device.

## Limits

Requires the Nanosic MCU firmware from the user's own device (and `uke-qtee` + `devauth.mbn` for mutual authentication); firmware is not in this repository.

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
