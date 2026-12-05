/* SPDX-License-Identifier: MIT */
/* Host-side protocol and stroke-state tests for the uke pen core. */
#include "uke_pen_proto.h"
#include "uke_pen_abi.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned g_checks;
static unsigned g_failures;

#define CHECK(cond) do { \
    g_checks++; \
    if (!(cond)) { \
        g_failures++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

#define CHECK_EQ(a, b) do { \
    unsigned long long _a = (unsigned long long)(a); \
    unsigned long long _b = (unsigned long long)(b); \
    g_checks++; \
    if (_a != _b) { \
        g_failures++; \
        printf("FAIL %s:%d: %s=%llu expected %s=%llu\n", \
               __FILE__, __LINE__, #a, _a, #b, _b); \
    } \
} while (0)

#define MS(n) ((uke_u64)(n) * UKE_PEN_MS)

static void PutPressure(uke_u8 body[14], uke_u16 raw)
{
    memset(body, 0, 14);
    body[0] = (uke_u8)(raw & 0xFFU);
    body[1] = (uke_u8)(raw >> 8);
}

static int ContainsBytes(const uke_u8 *hay, size_t hayLen,
                         const uke_u8 *needle, size_t needleLen)
{
    size_t i;

    if (needleLen == 0U || hayLen < needleLen) {
        return 0;
    }
    for (i = 0U; i + needleLen <= hayLen; ++i) {
        if (memcmp(hay + i, needle, needleLen) == 0) {
            return 1;
        }
    }
    return 0;
}

static void TestDescriptor(void)
{
    static const uke_u8 xTiltUsage[2] = { 0x09U, 0x3DU };
    static const uke_u8 yTiltUsage[2] = { 0x09U, 0x3EU };
    static const uke_u8 pressureMax[3] = { 0x26U, 0xFFU, 0x3FU };
    static const uke_u8 degreesUnit[2] = { 0x65U, 0x14U };
    static const uke_u8 tiltLogicalMin[2] = { 0x15U, 0xC4U };
    static const uke_u8 tiltLogicalMax[2] = { 0x25U, 0x3CU };
    static const uke_u8 tiltPhysicalMin[2] = { 0x35U, 0xC4U };
    static const uke_u8 tiltPhysicalMax[2] = { 0x45U, 0x3CU };

    CHECK_EQ(sizeof(g_UkePenHidDescriptor), UKE_PEN_DESC_LEN);
    CHECK_EQ(UKE_PEN_DESC_LEN, 106);
    CHECK_EQ(UKE_PEN_REPORT_LEN, 10);
    CHECK_EQ(g_UkePenHidDescriptor[0], 0x05U);
    CHECK_EQ(g_UkePenHidDescriptor[1], 0x0DU);
    CHECK_EQ(g_UkePenHidDescriptor[2], 0x09U);
    CHECK_EQ(g_UkePenHidDescriptor[3], 0x02U);
    CHECK_EQ(g_UkePenHidDescriptor[4], 0xA1U);
    CHECK_EQ(g_UkePenHidDescriptor[5], 0x01U);
    CHECK_EQ(g_UkePenHidDescriptor[6], 0x85U);
    CHECK_EQ(g_UkePenHidDescriptor[7], UKE_PEN_REPORT_ID);
    CHECK_EQ(g_UkePenHidDescriptor[UKE_PEN_DESC_LEN - 1U], 0xC0U);

    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           xTiltUsage, sizeof xTiltUsage), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           yTiltUsage, sizeof yTiltUsage), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           pressureMax, sizeof pressureMax), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           degreesUnit, sizeof degreesUnit), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           tiltLogicalMin, sizeof tiltLogicalMin), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           tiltLogicalMax, sizeof tiltLogicalMax), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           tiltPhysicalMin, sizeof tiltPhysicalMin), 1);
    CHECK_EQ(ContainsBytes(g_UkePenHidDescriptor, UKE_PEN_DESC_LEN,
                           tiltPhysicalMax, sizeof tiltPhysicalMax), 1);
}

static void TestAbiV2(void)
{
    UKE_PEN_SUBMIT submit;

    memset(&submit, 0, sizeof submit);
    CHECK_EQ(UKE_PEN_ABI_VERSION, 2);
    CHECK_EQ(UKE_PEN_SUBMIT_V1_SIZE, 64);
    CHECK_EQ(sizeof(UKE_PEN_SUBMIT), 72);
    CHECK_EQ(offsetof(UKE_PEN_SUBMIT, TiltX), 64);
    CHECK_EQ(offsetof(UKE_PEN_SUBMIT, TiltY), 68);
    CHECK_EQ(offsetof(UKE_PEN_SUBMIT, BleBody) + sizeof submit.BleBody, 64);
    CHECK_EQ(sizeof(UKE_PEN_PEN_SAMPLE), 20);
}

