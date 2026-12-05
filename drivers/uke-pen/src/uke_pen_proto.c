/* SPDX-License-Identifier: MIT */
#include "uke_pen_proto.h"

/* Integrated pen top-level collection (Digitizer 0x0D / Pen 0x02).
 * X/Y logical and physical ranges intentionally mirror the touch descriptor so
 * Windows applies one mapping for both devices; no rotation is done here.
 * Report id 1 payload is 9 bytes: flags(1) X(2) Y(2) pressure(2) tiltX(1)
 * tiltY(1).  Pressure logical max is 16383; tilt is -60..60 degrees. */
const uke_u8 g_UkePenHidDescriptor[UKE_PEN_DESC_LEN] = {
    0x05U, 0x0DU,               /* Usage Page (Digitizer) */
    0x09U, 0x02U,               /* Usage (Pen) */
    0xA1U, 0x01U,               /* Collection (Application) */
    0x85U, 0x01U,               /*   Report ID (1) */
    0x09U, 0x32U,               /*   Usage (In Range) */
    0x09U, 0x42U,               /*   Usage (Tip Switch) */
    0x09U, 0x44U,               /*   Usage (Barrel Button) */
    0x15U, 0x00U,               /*   Logical Minimum (0) */
    0x25U, 0x01U,               /*   Logical Maximum (1) */
    0x75U, 0x01U,               /*   Report Size (1) */
    0x95U, 0x03U,               /*   Report Count (3) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x75U, 0x05U,               /*   Report Size (5) */
    0x81U, 0x03U,               /*   Input (Const,Var,Abs) */
    0x05U, 0x01U,               /*   Usage Page (Generic Desktop) */
    0x09U, 0x30U,               /*   Usage (X) */
    0x26U, 0xFFU, 0x7CU,        /*   Logical Maximum (31999) */
    0x55U, 0x0EU,               /*   Unit Exponent (-2) */
    0x65U, 0x11U,               /*   Unit (cm) */
    0x35U, 0x00U,               /*   Physical Minimum (0) */
    0x46U, 0x36U, 0x09U,        /*   Physical Maximum (2358 = 23.58cm) */
    0x75U, 0x10U,               /*   Report Size (16) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0x09U, 0x31U,               /*   Usage (Y) */
    0x26U, 0x6FU, 0x53U,        /*   Logical Maximum (21359) */
    0x46U, 0x26U, 0x06U,        /*   Physical Maximum (1574 = 15.74cm) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0x55U, 0x00U,               /*   Unit Exponent (0) */
    0x65U, 0x00U,               /*   Unit (None) */
    0x45U, 0x00U,               /*   Physical Maximum (0) */
    0x05U, 0x0DU,               /*   Usage Page (Digitizer) */
    0x09U, 0x30U,               /*   Usage (Tip Pressure) */
    0x26U, 0xFFU, 0x3FU,        /*   Logical Maximum (16383) */
    0x75U, 0x10U,               /*   Report Size (16) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0x09U, 0x3DU,               /*   Usage (X Tilt) */
    0x15U, 0xC4U,               /*   Logical Minimum (-60) */
    0x25U, 0x3CU,               /*   Logical Maximum (60) */
    0x35U, 0xC4U,               /*   Physical Minimum (-60) */
    0x45U, 0x3CU,               /*   Physical Maximum (60) */
    0x65U, 0x14U,               /*   Unit (Degrees) */
    0x55U, 0x00U,               /*   Unit Exponent (0) */
    0x75U, 0x08U,               /*   Report Size (8) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0x09U, 0x3EU,               /*   Usage (Y Tilt) */
    0x81U, 0x02U,               /*   Input (Data,Var,Abs) */
    0xC0U                       /* End Collection */
};

static uke_u16 UkePenClampU16(uke_u16 value, uke_u16 limit)
{
    return (value > limit) ? limit : value;
}

