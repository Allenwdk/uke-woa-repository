// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
typedef UINT64 uke_u64;
typedef INT32  uke_i32;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
typedef int32_t  uke_i32;
#endif

/*
 * Qualcomm SM7675 TSENS v2 hardware definitions (verified from uke-cliffs7-board.dts,
 * Pad 7 qcom_tsens.ko tsens_v2_regfields, and hyp.img Stage-2 access table).
 * SROT pages (0x0C222000..0x0C224000) are Stage-2 READ-ONLY (flag 0x4);
 * TM pages (0x0C228000..0x0C22A000) are read-only consumed by this driver.
 */
#define UKE_TSENS_CTRL_COUNT            3U
#define UKE_TSENS_TOTAL_SENSORS         35U
#define UKE_TSENS_MMIO_SPAN             0x1000U

#define UKE_TSENS0_TM_PHYS              0x0C228000ULL
#define UKE_TSENS0_SROT_PHYS            0x0C222000ULL
#define UKE_TSENS0_SENSORS              14U

#define UKE_TSENS1_TM_PHYS              0x0C229000ULL
#define UKE_TSENS1_SROT_PHYS            0x0C223000ULL
#define UKE_TSENS1_SENSORS              16U

#define UKE_TSENS2_TM_PHYS              0x0C22A000ULL
#define UKE_TSENS2_SROT_PHYS            0x0C224000ULL
#define UKE_TSENS2_SENSORS              5U

/* SROT register offsets (verified from qcom_tsens.ko tsens_v2_regfields) */
#define UKE_TSENS_SROT_HW_VER_REG       0x0000U
#define UKE_TSENS_SROT_CTRL_REG         0x0004U
#define UKE_TSENS_CTRL_TSENS_EN_BIT     (1U << 0)

/* TM sensor status offsets: 0x0A0 + 4 * sensor_idx (max 16 per controller -> 0x0DC) */
#define UKE_TSENS_TM_SN_STATUS_BASE     0x00A0U
#define UKE_TSENS_TM_SN_STATUS_STRIDE   0x0004U
#define UKE_TSENS_SN_VALID_BIT          (1U << 21)
#define UKE_TSENS_SN_TEMP_MASK          0x0FFFU

#define UKE_TSENS_TEMP_MIN_MILLIC       (-60000)
#define UKE_TSENS_TEMP_MAX_MILLIC       160000

typedef struct _UKE_TSENS_CTRL_SPEC {
    uke_u64 TmPhysBase;
    uke_u64 SrotPhysBase;
    uke_u32 SensorCount;
    uke_u32 GlobalOffset;
} UKE_TSENS_CTRL_SPEC;

typedef struct _UKE_TSENS_SUMMARY {
    uke_u32 ValidCount;
    uke_i32 MaxTempMilliC;
    uke_i32 CpuMaxMilliC;
    uke_i32 GpuMaxMilliC;
    uke_i32 DdrTempMilliC;
} UKE_TSENS_SUMMARY;

typedef struct _UKE_TSENS_SNAPSHOT {
    uke_u32 ValidCount;
    uke_u32 ValidMaskLo;
    uke_u32 ValidMaskHi;
    uke_i32 MaxTempMilliC;
    uke_i32 CpuMaxMilliC;
    uke_i32 GpuMaxMilliC;
    uke_i32 DdrTempMilliC;
    uke_i32 TempsMilliC[UKE_TSENS_TOTAL_SENSORS];
} UKE_TSENS_SNAPSHOT;

extern const UKE_TSENS_CTRL_SPEC g_UkeTsensSpecs[UKE_TSENS_CTRL_COUNT];

int UkeTsensDecodeSensor(uke_u32 rawStatus, uke_i32 *outMilliC);
uke_u32 UkeTsensMilliCToDeciKelvin(uke_i32 milliC);
void UkeTsensSummarize(
    const uke_i32 temps[UKE_TSENS_TOTAL_SENSORS],
    uke_u64 validMask,
    UKE_TSENS_SUMMARY *outSummary
);
