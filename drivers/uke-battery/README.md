# uke-battery

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** PM7550BA BCL battery  
**Device IDs:** `UKE\SPMI_BATTERY`

## Capacity reporting

Each core GLINK poll reads Xiaomi's `SOC_DECIMAL` immediately after `CAPACITY`.
The driver combines the current decimal with the fresh or cached UI percentage,
guards against the two replies crossing a whole-percent boundary, and keeps the
Windows truncated percentage equal to the UI percentage. At 33,217 mWh, a
0.01% step averages 3.32 mWh. The existing poll budget and display-off cadence
are unchanged.

`SocCentiPct` is the reported SOC in hundredths of a percent. `PmicSocCentiPct`
retains the raw capacity reading. `FineCapacityActive` is 1 for GLINK samples
with a valid `PmicSocDecimal` (bit 29 of `PmicValidMask`) and a UI percentage
from 1 through 99. A missing or invalid decimal gives a whole-percent reading.
Empty and full remain exact.

The initial SPMI battery tag advertises 1% granularity. The first GLINK capacity
sample establishes a fine reporting scale (4 mWh at 33,217 mWh). Transient
read failures and resume preserve that scale and do not change the tag.

## Verification

Host tests cover every hundredth from 0% through 100% on nine pack sizes,
charging and discharging boundary transitions, and notification thresholds.
Earlier device checks verified PnP status 0 (1.0.0.9), capacity/SOC and magnetic
pen-dock charger/MAC/SOC properties. Fine reporting still needs a device check.

## Limits

The OCV-to-SOC fallback is board-calibrated. Independent verification of VBUS and charging current is still open.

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

PM7550BA battery class driver with SPMI and GLINK power-supply data.

## 中文摘要

PM7550BA 电池类驱动，使用 SPMI 与 GLINK 电源数据。
