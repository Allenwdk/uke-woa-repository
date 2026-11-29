// SPDX-License-Identifier: MIT
#pragma once

#include "uke_wpss_ioctl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Hardware constants backed by Xiaomi Pad 7 (SM7675 / xiaomi-uke) Specs 01/02/03:
 *   - Spec 01: CmdDb 0x81C60000 (0x20000), APPS RSC drv-2 0x17A20000 (0x10000, v3.0),
 *              AOSS QMP 0x0C300000 (0x1000), WPSS PIL RAM 0x9BB00000 (0x01900000)
 *   - Spec 02: IPCC 0x00406000 (0x1000, GSI 0x105), SMEM 0x81D00000 (0x200000),
 *              TCSR HW Spinlock 3 0x01F43000 (0x1000),
 *              SMP2P 0x268 outbound APPS->WPSS ("master-kernel") &
 *              0x269 inbound WPSS->APPS ("slave-kernel")
 *   - Spec 03: apps-smmu 0x15000000 (0x80000; Gate F2a RO maps ONLY 0x2000 GR0+GR1),
 *              display handoff SID 0x1C00, WLAN MSA RAM 0xA6400000 (0x00C00000)
 */

/* Res[0]: IPCC MPROC APPS slice (read-only IPCC_REG_VERSION) */
#define UKE_WPSS_IPCC_PHYS_BASE         0x00406000ULL
#define UKE_WPSS_IPCC_SPAN              0x00001000U
#define UKE_IPCC_REG_VERSION            0x0000U

/* Res[1]: SMEM 2 MiB region */
#define UKE_WPSS_SMEM_PHYS_BASE         0x81D00000ULL
#define UKE_WPSS_SMEM_SPAN              0x00200000U
#define UKE_SMEM_TOC_OFFSET             0x001FF000U
#define UKE_SMEM_TOC_SIZE               0x00001000U
#define UKE_SMEM_TOC_HDR_SIZE           32U
#define UKE_SMEM_TOC_ENTRY_SIZE         48U
#define UKE_SMEM_TOC_MAX_ENTRIES        84U
#define UKE_SMEM_PART_HDR_SIZE          32U
#define UKE_SMEM_PRIV_ENTRY_SIZE        16U
#define UKE_SMEM_MAX_CACHELINE          4096U

#define UKE_SMEM_TOC_MAGIC              0x434F5424U /* "$TOC" */
#define UKE_SMEM_TOC_VERSION            1U
#define UKE_SMEM_PART_MAGIC             0x54525024U /* "$PRT" */
#define UKE_SMEM_ENTRY_CANARY           0xA5A5U

#define UKE_SMEM_HOST_APPS              0U
#define UKE_SMEM_HOST_WPSS              13U         /* 0x0D */
#define UKE_SMEM_HOST_GLOBAL            0xFFFEU

/* WPSS SMEM items of interest (Spec 02 Sec.2.3 & Sec.2.4) */
#define UKE_SMEM_ITEM_GLINK_DESC        0x01DEU     /* 478: GLINK native xprt descriptor */
#define UKE_SMEM_ITEM_GLINK_FIFO        0x01DFU     /* 479: GLINK native xprt FIFO 0 */
#define UKE_SMEM_ITEM_SMP2P_OUT         0x0268U     /* 616: outbound APPS -> WPSS SMP2P ("master-kernel") */
#define UKE_SMEM_ITEM_SMP2P_IN          0x0269U     /* 617: inbound  WPSS -> APPS SMP2P ("slave-kernel") */