uke_u16 UkePenScalePressureRange(uke_u16 raw, uke_u16 rawMax)
{
    uke_u32 scaled;

    if (rawMax == 0U) {
        rawMax = (uke_u16)UKE_PEN_PRESSURE_RAW_MAX;
    }
    if (raw == 0U) {
        return 0U;
    }
    if (raw >= rawMax) {
        return (uke_u16)UKE_PEN_PRESSURE_HID_MAX;
    }
    scaled = ((uke_u32)raw * UKE_PEN_PRESSURE_HID_MAX +
              (uke_u32)(rawMax / 2U)) / (uke_u32)rawMax;
    if (scaled > UKE_PEN_PRESSURE_HID_MAX) {
        scaled = UKE_PEN_PRESSURE_HID_MAX;
    }
    return (uke_u16)scaled;
}

uke_u16 UkePenScalePressure(uke_u16 raw)
{
    return UkePenScalePressureRange(raw, (uke_u16)UKE_PEN_PRESSURE_RAW_MAX);
}

uke_u16 UkePenScalePressureM80p(uke_u16 raw)
{
    return UkePenScalePressureRange(raw, (uke_u16)UKE_PEN_PRESSURE_M80P_RAW_MAX);
}

static uke_u32 UkePenBleBodyLength(uke_u8 reportId)
{
    switch (reportId) {
    case UKE_PEN_BLE_ID_BODY:
        return UKE_PEN_BLE_BODY_LEN_BODY;
    case UKE_PEN_BLE_ID_PRESSURE:
        return UKE_PEN_BLE_BODY_LEN_PRESSURE;
    case UKE_PEN_BLE_ID_MOTION:
        return UKE_PEN_BLE_BODY_LEN_MOTION;
    default:
        return 0U;
    }
}

static uke_u32 UkePenBleSlot(uke_u8 reportId)
{
    switch (reportId) {
    case UKE_PEN_BLE_ID_BODY:
        return 0U;
    case UKE_PEN_BLE_ID_PRESSURE:
        return 1U;
    default:
        return 2U;
    }
}

static int UkePenBlePressureFresh(const UKE_PEN_STATE *state, uke_u64 now)
{
    if (!state->BlePressureSeen) {
        return 0;
    }
    if (state->BleLastRawTime == 0U) {
        return 0;
    }
    if (state->BleLastRawTime > now) {
        return 0;
    }
    if (state->LiftTime != 0U && state->BleLastRawTime < state->LiftTime) {
        /* Sample predates the previous lift: never leak across strokes. */
        return 0;
    }
    if (state->BleLastRawTime < state->StrokeStart &&
        state->StrokeStart - state->BleLastRawTime > UKE_PEN_PRESSURE_LEAD) {
        return 0;
    }
    if (now - state->BleLastRawTime > UKE_PEN_PRESSURE_MAX_AGE) {
        return 0;
    }
    return 1;
}

/* BLE pressure wins while it is fresh.  When there is no fresh BLE sample
 * (disconnected, stale, or never seen) the kernel panel source pressure is
 * used so a pen capture without Bluetooth still reports pressure. */
static uke_u16 UkePenFusedPressure(const UKE_PEN_STATE *state, uke_u64 now)
{
    if (!state->PanelTip) {
        return 0U;
    }
    if (state->HandFusionActive) {
        return state->PanelPressure;
    }
    if (UkePenBlePressureFresh(state, now)) {
        return UkePenScalePressure(state->BleLastRaw);
    }
    if (state->PanelPressureSeen) {
        return state->PanelPressure;
    }
    return 0U;
}

static void UkePenClearBleFifo(UKE_PEN_STATE *state)
{
    state->BleFifoHead = 0U;
    state->BleFifoCount = 0U;
    state->BleLastPushed = 0U;
    state->BleCurPressure = 0U;
    state->BleCurPressureTime = 0U;
}

void UkePenSetBlePressureMax(UKE_PEN_STATE *state, uke_u16 rawMax)
{
    if (state == 0) {
        return;
    }
    state->BlePressureRawMax = rawMax;
}

void UkePenSetBarrel(UKE_PEN_STATE *state, uke_u8 pressed)
{
    if (state == 0) {
        return;
    }
    state->BarrelPressed = (pressed != 0U) ? 1U : 0U;
}

void UkePenReset(UKE_PEN_STATE *state)
{
    if (state == 0) {
        return;
    }
    *state = (UKE_PEN_STATE){0};
    /* The zero report has the report id byte set; do not emit it at startup. */
    state->LastReport[0] = UKE_PEN_REPORT_ID;
}

