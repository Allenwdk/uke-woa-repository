# uke-audio

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** AudioReach + 4x FS19xx + WCD939x  
**Device IDs:** `ROOT\UKEAUDIO0`, `ACPI\UKEA0001`

## Verification

Host tests pass; PnP status 0; playback through the four speakers works. Microphone capture is silent and remains under investigation.

## Limits

Requires ADSP firmware and fs19xx.fsm from the user's own device; firmware is not in this repository. The host test skips the stock fs19xx.fsm checks when the file is absent; place it at firmware/fs19xx.fsm to run them. The in-tree source may be newer than the signed package used on the device.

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

AudioReach playback/capture driver with four FS19xx amplifiers and WCD939x codec configuration.

## 中文摘要

AudioReach 播放/采集驱动，含四路 FS19xx 功放与 WCD939x codec 配置。
