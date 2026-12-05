/* SPDX-License-Identifier: MIT */
#pragma once

/*
 * uke_pen_proto.h - board pen fusion core for Xiaomi Pad 7 (uke).
 *
 * Sources:
 *  - NativeFocusPenPro b946ec01745f4888020339f2137a634339b9443f
 *      UkePenBle.h, UkePenReports.cpp, UkePenStroke.h (BSD-2-Clause-Patent).
 *    Only report sizing, pressure field position and timing constants were
 *    re-derived; no Apple-platform code is included.
 *  - uke-touch-hid HID report layout (report id 1, 6 bytes per contact).
 *
 * The Focus Pen Pro (VID 0x0022 / PID 0x5081) advertises a HID report map
 * with report ids 1 (mouse), 2 (1-byte body/key gesture), 5 (14-byte vendor
 * pressure frame) and 6 (20-byte motion frame).  The standard Focus Pen
 * (VID 0x0022 / PID 0x4D80) exposes ids 1, 2 and 5 only; its vendor
 * top-level collection stays on usage page 0x07 (Generic Desktop) usage
 * 0x57, with report id 5 carrying 14 data bytes.  Windows opens the mouse
 * and keyboard collections exclusively, so only the vendor collection is
 * readable.  Only report 5 is used for pressure; ids 2 and 6 are accepted
 * for timing/diagnostics but never turned into HID fields.
 */

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
typedef UINT64 uke_u64;
typedef INT8   uke_i8;
typedef INT32  uke_i32;
typedef INT64  uke_i64;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
typedef int8_t   uke_i8;
typedef int32_t  uke_i32;
typedef int64_t  uke_i64;
#endif

/* Panel logical range is identical to the touch digitizer descriptor. */
#define UKE_PEN_X_MAX                 31999U
#define UKE_PEN_Y_MAX                 21359U

/* Report ids observed in the P81c report map. */
#define UKE_PEN_BLE_ID_MOUSE          1U
#define UKE_PEN_BLE_ID_BODY           2U
#define UKE_PEN_BLE_ID_PRESSURE       5U
#define UKE_PEN_BLE_ID_MOTION         6U

#define UKE_PEN_BLE_BODY_LEN_BODY     1U
#define UKE_PEN_BLE_BODY_LEN_PRESSURE 14U
#define UKE_PEN_BLE_BODY_LEN_MOTION   20U

/* Raw pressure ranges (verified from libtouchreport.so 0xbd8a8 + o82_nova_thp_config.ini).
 * M80p (Focus Pen PID 0x4D80) raw BLE pressure is 0..8191 (0x1FFF).
 * P81c (Focus Pen Pro PID 0x5081) raw BLE pressure is 0..16383 (0x3FFF).
 * Legacy bridge scaling uses UKE_PEN_PRESSURE_RAW_MAX (0x4000).
 * All scale into the HID logical range 0..16383. */
#define UKE_PEN_PRESSURE_RAW_MAX      0x4000U
#define UKE_PEN_PRESSURE_M80P_RAW_MAX 8191U
#define UKE_PEN_PRESSURE_P81C_RAW_MAX 16383U
#define UKE_PEN_PRESSURE_HID_MAX      16383U

/* Android libtouchreport.so BLE pressure FIFO capacity (0xbd8a8). */
#define UKE_PEN_BLE_FIFO_CAP          10U

/* Optional pen model hint in UKE_PEN_SUBMIT.Reserved (ABI v2 compatible). */
#define UKE_PEN_MODEL_DEFAULT         0U
#define UKE_PEN_MODEL_M80P            1U  /* Focus Pen 0x4D80 (max 8191) */
#define UKE_PEN_MODEL_P81C            2U  /* Focus Pen Pro 0x5081 (max 16383) */

/* Tilt is reported in whole degrees (Digitizer X-Tilt / Y-Tilt). */
#define UKE_PEN_TILT_MAX              60
#define UKE_PEN_TILT_MIN              (-UKE_PEN_TILT_MAX)

/* PenPanelSource registry values.  Only an explicit 1 selects the kernel
 * touch-interface poller; every other value keeps the user-mode bridge
 * submit path (historical default 0). */
#define UKE_PEN_PANEL_SOURCE_BRIDGE   0U
#define UKE_PEN_PANEL_SOURCE_TOUCH    1U

/* Timing constants re-derived from UkePenStroke.h. */
#define UKE_PEN_MS                    10000ULL      /* 100 ns units */
#define UKE_PEN_PRESSURE_INPUT_MAX_AGE (120ULL * UKE_PEN_MS)
#define UKE_PEN_PRESSURE_MAX_AGE       (240ULL * UKE_PEN_MS)
#define UKE_PEN_PRESSURE_LEAD          (8ULL * UKE_PEN_MS)
#define UKE_PEN_PRESSURE_START_WAIT    (16ULL * UKE_PEN_MS)
#define UKE_PEN_LIFT_CONFIRM           (16ULL * UKE_PEN_MS)
#define UKE_PEN_PANEL_TIMEOUT          (50ULL * UKE_PEN_MS)
#define UKE_PEN_HOVER_MAX_AGE          (100ULL * UKE_PEN_MS)