static void UkePenFillReport(
    UKE_PEN_STATE *state,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    uke_u8 tip = 0U;
    uke_u8 inRange = 0U;
    uke_u8 hover = 0U;
    uke_u16 pressure = 0U;

    if (state->PanelValid) {
        uke_u64 age = (now >= state->PanelLastTime) ? now - state->PanelLastTime : 0U;

        if (state->PanelTip && age <= UKE_PEN_PANEL_TIMEOUT) {
            tip = 1U;
        }
        if (state->PanelHover && age <= UKE_PEN_HOVER_MAX_AGE) {
            hover = 1U;
        }
        if (state->LiftPending &&
            now >= state->LiftTime &&
            now - state->LiftTime < UKE_PEN_LIFT_CONFIRM) {
            hover = 1U;
        }
    }

    if (tip) {
        inRange = 1U;
        pressure = UkePenFusedPressure(state, now);
    } else {
        inRange = hover ? 1U : 0U;
    }

    out->Time = now;
    out->X = state->PanelX;
    out->Y = state->PanelY;
    out->Pressure = pressure;
    out->Tip = tip;
    out->InRange = inRange;
    out->Barrel = (inRange != 0U) ? state->BarrelPressed : 0U;
    out->Changed = 0U;
    out->TiltX = (inRange != 0U) ? state->PanelTiltX : 0;
    out->TiltY = (inRange != 0U) ? state->PanelTiltY : 0;

    {
        uke_u8 packed[UKE_PEN_REPORT_LEN];
        uke_u32 i;
        uke_u8 changed = 0U;

        UkePenPackReport(out, packed);
        for (i = 0U; i < UKE_PEN_REPORT_LEN; ++i) {
            if (packed[i] != state->LastReport[i]) {
                changed = 1U;
                break;
            }
        }
        for (i = 0U; i < UKE_PEN_REPORT_LEN; ++i) {
            state->LastReport[i] = packed[i];
        }
        out->Changed = changed;
        if (changed) {
            state->ReportsEmitted++;
            state->LastEmitTime = now;
            state->EmitPressure = pressure;
        }
    }
}

int UkePenBleAccept(
    UKE_PEN_STATE *state,
    uke_u8 reportId,
    const uke_u8 *body,
    uke_u32 bodyLen,
    uke_u64 now)
{
    uke_u32 expected;
    uke_u32 slot;

    if (state == 0 || body == 0) {
        if (state != 0) {
            state->BleRejectedLength++;
        }
        return 0;
    }

    expected = UkePenBleBodyLength(reportId);
    if (expected == 0U || bodyLen != expected) {
        state->BleRejectedLength++;
        return 0;
    }

    slot = UkePenBleSlot(reportId);
    if (state->BleLastTime[slot] != 0U && now <= state->BleLastTime[slot]) {
        state->BleRejectedReplay++;
        return 0;
    }
    state->BleLastTime[slot] = now;
    state->BleSamples++;
    state->BleConnected = 1U;

    if (reportId == UKE_PEN_BLE_ID_PRESSURE) {
        uke_u16 raw = (uke_u16)((uke_u16)body[0] | ((uke_u16)body[1] << 8));
        state->BlePressureSamples++;
        state->BleLastRaw = raw;
        state->BleLastRawTime = now;
        state->BlePressureSeen = 1U;
        state->BleLastTx1Freq = (uke_u16)((uke_u16)body[4] | ((uke_u16)body[5] << 8));
        state->BleLastTx2Freq = (uke_u16)((uke_u16)body[6] | ((uke_u16)body[7] << 8));
        state->BleLastPenTickMs =
            (uke_u32)body[8] |
            ((uke_u32)body[9] << 8) |
            ((uke_u32)body[10] << 16) |
            ((uke_u32)body[11] << 24);

        /* Android libtouchreport.so (0xbd8a8) pressure FIFO deque (cap 10):
         * - raw > 0: push to FIFO, drop oldest on overflow, track last_pushed.
         * - raw == 0: if last_pushed != 0, flush FIFO immediately and push
         *   single 0 (eliminates lift lag); otherwise clear retained cur_p. */
        if (raw > 0U) {
            uke_u32 tail;
            if (state->BleFifoCount >= UKE_PEN_BLE_FIFO_CAP) {
                state->BleFifoHead =
                    (uke_u8)((state->BleFifoHead + 1U) % UKE_PEN_BLE_FIFO_CAP);
                state->BleFifoCount--;
            }
            tail = ((uke_u32)state->BleFifoHead + (uke_u32)state->BleFifoCount) %
                   UKE_PEN_BLE_FIFO_CAP;
            state->BleFifoRaw[tail] = raw;
            state->BleFifoTime[tail] = now;
            state->BleFifoCount++;
            state->BleLastPushed = raw;
        } else {
            if (state->BleLastPushed != 0U) {
                state->BleFifoHead = 0U;
                state->BleFifoCount = 1U;
                state->BleFifoRaw[0] = 0U;
                state->BleFifoTime[0] = now;
                state->BleLastPushed = 0U;
            } else {
                state->BleCurPressure = 0U;
                state->BleCurPressureTime = now;
            }
        }
    } else if (reportId == UKE_PEN_BLE_ID_BODY) {
        state->BleBodySamples++;
    } else {
        state->BleMotionSamples++;
    }

    return 1;
}

