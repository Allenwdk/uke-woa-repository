# uke-camera

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** Dual camera control plane & Stage 1 MIPI CSI-2 RAW10 capture (Rear OV13B10 + Front OV08D10)  
**Device IDs:** `ACPI\UKEC0001`

## Verification

Host tests pass (448 assertions); PnP status 0 (1.0.0.13); native Windows bring-up, chip-ID reads, and live Stage 1 MIPI CSI-2 RAW10 DMA captures verified for both Rear OV13B10 (0x560D42, 4-lane CSIPHY1, 2104x1184 RGGB) and Front OV08D10 (0x560847, 2-lane CSIPHY4, 3264x2448 RGGB) with crc_err=0, stats_ecc=0, color-bar and real-scene frames, and seamless consecutive Front/Rear switching. AVStream Windows Camera app integration is in progress.

## Limits

KMDF control-plane + Stage 1 single-frame RAW10 capture IOCTL driver (GUID_DEVINTERFACE_UKE_CAMERA) for both Rear OV13B10 and Front OV08D10; AVStream KSCATEGORY_VIDEO_CAMERA for the Windows Camera app is Stage 2.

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

SM7675 dual-camera KMDF driver with native bring-up and Stage 1 Rear OV13B10 + Front OV08D10 MIPI CSI-2 RAW10 capture.

## 中文摘要

SM7675 双摄 KMDF 驱动，支持后摄 OV13B10（2104x1184）与前摄 OV08D10（3264x2448）原生上电与 Stage 1 MIPI CSI-2 RAW10 实机抓帧。