static void TestPressureScale(void)
{
    CHECK_EQ(UkePenScalePressure(0), 0);
    CHECK_EQ(UkePenScalePressure(1), 1);
    CHECK_EQ(UkePenScalePressure(0x0100), 256);
    CHECK_EQ(UkePenScalePressure(0x2000), 8192);
    CHECK_EQ(UkePenScalePressure(0x3000), 12287);
    CHECK_EQ(UkePenScalePressure(0x4000), 16383);
    CHECK_EQ(UkePenScalePressure(0xFFFF), 16383);

    CHECK_EQ(UkePenScalePressureM80p(0), 0);
    CHECK_EQ(UkePenScalePressureM80p(0x0100), 512);
    CHECK_EQ(UkePenScalePressureM80p(0x1000), 8193);
    CHECK_EQ(UkePenScalePressureM80p(0x1FFF), 16383);
    CHECK_EQ(UkePenScalePressureM80p(0xFFFF), 16383);

    CHECK_EQ(UkePenScalePressureRange(0x2000, 0x4000), 8192);
    CHECK_EQ(UkePenScalePressureRange(0x1000, 0x4000), 4096);
    /* A zero range falls back to the BLE range instead of dividing by zero. */
    CHECK_EQ(UkePenScalePressureRange(100, 0), 100);
}

static void TestBleAccept(void)
{
    UKE_PEN_STATE st;
    uke_u8 pressure[14];
    uke_u8 body[1] = { 0x6E };
    uke_u8 motion[20];

    UkePenReset(&st);
    memset(motion, 0xAA, sizeof motion);
    PutPressure(pressure, 0x1234);

    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(100)), 1);
    CHECK_EQ(st.BleLastRaw, 0x1234);
    CHECK_EQ(st.BlePressureSamples, 1);
    CHECK_EQ(st.BleConnected, 1);

    /* Replay at the same or older timestamp is rejected. */
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(100)), 0);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(99)), 0);
    CHECK_EQ(st.BleRejectedReplay, 2);

    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(101)), 1);

    /* Wrong length / unknown id / short body. */
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 13, MS(102)), 0);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 15, MS(102)), 0);
    CHECK_EQ(UkePenBleAccept(&st, 9, pressure, 14, MS(102)), 0);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_BODY, body, 2, MS(102)), 0);
    CHECK_EQ(st.BleRejectedLength, 4);

    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_BODY, body, 1, MS(103)), 1);
    CHECK_EQ(st.BleBodySamples, 1);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_MOTION, motion, 20, MS(104)), 1);
    CHECK_EQ(st.BleMotionSamples, 1);
}

