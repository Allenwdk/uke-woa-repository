# uke-camera

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** Dual camera control plane (Rear OV13B10 + Front OV08D10)  
**Device IDs:** `ACPI\UKEC0001`

## Verification

Host tests pass (448 assertions); PnP status 0 (1.0.0.6); native Windows power/clock/GPIO/CCI0/QUP1_SE0-I2C/SMMU bring-up and chip-ID reads verified on device for Rear OV13B10 (0x560D42) and Front OV08D10 (0x560847) with clean unwind. MIPI CSI-2 frame streaming and AVStream camera interface remain open.

## Limits

Control-plane KMDF driver only (exposes GUID_DEVINTERFACE_UKE_CAMERA); does not yet implement MIPI CSIPHY/CSID/IFE DMA streaming or AVStream KSCATEGORY_VIDEO_CAMERA for the Windows Camera app.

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

SM7675 dual-camera KMDF control-plane driver for Rear OV13B10 (CCI0) and Front OV08D10 (QUP1 SE0 I2C + SMMU).

## 中文摘要

SM7675 双摄 KMDF 控制面驱动，支持后摄 OV13B10（CCI0）与前摄 OV08D10（QUP1 SE0 I2C + SMMU）原生上电与读 ID。