/* The kernel poller releases a contact when no new producer Sequence arrived
 * within this window.  It matches the bridge panel timeout so both sources
 * age out identically. */
#define UKE_PEN_PANEL_SOURCE_STALE     UKE_PEN_PANEL_TIMEOUT

/* HID integrated pen input report: id + flags + X + Y + pressure + tilt. */
#define UKE_PEN_REPORT_ID             1U
#define UKE_PEN_REPORT_LEN            10U
#define UKE_PEN_DESC_LEN              106U

/* Bit order follows the descriptor's usage order: In Range is bit0,
 * Tip Switch bit1, Barrel Button bit2. */
#define UKE_PEN_FLAG_INRANGE          0x01U
#define UKE_PEN_FLAG_TIP              0x02U
#define UKE_PEN_FLAG_BARREL           0x04U

/* Status counters exposed through the driver IOCTL and registry telemetry. */
typedef struct _UKE_PEN_STATE {
    /* Panel side. */
    uke_u64 PanelSamples;
    uke_u64 PanelTimeouts;
    uke_u64 PanelClamped;
    uke_u64 PanelLastTime;
    uke_u16 PanelX;
    uke_u16 PanelY;
    uke_u16 PanelPressure;
    uke_i32 PanelTiltX;
    uke_i32 PanelTiltY;
    uke_u8  PanelTip;
    uke_u8  PanelHover;
    uke_u8  PanelValid;
    uke_u8  PanelPressureSeen;

    /* BLE pressure side. */
    uke_u64 BleSamples;
    uke_u64 BlePressureSamples;
    uke_u64 BleBodySamples;
    uke_u64 BleMotionSamples;
    uke_u64 BleRejectedLength;
    uke_u64 BleRejectedReplay;
    uke_u64 BleDisconnects;
    uke_u64 BleLastTime[3];
    uke_u16 BleLastRaw;
    uke_u64 BleLastRawTime;
    uke_u8  BlePressureSeen;
    uke_u8  BleConnected;

    /* Android pressure FIFO deque (cap 10, zero-flush on lift) & Report 5 diagnostics. */
    uke_u16 BleFifoRaw[UKE_PEN_BLE_FIFO_CAP];
    uke_u64 BleFifoTime[UKE_PEN_BLE_FIFO_CAP];
    uke_u8  BleFifoHead;
    uke_u8  BleFifoCount;
    uke_u16 BleLastPushed;
    uke_u16 BleCurPressure;
    uke_u64 BleCurPressureTime;
    uke_u16 BlePressureRawMax;
    uke_u16 BleLastTx1Freq;
    uke_u16 BleLastTx2Freq;
    uke_u32 BleLastPenTickMs;
    uke_u8  BarrelPressed;
    uke_u8  HandFusionActive;

    /* Fusion state. */
    uke_u64 StrokeStart;
    uke_u64 StrokeLastContact;
    uke_u64 LiftTime;
    uke_u64 LastEmitTime;
    uke_u16 EmitPressure;
    uke_u8  WasTip;
    uke_u8  LiftPending;

    /* Output counters. */
    uke_u64 ReportsEmitted;
    uke_u64 ReportsDropped;
    uke_u64 LastTickStatus;

    /* Last emitted report for replay checks. */
    uke_u8  LastReport[UKE_PEN_REPORT_LEN];
} UKE_PEN_STATE;

typedef struct _UKE_PEN_REPORT {
    uke_u64 Time;
    uke_u16 X;
    uke_u16 Y;
    uke_u16 Pressure;
    uke_u8  Tip;
    uke_u8  InRange;
    uke_u8  Barrel;
    uke_u8  Changed;
    uke_i32 TiltX;
    uke_i32 TiltY;
} UKE_PEN_REPORT;

typedef struct _UKE_PEN_BLE_FRAME {
    uke_u8  ReportId;
    uke_u8  Body[UKE_PEN_BLE_BODY_LEN_MOTION];
    uke_u32 BodyLen;
    uke_u64 Time;
} UKE_PEN_BLE_FRAME;

/* Kernel panel source sample (PenPanelSource=1).  Pressure is already scaled
 * into the HID logical range; tilt is in whole degrees.  Tip/InRange are
 * explicit so the caller can map a producer frame without the fusion core
 * knowing the producer ABI. */
typedef struct _UKE_PEN_PEN_SAMPLE {
    uke_u16 X;
    uke_u16 Y;
    uke_u16 Pressure;
    uke_i32 TiltX;
    uke_i32 TiltY;
    uke_u8  Tip;
    uke_u8  InRange;
} UKE_PEN_PEN_SAMPLE;

/* Sequence dedup and staleness state for the kernel panel poller.  The
 * producer increments Sequence on every publish, so an identical Sequence
 * means the frame was already consumed and must not refresh the sample time. */
