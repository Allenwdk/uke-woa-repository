// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "uke_epss_hw.h"

static size_t ToUtf16(const char *ascii, uint16_t *buf, size_t cap)
{
    size_t i = 0U;
    while (ascii[i] != '\0' && i + 1U < cap) {
        buf[i] = (uint16_t)(uint8_t)ascii[i];
        ++i;
    }
    buf[i] = 0U;
    return i;
}

static void TestCpuDomainMapping(void)
{
    uint32_t i;
    for (i = 0U; i <= 2U; ++i) {
        assert(UkeEpssDomainForCpu(i) == 0U);
    }
    for (i = 3U; i <= 6U; ++i) {
        assert(UkeEpssDomainForCpu(i) == 1U);
    }
    assert(UkeEpssDomainForCpu(7U) == 2U);
    assert(UkeEpssDomainForCpu(8U) == UINT32_MAX);
    assert(UkeEpssDomainForCpu(99U) == UINT32_MAX);

    assert(UkeEpssPhysBaseForDomain(0U) == UKE_EPSS_BASE_DOMAIN0);
    assert(UkeEpssPhysBaseForDomain(1U) == UKE_EPSS_BASE_DOMAIN1);
    assert(UkeEpssPhysBaseForDomain(2U) == UKE_EPSS_BASE_DOMAIN2);
    assert(UkeEpssPhysBaseForDomain(3U) == 0ULL);

    assert(UkeEpssMemberCountForDomain(0U) == 3U);
    assert(UkeEpssMemberCountForDomain(1U) == 4U);
    assert(UkeEpssMemberCountForDomain(2U) == 1U);
    assert(UkeEpssMemberCountForDomain(3U) == 0U);
}

static void TestDeviceIdParsing(void)
{
    uint16_t buf[128];
    size_t len;
    uint32_t cpu = UINT32_MAX;
    uint32_t i;

    for (i = 0U; i < 8U; ++i) {
        char s[128];
        snprintf(s, sizeof(s), "\\_SB.CPU%u", i);
        len = ToUtf16(s, buf, 128U);
        assert(UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));
        assert(cpu == i);

        snprintf(s, sizeof(s), "ACPI\\QUALCOMM_-_ARMV8_(64-BIT)_FAMILY_8_MODEL_D80_REVISION___1\\%u", i);
        len = ToUtf16(s, buf, 128U);
        assert(UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));
        assert(cpu == i);
    }

    /* Case insensitivity + trailing NUL handling */
    len = ToUtf16("\\_sb.cpu7", buf, 128U);
    assert(UkeEpssParseDeviceIdCpuIndex(buf, len + 1U, &cpu) && cpu == 7U);

    /* Negative cases */
    len = ToUtf16("\\_SB.CPU8", buf, 128U);
    assert(!UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));

    len = ToUtf16("\\_SB.CPU01", buf, 128U);
    assert(!UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));

    len = ToUtf16("\\_SB.USB0", buf, 128U);
    assert(!UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));

    len = ToUtf16("ACPI\\UKEU0001\\0", buf, 128U);
    assert(!UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));

    len = ToUtf16("ACPI\\QUALCOMM_-_ARMV8_MODEL\\9", buf, 128U);
    assert(!UkeEpssParseDeviceIdCpuIndex(buf, len, &cpu));

    assert(!UkeEpssParseDeviceIdCpuIndex(buf, 0U, &cpu));
    assert(!UkeEpssParseDeviceIdCpuIndex(NULL, 5U, &cpu));
}