/* Res[2]: AOP CmdDb 128 KiB shared memory (Spec 01 Sec.1.1) */
#define UKE_WPSS_CMDDB_PHYS_BASE        0x81C60000ULL
#define UKE_WPSS_CMDDB_SPAN             0x00020000U
#define UKE_CMDDB_MAGIC                 0x0C0330DBU
#define UKE_CMDDB_VERSION               1U
#define UKE_CMDDB_MAX_SLAVES            8U
#define UKE_CMDDB_HDR_SIZE              0x0090U     /* 144 bytes */
#define UKE_CMDDB_RSC_HDR_OFFSET        0x0008U
#define UKE_CMDDB_RSC_HDR_SIZE          0x0010U     /* 16 bytes */
#define UKE_CMDDB_ENTRY_HDR_SIZE        0x0018U     /* 24 bytes */
#define UKE_CMDDB_OFF_VERSION           0x0000U
#define UKE_CMDDB_OFF_MAGIC             0x0004U
#define UKE_CMDDB_OFF_CHECKSUM          0x0088U
#define UKE_CMDDB_OFF_STANDALONE        0x008CU

/* Res[3]: APPS RSC drv-2 64 KiB MMIO (Spec 01 Sec.1.2, RSC v3.0) */
#define UKE_WPSS_RSC_PHYS_BASE          0x17A20000ULL
#define UKE_WPSS_RSC_SPAN               0x00010000U
#define UKE_WPSS_RSC_RO_MAP_SPAN        0x00002000U /* covers +0x0000..+0x1FFF (incl. TCS 3 & 4) */
#define UKE_RSC_REG_DRV_ID              0x0000U
#define UKE_RSC_REG_SOLVER_CONFIG       0x0004U
#define UKE_RSC_REG_PRNT_CHLD_CONFIG    0x000CU
#define UKE_RSC_TCS_BASE_OFFSET         0x0D00U
#define UKE_RSC_TCS_STRIDE              0x02A0U
#define UKE_RSC_REG_IRQ_ENABLE          0x0D00U
#define UKE_RSC_REG_IRQ_STATUS          0x0D04U
#define UKE_RSC_V3_TCS_WAIT_FOR_CMPL    0x0020U
#define UKE_RSC_V3_TCS_CONTROL          0x0024U
#define UKE_RSC_V3_TCS_STATUS           0x0028U
#define UKE_RSC_V3_TCS_CMD_ENABLE       0x002CU
#define UKE_RSC_V2_TCS_WAIT_FOR_CMPL    0x0010U
#define UKE_RSC_V2_TCS_CONTROL          0x0014U
#define UKE_RSC_V2_TCS_STATUS           0x0018U
#define UKE_RSC_V2_TCS_CMD_ENABLE       0x001CU

/* Res[4]: AOSS QMP mailbox SRAM (Spec 01 Sec.1.4) */
#define UKE_WPSS_QMP_PHYS_BASE          0x0C300000ULL
#define UKE_WPSS_QMP_SPAN               0x00001000U
#define UKE_QMP_DESC_MAGIC              0x4D41494CU /* "MAIL" */
#define UKE_QMP_DESC_VERSION            1U
#define UKE_QMP_REG_MAGIC               0x0000U
#define UKE_QMP_REG_VERSION             0x0004U
#define UKE_QMP_REG_FEATURES            0x0008U
#define UKE_QMP_REG_UCORE_LINK_STATE    0x000CU
#define UKE_QMP_REG_MCORE_LINK_STATE    0x0010U
#define UKE_QMP_REG_UCORE_CH_STATE      0x0014U
#define UKE_QMP_REG_MCORE_CH_STATE      0x0018U
#define UKE_QMP_REG_MCORE_LINK_ACK      0x0024U
#define UKE_QMP_REG_UCORE_LINK_ACK      0x0028U
#define UKE_QMP_REG_MCORE_CH_ACK        0x002CU
#define UKE_QMP_REG_UCORE_CH_ACK        0x0030U
#define UKE_QMP_REG_MCORE_MBOX_SIZE     0x0034U
#define UKE_QMP_REG_MCORE_MBOX_OFFSET   0x0038U
#define UKE_QMP_MIN_RO_SPAN             0x0040U

