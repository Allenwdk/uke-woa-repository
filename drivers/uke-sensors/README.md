# uke-sensors

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** ADSP SSC sensor hub  
**Device IDs:** `ACPI\UKES0005`

## FastRPC directory probes

Version 1.0.0.28 (OFFLINE) resolves `<directory>/DIR` against the allowed
sensor paths, including mapped roots. It opens the parent directory and
rejects regular files and final reparse points. Resolved-path logging is
enabled only when `DebugFileLogs` is set.

## Verification

v1.0.0.20: Host tests pass (56 assertions + worker shutdown); PnP status 0; accelerometer, gyroscope, magnetometer, front ALS, rear SIP1328 ALS (ambient_light_back), and Windows auto-rotation verified on device.

## Power transitions

Version 1.0.0.27 requires uke-adsp 1.0.0.22 or later. Install or roll back
the pair together. Each SSC, TFTP and FastRPC channel binds the manual-reset
stop event for the current D0 interval before issuing a receive. D0 exit
signals the event before joining workers. Reentry uses a new event and
new channel handles.

## Limits

Depends on ADSP/SSC firmware and sensor configuration from the device's own firmware partition.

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

ADSP SSC sensor hub driver (QMI, TFTP, FastRPC).

## 中文摘要

ADSP SSC 传感器中枢驱动（QMI、TFTP、FastRPC）。