static int UkePenPanelApply(
    UKE_PEN_STATE *state,
    uke_u16 x,
    uke_u16 y,
    uke_u8 tip,
    uke_u8 inRange,
    uke_u16 pressure,
    uke_i32 tiltX,
    uke_i32 tiltY,
    uke_u8 penFieldsValid,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    UKE_PEN_REPORT scratch;
    uke_u8 tipBit;
    uke_u8 hoverBit;

    if (state == 0) {
        return 0;
    }
    if (out == 0) {
        out = &scratch;
    }

    if (x > UKE_PEN_X_MAX) {
        x = (uke_u16)UKE_PEN_X_MAX;
        state->PanelClamped++;
    }
    if (y > UKE_PEN_Y_MAX) {
        y = (uke_u16)UKE_PEN_Y_MAX;
        state->PanelClamped++;
    }
    if (now < state->PanelLastTime) {
        /* Monotonic clock required; ignore a stale sample. */
        return 0;
    }

    tipBit = (tip != 0U && inRange != 0U) ? 1U : 0U;
    hoverBit = (tipBit == 0U && inRange != 0U) ? 1U : 0U;

    if (tipBit != 0U && state->WasTip == 0U) {
        state->StrokeStart = now;
        state->LiftPending = 0U;
    } else if (tipBit == 0U && state->WasTip != 0U) {
        state->LiftTime = now;
        state->LiftPending = 1U;
        state->StrokeLastContact = state->PanelLastTime;
    }

    if (tipBit != 0U) {
        state->StrokeLastContact = now;
    }

    state->PanelSamples++;
    state->PanelX = x;
    state->PanelY = y;
    state->PanelTip = tipBit;
    state->PanelHover = hoverBit;
    state->PanelLastTime = now;
    state->PanelValid = 1U;
    state->WasTip = tipBit;

    if (penFieldsValid != 0U) {
        if (pressure > UKE_PEN_PRESSURE_HID_MAX) {
            pressure = (uke_u16)UKE_PEN_PRESSURE_HID_MAX;
        }
        if (tiltX > UKE_PEN_TILT_MAX) {
            tiltX = UKE_PEN_TILT_MAX;
        }
        if (tiltX < UKE_PEN_TILT_MIN) {
            tiltX = UKE_PEN_TILT_MIN;
        }
        if (tiltY > UKE_PEN_TILT_MAX) {
            tiltY = UKE_PEN_TILT_MAX;
        }
        if (tiltY < UKE_PEN_TILT_MIN) {
            tiltY = UKE_PEN_TILT_MIN;
        }
        state->PanelPressure = pressure;
        state->PanelPressureSeen = 1U;
        state->PanelTiltX = tiltX;
        state->PanelTiltY = tiltY;
    }

    UkePenFillReport(state, now, out);
    return (int)out->Changed;
}

int UkePenPanelSample(
    UKE_PEN_STATE *state,
    uke_u16 x,
    uke_u16 y,
    uke_u8 tip,
    uke_u8 hover,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    uke_u8 inRange = (tip != 0U || hover != 0U) ? 1U : 0U;

    return UkePenPanelApply(state, x, y, tip, inRange, 0U, 0, 0, 0U, now, out);
}

