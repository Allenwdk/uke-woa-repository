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

static void TestOffset(void)
{
    uke_i64 offset = 0;

    CHECK(!UkePmicRtcComputeOffset(UKE_RTC_MIN_VALID_FILETIME, 0U, NULL), "missing offset output");
    CHECK(!UkePmicRtcComputeOffset(131907744000000000LL, 123U, &offset), "2019 firmware clock");
    CHECK(!UkePmicRtcComputeOffset(UKE_RTC_MIN_VALID_FILETIME - 1, 0U, &offset), "before 2024");
    CHECK(!UkePmicRtcComputeOffset(UKE_RTC_MAX_VALID_FILETIME + 1, 0U, &offset), "after UTC limit");
    CHECK(offset == 0, "invalid clocks leave offset untouched");
    CHECK(UkePmicRtcComputeOffset(UKE_RTC_MIN_VALID_FILETIME, UINT32_MAX, &offset), "minimum UTC");
    CHECK(offset == UKE_RTC_MIN_VALID_FILETIME - 42949672950000000LL, "full-width raw counter");
    CHECK(UkePmicRtcComputeOffset(UKE_RTC_MAX_VALID_FILETIME, 0U, &offset), "maximum UTC");
    CHECK(offset == UKE_RTC_MAX_VALID_FILETIME, "zero counter");
}

static void TestResume(void)
{
    const uke_i64 utc = 134000000001234567LL;
    const uke_u32 anchor = 1154294U;
    uke_i64 offset, target, delta;

    CHECK(UkePmicRtcComputeOffset(utc, anchor, &offset), "anchor Windows UTC");
    CHECK(offset == utc - 11542940000000LL, "preserve fractional UTC ticks");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor + 18000U, utc, &target, &delta),
          "five hours in S4");
    CHECK(target == utc + 180000000000LL && delta == 18000, "exact five-hour correction");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, 1188266U, utc, &target, &delta),
          "Pad 7 S0ix and S4 sample");
    CHECK(target == utc + 339720000000LL && delta == 33972, "measured elapsed seconds");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc + 600000000LL, &target, &delta),
          "correct an advanced system clock");
    CHECK(target == utc && delta == -60, "signed negative correction");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, 131907744000000000LL, &target, &delta),
          "a valid anchor can repair a 2019 boot clock");
    CHECK(target == utc && delta > 0, "boot clock restored");

    CHECK(!UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc, &target, &delta),
          "aligned clocks");
    CHECK(target == utc && delta == 0, "zero correction");
    CHECK(!UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc - 19999999LL, &target, &delta),
          "forward drift below two seconds");
    CHECK(delta == 1, "positive fractional delta truncates toward zero");
    CHECK(!UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc + 19999999LL, &target, &delta),
          "backward drift below two seconds");
    CHECK(delta == -1, "negative fractional delta truncates toward zero");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc - 20000000LL, &target, &delta)
          && delta == 2, "exactly two seconds forward");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, anchor, anchor, utc + 20000000LL, &target, &delta)
          && delta == -2, "exactly two seconds backward");
}

static void TestSyncLimits(void)
{
    const uke_i64 minUtc = UKE_RTC_MIN_VALID_FILETIME;
    const uke_i64 maxUtc = UKE_RTC_MAX_VALID_FILETIME;
    const uke_u32 maxElapsed = (uke_u32)UKE_RTC_MAX_ELAPSED_SEC;
    uke_i64 target = -1, delta = -1;
    uke_i64 offset;

    CHECK(!UkePmicRtcComputeSyncTarget(0, minUtc, 1U, 10U, 0, &target, &delta), "no anchor");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc, 10U, 9U, 0, &target, &delta), "PMIC reset");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc, UINT32_MAX, 0U, 0, &target, &delta), "wrap");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc, 1U, maxElapsed + 2U, 0, &target, &delta),
          "over ten years since anchor");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc - 1, 0U, 0U, 0, &target, &delta), "target too early");
    CHECK(!UkePmicRtcComputeSyncTarget(1, maxUtc, 0U, 1U, 0, &target, &delta), "target in 2100");
    CHECK(!UkePmicRtcComputeSyncTarget(1, INT64_MAX, 0U, 1U, 0, &target, &delta), "overflowing offset");
    CHECK(!UkePmicRtcComputeSyncTarget(1, INT64_MIN, 0U, 1U, 0, &target, &delta), "negative offset");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc, 0U, 0U, 0, NULL, &delta), "missing target output");
    CHECK(!UkePmicRtcComputeSyncTarget(1, minUtc, 0U, 0U, 0, &target, NULL), "missing delta output");
    CHECK(target == -1 && delta == -1, "rejected samples leave outputs untouched");
    CHECK(UkePmicRtcComputeSyncTarget(1, minUtc, 1U, maxElapsed + 1U, 0, &target, &delta),
          "exactly ten years since nonzero anchor");
    CHECK(UkePmicRtcComputeOffset(maxUtc, UINT32_MAX, &offset), "anchor at maximum counter");
    CHECK(UkePmicRtcComputeSyncTarget(1, offset, UINT32_MAX, UINT32_MAX, 0, &target, &delta)
          && target == maxUtc, "round trip maximum counter and UTC");
    CHECK(UkePmicRtcComputeSyncTarget(1, minUtc, 0U, 0U, INT64_MIN, &target, &delta)
          && target == minUtc && delta == 935685744485LL, "extreme forward correction");
    CHECK(UkePmicRtcComputeSyncTarget(1, minUtc, 0U, 0U, INT64_MAX, &target, &delta)
          && target == minUtc && delta == -908988662885LL, "extreme backward correction");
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

    TestOffset();
    TestResume();
    TestSyncLimits();

    printf("UKE_PMIC_RTC_HOST_TEST=PASS (%d assertions passed)\n", g_AssertCount);
    return 0;
}