static void TestStrokeFusion(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 pressure[14];
    uke_u8 packed[UKE_PEN_REPORT_LEN];

    UkePenReset(&st);
    PutPressure(pressure, 0x2000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(100)), 1);

    /* Touch down 2 ms after the pressure sample. */
    CHECK_EQ(UkePenPanelSample(&st, 1000, 2000, 1, 0, MS(102), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(rep.Pressure, 8192);
    CHECK_EQ(rep.X, 1000);
    CHECK_EQ(rep.Y, 2000);

    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[0], 1);
    CHECK_EQ(packed[1], 0x03);
    CHECK_EQ(packed[2] | (packed[3] << 8), 1000);
    CHECK_EQ(packed[4] | (packed[5] << 8), 2000);
    CHECK_EQ(packed[6] | (packed[7] << 8), 8192);

    /* Identical position and pressure: no duplicate report. */
    CHECK_EQ(UkePenPanelSample(&st, 1000, 2000, 1, 0, MS(110), &rep), 0);

    /* Keep the panel contact alive, then let the pressure age out (240 ms)
     * while the tip stays down. */
    CHECK_EQ(UkePenPanelSample(&st, 1000, 2000, 1, 0, MS(340), &rep), 0);
    CHECK_EQ(UkePenTick(&st, MS(350), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.Pressure, 0);

    /* Fresh pressure resumes within the same stroke. */
    PutPressure(pressure, 0x1000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(360)), 1);
    UkePenBuildReport(&st, MS(360), &rep);
    CHECK_EQ(rep.Pressure, 4096);

    /* Lift: tip clears immediately, InRange is held for the confirm window. */
    CHECK_EQ(UkePenPanelSample(&st, 1000, 2000, 0, 0, MS(370), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(rep.Pressure, 0);
    CHECK_EQ(UkePenTick(&st, MS(380), &rep), 0);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(UkePenTick(&st, MS(390), &rep), 1);
    CHECK_EQ(rep.InRange, 0);

    /* A stale sample from the previous stroke must not leak into a new one. */
    CHECK_EQ(UkePenPanelSample(&st, 1200, 2200, 1, 0, MS(400), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.Pressure, 0); /* sample at 360 ms predates the 370 ms lift */

    PutPressure(pressure, 0x0400);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(401)), 1);
    UkePenBuildReport(&st, MS(401), &rep);
    CHECK_EQ(rep.Pressure, 1024);
}

static void TestPanelTimeoutAndClamp(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;

    UkePenReset(&st);
    CHECK_EQ(UkePenPanelSample(&st, 40000, 30000, 1, 0, MS(10), &rep), 1);
    CHECK_EQ(rep.X, UKE_PEN_X_MAX);
    CHECK_EQ(rep.Y, UKE_PEN_Y_MAX);
    CHECK_EQ(st.PanelClamped, 2);

    CHECK_EQ(UkePenTick(&st, MS(70), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(st.PanelTimeouts, 1);

    /* Stale sample is ignored. */
    CHECK_EQ(UkePenPanelSample(&st, 10, 10, 1, 0, MS(5), &rep), 0);
}

static void TestHoverAndBleDisconnect(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 pressure[14];

    UkePenReset(&st);
    PutPressure(pressure, 0x0800);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(100)), 1);
    CHECK_EQ(UkePenPanelSample(&st, 500, 600, 0, 1, MS(101), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(rep.Pressure, 0);
    CHECK_EQ(UkePenTick(&st, MS(220), &rep), 1);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(st.PanelTimeouts, 1);

    CHECK_EQ(UkePenPanelSample(&st, 700, 800, 1, 0, MS(300), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.Pressure, 0); /* old BLE sample is 200 ms old */

    PutPressure(pressure, 0x2000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(301)), 1);
    UkePenBuildReport(&st, MS(301), &rep);
    CHECK_EQ(rep.Pressure, 8192);

    CHECK_EQ(UkePenBleDisconnect(&st, MS(310), &rep), 1);
    CHECK_EQ(st.BleDisconnects, 1);
    CHECK_EQ(st.BleConnected, 0);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.Pressure, 0);

    /* A frame after disconnect is treated as a fresh connection. */
    PutPressure(pressure, 0x0100);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(320)), 1);
    CHECK_EQ(st.BleConnected, 1);
    UkePenBuildReport(&st, MS(320), &rep);
    CHECK_EQ(rep.Pressure, 256);
}

static void TestTimeWrap(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 pressure[14];
    const uke_u64 base = 0xFFFFFFFF00000000ULL;

    UkePenReset(&st);
    PutPressure(pressure, 0x1000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, base), 1);
    CHECK_EQ(UkePenPanelSample(&st, 1, 2, 1, 0, base + MS(1), &rep), 1);
    CHECK_EQ(UkePenPanelSample(&st, 3, 4, 1, 0, base + MS(2), &rep), 1);
    CHECK_EQ(rep.Pressure, 4096);
}

static void TestPressureEdgeSelection(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 pressure[14];

    /* Sample more than 8 ms before onset is not adopted. */
    UkePenReset(&st);
    PutPressure(pressure, 0x3000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(100)), 1);
    CHECK_EQ(UkePenPanelSample(&st, 10, 20, 1, 0, MS(120), &rep), 1);
    CHECK_EQ(rep.Pressure, 0);

    /* A sample arriving within 16 ms after onset is adopted. */
    PutPressure(pressure, 0x3000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(130)), 1);
    UkePenBuildReport(&st, MS(130), &rep);
    CHECK_EQ(rep.Pressure, 12287);
}