uke_u8 UkePenHandPressureTip(const UKE_PEN_STATE *state, uke_u64 now)
{
    return (uke_u8)(state != 0 && state->BleConnected && state->BlePressureSeen &&
                    state->BleLastRaw > 0 && state->BleLastRawTime > 0 &&
                    state->BleLastRawTime <= now &&
                    now - state->BleLastRawTime <= UKE_PEN_PRESSURE_INPUT_MAX_AGE &&
                    state->BleLastRawTime >= state->LiftTime);
}

uke_u16 UkePenConsumeBlePressure(UKE_PEN_STATE *state, uke_u64 now)
{
    if (state == 0) {
        return 0U;
    }
    if (state->BleFifoCount > 0U) {
        state->BleCurPressure = state->BleFifoRaw[state->BleFifoHead];
        state->BleCurPressureTime = state->BleFifoTime[state->BleFifoHead];
        state->BleFifoHead =
            (uke_u8)((state->BleFifoHead + 1U) % UKE_PEN_BLE_FIFO_CAP);
        state->BleFifoCount--;
    }
    if (!state->BleConnected ||
        state->BleCurPressureTime == 0U ||
        state->BleCurPressureTime > now ||
        state->BleCurPressureTime < state->LiftTime ||
        (now - state->BleCurPressureTime) > UKE_PEN_PRESSURE_MAX_AGE) {
        state->BleCurPressure = 0U;
        return 0U;
    }
    return state->BleCurPressure;
}

int UkePenHandFuse(
    UKE_PEN_STATE *state,
    uke_u8 present,
    uke_u8 hover,
    uke_u16 x,
    uke_u16 y,
    uke_i32 tiltX,
    uke_i32 tiltY,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    UKE_PEN_REPORT scratch;
    uke_u16 curP;
    uke_u16 rawMax;

    if (state == 0) {
        return 0;
    }
    if (out == 0) {
        out = &scratch;
    }
    if (now < state->PanelLastTime) {
        return 0;
    }

    state->HandFusionActive = 1U;
    curP = UkePenConsumeBlePressure(state, now);

    if (present == 0U) {
        if (state->WasTip != 0U) {
            state->LiftTime = now;
            state->StrokeLastContact = state->PanelLastTime;
        }
        state->PanelSamples++;
        state->PanelLastTime = now;
        state->PanelValid = 0U;
        state->PanelTip = 0U;
        state->PanelHover = 0U;
        state->WasTip = 0U;
        state->LiftPending = 0U;
        state->PanelPressure = 0U;
        state->PanelPressureSeen = 0U;
        state->PanelTiltX = 0;
        state->PanelTiltY = 0;
        UkePenFillReport(state, now, out);
        return (int)out->Changed;
    }

    if (x > UKE_PEN_X_MAX) {
        x = (uke_u16)UKE_PEN_X_MAX;
        state->PanelClamped++;
    }
    if (y > UKE_PEN_Y_MAX) {
        y = (uke_u16)UKE_PEN_Y_MAX;
        state->PanelClamped++;
    }
    if (tiltX > UKE_PEN_TILT_MAX) {
        tiltX = UKE_PEN_TILT_MAX;
    } else if (tiltX < UKE_PEN_TILT_MIN) {
        tiltX = UKE_PEN_TILT_MIN;
    }
    if (tiltY > UKE_PEN_TILT_MAX) {
        tiltY = UKE_PEN_TILT_MAX;
    } else if (tiltY < UKE_PEN_TILT_MIN) {
        tiltY = UKE_PEN_TILT_MIN;
    }

    state->PanelSamples++;
    state->PanelX = x;
    state->PanelY = y;
    state->PanelTiltX = tiltX;
    state->PanelTiltY = tiltY;
    state->PanelLastTime = now;
    state->PanelValid = 1U;
    state->LiftPending = 0U;

    if (hover != 0U) {
        /* Exact Android hover rule: InRange=1, Tip=0, Pressure=0 (masks stale BLE pressure). */
        if (state->WasTip != 0U) {
            state->LiftTime = now;
            state->StrokeLastContact = state->PanelLastTime;
        }
        state->PanelTip = 0U;
        state->PanelHover = 1U;
        state->WasTip = 0U;
        state->PanelPressure = 0U;
        state->PanelPressureSeen = 1U;
    } else {
        /* Exact Android contact rule: InRange=1, Tip=1, raw_out_p = cur_p ? cur_p : 1. */
        uke_u16 rawOut = (curP != 0U) ? curP : 1U;
        rawMax = (state->BlePressureRawMax != 0U)
            ? state->BlePressureRawMax
            : (uke_u16)UKE_PEN_PRESSURE_M80P_RAW_MAX;
        if (state->WasTip == 0U) {
            state->StrokeStart = now;
        }
        state->StrokeLastContact = now;
        state->PanelTip = 1U;
        state->PanelHover = 0U;
        state->WasTip = 1U;
        state->PanelPressure = UkePenScalePressureRange(rawOut, rawMax);
        state->PanelPressureSeen = 1U;
    }

    UkePenFillReport(state, now, out);
    return (int)out->Changed;
}

