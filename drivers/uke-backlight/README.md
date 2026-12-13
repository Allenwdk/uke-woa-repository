# uke-backlight

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Dual KTZ8866 I2C backlight controller  
**Device IDs:** `ACPI\UKEL0001`

## Verification

v1.0.0.3: Host tests pass (40 assertions); WMI brightness control (68 -> 40 -> 68) and `GUID_CONSOLE_DISPLAY_STATE` display-off/dim/restore (`BL_EN` off while preserving LCD bias rails, `BkltDisplayOffCount=5`, `BkltDisplayOnCount=5`) verified on device; PnP status 0.

## Resume checks for 1.0.0.7

D0 restores LCD bias first and schedules LED restoration on the display
worker. The worker records a transition only after every open controller
accepts the brightness and enable writes. A failed transfer gets one retry
per worker run. Further failures keep the requested level until the next
notification or D0 entry. Brightness queries preserve the user setting
while the display is off, dimmed or awaiting restoration.

Check `BkltDisplayApplyStatus`, `BkltRestorePending`, `BkltDisplayState`
and `BkltAppliedRawLevel` together. Repeat an On notification after
injecting a failure on either bus. Both controllers should return to the
original level and the successful On transition should be counted once.
Verify that a user setting of zero remains zero across the same sequence.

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

Dual KTZ8866 I2C backlight driver with WMI brightness control and `GUID_CONSOLE_DISPLAY_STATE` display-off/dim/restore power handling.

## 中文摘要

双 KTZ8866 I2C 背光驱动，提供 WMI 亮度控制及现代待机/熄屏背光关闭与恢复。