static void TestReportPacking10(void)
{
    UKE_PEN_REPORT rep;
    uke_u8 packed[UKE_PEN_REPORT_LEN];

    memset(&rep, 0, sizeof rep);
    rep.X = 0x1234U;
    rep.Y = 0x5678U;
    rep.Pressure = 0x3FFFU;
    rep.Tip = 1U;
    rep.InRange = 1U;
    rep.Barrel = 0U;
    rep.TiltX = -30;
    rep.TiltY = 45;

    memset(packed, 0xAA, sizeof packed);
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[0], 1U);
    CHECK_EQ(packed[1], 0x03U);
    CHECK_EQ(packed[2], 0x34U);
    CHECK_EQ(packed[3], 0x12U);
    CHECK_EQ(packed[4], 0x78U);
    CHECK_EQ(packed[5], 0x56U);
    CHECK_EQ(packed[6], 0xFFU);
    CHECK_EQ(packed[7], 0x3FU);
    CHECK_EQ(packed[8], 0xE2U); /* -30 */
    CHECK_EQ(packed[9], 0x2DU); /* 45 */

    memset(&rep, 0, sizeof rep);
    rep.X = 1U;
    rep.Y = 2U;
    rep.Pressure = 3U;
    rep.Tip = 1U;
    rep.InRange = 1U;
    rep.Barrel = 1U;
    rep.TiltX = -60;
    rep.TiltY = 60;
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[1], 0x07U);
    CHECK_EQ(packed[8], 0xC4U); /* -60 */
    CHECK_EQ(packed[9], 0x3CU); /* 60 */
}

static void TestTiltClampAndPanelPressure(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    UKE_PEN_PEN_SAMPLE sample;
    uke_u8 packed[UKE_PEN_REPORT_LEN];
    uke_u8 pressure[14];

    memset(&sample, 0, sizeof sample);
    UkePenReset(&st);

    /* In-range bit clear on a fresh state: no contact, no tilt. */
    sample.X = 100U;
    sample.Y = 200U;
    sample.Pressure = 12000U;
    sample.TiltX = 30;
    sample.TiltY = 40;
    (void)UkePenPanelPenSample(&st, &sample, MS(5), &rep);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(rep.Pressure, 0);
    CHECK_EQ(rep.TiltX, 0);
    CHECK_EQ(rep.TiltY, 0);

    /* Tip with out-of-range tilt clamps to the HID limits.  Without BLE the
     * panel pressure is reported. */
    sample.Tip = 1U;
    sample.InRange = 1U;
    sample.TiltX = 200;
    sample.TiltY = -200;
    CHECK_EQ(UkePenPanelPenSample(&st, &sample, MS(10), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(rep.X, 100);
    CHECK_EQ(rep.Y, 200);
    CHECK_EQ(rep.Pressure, 12000);
    CHECK_EQ(rep.TiltX, UKE_PEN_TILT_MAX);
    CHECK_EQ(rep.TiltY, -UKE_PEN_TILT_MAX);

    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[8], 0x3CU);
    CHECK_EQ(packed[9], 0xC4U);

    /* Pressure above the logical maximum is clamped, not wrapped. */
    {
        UKE_PEN_STATE clampState;
        UKE_PEN_PEN_SAMPLE clampSample = sample;

        clampSample.Pressure = 0xFFFFU;
        UkePenReset(&clampState);
        CHECK_EQ(UkePenPanelPenSample(&clampState, &clampSample, MS(12), &rep), 1);
        CHECK_EQ(rep.Pressure, UKE_PEN_PRESSURE_HID_MAX);
    }

    /* A fresh BLE sample overrides the panel pressure. */
    PutPressure(pressure, 0x2000);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, pressure, 14, MS(11)), 1);
    UkePenBuildReport(&st, MS(11), &rep);
    CHECK_EQ(rep.Pressure, 8192);

    /* Dropping InRange releases the tip; tilt disappears after the lift
     * confirm window. */
    sample.Tip = 1U;
    sample.InRange = 0U;
    CHECK_EQ(UkePenPanelPenSample(&st, &sample, MS(20), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.Pressure, 0);
    CHECK_EQ(UkePenTick(&st, MS(40), &rep), 1);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(rep.TiltX, 0);
    CHECK_EQ(rep.TiltY, 0);
}

