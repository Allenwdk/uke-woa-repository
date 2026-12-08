# uke-ppm-pep

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Native Windows Processor Power Management PEP (`SM7675` EPSS)  
**Device IDs:** `ROOT\UKE_PPM_PEP`

## Windows 11 power modes

The v1.0.0.4 INF provisions processor settings for the Best Power Efficiency and Best Performance overlays on AC and battery power. Windows Settings exposes both modes alongside Balanced.

## Verification

v1.0.0.3: Pure WDM driver registering with `PoFxRegisterPlugin` (`StartType = 1`, `System Bus Extender`) and auto-enabling `AllowPepPerfStates = 1`. Decodes the three live Qualcomm EPSS hardware LUT domains (`D0` 0x17D91000 365–1901 MHz, `D1` 0x17D92000 480–2611 MHz, `D2` 0x17D93000 480–2803 MHz) into strictly descending discrete performance states, suppresses false thermal throttling on `+0x308`, and avoids hot-path periodic registry flushes. Live-verified on Pad 7: all 8 logical processors managed by `Power Engine Plugin` (`Kernel-Processor-Power` Event 55 × 8, Event 54 × 0), live DVFS clock & voltage scaling across Silver/Gold/Prime, and `PROCTHROTTLEMAX` cap compliance.

## Limits

Binds to `ROOT\UKE_PPM_PEP` with `DriverUnload = NULL` (Windows does not provide `PoFxUnregisterPlugin` on a live kernel). Provides discrete/continuous CPPC-style frequency scaling without custom platform idle state (LPI) overrides.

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

Native Windows `FxPPM` (`PoFxRegisterPlugin`) driver providing per-cluster EPSS DVFS for Xiaomi Pad 7 (SM7675).

## 中文摘要

SM7675 原生 Windows PPM PEP（`PoFxRegisterPlugin`）驱动，直接基于三簇硬件 EPSS LUT 提供 Silver/Gold/Prime 异构 DVFS 调频。