static void TestRawLutDecodingAndOrdering(void)
{
    /* Realistic Silver/Gold/Prime raw EPSS LUT entries (L-val + core_count metadata bits) */
    uint32_t rawD0[40];
    uint32_t rawD1[40];
    uint32_t rawD2[40];
    const uint32_t lD0[13] = { 19U, 26U, 32U, 39U, 46U, 52U, 59U, 65U, 72U, 78U, 85U, 91U, 99U };
    const uint32_t lD1[17] = { 25U, 32U, 39U, 46U, 53U, 60U, 67U, 74U, 81U, 88U, 94U, 101U, 108U, 115U, 122U, 129U, 136U };
    const uint32_t lD2[15] = { 25U, 34U, 42U, 51U, 60U, 68U, 77U, 86U, 94U, 103U, 112U, 120U, 129U, 138U, 146U };
    UKE_EPSS_DOMAIN_TABLE tbl;
    uint32_t i;

    memset(rawD0, 0, sizeof(rawD0));
    memset(rawD1, 0, sizeof(rawD1));
    memset(rawD2, 0, sizeof(rawD2));

    for (i = 0U; i < 13U; ++i) {
        rawD0[i] = lD0[i] | (3U << 16);
    }
    /* Duplicate terminal entry sentinel like SM8635/SM7675 EPSS */
    rawD0[13] = rawD0[12];
    rawD0[14] = rawD0[12];

    UkeEpssInitDomainFromRawLut(0U, rawD0, 40U, &tbl);
    assert(tbl.Source == UKE_EPSS_LUT_SOURCE_HW);
    assert(tbl.StateCount == 13U);
    assert(tbl.MaxValidLutIndex == 12U);
    assert(tbl.HighestFreqMhz == 1901U);
    assert(tbl.NominalFreqMhz == 1901U);
    assert(tbl.LowestFreqMhz == 365U);
    assert(tbl.LowestNonlinearFreqMhz == 749U);
    assert(tbl.States[0].EpssIndex == 12U);
    assert(tbl.States[12].EpssIndex == 0U);
    for (i = 1U; i < tbl.StateCount; ++i) {
        assert(tbl.States[i].FreqMhz < tbl.States[i - 1U].FreqMhz);
    }
    assert(UkeEpssFreqForRawPerfReg(&tbl, 0U) == 365U);
    assert(UkeEpssFreqForRawPerfReg(&tbl, 12U) == 1901U);
    assert(UkeEpssFreqForRawPerfReg(&tbl, 0x10C0000CU) == 1901U);
    assert(UkeEpssFreqForRawPerfReg(&tbl, 50U) == 1901U);

    for (i = 0U; i < 17U; ++i) {
        rawD1[i] = lD1[i] | (4U << 16);
    }
    UkeEpssInitDomainFromRawLut(1U, rawD1, 40U, &tbl);
    assert(tbl.Source == UKE_EPSS_LUT_SOURCE_HW);
    assert(tbl.StateCount == 17U);
    assert(tbl.HighestFreqMhz == 2611U);
    assert(tbl.LowestFreqMhz == 480U);

    for (i = 0U; i < 15U; ++i) {
        rawD2[i] = lD2[i] | (1U << 16);
    }
    UkeEpssInitDomainFromRawLut(2U, rawD2, 40U, &tbl);
    assert(tbl.Source == UKE_EPSS_LUT_SOURCE_HW);
    assert(tbl.StateCount == 15U);
    assert(tbl.HighestFreqMhz == 2803U);
    assert(tbl.LowestFreqMhz == 480U);

    /* Deduplicated entry test (identical L-vals in adjacent slots keep real EpssIndex) */
    memset(rawD0, 0, sizeof(rawD0));
    rawD0[0] = 19U; /* 365 MHz, idx 0 */
    rawD0[1] = 26U | (1U << 16); /* 499 MHz */
    rawD0[2] = 26U | (2U << 16); /* 499 MHz, different metadata bits -> deduped to idx 2 */
    rawD0[3] = 52U | (3U << 16); /* 998 MHz, idx 3 */
    UkeEpssInitDomainFromRawLut(0U, rawD0, 40U, &tbl);
    assert(tbl.Source == UKE_EPSS_LUT_SOURCE_HW);
    assert(tbl.StateCount == 3U);
    assert(tbl.MaxValidLutIndex == 3U);
    assert(tbl.States[0].FreqMhz == 998U && tbl.States[0].EpssIndex == 3U);
    assert(tbl.States[1].FreqMhz == 499U && tbl.States[1].EpssIndex == 2U);
    assert(tbl.States[2].FreqMhz == 365U && tbl.States[2].EpssIndex == 0U);

    /* Fallback safety test when raw LUT is empty/zeros */
    memset(rawD0, 0, sizeof(rawD0));
    UkeEpssInitDomainFromRawLut(0U, rawD0, 40U, &tbl);
    assert(tbl.Source == UKE_EPSS_LUT_SOURCE_FALLBACK);
    assert(tbl.StateCount == 13U);
    assert(tbl.HighestFreqMhz == 1901U);
    assert(tbl.LowestFreqMhz == 365U);
}