static void TestPanelSourceDefault(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 packed[UKE_PEN_REPORT_LEN];

    CHECK_EQ(UkePenPanelSourceFromRegistry(0), UKE_PEN_PANEL_SOURCE_BRIDGE);
    CHECK_EQ(UkePenPanelSourceFromRegistry(1), UKE_PEN_PANEL_SOURCE_TOUCH);
    CHECK_EQ(UkePenPanelSourceFromRegistry(2), UKE_PEN_PANEL_SOURCE_BRIDGE);
    CHECK_EQ(UkePenPanelSourceFromRegistry(0xFFFFFFFFU), UKE_PEN_PANEL_SOURCE_BRIDGE);

    /* PenPanelSource=0 keeps the historical bridge submit path: no producer
     * polling, no tilt, same tip/hover semantics. */
    UkePenReset(&st);
    CHECK_EQ(UkePenPanelSample(&st, 321, 654, 1, 0, MS(10), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.InRange, 1);
    CHECK_EQ(rep.Pressure, 0);
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[8], 0U);
    CHECK_EQ(packed[9], 0U);

    CHECK_EQ(UkePenPanelSample(&st, 321, 654, 0, 0, MS(20), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 1); /* lift confirm window */
    CHECK_EQ(UkePenTick(&st, MS(40), &rep), 1);
    CHECK_EQ(rep.InRange, 0);
}

static void TestSequenceDedup(void)
{
    UKE_PEN_PANEL_POLL poll;

    UkePenPanelPollReset(&poll);
    CHECK_EQ(poll.SequenceValid, 0);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(10)), 1);
    CHECK_EQ(poll.FramesAccepted, 1);

    /* Byte-identical republish still gets a new Sequence; the same Sequence
     * is the dedup key and must not refresh the sample time. */
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(15)), 0);
    CHECK_EQ(poll.FramesDuplicate, 1);
    CHECK_EQ(poll.LastFrameTime, MS(10));

    CHECK_EQ(UkePenPanelPollAccept(&poll, 2U, MS(20)), 1);
    CHECK_EQ(poll.LastFrameTime, MS(20));
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(21)), 0);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 3U, MS(19)), 0);
    CHECK_EQ(poll.LastFrameTime, MS(20));
    UkePenPanelPollReset(&poll);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 0xFFFFFFFFU, MS(30)), 1);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(40)), 1); /* 32-bit wrap */
    CHECK_EQ(poll.FramesAccepted, 2);
}

static void TestStaleTimeoutAndProducerMissing(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    UKE_PEN_PEN_SAMPLE sample;
    UKE_PEN_PANEL_POLL poll;

    memset(&sample, 0, sizeof sample);
    UkePenReset(&st);
    UkePenPanelPollReset(&poll);

    /* Producer never appeared: no phantom report and no timeout. */
    CHECK_EQ(UkePenPanelPollAge(&st, &poll, MS(1000), &rep), 0);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(poll.StaleReleases, 0);
    CHECK_EQ(st.PanelTimeouts, 0);

    /* A live frame holds the tip; duplicate sequences alone must not keep a
     * dead producer's contact alive. */
    sample.X = 50U;
    sample.Y = 60U;
    sample.Pressure = 700U;
    sample.Tip = 1U;
    sample.InRange = 1U;
    sample.TiltX = 7;
    sample.TiltY = -7;
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(100)), 1);
    CHECK_EQ(UkePenPanelPenSample(&st, &sample, MS(100), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(130)), 0);
    CHECK_EQ(UkePenPanelPollAge(&st, &poll, MS(150), &rep), 0);
    CHECK_EQ(rep.Tip, 1); /* exactly 50 ms is not stale yet */

    CHECK_EQ(UkePenPanelPollAge(&st, &poll, MS(151), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(rep.Pressure, 0);
    CHECK_EQ(rep.TiltX, 0);
    CHECK_EQ(rep.TiltY, 0);
    CHECK_EQ(poll.StaleReleases, 1);
    CHECK_EQ(st.PanelTimeouts, 1);
    CHECK_EQ(UkePenPanelPollAge(&st, &poll, MS(300), &rep), 0);
    CHECK_EQ(poll.StaleReleases, 1);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(320)), 0);

    /* The producer returns with a new sequence: contact re-engages. */
    sample.Pressure = 900U;
    CHECK_EQ(UkePenPanelPollAccept(&poll, 2U, MS(400)), 1);
    CHECK_EQ(UkePenPanelPenSample(&st, &sample, MS(400), &rep), 1);
    CHECK_EQ(rep.Tip, 1);
    CHECK_EQ(rep.Pressure, 900);

    /* The timer's UkePenTick also releases a kernel-sourced tip when the poll
     * path stops running (e.g. the touch interface failed to open). */
    UkePenReset(&st);
    UkePenPanelPollReset(&poll);
    CHECK_EQ(UkePenPanelPollAccept(&poll, 1U, MS(500)), 1);
    CHECK_EQ(UkePenPanelPenSample(&st, &sample, MS(500), &rep), 1);
    CHECK_EQ(UkePenTick(&st, MS(560), &rep), 1);
    CHECK_EQ(rep.Tip, 0);
    CHECK_EQ(rep.InRange, 0);
    CHECK_EQ(st.PanelTimeouts, 1);
}

