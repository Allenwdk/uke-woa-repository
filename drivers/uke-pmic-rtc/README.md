# uke-pmic-rtc

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** PMK8550 SPMI PMIC RTC  
**Device IDs:** `UKE\SPMI_RTC`

## Offline clock synchronization

The PMK8550 counter keeps ticking across cold boots and hibernation. The
driver reads SID 0, peripheral `0x61`, and restores Windows UTC on boot
and system resume without waiting for a network connection. It never writes
the RTC data registers (`0x40`), control register, or alarm. Android/HyperOS
keeps its own `ats_2` offset against the same counter.

```text
WindowsUtc100ns = UtcOffset100ns + RawSeconds * 10000000
```

The driver loads the following non-volatile values from
`HKLM\SYSTEM\CurrentControlSet\Services\uke_pmic_rtc\Parameters` during hardware preparation.

| Value | Type | Meaning |
| --- | --- | --- |
| `UtcOffset100ns` | REG_QWORD | Windows UTC in FILETIME ticks minus the PMIC ticks at the anchor |
| `AnchorRawSec` | REG_DWORD | Raw PMIC seconds at the last successful save |
| `OffsetValid` | REG_DWORD | Set to 1 after both values are saved and cleared before replacing them |

On first use, an enabled RTC and a valid Windows clock are enough to seed the
anchor. If Windows starts with the firmware's dummy 2019 time, set the time
manually or let NTP correct it once. The driver accepts anchors and restored
UTC from 2024-01-01 00:00:00 through 2099-12-31 23:59:59 inclusive.

External system time changes refresh the anchor if the offset changes by at
least one second, the counter goes backwards, or at least 86,400 raw seconds
have elapsed. The driver's own time corrections do not request an anchor save.
There is no periodic polling. Ordinary S0 idle retains the five-second D3
timeout hint and does not trigger a clock correction.

At boot or resume the driver skips a failed read, a disabled RTC, a counter
below the anchor, an advance over 315,360,000 seconds, or an out-of-range UTC
target. It corrects Windows in either direction for differences of **at least
two seconds**. After PMIC power loss, a valid external time update can establish
a new anchor.

## Diagnostics

The volatile `Parameters\Diag` subkey retains the existing RTC read statistics
and adds these fields. The status and alarm IOCTL layouts are unchanged.

| Field | Meaning |
| --- | --- |
| `OffsetValid` | A complete anchor is loaded. The current sample must still pass the counter and UTC checks. |
| `AnchorRawSec` | Raw seconds paired with the loaded offset |
| `SyncApplyCount` | Number of calls to `ZwSetSystemTime` during this device instance |
| `LastSyncDeltaSec` | Requested UTC minus previous Windows UTC in whole seconds, stored as a signed two's-complement REG_QWORD |
| `LastSyncStatus` | NTSTATUS from the last clock adjustment attempt. Zero indicates success when the count is nonzero. |
| `AnchorSaveCount` | Number of completed persistent saves during this device instance |
| `LastAnchorStatus` | NTSTATUS from the latest anchor load or update check |

All fields except `LastSyncDeltaSec` are REG_DWORD. To check offline S4 resume,
confirm `OffsetValid = 1`, disconnect networking, and compare the change in
`LastSeconds` with elapsed wall time. If Windows was five hours behind, expect
`SyncApplyCount` to increase, `LastSyncDeltaSec` near +18,000, and `LastSyncStatus = 0`.

## Verification

The baseline driver reported PnP status 0. Pad 7 measurements across S0ix and
S4 showed a counter advance from 1,154,294 to 1,188,266 seconds, matching
33,972 seconds of elapsed wall time. Host tests cover the read protocol,
offset arithmetic, correction thresholds, reset detection, and UTC limits.

## Limits

`IOCTL_UKE_RTC_GET_ALARM_STATUS` reports APID, owner, IRQ assertion, and IRQ enable using read-only SPMI transactions. The stock Pad 7 DTB identifies PMK8550 SID 0, alarm peripheral `0x62`, IRQ bit 1. The driver needs verified alarm compare, enable and clear semantics, plus a Windows wake registration path, before it can program alarms.

## Build

Prerequisites: MSVC 14.51, WDK/SDK 10.0.26100, Python 3.11+.

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_WDK_ROOT = "C:\path\to\wdk-toolchain"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # optional
python build.py
```

Outputs: `out/x64` (host tests), `out/arm64` (driver), `out/pkg` (INF/CAT).

## 中文摘要

驱动只读 PMK8550 实时时钟计数器，在 Windows 注册表中单独保存 UTC 偏移量。
冷启动或从休眠恢复时可离线校时，不影响 Android/HyperOS 的计时偏移量。
