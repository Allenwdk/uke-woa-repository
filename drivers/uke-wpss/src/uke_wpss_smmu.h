// SPDX-License-Identifier: MIT
#pragma once

/*
 * Xiaomi Pad 7 (SM7675 / xiaomi-uke) QSMMUv500 (0x15000000) Stage-1 LPAE Driver
 * for WCN6750 SID 0x1400 (mask 0x0001).
 *
 * Pure C11, compilable on BOTH x64 host unit tests and ARM64 KMDF (/W4 /WX).
 *
 * Verified live silicon & hyp.img EL2 rules (Spec 03 Sec.1 & Gate F2a):
 *   - NEVER hardcode cb_base_off, smr_idx, or cb_idx: read IDR0/IDR1/SMR/S2CR/CBAR
 *     dynamically at runtime (live Pad 7: num_smrg=110, num_cb=71, pagesize=4096,
 *     num_pagendxb=6 -> cb_base_off=0x00080000, first_free_smr=4, first_free_cb=5).
 *   - NEVER disturb pre-existing SMR[0..3] / 0x1C00 display handoff or in-use CBs.
 *   - STRICTLY NEVER write S2CR.TYPE=1 (Bypass): EL2 rewrites TYPE=1 into TYPE=2
 *     (FAULT). Always use S2CR.TYPE=0 (Translation) + CBAR.TYPE=1 (EL2 upgrades
 *     to TYPE=3 nested S1+S2) + CBA2R.VA64=1.
 *   - 3-level 4 KiB AArch64 LPAE Stage-1 page tables (T0SZ=28, 36-bit IOVA,
 *     TG0=0, SH0=3, ORGN0=1, IRGN0=1, EPD1=1, MAIR0=0x0000FF00):
 *       AttrIdx 0 (0x00): Device-nGnRnE -> MSI doorbell PA 0x17110040 mapped via
 *                         4 KiB page PA 0x17110000 at IOVA 0xC0000000 -> 0xC0000040.
 *       AttrIdx 1 (0xFF): Normal WBWA ISH -> contiguous DMA pool at IOVA 0xB0000000+.
 */

#include "uke_wpss_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GR1 register offsets from SMMU base (valid when PAGESIZE == 4096) */
#define UKE_SMMU_GR1_CBFRSYNRA_BASE     0x1400U
#define UKE_SMMU_GR1_CBA2R_BASE         0x1800U

/* Context Bank (CBn) register offsets (AArch64 Stage-1 when CBA2R.VA64=1) */
#define UKE_SMMU_CB_SCTLR               0x0000U
#define UKE_SMMU_CB_ACTLR               0x0004U
#define UKE_SMMU_CB_TCR2                0x0010U
#define UKE_SMMU_CB_TTBR0_LO            0x0020U
#define UKE_SMMU_CB_TTBR0_HI            0x0024U
#define UKE_SMMU_CB_TTBR1_LO            0x0028U
#define UKE_SMMU_CB_TTBR1_HI            0x002CU
#define UKE_SMMU_CB_TCR                 0x0030U
#define UKE_SMMU_CB_MAIR0               0x0038U
#define UKE_SMMU_CB_MAIR1               0x003CU
#define UKE_SMMU_CB_FSR                 0x0058U
#ifndef UKE_SMMU_CB_FSR_FAULT_MASK
#define UKE_SMMU_CB_FSR_FAULT_MASK      0xC00001FEU
#define UKE_SMMU_CB_FSR_FORMAT_MASK     0x00000600U
#endif
#define UKE_SMMU_CB_FAR_LO              0x0060U
#define UKE_SMMU_CB_FAR_HI              0x0064U
#define UKE_SMMU_CB_FSYNR0              0x0068U
#define UKE_SMMU_CB_FSYNR1              0x006CU
#define UKE_SMMU_CB_TLBIALL             0x0618U
#define UKE_SMMU_CB_TLBSYNC             0x07F0U
#define UKE_SMMU_CB_TLBSTATUS           0x07F4U

/* WCN6750 StreamID / Mask and EL2-safe GR0/GR1 register values */
#define UKE_SMMU_WCN6750_SID            0x1400U
#define UKE_SMMU_WCN6750_MASK           0x0001U
#define UKE_SMMU_WCN6750_SMR_VAL        0x80011400U /* VALID=1 | MASK=0x0001 | SID=0x1400 */

