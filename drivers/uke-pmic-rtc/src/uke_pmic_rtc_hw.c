// SPDX-License-Identifier: MIT
#include "uke_pmic_rtc_hw.h"

int UkePmicRtcReadSeconds(
    UKE_RTC_READ_FN readFn,
    void *readCtx,
    uke_u32 *outSeconds,
    int *outRolloverRetried
)
{
    uke_u8 buf[4] = { 0U, 0U, 0U, 0U };
    uke_u8 reReadB0 = 0U;
    int rc;

    if (outRolloverRetried != 0) {
        *outRolloverRetried = 0;
    }
    if (readFn == 0 || outSeconds == 0) {
        return -1;
    }

    /* Matches pm8xxx_rtc_read_rtc_data (0xb7c..0xc18): 4B bulk read then B0 rollover check */
    rc = readFn(readCtx, UKE_RTC_REG_READ_DATA, buf, 4U);
    if (rc != 0) {
        return rc;
    }

    rc = readFn(readCtx, UKE_RTC_REG_READ_DATA, &reReadB0, 1U);
    if (rc != 0) {
        return rc;
    }

    if (reReadB0 < buf[0]) {
        if (outRolloverRetried != 0) {
            *outRolloverRetried = 1;
        }
        rc = readFn(readCtx, UKE_RTC_REG_READ_DATA, buf, 4U);
        if (rc != 0) {
            return rc;
        }
    }

    *outSeconds = ((uke_u32)buf[0]) |
                  (((uke_u32)buf[1]) << 8U) |
                  (((uke_u32)buf[2]) << 16U) |
                  (((uke_u32)buf[3]) << 24U);
    return 0;
}

int UkePmicRtcIsEnabled(uke_u8 ctrlReg)
{
    return ((ctrlReg & UKE_RTC_CTRL_ENABLE_BIT) != 0U) ? 1 : 0;
}

int UkePmicRtcComputeOffset(uke_i64 sysUtc100ns, uke_u32 rawSeconds, uke_i64 *outOffset100ns)
{
    if (outOffset100ns == 0 || sysUtc100ns < UKE_RTC_MIN_VALID_FILETIME ||
        sysUtc100ns > UKE_RTC_MAX_VALID_FILETIME) {
        return 0;
    }

    *outOffset100ns = sysUtc100ns - (uke_i64)rawSeconds * UKE_RTC_TICKS_PER_SEC;
    return 1;
}

int UkePmicRtcComputeSyncTarget(
    int offsetValid,
    uke_i64 offset100ns,
    uke_u32 anchorRawSec,
    uke_u32 rawSeconds,
    uke_i64 curSysUtc100ns,
    uke_i64 *outTargetUtc100ns,
    uke_i64 *outDeltaSec
)
{
    uke_i64 rawTicks, target, seconds;
    uke_u64 magnitude;

    if (!offsetValid || outTargetUtc100ns == 0 || outDeltaSec == 0 ||
        rawSeconds < anchorRawSec ||
        (uke_u64)(rawSeconds - anchorRawSec) > UKE_RTC_MAX_ELAPSED_SEC) {
        return 0;
    }

    /* Bound the registry value before adding. Even UINT32_MAX seconds fit. */
    rawTicks = (uke_i64)rawSeconds * UKE_RTC_TICKS_PER_SEC;
    if (offset100ns < UKE_RTC_MIN_VALID_FILETIME - rawTicks ||
        offset100ns > UKE_RTC_MAX_VALID_FILETIME - rawTicks) {
        return 0;
    }
    target = offset100ns + rawTicks;

    /* The current Windows time can be invalid. Divide before restoring the
     * sign so even the distance from INT64_MIN is representable. */
    magnitude = target >= curSysUtc100ns
        ? (uke_u64)target - (uke_u64)curSysUtc100ns
        : (uke_u64)curSysUtc100ns - (uke_u64)target;
    seconds = (uke_i64)(magnitude / (uke_u64)UKE_RTC_TICKS_PER_SEC);
    *outTargetUtc100ns = target;
    *outDeltaSec = target >= curSysUtc100ns ? seconds : -seconds;
    return magnitude >= (uke_u64)UKE_RTC_SYNC_THRESHOLD_100NS;
}
