# uke-camera

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** Dual camera control plane & Stage 1 MIPI CSI-2 RAW10 capture (Rear OV13B10 + Front OV08D10)  
**Device IDs:** `ACPI\UKEC0001`

## Verification

Host tests pass (448 assertions); PnP status 0 (1.0.0.12); native Windows bring-up and chip-ID reads verified for Rear OV13B10 (0x560D42) and Front OV08D10 (0x560847), plus live Rear OV13B10 Stage 1 MIPI CSI-2 4-lane D-PHY RAW10 DMA capture (2104x1184, CSIPHY1 -> CSID-Lite0 -> IFE-Lite0 Bus-WR WM0 -> CAMNOC CPAS Q-Channel -> apps_smmu, crc_err=0, stats_ecc=0, color-bar and real-scene frames) with consecutive capture/read-ID stability. Front OV08D10 streaming and AVStream camera interface remain open.

## Limits

KMDF control-plane + Stage 1 single-frame RAW10 capture IOCTL driver (GUID_DEVINTERFACE_UKE_CAMERA); does not yet expose AVStream KSCATEGORY_VIDEO_CAMERA for the Windows Camera app.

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

SM7675 dual-camera KMDF driver with native bring-up and Stage 1 Rear OV13B10 MIPI CSI-2 RAW10 capture.

## 中文摘要

SM7675 双摄 KMDF 驱动，支持后摄 OV13B10 与前摄 OV08D10 原生上电读 ID 及后摄 Stage 1 MIPI CSI-2 RAW10 实机抓帧。
