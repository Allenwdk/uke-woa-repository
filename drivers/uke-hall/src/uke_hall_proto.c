// SPDX-License-Identifier: MIT
#include "uke_hall_proto.h"

/*
 * Two clean Application Collections matched inbox by input.inf (HID_Raw_Inst):
 *   1) Usage Page 0xFF00 / Usage 0x01:
 *      - Report 0x01 Input  (6B): [0x01, flags, lidClosed, tabletMode, rawLid, rawTable]
 *      - Report 0x02 Feature(10B): [0x02, ver, flags, lidClosed, tabletMode, rawLid, rawTable, irqLo, irqHi, initHw]
 *   2) Usage Page 0x01 / Usage 0x80 (System Control):
 *      - Report 0x03 Input  (2B): [0x03, bit0=SysCtlSleep]
 */
const uke_u8 g_UkeHallHidDescriptor[UKE_HALL_HID_DESC_LEN] = {
    /* Collection 1: Vendor-Defined Hall State + Diagnostics (55 bytes) */
    0x06U, 0x00U, 0xFFU,        /* Usage Page (Vendor Defined 0xFF00) */
    0x09U, 0x01U,               /* Usage (0x01) */
    0xA1U, 0x01U,               /* Collection (Application) */
    0x85U, 0x01U,               /*   Report ID (1) */
    0x15U, 0x00U,               /*   Logical Minimum (0) */
    0x26U, 0xFFU, 0x00U,        /*   Logical Maximum (255) */
    0x75U, 0x08U,               /*   Report Size (8) */
    0x95U, 0x05U,               /*   Report Count (5) */
    0x09U, 0x20U,               /*   Usage (StateFlags) */
    0x09U, 0x21U,               /*   Usage (LidClosed) */
    0x09U, 0x22U,               /*   Usage (TabletMode) */
    0x09U, 0x23U,               /*   Usage (RawLidPin99) */
    0x09U, 0x24U,               /*   Usage (RawTablePin100) */
    0x81U, 0x02U,               /*   Input (Data, Var, Abs) */
    0x85U, 0x02U,               /*   Report ID (2) */
    0x95U, 0x09U,               /*   Report Count (9) */
    0x09U, 0x30U,               /*   Usage (ProtoVersion) */
    0x09U, 0x31U,               /*   Usage (StateFlags) */
    0x09U, 0x32U,               /*   Usage (LidClosed) */
    0x09U, 0x33U,               /*   Usage (TabletMode) */
    0x09U, 0x34U,               /*   Usage (RawLidPin99) */
    0x09U, 0x35U,               /*   Usage (RawTablePin100) */
    0x09U, 0x36U,               /*   Usage (IrqCountLow) */
    0x09U, 0x37U,               /*   Usage (IrqCountHigh) */
    0x09U, 0x38U,               /*   Usage (InitialRawAndHwFlags) */
    0xB1U, 0x02U,               /*   Feature (Data, Var, Abs) */
    0xC0U,                      /* End Collection */

    /* Collection 2: System Control Sleep Switch (27 bytes) */
    0x05U, 0x01U,               /* Usage Page (Generic Desktop) */
    0x09U, 0x80U,               /* Usage (System Control) */
    0xA1U, 0x01U,               /* Collection (Application) */
    0x85U, 0x03U,               /*   Report ID (3) */
    0x15U, 0x00U,               /*   Logical Minimum (0) */
    0x25U, 0x01U,               /*   Logical Maximum (1) */
    0x75U, 0x01U,               /*   Report Size (1) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x09U, 0x82U,               /*   Usage (System Sleep) */
    0x81U, 0x02U,               /*   Input (Data, Var, Abs) */
    0x75U, 0x07U,               /*   Report Size (7) */
    0x95U, 0x01U,               /*   Report Count (1) */
    0x81U, 0x03U,               /*   Input (Const, Var, Abs) */
    0xC0U                       /* End Collection */
};

uke_u8 UkeHallApplyPolarity(uke_u8 rawVal, uke_u8 activeLow)
{
    uke_u8 normalized = (rawVal != 0U) ? 1U : 0U;
    if (activeLow != 0U) {
        return (normalized == 0U) ? 1U : 0U;
    }
    return normalized;
}