int UkePenPanelPenSample(
    UKE_PEN_STATE *state,
    const UKE_PEN_PEN_SAMPLE *sample,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    if (state == 0 || sample == 0) {
        return 0;
    }
    return UkePenPanelApply(state, sample->X, sample->Y, sample->Tip,
                            sample->InRange, sample->Pressure,
                            sample->TiltX, sample->TiltY, 1U, now, out);
}

uke_u8 UkePenPanelSourceFromRegistry(uke_u32 registryValue)
{
    return (uke_u8)((registryValue == UKE_PEN_PANEL_SOURCE_TOUCH)
                        ? UKE_PEN_PANEL_SOURCE_TOUCH
                        : UKE_PEN_PANEL_SOURCE_BRIDGE);
}

void UkePenPanelPollReset(UKE_PEN_PANEL_POLL *poll)
{
    if (poll == 0) {
        return;
    }
    *poll = (UKE_PEN_PANEL_POLL){0};
}

int UkePenPanelPollAccept(UKE_PEN_PANEL_POLL *poll, uke_u32 sequence, uke_u64 now)
{
    if (poll == 0) {
        return 0;
    }
    if (poll->SequenceValid != 0U) {
        uke_u32 distance = sequence - poll->LastSequence;
        if (distance == 0U || distance >= 0x80000000U || now < poll->LastFrameTime) {
            poll->FramesDuplicate++;
            return 0;
        }
    }

    poll->LastSequence = sequence;
    poll->SequenceValid = 1U;
    poll->FrameSeen = 1U;
    poll->LastFrameTime = now;
    poll->FramesAccepted++;
    return 1;
}

int UkePenPanelPollAge(
    UKE_PEN_STATE *state,
    UKE_PEN_PANEL_POLL *poll,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    UKE_PEN_REPORT scratch;

    if (state == 0) {
        return 0;
    }
    if (out == 0) {
        out = &scratch;
    }
    if (poll == 0 || poll->FrameSeen == 0U) {
        UkePenBuildReport(state, now, out);
        return (int)out->Changed;
    }
    if (now < poll->LastFrameTime ||
        now - poll->LastFrameTime <= UKE_PEN_PANEL_SOURCE_STALE) {
        UkePenBuildReport(state, now, out);
        return (int)out->Changed;
    }

    poll->FrameSeen = 0U;
    if (state->PanelValid != 0U) {
        state->PanelValid = 0U;
        state->PanelTip = 0U;
        state->PanelHover = 0U;
        state->WasTip = 0U;
        state->LiftPending = 0U;
        state->PanelPressure = 0U;
        state->PanelPressureSeen = 0U;
        state->PanelTiltX = 0;
        state->PanelTiltY = 0;
        state->PanelTimeouts++;
        poll->StaleReleases++;
    }

    UkePenFillReport(state, now, out);
    return (int)out->Changed;
}