static int Replay(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep = {0};

    if (!f) {
        printf("cannot open %s\n", path);
        return 2;
    }
    UkePenReset(&st);
    while (fgets(line, sizeof line, f)) {
        char kind = 0;
        unsigned long long t = 0;
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }
        if (sscanf_s(line, " %c %llu", &kind, 1U, &t) < 2) {
            continue;
        }
        if (kind == 'P') {
            unsigned x = 0, y = 0, tip = 0, hover = 0;
            if (sscanf_s(line, " P %llu %u %u %u %u", &t, &x, &y, &tip, &hover) == 5) {
                (void)UkePenPanelSample(&st, (uke_u16)x, (uke_u16)y,
                                        (uke_u8)tip, (uke_u8)hover, t, &rep);
            }
        } else if (kind == 'B') {
            unsigned id = 0;
            char hex[128] = {0};
            if (sscanf_s(line, " B %llu %u %120s", &t, &id, hex, (unsigned)sizeof(hex)) == 3) {
                uke_u8 body[32];
                size_t n = strlen(hex) / 2;
                size_t i;
                if (n > sizeof body) {
                    n = sizeof body;
                }
                for (i = 0; i < n; ++i) {
                    unsigned v = 0;
                    if (sscanf_s(hex + i * 2, "%2x", &v) != 1) {
                        break;
                    }
                    body[i] = (uke_u8)v;
                }
                (void)UkePenBleAccept(&st, (uke_u8)id, body, (uke_u32)n, t);
                UkePenBuildReport(&st, t, &rep);
            }
        } else if (kind == 'D') {
            (void)UkePenBleDisconnect(&st, t, &rep);
        } else if (kind == 'T') {
            (void)UkePenTick(&st, t, &rep);
        } else {
            continue;
        }
        printf("{\"t\":%llu,\"x\":%u,\"y\":%u,\"tip\":%u,\"inrange\":%u,"
               "\"pressure\":%u,\"changed\":%u,\"emitted\":%llu}\n",
               t, rep.X, rep.Y, rep.Tip, rep.InRange, rep.Pressure,
               rep.Changed, st.ReportsEmitted);
    }
    fclose(f);
    return 0;
}

static void TestFlagBitOrder(void)
{
    UKE_PEN_REPORT rep;
    uke_u8 packed[UKE_PEN_REPORT_LEN];

    CHECK_EQ(UKE_PEN_FLAG_INRANGE, 0x01U);
    CHECK_EQ(UKE_PEN_FLAG_TIP, 0x02U);
    CHECK_EQ(UKE_PEN_FLAG_BARREL, 0x04U);
    CHECK_EQ(UKE_PEN_STATUS_V1_SIZE, 240U);

    memset(&rep, 0, sizeof(rep));
    rep.InRange = 1U;
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[1], 0x01U); /* descriptor: In Range is bit0, Tip bit1 */

    rep.Tip = 1U;
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[1], 0x03U); /* contact: both bits, unchanged */
}

static void TestHandContactRequiresPressure(void)
{
    UKE_PEN_STATE state;
    uke_u8 body[UKE_PEN_BLE_BODY_LEN_PRESSURE] = {0};
    UkePenReset(&state);
    CHECK_EQ(UkePenHandPressureTip(&state, 1), 0);
    body[0] = 12;
    CHECK_EQ(UkePenBleAccept(&state, UKE_PEN_BLE_ID_PRESSURE, body, sizeof(body), 10), 1);
    CHECK_EQ(UkePenHandPressureTip(&state, 9), 0);
    CHECK_EQ(UkePenHandPressureTip(&state, 10), 1);
    CHECK_EQ(UkePenHandPressureTip(&state, 10 + UKE_PEN_PRESSURE_INPUT_MAX_AGE + 1), 0);
    state.LiftTime = 11;
    CHECK_EQ(UkePenHandPressureTip(&state, 11), 0);
    body[0] = 0;
    CHECK_EQ(UkePenBleAccept(&state, UKE_PEN_BLE_ID_PRESSURE, body, sizeof(body), 12), 1);
    CHECK_EQ(UkePenHandPressureTip(&state, 12), 0);
    body[0] = 9;
    CHECK_EQ(UkePenBleAccept(&state, UKE_PEN_BLE_ID_PRESSURE, body, sizeof(body), 13), 1);
    UkePenBleDisconnect(&state, 14, NULL);
    CHECK_EQ(UkePenHandPressureTip(&state, 14), 0);
}

static void PutReport5(uke_u8 body[14], uke_u16 raw, uke_u32 tickMs)
{
    memset(body, 0, 14);
    body[0] = (uke_u8)(raw & 0xFFU);
    body[1] = (uke_u8)((raw >> 8) & 0xFFU);
    /* Real Pad 7 Focus Pen tx1=28571 (0x6F9B), tx2=17391 (0x43EF), const=0x38 0xA2 */
    body[4] = 0x9BU; body[5] = 0x6FU;
    body[6] = 0xEFU; body[7] = 0x43U;
    body[8] = (uke_u8)(tickMs & 0xFFU);
    body[9] = (uke_u8)((tickMs >> 8) & 0xFFU);
    body[10] = (uke_u8)((tickMs >> 16) & 0xFFU);
    body[11] = (uke_u8)((tickMs >> 24) & 0xFFU);
    body[12] = 0x38U; body[13] = 0xA2U;
}

