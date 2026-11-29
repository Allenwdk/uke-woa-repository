# uke-tsens

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** TSENS v2 thermal sensor  
**Device IDs:** `ACPI\UKET0002`

## Verification

Host tests pass; PnP status 0 in the golden baseline.

## Limits

Read-only thermal telemetry; no thermal throttling policy.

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

SM7675 TSENS v2 35-channel thermal sensor driver.

## 中文摘要

SM7675 TSENS v2 35 通道温度传感器驱动。