static void TestPerfSelectionAndClamping(void)
{
    uint32_t rawD0[40];
    const uint32_t lD0[13] = { 19U, 26U, 32U, 39U, 46U, 52U, 59U, 65U, 72U, 78U, 85U, 91U, 99U };
    UKE_EPSS_DOMAIN_TABLE tbl;
    uint32_t epssIdx = 0U;
    uint32_t freqMhz = 0U;
    uint32_t i;

    memset(rawD0, 0, sizeof(rawD0));
    for (i = 0U; i < 13U; ++i) {
        rawD0[i] = lD0[i];
    }
    UkeEpssInitDomainFromRawLut(0U, rawD0, 40U, &tbl);

    /* Discrete state selection: index 0 is highest (1901 MHz, EPSS 12), index 12 is lowest (365 MHz, EPSS 0) */
    assert(UkeEpssSelectDiscreteState(&tbl, 0U, 12U, 0U, &epssIdx, &freqMhz));
    assert(epssIdx == 12U && freqMhz == 1901U);

    assert(UkeEpssSelectDiscreteState(&tbl, 0U, 12U, 12U, &epssIdx, &freqMhz));
    assert(epssIdx == 0U && freqMhz == 365U);

    /* Clamping with thermal cap (minState=3 -> highest allowed is States[3]) */
    assert(UkeEpssSelectDiscreteState(&tbl, 3U, 10U, 0U, &epssIdx, &freqMhz));
    assert(epssIdx == tbl.States[3].EpssIndex && freqMhz == tbl.States[3].FreqMhz);

    /* Clamping lower bound (desired=12 capped to maxState=10) */
    assert(UkeEpssSelectDiscreteState(&tbl, 3U, 10U, 12U, &epssIdx, &freqMhz));
    assert(epssIdx == tbl.States[10].EpssIndex && freqMhz == tbl.States[10].FreqMhz);

    /* Autonomous 0xFF picks minState */
    assert(UkeEpssSelectDiscreteState(&tbl, 2U, 8U, 0xFFU, &epssIdx, &freqMhz));
    assert(epssIdx == tbl.States[2].EpssIndex && freqMhz == tbl.States[2].FreqMhz);

    /* Continuous PERF_SET selection */
    assert(UkeEpssSelectPerformance(&tbl, 365U, 1901U, 365U, &epssIdx, &freqMhz));
    assert(epssIdx == 0U && freqMhz == 365U);

    assert(UkeEpssSelectPerformance(&tbl, 365U, 1901U, 1000U, &epssIdx, &freqMhz));
    assert(epssIdx == 6U && freqMhz == 1133U); /* 59 * 19.2 = 1133 */

    assert(UkeEpssSelectPerformance(&tbl, 365U, 1200U, 1901U, &epssIdx, &freqMhz));
    assert(freqMhz == 1248U || freqMhz <= 1901U);
    assert(freqMhz == 1248U); /* lowest state >= 1200 MHz */

    assert(UkeEpssSelectPerformance(&tbl, 365U, 1901U, 2500U, &epssIdx, &freqMhz));
    assert(epssIdx == 12U && freqMhz == 1901U);
}

int main(void)
{
    TestCpuDomainMapping();
    TestDeviceIdParsing();
    TestRawLutDecodingAndOrdering();
    TestPerfSelectionAndClamping();
    printf("uke_ppm_pep_host_test: ALL TESTS PASSED\n");
    return 0;
}
