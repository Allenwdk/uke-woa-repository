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
