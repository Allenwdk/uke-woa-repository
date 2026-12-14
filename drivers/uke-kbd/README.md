# uke-kbd

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Nanosic Pogo keyboard and touchpad  
**Device IDs:** `ACPI\UKEK0001`, `ACPI\UKES0060` (inbox `msgpiowin32.inf` binding)

## Verification

### Recovery after idle or S4

Version 1.0.0.34 keeps a quiet, authenticated Pogo keyboard idle. Previously
ten seconds without input could start another MiAuth exchange even when
the MCU still reported 0x27. The driver now uses the console display state
to arm one check across off-to-on transitions. A real IRQ or valid frame
after power-on cancels that silence check.

The passive reader waits for GPIO 116 or the interrupt notification during
each response window. A fresh A2 after the final status query must show
both Connected and Auth. The driver no longer sets the MCU Auth bit in its
cached status. D0 exit interrupts the wait. A new explicit reauthentication
request, removal, or rate limit defers or cancels the current attempt
without charging a failed idle recovery.

After activation verify that `PogoStatusGeneration` advanced, `AuthCompleted`
is 1 and `AuthPending` is 0. Leave the screen on for at least one minute.
`AuthAttempts`, `IdleRecoveryCount` and `InvalidFrameCount` should stay
constant without a link or power transition.

Version 1.0.0.33 checks the Hall state, Pogo link and authentication again
under the read lock before a deferred idle reset. A pulse starts the same
bounded firmware upload as D0 recovery. A pending ROM retry retains its
deadline. Input activation and authentication resume only after the
application starts. Check the idle reset count and upload status together.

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

Version 1.0.0.32 (OFFLINE) passed the host suite (82 reported checks, including the idle/DRIPS gate, the recovery-step truth table, the `0x24` REAUTH/INIT parse and the partial-reply settle table). The suite also exercises early Hall polls, one-second Slate retries and the three-second authentication gate.

HISTORICAL. On a single user device the explicit `0x24` INIT request was observed at boot and re-authenticated, and after blocking standby the link recovered (`PogoRawStatus` 0x23 -> 0x27, `AuthSuccessCount` 1 -> 11, `ReactivateCount` 1 -> 7, `VhfReportCount` 0 -> 87); it has not been re-verified by the maintainer.

## Limits

Requires the Nanosic MCU firmware from the user's own device (and `uke-qtee` + `devauth.mbn` for mutual authentication); firmware is not in this repository.

The idle recovery path runs independently of the held-input watchdog.
With host activation complete and Pogo connected, a missing Auth bit for
three seconds, a silent display wake for ten seconds or a stalled handshake
can arm recovery. Explicit MCU `0x24` REAUTH and INIT requests also queue
authentication. A `0x28` keepalive on an authenticated link does nothing.

The timer allows at least 15 seconds between attempts. A partial response
preserves the count of failed attempts until authentication succeeds.
After two failed recoveries the timer queues a bounded MCU reset. The
passive reader rechecks the current connection and posture under the read
lock before touching GPIO or reloading firmware.

## Tablet posture

When the uke-hall driver publishes an active GPIO 100 state in
`Services\uke_hall\Parameters\Live\HallTabletMode`, uke-kbd requests Slate mode
through the existing ACPI UKES0060 indicator and suppresses Pogo input. It
releases any held inputs on entry. When the signal clears, the driver resumes
input and uses its existing Pogo connection and keyboard Hall state to select
the posture. GPIO 99 retains its existing lid behavior.

The live key is volatile and independent of diagnostic logging. Value 2
invalidates the sample on power exit. Four consecutive missing samples
release suppression. Authentication loss uses three elapsed seconds of
interrupt time, independent of the 250 ms posture polling interval. When
a Slate operation fails, the worker waits a full second before retrying
the same posture. The retry limit is 30 attempts.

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