#define UKE_SMMU_CBA2R_VA64             0x00000001U
#define UKE_SMMU_CBAR_TYPE_S1           0x00010000U /* TYPE=1 -> EL2 upgrades to TYPE=3 */
#define UKE_SMMU_S2CR_TYPE_TRANS        0x00000000U /* TYPE=0 Translation (NEVER TYPE=1!) */
#define UKE_SMMU_S2CR_TYPE_FAULT        0x00020000U /* TYPE=2 Fault (teardown only) */

/*
 * Stage-1 36-bit AArch64 LPAE control register values:
 *   TCR   = T0SZ(28) | IRGN0(1<<8) | ORGN0(1<<10) | SH0(3<<12) | TG0(0<<14) | EPD1(1<<23)
 *         = 0x0080351C
 *   MAIR0 = AttrIdx0=0x00 (Device-nGnRnE) | AttrIdx1=0xFF (Normal WBWA)
 *         = 0x0000FF00
 *   SCTLR = M(1<<0) | CFRE(1<<5) | CFIE(1<<6) | CFCFG(0<<7) | HUPCF(1<<8)
 *         = 0x00000161
 */
#define UKE_SMMU_TCR_36BIT_4K           0x0080351CU
#define UKE_SMMU_TCR2_SEP_UPSTREAM      (7U << 15U)
#define UKE_SMMU_MAIR0_DEFAULT          0x0000FF00U
#define UKE_SMMU_SCTLR_M                (1U << 0)
#define UKE_SMMU_SCTLR_CFRE             (1U << 5)
#define UKE_SMMU_SCTLR_CFIE             (1U << 6)
#define UKE_SMMU_SCTLR_HUPCF            (1U << 8)
#define UKE_SMMU_SCTLR_ENABLE           (UKE_SMMU_SCTLR_M | UKE_SMMU_SCTLR_CFRE | \
                                         UKE_SMMU_SCTLR_CFIE | UKE_SMMU_SCTLR_HUPCF)
#define UKE_SMMU_TLBSTATUS_SACTIVE      (1U << 0)
#define UKE_SMMU_TLBSYNC_MAX_POLLS      100000U

/* AArch64 4 KiB LPAE 3-level (36-bit VA) geometry and descriptor bits */
#define UKE_SMMU_PAGE_SIZE              4096U
#define UKE_SMMU_PAGE_MASK              0xFFFULL
#define UKE_SMMU_PA_MASK                0x0000FFFFFFFFF000ULL
#define UKE_SMMU_VA_BITS                36U
#define UKE_SMMU_VA_LIMIT               (1ULL << UKE_SMMU_VA_BITS)
#define UKE_SMMU_L1_ENTRIES             64U         /* VA[35:30], 1 GiB each */
#define UKE_SMMU_L2_ENTRIES             512U        /* VA[29:21], 2 MiB each */
#define UKE_SMMU_L3_ENTRIES             512U        /* VA[20:12], 4 KiB each */

#define UKE_SMMU_PTE_TYPE_MASK          0x3ULL
#define UKE_SMMU_PTE_TYPE_TABLE         0x3ULL      /* L1/L2 table descriptor */
#define UKE_SMMU_PTE_TYPE_PAGE          0x3ULL      /* L3 page descriptor */
#define UKE_SMMU_PTE_ATTRIDX_SHIFT      2U
#define UKE_SMMU_PTE_AP_RW_ALL          (1ULL << 6) /* AP[2:1]=01: EL1+EL0 RW */
#define UKE_SMMU_PTE_SH_OSH             (2ULL << 8) /* Outer Shareable (Device) */
#define UKE_SMMU_PTE_SH_ISH             (3ULL << 8) /* Inner Shareable (Normal WBWA) */
#define UKE_SMMU_PTE_AF                 (1ULL << 10)/* Access Flag */
#define UKE_SMMU_PTE_PXN                (1ULL << 53)/* Privileged Execute-Never */
#define UKE_SMMU_PTE_UXN                (1ULL << 54)/* Unprivileged Execute-Never */

