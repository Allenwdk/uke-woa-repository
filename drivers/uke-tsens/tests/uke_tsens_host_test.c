// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uke_tsens_hw.h"

static int g_Asserts = 0;

#define ASSERT_TRUE(cond)                                                       \
    do {                                                                        \
        g_Asserts++;                                                            \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define ASSERT_EQ_I32(a, b)                                                     \
    do {                                                                        \
        uke_i32 va_ = (uke_i32)(a);                                             \
        uke_i32 vb_ = (uke_i32)(b);                                             \
        g_Asserts++;                                                            \
        if (va_ != vb_) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %d != %d\n", __FILE__, __LINE__, va_, vb_); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define ASSERT_EQ_U32(a, b)                                                     \
    do {                                                                        \
        uke_u32 va_ = (uke_u32)(a);                                             \
        uke_u32 vb_ = (uke_u32)(b);                                             \
        g_Asserts++;                                                            \
        if (va_ != vb_) {                                                       \
            fprintf(stderr, "FAIL %s:%d: 0x%X != 0x%X\n", __FILE__, __LINE__, va_, vb_); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

int main(void)
{
    uke_i32 temp = 0;
    uke_i32 temps[UKE_TSENS_TOTAL_SENSORS];
    UKE_TSENS_SUMMARY sum;
    uke_u64 validMask = 0ULL;
    uke_u32 i;

    /* Controller physical spec table matches SM7675 DTS */
    ASSERT_EQ_U32(g_UkeTsensSpecs[0].TmPhysBase, 0x0C228000U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[0].SrotPhysBase, 0x0C222000U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[0].SensorCount, 14U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[0].GlobalOffset, 0U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[1].SensorCount, 16U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[1].GlobalOffset, 14U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[2].SensorCount, 5U);
    ASSERT_EQ_U32(g_UkeTsensSpecs[2].GlobalOffset, 30U);

    /* Valid bit + 12-bit signed deci-Celsius decoding */
    ASSERT_EQ_U32(UkeTsensDecodeSensor(0x0000010DU, &temp), 0U); /* VALID bit 21 clear */
    ASSERT_EQ_U32(UkeTsensDecodeSensor(0xFFFFFFFFU, &temp), 0U);
    ASSERT_EQ_U32(UkeTsensDecodeSensor(UKE_TSENS_SN_VALID_BIT | 0x10DU, &temp), 1U);
    ASSERT_EQ_I32(temp, 26900); /* 26.9 C */
    ASSERT_EQ_U32(UkeTsensDecodeSensor(UKE_TSENS_SN_VALID_BIT | 0x000U, &temp), 1U);
    ASSERT_EQ_I32(temp, 0);
    ASSERT_EQ_U32(UkeTsensDecodeSensor(UKE_TSENS_SN_VALID_BIT | 0xFD8U, &temp), 1U); /* -40 * 100 = -4.0 C */
    ASSERT_EQ_I32(temp, -4000);
    ASSERT_EQ_U32(UkeTsensDecodeSensor(UKE_TSENS_SN_VALID_BIT | 0x7FFU, &temp), 0U); /* 204.7 C out of bounds */

    /* Kelvin conversion */
    ASSERT_EQ_U32(UkeTsensMilliCToDeciKelvin(27300), 3005U);
    ASSERT_EQ_U32(UkeTsensMilliCToDeciKelvin(0), 2732U);
    ASSERT_EQ_U32(UkeTsensMilliCToDeciKelvin(-10000), 2632U);

    /* Multi-controller summary */
    memset(temps, 0, sizeof(temps));
    for (i = 0U; i < UKE_TSENS_TOTAL_SENSORS; ++i) {
        temps[i] = 26000;
        validMask |= (1ULL << i);
    }
    temps[2] = 38500;  /* CPU */
    temps[23] = 34200; /* GPU */
    temps[27] = 29100; /* DDR */
    temps[30] = 39900; /* AOSS2 max */
    validMask &= ~(1ULL << 18); /* simulate 1 disabled sensor */

    UkeTsensSummarize(temps, validMask, &sum);
    ASSERT_EQ_U32(sum.ValidCount, 34U);
    ASSERT_EQ_I32(sum.MaxTempMilliC, 39900);
    ASSERT_EQ_I32(sum.CpuMaxMilliC, 38500);
    ASSERT_EQ_I32(sum.GpuMaxMilliC, 34200);
    ASSERT_EQ_I32(sum.DdrTempMilliC, 29100);

    printf("UKE_TSENS_HOST_TEST=PASS (%d assertions passed)\n", g_Asserts);
    return 0;
}
