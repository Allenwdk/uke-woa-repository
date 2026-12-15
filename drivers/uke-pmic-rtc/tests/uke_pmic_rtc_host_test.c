// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "uke_pmic_rtc_hw.h"

static int g_AssertCount = 0;

#define CHECK(cond, msg) do { \
    g_AssertCount++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL (%d): %s\n", __LINE__, (msg)); \
        exit(1); \
    } \
} while (0)

typedef struct _MOCK_RTC_STATE {
    int   CallCount;
    int   InjectRollover;
    int   FailStep;
    uke_u32 Val1;
    uke_u32 Val2;
} MOCK_RTC_STATE;

static int MockRtcReadFn(void *rawCtx, uke_u8 regOff, uke_u8 *outBuf, uke_u32 len)
{
    MOCK_RTC_STATE *s = (MOCK_RTC_STATE *)rawCtx;
    uke_u32 v;

    if (regOff != UKE_RTC_REG_READ_DATA || outBuf == 0) {
        return -1;
    }
    s->CallCount++;
    if (s->FailStep == s->CallCount) {
        return -5;
    }

    if (s->CallCount == 1) {
        v = s->Val1;
    } else if (s->CallCount == 2) {
        v = s->InjectRollover ? s->Val2 : s->Val1;
    } else {
        v = s->Val2;
    }

    for (uke_u32 i = 0; i < len; ++i) {
        outBuf[i] = (uke_u8)((v >> (i * 8U)) & 0xFFU);
    }
    return 0;
}

int main(void)
{
    CHECK(!UkeRtcAccessAllowed(0, 1), "no bus");
    CHECK(!UkeRtcAccessAllowed(1, 0), "D3 rejects bus access");
    CHECK(UkeRtcAccessAllowed(1, 1), "D0 accepts reads");

    MOCK_RTC_STATE st;
    uke_u32 secs = 0U;
    int retried = 0;

    /* 1. Normal read without rollover */
    memset(&st, 0, sizeof(st));
    st.Val1 = 36587602U;
    st.Val2 = 36587602U;
    CHECK(UkePmicRtcReadSeconds(MockRtcReadFn, &st, &secs, &retried) == 0, "normal read ok");
    CHECK(secs == 36587602U, "live epoch value match");
    CHECK(retried == 0, "no rollover retry when unchanged");
    CHECK(st.CallCount == 2, "two calls (4B + 1B confirm)");

    /* 2. Rollover mid-read (0x022E46FF -> 0x022E4700 -> reReadB0 == 0x00 < 0xFF) */
    memset(&st, 0, sizeof(st));
    st.InjectRollover = 1;
    st.Val1 = 0x022E46FFU;
    st.Val2 = 0x022E4700U;
    CHECK(UkePmicRtcReadSeconds(MockRtcReadFn, &st, &secs, &retried) == 0, "rollover read ok");
    CHECK(secs == 0x022E4700U, "rollover re-read yields incremented seconds");
    CHECK(retried == 1, "rollover retry flag set");
    CHECK(st.CallCount == 3, "three calls on rollover retry");

    /* 3. CTRL enable bit check */
    CHECK(UkePmicRtcIsEnabled(0x80U) == 1, "ctrl bit7 enabled");
    CHECK(UkePmicRtcIsEnabled(0x83U) == 1, "ctrl bit7+low bits enabled");
    CHECK(UkePmicRtcIsEnabled(0x7FU) == 0, "ctrl disabled when bit7 clear");

    /* 4. Error propagation */
    memset(&st, 0, sizeof(st));
    st.FailStep = 2;
    CHECK(UkePmicRtcReadSeconds(MockRtcReadFn, &st, &secs, &retried) != 0, "propagates read failure");

    printf("UKE_PMIC_RTC_HOST_TEST=PASS (%d assertions passed)\n", g_AssertCount);
    return 0;
}