#define UKE_SMMU_PTE_ATTR_DEVICE        0U          /* AttrIdx=0 (0x00 Device-nGnRnE) */
#define UKE_SMMU_PTE_ATTR_NORMAL_WBWA   1U          /* AttrIdx=1 (0xFF Normal WBWA) */

/* WCN6750 Pad 7 IOVA & MSI doorbell addresses (Spec 03 Sec.1.1 & Sec.2.4) */
#define UKE_SMMU_IOVA_DMA_BASE          0xB0000000ULL
#define UKE_SMMU_IOVA_DYNAMIC_BASE      0xB0200000ULL /* Above 2 MiB CE pool guard */
#define UKE_SMMU_IOVA_DMA_END           0xC0000000ULL
#define UKE_SMMU_IOVA_MSI_PAGE          0xC0000000ULL
#define UKE_SMMU_MSI_DOORBELL_PA        0x17110040ULL
#define UKE_SMMU_MSI_DOORBELL_PAGE_PA   0x17110000ULL
#define UKE_SMMU_IOVA_MSI_DOORBELL      (UKE_SMMU_IOVA_MSI_PAGE | (UKE_SMMU_MSI_DOORBELL_PA & UKE_SMMU_PAGE_MASK))

/* Contiguous page-table pool size: 64 x 4 KiB = 256 KiB (covers CE pool + dynamic WMI chunks) */
#define UKE_SMMU_PT_POOL_DEFAULT_PAGES  64U
#define UKE_SMMU_PT_POOL_DEFAULT_BYTES  (UKE_SMMU_PT_POOL_DEFAULT_PAGES * UKE_SMMU_PAGE_SIZE)

/* Full SMMU ACPI resource window length in rev47 (1 MiB covers CBs @ +0x80000) */
#define UKE_WPSS_SMMU_FULL_SPAN         0x00100000U

/* Status codes */
#define UKE_SMMU_OK                     0U
#define UKE_SMMU_ERR_INVALID_ARG        1U
#define UKE_SMMU_ERR_INVALID_IDR        2U
#define UKE_SMMU_ERR_UNSUPPORTED_PGSZ   3U
#define UKE_SMMU_ERR_NO_FREE_SMR        4U
#define UKE_SMMU_ERR_NO_FREE_CB         5U
#define UKE_SMMU_ERR_CB_OUT_OF_WINDOW   6U
#define UKE_SMMU_ERR_PT_OOM             7U
#define UKE_SMMU_ERR_UNALIGNED          8U
#define UKE_SMMU_ERR_IOVA_RANGE         9U
#define UKE_SMMU_ERR_NOT_MAPPED         10U
#define UKE_SMMU_ERR_TLB_TIMEOUT        11U
#define UKE_SMMU_ERR_BAD_PA             12U
#define UKE_SMMU_ERR_RELEASE            13U

typedef struct _UKE_SMMU_PT_POOL {
    UINT8  *PoolVa;
    UINT64  PoolPa;
    UINT32  TotalPages;
    UINT32  UsedPages;
    UINT64 *L1Va;
    UINT64  L1Pa;
    UINT32  MappedPages;
    UINT32  Reserved0;
} UKE_SMMU_PT_POOL;

typedef struct _UKE_SMMU_FAULT_INFO {
    UINT32 Fsr;
    UINT32 Fsynr0;
    UINT32 Fsynr1;
    UINT32 Reserved0;
    UINT64 Far;
} UKE_SMMU_FAULT_INFO;