void UkeHallDecodeRawPins(
    uke_u8 rawLid,
    uke_u8 rawTable,
    uke_u8 lidValid,
    uke_u8 tableValid,
    uke_u8 activeLowMask,
    UKE_HALL_STATE *outState
)
{
    uke_u8 flags = 0U;

    if (outState == 0) {
        return;
    }

    outState->RawLid = (rawLid != 0U) ? 1U : 0U;
    outState->RawTable = (rawTable != 0U) ? 1U : 0U;
    outState->LidValid = (lidValid != 0U) ? 1U : 0U;
    outState->TableValid = (tableValid != 0U) ? 1U : 0U;

    outState->LidClosed = outState->LidValid
        ? UkeHallApplyPolarity(outState->RawLid, (uke_u8)(activeLowMask & 0x01U))
        : 0U;
    outState->TabletMode = outState->TableValid
        ? UkeHallApplyPolarity(outState->RawTable, (uke_u8)((activeLowMask >> 1U) & 0x01U))
        : 0U;

    if (outState->LidClosed) {
        flags |= UKE_HALL_FLAG_LID_CLOSED;
    }
    if (outState->TabletMode) {
        flags |= UKE_HALL_FLAG_TABLET_MODE;
    }
    if (outState->LidValid) {
        flags |= UKE_HALL_FLAG_LID_VALID;
    }
    if (outState->TableValid) {
        flags |= UKE_HALL_FLAG_TABLE_VALID;
    }
    outState->Flags = flags;
    outState->PackedRaw = (uke_u8)((outState->RawLid & 0x01U) | ((outState->RawTable & 0x01U) << 1U));
}

void UkeHallDecodeGpioMasks(
    uke_u8 ioCount,
    uke_u8 mask0,
    uke_u8 mask1,
    uke_u8 activeLowMask,
    UKE_HALL_STATE *outState
)
{
    if (outState == 0) {
        return;
    }

    if (ioCount == 0U) {
        UkeHallDecodeRawPins(0U, 0U, 0U, 0U, activeLowMask, outState);
        return;
    }

    if (ioCount == 1U) {
        /* Combined 2-pin GpioIo {99, 100}: bit0=lid_hall, bit1=table_hall. */
        UkeHallDecodeRawPins(
            (uke_u8)(mask0 & 0x01U),
            (uke_u8)((mask0 >> 1U) & 0x01U),
            1U,
            1U,
            activeLowMask,
            outState
        );
        return;
    }

    /* Separate GpioIo targets: target 0 bit0=lid_hall(99), target 1 bit0=table_hall(100). */
    UkeHallDecodeRawPins(
        (uke_u8)(mask0 & 0x01U),
        (uke_u8)(mask1 & 0x01U),
        1U,
        1U,
        activeLowMask,
        outState
    );
}

int UkeHallDetectTransition(
    const UKE_HALL_STATE *prevState,
    const UKE_HALL_STATE *newState,
    int *outLidChanged,
    int *outTableChanged
)
{
    int lidChanged;
    int tableChanged;

    if (outLidChanged != 0) {
        *outLidChanged = 0;
    }
    if (outTableChanged != 0) {
        *outTableChanged = 0;
    }
    if (prevState == 0 || newState == 0) {
        return 0;
    }

    lidChanged = (prevState->LidValid != newState->LidValid) ||
                 (prevState->LidClosed != newState->LidClosed);
    tableChanged = (prevState->TableValid != newState->TableValid) ||
                   (prevState->TabletMode != newState->TabletMode);

    if (outLidChanged != 0) {
        *outLidChanged = lidChanged ? 1 : 0;
    }
    if (outTableChanged != 0) {
        *outTableChanged = tableChanged ? 1 : 0;
    }
    return (lidChanged || tableChanged) ? 1 : 0;
}

int UkeHallShouldTriggerSleep(
    uke_u8 enableSleepOnLid,
    int initialized,
    const UKE_HALL_STATE *prevState,
    const UKE_HALL_STATE *newState
)
{
    if (enableSleepOnLid == 0U || initialized == 0 || prevState == 0 || newState == 0) {
        return 0;
    }
    if (!prevState->LidValid || !newState->LidValid) {
        return 0;
    }
    return (prevState->LidClosed == 0U && newState->LidClosed == 1U) ? 1 : 0;
}

int UkeHallComputeConvertibleSlateMode(const UKE_HALL_STATE *state)
{
    if (state == 0 || state->TableValid == 0U) {
        return -1;
    }
    /* Windows PriorityControl\ConvertibleSlateMode: 0=Slate/Tablet, 1=Laptop/Open. */
    return (state->TabletMode != 0U) ? 0 : 1;
}

uke_u32 UkeHallClampDebounceMs(uke_u32 rawMs)
{
    if (rawMs > UKE_HALL_MAX_DEBOUNCE_MS) {
        return UKE_HALL_MAX_DEBOUNCE_MS;
    }
    return rawMs;
}

