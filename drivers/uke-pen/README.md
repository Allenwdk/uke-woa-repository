# uke-pen

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Integrated stylus digitizer (panel hand + BLE pressure)  
**Device IDs:** `ACPI\UKEP0001`

## Verification

Host tests pass (335+114 assertions + bridge 60 assertions); PnP status 0 (1.0.0.7); ~310 Hz high-resolution polling, sub-channel slope interpolation, real BLE pressure, hover/tip transitions, and hardened UkePenBridge verified on device.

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
