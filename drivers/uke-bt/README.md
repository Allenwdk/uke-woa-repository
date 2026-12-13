# uke-bt

**Status:** `PARTIAL`  
**License:** MIT  
**Role:** WCN6750 Bluetooth UART BTHX bus  
**Device IDs:** `ACPI\UKEB0002`

## Verification

Host tests pass; PnP status 0; a Bluetooth headset enumerated. Audio latency and input stability remain open.

Version 1.0.0.26 votes for the QUP branch and checks that the UART interrupt
outputs are masked in D0Entry, before KMDF connects the level interrupt. A
warm boot can otherwise strand the radio worker behind repeated deliveries
before it has had a chance to reset the sequencers. The branch stays powered
through radio retries and interrupt disconnect. Only the receive sequencer
is routed when the radio worker arms RX.

Check `BtD0Entries`, `BtEntrySeIrqEn`, `BtEntryMPending` and
`BtEntrySPending` for the state inherited on entry. The pending values
record each sequencer's status intersected with its enable mask.
`BtRxUnexpectedMasks` counts later deliveries where the ISR closed an
unexpected output. `BtRxMaskFailures` records failures to verify the mask
while connected. Normal traffic should advance `BtRxIrqCount` and the HCI
completion counters with no mask failures or polling fallback.

Version 1.0.0.14 acknowledges RX LAST before draining the FIFO and acknowledges
the level-latched watermark after the drain. A 500 ms watchdog switches to
1 ms high-resolution polling for the rest of D0 after two consecutive samples
with RX pending and no ISR entry. Host tests exercise both paths with simulated
GENI registers. The service Parameters key records ISR entries and rejects,
the active fallback state, and the register snapshot from the transition.

### BLE mouse check on the Pad

In Windows PowerShell 5.1, wake the paired mouse and run the following from
this directory at boot and again after S4. Use the mouse's exact display name.

```powershell
.\tests\Test-UkeBleMouse.ps1 -Name G309
```

The check requires a powered radio with BLE central support, a paired
endpoint, a successful uncached GATT query including HID service 0x1812,
and a present, healthy `mouhid` node in the same device container. It reports
the connection state before the query because the query can initiate a
connection. Confirm pointer movement separately. The test leaves bonding
and radio settings unchanged.

On 1.0.0.24 the G309 remained paired during an incident where Windows
reported classic support but no BLE central role. LE scanning failed with
`TransportNotSupported` and both ACL counters stayed at zero despite HCI
command completions. A normal restart restored BLE and the original pairing
worked across S4. An awake mouse is needed to interpret `Unreachable` when
the adapter still supports BLE.

If BLE disappears again, capture the adapter capabilities and the
`uke_bt\Parameters` counters before restarting. Compare the first boot
sample with each D0 entry. To isolate controller initialization from host
policy, instrument `UkeBtOnH4Packet` in `src/uke_bt.c` for command completion
opcodes, status and the LE feature bit during BthMini startup. Keep device
addresses and data payloads out of diagnostics.

## Limits

Requires msbtfw12 and msnv12 firmware from the user's own device; firmware is not in this repository.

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

WCN6750 Bluetooth UART transport driver.

## 中文摘要

WCN6750 蓝牙 UART 传输驱动。