int UkeHallBuildStateInputReport(
    const UKE_HALL_STATE *state,
    uke_u8 *outBuf,
    uke_u32 outBufCap,
    uke_u32 *outBytesWritten
)
{
    if (outBytesWritten != 0) {
        *outBytesWritten = 0U;
    }
    if (state == 0 || outBuf == 0 || outBufCap < UKE_HALL_STATE_REPORT_LEN) {
        return 0;
    }

    outBuf[0] = UKE_HALL_REPORT_ID_STATE;
    outBuf[1] = state->Flags;
    outBuf[2] = state->LidClosed;
    outBuf[3] = state->TabletMode;
    outBuf[4] = state->RawLid;
    outBuf[5] = state->RawTable;

    if (outBytesWritten != 0) {
        *outBytesWritten = UKE_HALL_STATE_REPORT_LEN;
    }
    return 1;
}

int UkeHallBuildFeatureReport(
    uke_u8 reportId,
    const UKE_HALL_STATE *state,
    uke_u8 initialRaw,
    uke_u16 irqCount16,
    uke_u8 hwFlags,
    uke_u8 *outBuf,
    uke_u32 outBufCap,
    uke_u32 *outBytesWritten
)
{
    if (outBytesWritten != 0) {
        *outBytesWritten = 0U;
    }
    if (reportId != UKE_HALL_REPORT_ID_FEATURE ||
        state == 0 ||
        outBuf == 0 ||
        outBufCap < UKE_HALL_FEATURE_REPORT_LEN) {
        return 0;
    }

    outBuf[0] = UKE_HALL_REPORT_ID_FEATURE;
    outBuf[1] = UKE_HALL_PROTO_VERSION;
    outBuf[2] = state->Flags;
    outBuf[3] = state->LidClosed;
    outBuf[4] = state->TabletMode;
    outBuf[5] = state->RawLid;
    outBuf[6] = state->RawTable;
    outBuf[7] = (uke_u8)(irqCount16 & 0xFFU);
    outBuf[8] = (uke_u8)((irqCount16 >> 8U) & 0xFFU);
    outBuf[9] = (uke_u8)((initialRaw & 0x03U) | (hwFlags & 0xFCU));

    if (outBytesWritten != 0) {
        *outBytesWritten = UKE_HALL_FEATURE_REPORT_LEN;
    }
    return 1;
}

int UkeHallBuildSysCtlReport(
    uke_u8 sleepActive,
    uke_u8 *outBuf,
    uke_u32 outBufCap,
    uke_u32 *outBytesWritten
)
{
    if (outBytesWritten != 0) {
        *outBytesWritten = 0U;
    }
    if (outBuf == 0 || outBufCap < UKE_HALL_SYSCTL_REPORT_LEN) {
        return 0;
    }

    outBuf[0] = UKE_HALL_REPORT_ID_SYSCTL;
    outBuf[1] = (sleepActive != 0U) ? 0x01U : 0x00U;

    if (outBytesWritten != 0) {
        *outBytesWritten = UKE_HALL_SYSCTL_REPORT_LEN;
    }
    return 1;
}

/* Build Windows IOCTL_GET_SYS_BUTTON_EVENT bitmask for native GUID_DEVICE_LID switch. */
uke_u32 UkeHallBuildLidEventMask(int isInitial, uke_u8 lidClosed)
{
    uke_u32 mask = UKE_SYS_BUTTON_LID;

    mask |= (isInitial != 0) ? UKE_SYS_BUTTON_LID_INITIAL : UKE_SYS_BUTTON_LID_CHANGED;
    mask |= (lidClosed != 0U) ? UKE_SYS_BUTTON_LID_CLOSED : UKE_SYS_BUTTON_LID_OPEN;
    return mask;
}

/*
 * Require `requiredSamples` consecutive identical raw readings before committing a change
 * away from `committedRaw`. Returns 1 when `sampleRaw` is stable and ready to commit.
 */
int UkeHallDebounceSample(
    UKE_HALL_DEBOUNCE *filter,
    uke_u8 committedRaw,
    uke_u8 sampleRaw,
    uke_u8 requiredSamples
)
{
    uke_u8 req = (requiredSamples == 0U) ? 1U : requiredSamples;

    if (filter == 0) {
        return (sampleRaw != committedRaw) ? 1 : 0;
    }

    if (sampleRaw == committedRaw) {
        filter->HasCandidate = 0U;
        filter->CandidateRaw = committedRaw;
        filter->Streak = 0U;
        return 0;
    }

    if (filter->HasCandidate != 0U && filter->CandidateRaw == sampleRaw) {
        if (filter->Streak < 0xFFU) {
            filter->Streak++;
        }
    } else {
        filter->HasCandidate = 1U;
        filter->CandidateRaw = sampleRaw;
        filter->Streak = 1U;
    }

    if (filter->Streak >= req) {
        filter->HasCandidate = 0U;
        filter->CandidateRaw = sampleRaw;
        filter->Streak = 0U;
        return 1;
    }
    return 0;
}