int UkePenTick(
    UKE_PEN_STATE *state,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    UKE_PEN_REPORT scratch;

    if (state == 0) {
        return 0;
    }
    if (out == 0) {
        out = &scratch;
    }

    if (state->PanelValid &&
        now >= state->PanelLastTime &&
        now - state->PanelLastTime > UKE_PEN_PANEL_TIMEOUT) {
        state->PanelValid = 0U;
        state->PanelTip = 0U;
        state->PanelHover = 0U;
        state->WasTip = 0U;
        state->LiftPending = 0U;
        state->PanelPressure = 0U;
        state->PanelPressureSeen = 0U;
        state->PanelTiltX = 0;
        state->PanelTiltY = 0;
        state->PanelTimeouts++;
    }

    if (state->LiftPending &&
        now >= state->LiftTime &&
        now - state->LiftTime >= UKE_PEN_LIFT_CONFIRM) {
        state->LiftPending = 0U;
    }

    UkePenFillReport(state, now, out);
    return (int)out->Changed;
}

int UkePenBleDisconnect(
    UKE_PEN_STATE *state,
    uke_u64 now,
    UKE_PEN_REPORT *out)
{
    UKE_PEN_REPORT scratch;

    if (state == 0) {
        return 0;
    }
    if (out == 0) {
        out = &scratch;
    }

    state->BleDisconnects++;
    state->BleConnected = 0U;
    state->BlePressureSeen = 0U;
    state->BleLastRaw = 0U;
    state->BleLastRawTime = 0U;
    state->BleLastTime[0] = 0U;
    state->BleLastTime[1] = 0U;
    state->BleLastTime[2] = 0U;
    state->BarrelPressed = 0U;
    UkePenClearBleFifo(state);
    if (state->HandFusionActive && state->PanelTip) {
        uke_u16 rawMax = (state->BlePressureRawMax != 0U)
            ? state->BlePressureRawMax
            : (uke_u16)UKE_PEN_PRESSURE_M80P_RAW_MAX;
        state->PanelPressure = UkePenScalePressureRange(1U, rawMax);
    }

    UkePenFillReport(state, now, out);
    return (int)out->Changed;
}

void UkePenSetBleConnected(
    UKE_PEN_STATE *state,
    uke_u8 connected,
    uke_u64 now)
{
    if (state == 0) {
        return;
    }
    if (connected == 0U && state->BleConnected != 0U) {
        state->BleDisconnects++;
        state->BlePressureSeen = 0U;
        state->BleLastRaw = 0U;
        state->BleLastRawTime = 0U;
        state->BleLastTime[0] = 0U;
        state->BleLastTime[1] = 0U;
        state->BleLastTime[2] = 0U;
        state->BarrelPressed = 0U;
        UkePenClearBleFifo(state);
        if (state->HandFusionActive && state->PanelTip) {
            uke_u16 rawMax = (state->BlePressureRawMax != 0U)
                ? state->BlePressureRawMax
                : (uke_u16)UKE_PEN_PRESSURE_M80P_RAW_MAX;
            state->PanelPressure = UkePenScalePressureRange(1U, rawMax);
        }
    }
    state->BleConnected = (connected != 0U) ? 1U : 0U;
    state->LastTickStatus = now;
}

void UkePenBuildReport(UKE_PEN_STATE *state, uke_u64 now, UKE_PEN_REPORT *out)
{
    if (state == 0 || out == 0) {
        return;
    }
    UkePenFillReport(state, now, out);
}

void UkePenPackReport(const UKE_PEN_REPORT *report, uke_u8 out[UKE_PEN_REPORT_LEN])
{
    uke_u8 flags = 0U;

    if (report == 0 || out == 0) {
        return;
    }
    if (report->Tip) {
        flags |= UKE_PEN_FLAG_TIP;
    }
    if (report->InRange) {
        flags |= UKE_PEN_FLAG_INRANGE;
    }
    if (report->Barrel) {
        flags |= UKE_PEN_FLAG_BARREL;
    }

    out[0] = UKE_PEN_REPORT_ID;
    out[1] = flags;
    out[2] = (uke_u8)(report->X & 0xFFU);
    out[3] = (uke_u8)((report->X >> 8) & 0xFFU);
    out[4] = (uke_u8)(report->Y & 0xFFU);
    out[5] = (uke_u8)((report->Y >> 8) & 0xFFU);
    out[6] = (uke_u8)(report->Pressure & 0xFFU);
    out[7] = (uke_u8)((report->Pressure >> 8) & 0xFFU);
    out[8] = (uke_u8)(uke_i8)report->TiltX;
    out[9] = (uke_u8)(uke_i8)report->TiltY;
}
