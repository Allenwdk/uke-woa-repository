# uke-touch-thp

**Status:** `OFFLINE`  
**License:** GPL-3.0-or-later  
**Role:** Offline THP frame decoder / replay component

## Verification

Host self-tests and offline replay checks. No physical touch validation.

## Limits

Offline bring-up component only: no SPI/GPIO access, no firmware upload, no Windows HID injection. Contains Apache-2.0 vendor code and GPL-2.0-or-later patches; the combined directory is GPL-3.0-or-later. No firmware, calibration, or capture data included.

## Build

Prerequisites: MSVC 14.51, Windows SDK 10.0.26100, Python 3.11+.

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # optional
python build.py
```

## Scope

Offline decoder for the 5432-byte Novatek THP frame format (60x40 matrix, geometry check, contact tracking).

## License

GPL-3.0-or-later. See `COPYING.GPL-3.0` and `NOTICE.md`.

- `vendor/`: Apache-2.0.
- `patches/` and `vendor/touch-thp-packet.hpp`: GPL-2.0-or-later.
- Local wrapper: GPL-3.0-or-later.

## 中文摘要

离线 Novatek THP 帧解码组件（5432 字节帧、60x40 矩阵、几何校验、触点跟踪）。