/* Res[5]: TCSR HW Spinlock 3 for SMEM (Spec 02 Sec.2.1) */
#define UKE_WPSS_TCSR_LOCK3_PHYS_BASE   0x01F43000ULL
#define UKE_WPSS_TCSR_LOCK3_SPAN        0x00001000U
#define UKE_TCSR_LOCK_REG_OFFSET        0x0000U

/* Res[6]: apps-smmu (Spec 03 Sec.1; Gate F2a RO maps ONLY 0x2000 GR0+GR1) */
#define UKE_WPSS_SMMU_PHYS_BASE         0x15000000ULL
#define UKE_WPSS_SMMU_SPAN              0x00080000U
#define UKE_WPSS_SMMU_RO_MAP_SPAN       0x00002000U /* GR0 (0x0000..0x0FFF) + GR1 (0x1000..0x1FFF) */
#define UKE_SMMU_GR0_CR0                0x0000U
#define UKE_SMMU_GR0_IDR0               0x0020U
#define UKE_SMMU_GR0_IDR1               0x0024U
#define UKE_SMMU_GR0_IDR2               0x0028U
#define UKE_SMMU_GR0_IDR7               0x003CU
#define UKE_SMMU_GR0_SMR_BASE           0x0800U
#define UKE_SMMU_GR0_S2CR_BASE          0x0C00U
#define UKE_SMMU_GR1_CBAR_BASE          0x1000U
#define UKE_SMMU_DISPLAY_HANDOFF_SID    0x1C00U

/* Optional IPCC MPROC APPS interrupt (SPI 0xE5 + 32 = GSI 0x105) */
#define UKE_WPSS_IPCC_GSI               0x0105U

/* Forbidden physical RAM windows (MUST NEVER be mapped by Gate F2a uke_wpss.sys) */
#define UKE_FORBIDDEN_WPSS_BASE         0x9BB00000ULL
#define UKE_FORBIDDEN_WPSS_SPAN         0x01900000ULL /* [0x9BB00000..0x9D400000) */
#define UKE_FORBIDDEN_MSA_BASE          0xA6400000ULL
#define UKE_FORBIDDEN_MSA_SPAN          0x00C00000ULL /* [0xA6400000..0xA7000000) */

/* SMCCC / Qualcomm SIP SCM calling convention */
#define UKE_SMC64_SIP_STD_BASE          0x42000000ULL
#define UKE_SMC32_SIP_STD_BASE          0x02000000ULL
#define UKE_SMC_NOT_SUPPORTED           0xFFFFFFFFFFFFFFFFULL
#define UKE_SMC_MAX_RETRIES             64U

#define UKE_SCM_SVC_PIL                 0x02U
#define UKE_SCM_PIL_PAS_INIT_IMAGE      0x01U
#define UKE_SCM_PIL_PAS_IS_SUPPORTED    0x07U

#define UKE_SCM_SVC_INFO                0x06U
#define UKE_SCM_INFO_IS_CALL_AVAIL      0x01U

#define UKE_PAS_ID_ADSP                 1U
#define UKE_PAS_ID_WPSS                 6U
#define UKE_PAS_ID_CDSP                 18U

#define UKE_SCM_ARG_VAL                 0U
#define UKE_SCM_ARG_RO                  1U
#define UKE_SCM_ARG_RW                  2U
#define UKE_SCM_ARG_BUFVAL              3U

typedef struct _UKE_SMC_PROBE_DESC {
    UINT32 SvcId;
    UINT32 CmdId;
    UINT64 ParamId;
    UINT64 Arg0;
} UKE_SMC_PROBE_DESC;

typedef void (*UKE_SMC_INVOKER_FN)(
    UINT64 X0,
    UINT64 X1,
    UINT64 X2,
    UINT64 X3,
    UINT64 X4,
    UINT64 X5,
    UKE_SMC_RESULT *Out
);

