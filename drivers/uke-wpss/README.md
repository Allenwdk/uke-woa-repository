# uke-wpss

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** QCA6750 Wi-Fi 6E  
**Device IDs:** `ACPI\UKEW6750`

## Verification

Host tests pass; PnP status 0 (2.0.34.0); 5 GHz WPA3-Personal (H2E) 1201 Mbps link, DFS/CSA handling, and WDI scan/close lifecycle verified on device. 2.4 GHz A/B and multi-day soak tests remain open.

## Limits

Requires WCN6750 firmware supplied by the user from their own device; firmware is not in this repository.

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

QCA6750 Wi-Fi 6E WLAN driver (PIL, QMI, SMMU, WifiCx).

## 中文摘要

QCA6750 Wi-Fi 6E WLAN 驱动（PIL、QMI、SMMU、WifiCx）。