static void TestAndroidReport5FifoAndTransitions(void)
{
    UKE_PEN_STATE st;
    UKE_PEN_REPORT rep;
    uke_u8 body[14];
    uke_u8 packed[UKE_PEN_REPORT_LEN];
    unsigned i;

    UkePenReset(&st);
    UkePenSetBlePressureMax(&st, UKE_PEN_PRESSURE_M80P_RAW_MAX);

    /* 1. Away -> Hover (BLE streaming raw=0 at ~70 Hz) */
    PutReport5(body, 0U, 1000U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(100)), 1);
    CHECK_EQ(st.BleLastTx1Freq, 28571U);
    CHECK_EQ(st.BleLastTx2Freq, 17391U);
    CHECK_EQ(st.BleLastPenTickMs, 1000U);
    CHECK_EQ(st.BarrelPressed, 0U); /* Report 5 never sets barrel */

    CHECK_EQ(UkePenHandFuse(&st, 1U, 1U, 16000U, 10000U, 12, -15, MS(104), &rep), 1);
    CHECK_EQ(rep.InRange, 1U);
    CHECK_EQ(rep.Tip, 0U);
    CHECK_EQ(rep.Pressure, 0U);
    CHECK_EQ(rep.X, 16000U);
    CHECK_EQ(rep.Y, 10000U);
    CHECK_EQ(rep.TiltX, 12);
    CHECK_EQ(rep.TiltY, -15);
    CHECK_EQ(rep.Barrel, 0U);

    /* 2. Hover -> Light Press BEFORE BLE pressure arrives (~10ms lead):
     * Android guarantees instant Tip=1 with raw_out_p = 1 (M80p scaled = 2). */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 16050U, 10020U, 12, -15, MS(108), &rep), 1);
    CHECK_EQ(rep.InRange, 1U);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(1U));
    CHECK(rep.Pressure > 0U);

    /* 3. Light Press -> Heavy Press: BLE Report 5 arrives (FIFO push + pop + retain) */
    PutReport5(body, 300U, 1010U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(112)), 1);
    PutReport5(body, 2064U, 1017U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(114)), 1);
    CHECK_EQ(st.BleFifoCount, 2U);

    /* First hand frame pops 300 -> M80p scaled 600 */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 16100U, 10040U, 14, -14, MS(116), &rep), 1);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(300U));
    CHECK_EQ(st.BleFifoCount, 1U);

    /* Second hand frame pops 2064 -> M80p scaled 4128 */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 16150U, 10060U, 15, -13, MS(120), &rep), 1);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(2064U));
    CHECK_EQ(st.BleFifoCount, 0U);

    /* Third hand frame (FIFO empty, 240Hz SPI between 150Hz BLE): retains cur_p=2064 */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 16200U, 10080U, 15, -13, MS(124), &rep), 1);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(2064U));

    /* Full M80p max 8191 scales cleanly to HID max 16383 */
    PutReport5(body, 8191U, 1025U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(126)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 16250U, 10100U, 15, -13, MS(128), &rep), 1);
    CHECK_EQ(rep.Pressure, UKE_PEN_PRESSURE_HID_MAX);

    /* 4. FIFO overflow cap 10 drops oldest + zero-flush eliminates lift lag */
    for (i = 0U; i < 12U; ++i) {
        PutReport5(body, (uke_u16)(1000U + i * 100U), 1030U + i);
        CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(130 + i)), 1);
    }
    CHECK_EQ(st.BleFifoCount, UKE_PEN_BLE_FIFO_CAP);
    /* Non-zero -> 0 immediately flushes all 10 queued entries and pushes single 0 */
    PutReport5(body, 0U, 1050U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(145)), 1);
    CHECK_EQ(st.BleFifoCount, 1U);
    CHECK_EQ(st.BleLastPushed, 0U);

    /* 5. Lift to Hover: Tip=0, InRange=1, Pressure=0 (even if stale pressure existed) */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 1U, 16260U, 10110U, 10, -10, MS(150), &rep), 1);
    CHECK_EQ(rep.InRange, 1U);
    CHECK_EQ(rep.Tip, 0U);
    CHECK_EQ(rep.Pressure, 0U);
    CHECK_EQ(st.BleCurPressure, 0U);

    /* Even if BLE still has queued positive pressure while header says hover=1, hover masks it */
    PutReport5(body, 1500U, 1060U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(152)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 1U, 16270U, 10120U, 10, -10, MS(154), &rep), 1);
    CHECK_EQ(rep.InRange, 1U);
    CHECK_EQ(rep.Tip, 0U);
    CHECK_EQ(rep.Pressure, 0U);

    /* 6. Barrel button mapping: active while InRange, cleared when Away or disconnected */
    UkePenSetBarrel(&st, 1U);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 1U, 16270U, 10120U, 10, -10, MS(158), &rep), 1);
    CHECK_EQ(rep.InRange, 1U);
    CHECK_EQ(rep.Barrel, 1U);
    UkePenPackReport(&rep, packed);
    CHECK_EQ(packed[1], UKE_PEN_FLAG_INRANGE | UKE_PEN_FLAG_BARREL);

    /* 7. Hover -> Away (present==0): immediate Out-of-Range (InRange=0, Tip=0, Pressure=0, Tilt=0, Barrel=0) */
    CHECK_EQ(UkePenHandFuse(&st, 0U, 1U, 0U, 0U, 0, 0, MS(162), &rep), 1);
    CHECK_EQ(rep.InRange, 0U);
    CHECK_EQ(rep.Tip, 0U);
    CHECK_EQ(rep.Pressure, 0U);
    CHECK_EQ(rep.TiltX, 0);
    CHECK_EQ(rep.TiltY, 0);
    CHECK_EQ(rep.Barrel, 0U);

    /* 8. Pressure freshness timeout (>240ms) + BLE disconnect fallback */
    UkePenSetBarrel(&st, 0U);
    PutReport5(body, 4096U, 1100U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(200)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 10000U, 8000U, 0, 0, MS(205), &rep), 1);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(4096U));
    /* At 200 + 241ms = 441ms: stale BLE pressure expires -> drops to minimum tip pressure scale(1) */
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 10010U, 8000U, 0, 0, MS(441), &rep), 1);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(1U));

    /* Fresh BLE resumes, then BLE disconnect clears FIFO and drops to minimum tip pressure */
    PutReport5(body, 3000U, 1200U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(450)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 10020U, 8000U, 0, 0, MS(454), &rep), 1);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(3000U));
    CHECK_EQ(UkePenBleDisconnect(&st, MS(458), &rep), 1);
    CHECK_EQ(st.BleConnected, 0U);
    CHECK_EQ(st.BleFifoCount, 0U);
    CHECK_EQ(rep.Tip, 1U);
    CHECK_EQ(rep.Pressure, UkePenScalePressureM80p(1U));

    /* 9. P81c (Focus Pen Pro 0x5081, raw max 16383) 1:1 scaling */
    UkePenReset(&st);
    UkePenSetBlePressureMax(&st, UKE_PEN_PRESSURE_P81C_RAW_MAX);
    PutReport5(body, 8192U, 2000U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(10)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 5000U, 5000U, 0, 0, MS(14), &rep), 1);
    CHECK_EQ(rep.Pressure, 8192U);
    PutReport5(body, 16383U, 2010U);
    CHECK_EQ(UkePenBleAccept(&st, UKE_PEN_BLE_ID_PRESSURE, body, 14, MS(18)), 1);
    CHECK_EQ(UkePenHandFuse(&st, 1U, 0U, 5010U, 5000U, 0, 0, MS(22), &rep), 1);
    CHECK_EQ(rep.Pressure, 16383U);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--replay") == 0) {
        return Replay(argv[2]);
    }

    TestDescriptor();
    TestHandContactRequiresPressure();
    TestAbiV2();
    TestPressureScale();
    TestBleAccept();
    TestStrokeFusion();
    TestPanelTimeoutAndClamp();
    TestHoverAndBleDisconnect();
    TestTimeWrap();
    TestPressureEdgeSelection();
    TestReportPacking10();
    TestTiltClampAndPanelPressure();
    TestPanelSourceDefault();
    TestSequenceDedup();
    TestStaleTimeoutAndProducerMissing();
    TestFlagBitOrder();
    TestAndroidReport5FifoAndTransitions();

    printf("UKE_PEN_HOST_TEST checks=%u failures=%u\n", g_checks, g_failures);
    if (g_failures == 0) {
        printf("UKE_PEN_HOST_TEST=PASS (%u assertions)\n", g_checks);
        return 0;
    }
    printf("UKE_PEN_HOST_TEST=FAIL\n");
    return 1;
}