typedef struct _UKE_SMMU_STATE {
    volatile UINT8 *GrVa;
    UINT32          GrSpan;
    UINT32          Reserved0;
    volatile UINT8 *CbVa;
    UINT32          CbSpan;
    UINT32          SmmuWindowLength;
    UINT64          SmmuPhysBase;

    /* Live IDR/CR0 snapshots */
    UINT32          Cr0;
    UINT32          Idr0;
    UINT32          Idr1;
    UINT32          Idr2;
    UINT32          Idr7;
    UINT32          NumSmrg;
    UINT32          NumCb;
    UINT32          PageSizeBytes;
    UINT32          NumPageNdxb;
    UINT32          Oas;
    UINT32          ValidSmrCount;
    UINT32          NonZeroCbarCount;
    UINT32          DisplayHandoffFound;
    UINT32          DisplayHandoffSmrIdx;
    UINT64          CbBaseOffset;

    /* Dynamically allocated SMR & CB (NEVER hardcoded!) */
    UINT32          SmrIdx;
    UINT32          CbIdx;
    UINT64          CbPhysAddr;

    /* Programmed register values / readbacks */
    UINT32          ProgrammedSmr;
    UINT32          ProgrammedS2cr;
    UINT32          ProgrammedCbar;
    UINT32          ProgrammedCba2r;
    UINT32          ProgrammedTcr;
    UINT32          ProgrammedTcr2;
    UINT32          ProgrammedMair0;
    UINT32          ProgrammedSctlr;
    UINT32          ReadbackSmr;
    UINT32          ReadbackS2cr;
    UINT32          ReadbackCbar;
    UINT32          ReadbackCba2r;
    UINT32          ReadbackSctlr;
    UINT32          TlbSyncTimedOut;
    UINT64          ProgrammedTtbr0;

    /* Mapped IOVA/PA summary */
    UINT64          MsiDoorbellPa;
    UINT64          MsiDoorbellIova;
    UINT64          DmaPoolPa;
    UINT64          DmaPoolIova;
    UINT32          DmaPoolSize;
    UINT32          Initialized;

    void           *ArbSession; /* Kernel-mode PUKE_ARB_CLIENT_SESSION */
    UINT32          ArbHandle;  /* Kernel-mode UKE_ARB_SMMU_HANDLE */
    UINT32          ArbReserved;

    UKE_SMMU_PT_POOL PtPool;
} UKE_SMMU_STATE;

/* Pure-C 3-level 4 KiB AArch64 LPAE page-table builder & software walker */
UINT32 UkeSmmuPtInit(
    UKE_SMMU_PT_POOL *pool,
    UINT8 *poolVa,
    UINT64 poolPa,
    UINT32 poolBytes
);

UINT64 UkeSmmuMakeL3PageDesc(UINT64 pagePa, UINT32 attrType);

UINT32 UkeSmmuPtMapPage(
    UKE_SMMU_PT_POOL *pool,
    UINT64 iova,
    UINT64 pa,
    UINT32 attrType
);

UINT32 UkeSmmuPtMapRange(
    UKE_SMMU_PT_POOL *pool,
    UINT64 iovaBase,
    UINT64 paBase,
    UINT32 sizeBytes,
    UINT32 attrType
);

UINT32 UkeSmmuPtWalk(
    const UKE_SMMU_PT_POOL *pool,
    UINT64 iova,
    UINT64 *outPa,
    UINT64 *outL3Desc
);

/* Step 1 (100% RO): discover live IDR0/1/2/7, CbBaseOffset, first free SMR & CB */
UINT32 UkeSmmuDiscover(
    volatile UINT8 *grVa,
    UINT32 grSpan,
    UINT64 smmuPhysBase,
    UINT32 smmuWindowLength,
    UKE_SMMU_STATE *state
);

/* Step 2 (RW): build 3-level LPAE page tables and program GR0/GR1/CB[CbIdx] */
UINT32 UkeSmmuProgram(
    UKE_SMMU_STATE *state,
    volatile UINT8 *cbVa,
    UINT32 cbSpan,
    UINT8 *ptPoolVa,
    UINT64 ptPoolPa,
    UINT32 ptPoolBytes,
    UINT64 dmaPoolPa,
    UINT32 dmaPoolSize,
    UINT64 msiDoorbellPa
);

/* Dynamically map a 4 KiB-aligned host DMA region into [0xB0200000..0xC0000000) and invalidate TLB */
UINT32 UkeSmmuMapDynamicRegion(
    UKE_SMMU_STATE *state,
    UINT64 iovaBase,
    UINT64 paBase,
    UINT32 sizeBytes,
    UINT32 attrType
);

/* Read / clear fault status registers on our allocated CB */
UINT32 UkeSmmuReadFsr(
    const UKE_SMMU_STATE *state,
    UKE_SMMU_FAULT_INFO *outFault
);

void UkeSmmuClearFsr(
    const UKE_SMMU_STATE *state,
    UINT32 fsrMask
);

/* Clean teardown clearing ONLY our allocated SMR/S2CR/CB (never touching others) */
UINT32 UkeSmmuTeardown(UKE_SMMU_STATE *state);

#ifdef __cplusplus
}
#endif
