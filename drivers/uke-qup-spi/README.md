# uke-qup-spi

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** QUPv3 GENI SPI controller  
**Device IDs:** `ACPI\UKES0004`

## Verification

On the Pad 7, version 1.0.0.18 delivered 7,212 valid frames over two
consecutive 30-second samples. The panel frame counter and GPIO interrupt
count both advanced by 7,212. DMA error, timeout and false interrupt
counters stayed at zero. At about 120 frames/s, System used 1.91% and
2.04% of total CPU time, compared with 5.37% on 1.0.0.16. A separate
input session exercised both touch and pen hand frames. Input latency,
power consumption and S4 resume remain unmeasured.

The host tests cover both completion orders, combined error and
completion, stale timers, cancellation ownership, fragment delays, and
copies across unaligned MDL boundaries.

## Transfer and power behavior

The panel GPIO signals a new frame to `uke_touch_hid`. Its synchronous SPB
call can sleep while this controller owns the pending request. The controller
uses the separate SPI4 level interrupt (GSIV 389), assigned by the INF to
the boot CPU across idle and S4 transitions. It enables only the active directions
and master errors, plus command completion for TX-only transfers. The ISR
masks the route, acknowledges observed status and rearms outstanding sources
or schedules the completion DPC. An unrecognized active source stays masked
and fails that segment. Idle and D0 entry leave `SE_IRQ_EN` at zero.

The DPC advances a sequence or completes the request outside both locks.
Dynamic buffers and fault recovery use passive work items. The timer honors any
result already published by the ISR. Once per DMA segment, it checks for
a missing completion interrupt after the configured wire time plus 1 ms.
An incomplete snapshot leaves the IRQ route and latches untouched until
the ISR or the original 500 ms deadline. A timer can accept a transfer
only with all remaining completion bits set, no errors and an idle engine.
The driver never replays an SPB command.
Only the 16-byte startup loopback polls for normal DMA
completion, before interrupt connection. Cancellation and power-down share
the same ownership rules. D0 exit closes admission and drains callbacks
before KMDF disconnects the interrupt and the driver releases DMA resources.

For hardware checks, compare `SpiSeDmaXferCount`, `DbgIsrTotal` and
`DbgDpcCount` under the service Parameters key over multiple 10-second
telemetry updates. Split TX and RX completions can generate two interrupts.
Check `SpiSeDmaErrCount`, `SpiSeDmaTmoCount`, `DbgIsrFalseCount` and
`SpiSeDmaResetStatus`. Compare `ThpFramesRead`, `ThpFramesValid` and
`PenSpiFailures` on the touch device before and after screen transitions
and S4. Correlate `SpiD0Generation` and `DbgLastDeadlineD0`. Compare
`SpiSeDmaLateCompletions` and `SpiSeDmaTmoCount` with `SpiD0LateBaseline`
and `SpiD0TimeoutBaseline`. Both deltas should stay zero. A late completion
still indicates interrupt delivery needs investigation. Verify
`SpiD0IrqTargets` is 1 and `DbgLastIsrCpu` is 0 after traffic.
Profile all processes, since DPC samples can interrupt any thread.

## Limits

GSI/SE resources are taken from ACPI; board-specific clock votes are validated at start.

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

QUPv3 GENI SPI host controller driver.

## 中文摘要

QUPv3 GENI SPI 主机控制器驱动。
