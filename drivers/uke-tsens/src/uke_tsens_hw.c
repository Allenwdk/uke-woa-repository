// SPDX-License-Identifier: MIT
#include "uke_tsens_hw.h"

const UKE_TSENS_CTRL_SPEC g_UkeTsensSpecs[UKE_TSENS_CTRL_COUNT] = {
    { UKE_TSENS0_TM_PHYS, UKE_TSENS0_SROT_PHYS, UKE_TSENS0_SENSORS, 0U },
    { UKE_TSENS1_TM_PHYS, UKE_TSENS1_SROT_PHYS, UKE_TSENS1_SENSORS, 14U },
    { UKE_TSENS2_TM_PHYS, UKE_TSENS2_SROT_PHYS, UKE_TSENS2_SENSORS, 30U }
};

int UkeTsensDecodeSensor(uke_u32 rawStatus, uke_i32 *outMilliC)
{
    uke_u32 raw12;
    uke_i32 signedDeciC;
    uke_i32 milliC;

    if (outMilliC == 0 || rawStatus == 0xFFFFFFFFU) {
        return 0;
    }
    if ((rawStatus & UKE_TSENS_SN_VALID_BIT) == 0U) {
        return 0;
    }

    raw12 = rawStatus & UKE_TSENS_SN_TEMP_MASK;
    if ((raw12 & 0x0800U) != 0U) {
        signedDeciC = (uke_i32)(raw12 | 0xFFFFF000U);
    } else {
        signedDeciC = (uke_i32)raw12;
    }

    milliC = signedDeciC * 100;
    if (milliC < UKE_TSENS_TEMP_MIN_MILLIC || milliC > UKE_TSENS_TEMP_MAX_MILLIC) {
        return 0;
    }

    *outMilliC = milliC;
    return 1;
}

uke_u32 UkeTsensMilliCToDeciKelvin(uke_i32 milliC)
{
    uke_i32 dk = (milliC / 100) + 2732;
    if (dk < 2000) {
        dk = 2000;
    } else if (dk > 4732) {
        dk = 4732;
    }
    return (uke_u32)dk;
}

static int UkeTsensIsCpuChannel(uke_u32 ch)
{
    /* cpuss-0..1, cpu-1-*, cpu-2-*, cpu-0-* per DTS limits-stat sensor map */
    return ((ch >= 1U && ch <= 13U) || (ch >= 15U && ch <= 17U)) ? 1 : 0;
}

static int UkeTsensIsGpuChannel(uke_u32 ch)
{
    /* gpuss-0..3 per DTS limits-stat sensor map */
    return (ch >= 22U && ch <= 25U) ? 1 : 0;
}

void UkeTsensSummarize(
    const uke_i32 temps[UKE_TSENS_TOTAL_SENSORS],
    uke_u64 validMask,
    UKE_TSENS_SUMMARY *outSummary
)
{
    uke_u32 i;
    int hasMax = 0;
    int hasCpu = 0;
    int hasGpu = 0;

    if (outSummary == 0 || temps == 0) {
        return;
    }

    outSummary->ValidCount = 0U;
    outSummary->MaxTempMilliC = 0;
    outSummary->CpuMaxMilliC = 0;
    outSummary->GpuMaxMilliC = 0;
    outSummary->DdrTempMilliC = 0;

    for (i = 0U; i < UKE_TSENS_TOTAL_SENSORS; ++i) {
        uke_i32 t;
        if ((validMask & (1ULL << i)) == 0ULL) {
            continue;
        }
        t = temps[i];
        outSummary->ValidCount++;

        if (!hasMax || t > outSummary->MaxTempMilliC) {
            outSummary->MaxTempMilliC = t;
            hasMax = 1;
        }
        if (UkeTsensIsCpuChannel(i) && (!hasCpu || t > outSummary->CpuMaxMilliC)) {
            outSummary->CpuMaxMilliC = t;
            hasCpu = 1;
        }
        if (UkeTsensIsGpuChannel(i) && (!hasGpu || t > outSummary->GpuMaxMilliC)) {
            outSummary->GpuMaxMilliC = t;
            hasGpu = 1;
        }
        if (i == 27U) {
            outSummary->DdrTempMilliC = t;
        }
    }
}