/* 64-bit half-open physical range overlap helper: [baseA, baseA+lenA) vs [baseB, baseB+lenB) */
int UkeWpssRangesOverlap64(UINT64 baseA, UINT64 lenA, UINT64 baseB, UINT64 lenB);

/* Safety check rejecting forbidden WPSS (0x9BB00000) and MSA (0xA6400000) RAM ranges */
int UkeWpssIsForbiddenPhysRange(UINT64 physAddr, UINT32 length);

/* Safety check enforcing SMMU RO probe maps ONLY 0x15000000 with span <= 0x2000 (GR0+GR1) */
int UkeWpssIsValidSmmuRoMapRange(UINT64 physAddr, UINT32 mapLength);

/* SMCCC function ID and param_id helpers */
UINT64 UkeSmcMakeFnId64(UINT32 svcId, UINT32 cmdId);
UINT64 UkeSmcMakeFnId32(UINT32 svcId, UINT32 cmdId);
UINT64 UkeSmcMakeParamId(UINT32 argCount, UINT32 t0, UINT32 t1, UINT32 t2, UINT32 t3);

/* Populate the 5 read-only SMC probe descriptors */
void UkeSmcGetProbeDescriptors(UKE_SMC_PROBE_DESC outDescs[UKE_WPSS_SMC_PROBE_COUNT]);

/* Execute the 5 read-only SMC64 calls with single SMC32 fallback on r0 == -1 */
void UkeSmcExecuteProbeSet(
    UKE_SMC_INVOKER_FN invoker,
    UINT32 probeCount,
    UKE_WPSS_SMC_REPORT *outReport
);

/* Pure-C SMEM TOC / WPSS partition ($PRT) / uncached+cached item parser */
UINT32 UkeSmemParseAndScan(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UKE_WPSS_INFO *info
);

/* Pure-C CmdDb parser & key lookup (Spec 01 Sec.1.1) */
UINT32 UkeCmdDbLookup(
    const volatile UINT8 *cmdDbBase,
    UINT32 cmdDbSize,
    const char *key,
    UKE_CMDDB_ENTRY *outEntry
);

UINT32 UkeCmdDbParse(
    const volatile UINT8 *cmdDbBase,
    UINT32 cmdDbSize,
    UKE_WPSS_F2A_REPORT *outReport
);

/* Pure-C APPS RSC drv-2 RO reader (Spec 01 Sec.1.2) */
void UkeRscReadRo(
    const volatile UINT8 *rscBase,
    UINT32 rscSpan,
    UKE_WPSS_F2A_REPORT *outReport
);

/* Pure-C AOSS QMP RO reader (Spec 01 Sec.1.4) */
void UkeQmpReadRo(
    const volatile UINT8 *qmpBase,
    UINT32 qmpSpan,
    UKE_WPSS_F2A_REPORT *outReport
);

/* Pure-C SMMUv500 IDR decoder, slot analyzer, and RO GR0+GR1 reader (Spec 03 Sec.1) */
void UkeSmmuDecodeIdr(
    UINT32 cr0,
    UINT32 idr0,
    UINT32 idr1,
    UINT32 idr2,
    UINT32 idr7,
    UKE_WPSS_SMMU_RO_REPORT *outReport
);

void UkeSmmuAnalyzeSlots(UKE_WPSS_SMMU_RO_REPORT *report);

void UkeSmmuReadRo(
    const volatile UINT8 *smmuBase,
    UINT32 smmuMapSpan,
    UKE_WPSS_SMMU_RO_REPORT *outReport
);

#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
/* Implemented in src\uke_wpss_smc.asm */
extern void UkeArmSmcccSmc(
    UINT64 X0,
    UINT64 X1,
    UINT64 X2,
    UINT64 X3,
    UINT64 X4,
    UINT64 X5,
    UKE_SMC_RESULT *Out
);
#endif

#ifdef __cplusplus
}
#endif