typedef struct _UKE_PEN_PANEL_POLL {
    uke_u32 LastSequence;
    uke_u32 FramesAccepted;
    uke_u32 FramesDuplicate;
    uke_u32 StaleReleases;
    uke_u64 LastFrameTime;
    uke_u8  SequenceValid;
    uke_u8  FrameSeen;
} UKE_PEN_PANEL_POLL;

void UkePenReset(UKE_PEN_STATE *state);

/* Returns 1 when the frame was accepted, 0 when rejected.  body excludes the
 * HID report id, which is passed separately. */
int UkePenBleAccept(
    UKE_PEN_STATE *state,
    uke_u8 reportId,
    const uke_u8 *body,
    uke_u32 bodyLen,
    uke_u64 now100ns
);

/* Panel sample. tip=1 while the digitizer reports contact; hover=1 when the
 * panel reports proximity without contact.  Coordinates are passed through
 * unchanged so Windows applies exactly the same mapping as the touch device. */
int UkePenPanelSample(
    UKE_PEN_STATE *state,
    uke_u16 x,
    uke_u16 y,
    uke_u8 tip,
    uke_u8 hover,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);

/* Panel sample carrying the pen fields captured by uke_touch_hid (kernel
 * panel source).  Tip requires InRange; InRange without Tip is hover.  The
 * pressure and tilt values are clamped here, not by the caller. */
/* A hand matrix supplies position. Contact requires a recent, positive physical pressure report. */
uke_u8 UkePenHandPressureTip(const UKE_PEN_STATE *state, uke_u64 now);
/* Android-verified 0x1D hand-frame fusion: pops BLE pressure FIFO (retaining cur_p across
 * 150 Hz BLE vs 240 Hz SPI, expired on freshness timeout/disconnect), masks pressure on
 * hover=1, emits Tip=1 with raw_out_p=(cur_p ? cur_p : 1) scaled by BlePressureRawMax on
 * hover=0, and immediately releases to Out-of-Range when present==0. */
int UkePenHandFuse(
    UKE_PEN_STATE *state,
    uke_u8 present,
    uke_u8 hover,
    uke_u16 x,
    uke_u16 y,
    uke_i32 tiltX,
    uke_i32 tiltY,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);
void UkePenSetBlePressureMax(UKE_PEN_STATE *state, uke_u16 rawMax);
void UkePenSetBarrel(UKE_PEN_STATE *state, uke_u8 pressed);
uke_u16 UkePenConsumeBlePressure(UKE_PEN_STATE *state, uke_u64 now100ns);
int UkePenPanelPenSample(
    UKE_PEN_STATE *state,
    const UKE_PEN_PEN_SAMPLE *sample,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);

/* PenPanelSource registry interpretation: 1 => kernel touch poller, anything
 * else => historical user-mode bridge path. */
uke_u8 UkePenPanelSourceFromRegistry(uke_u32 registryValue);

void UkePenPanelPollReset(UKE_PEN_PANEL_POLL *poll);

/* Returns 1 when sequence differs from the last accepted one.  A repeated
 * Sequence is counted as a duplicate and does not update LastFrameTime. */
int UkePenPanelPollAccept(UKE_PEN_PANEL_POLL *poll, uke_u32 sequence, uke_u64 now100ns);

/* Releases a stalled kernel panel contact once no new Sequence has arrived
 * for UKE_PEN_PANEL_SOURCE_STALE.  Safe to call with no frame ever seen.
 * Returns out->Changed. */
int UkePenPanelPollAge(
    UKE_PEN_STATE *state,
    UKE_PEN_PANEL_POLL *poll,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);

int UkePenBleDisconnect(
    UKE_PEN_STATE *state,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);

/* Track BLE link state.  A disconnect clears pressure but leaves the panel
 * contact untouched, matching the upstream behaviour. */
void UkePenSetBleConnected(
    UKE_PEN_STATE *state,
    uke_u8 connected,
    uke_u64 now100ns
);

/* Time based release/lift handling.  Call at least every 10 ms. */
int UkePenTick(
    UKE_PEN_STATE *state,
    uke_u64 now100ns,
    UKE_PEN_REPORT *out
);

/* Fill out from current state.  out->Changed is 1 only if the packed report
 * bytes differ from the previous emitted report. */
void UkePenBuildReport(UKE_PEN_STATE *state, uke_u64 now100ns, UKE_PEN_REPORT *out);

/* Pack the HID input report (report id 1). */
void UkePenPackReport(const UKE_PEN_REPORT *report, uke_u8 out[UKE_PEN_REPORT_LEN]);

/* Scale raw pressure into the HID logical maximum (16383).  The P81c/BLE
 * range is 0..0x4000; UkePenScalePressureM80p handles the 0..8191 panel
 * range; UkePenScalePressureRange is the shared implementation. */
uke_u16 UkePenScalePressure(uke_u16 raw);
uke_u16 UkePenScalePressureM80p(uke_u16 raw);
uke_u16 UkePenScalePressureRange(uke_u16 raw, uke_u16 rawMax);

/* Report descriptor: integrated pen top-level collection 0x0D/0x02. */
extern const uke_u8 g_UkePenHidDescriptor[UKE_PEN_DESC_LEN];
