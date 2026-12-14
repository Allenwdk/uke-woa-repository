// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
typedef UINT64 uke_u64;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
#endif

/* QUPv3 GENI SE Common MMIO Registers (verified from spi-msm-geni.ko / SPIDxe.efi) */
#define UKE_GENI_SE_SPAN                    0x4000U
#define UKE_GENI_SE_HLOS_MAP_SPAN           0x3000U /* hyp.img AC gives HLOS 3 pages: 0x00A90000..0x00A92FFF */
#define UKE_GENI_FORCE_DEFAULT_REG          0x0020U
#define UKE_GENI_OUTPUT_CTRL                0x0024U
#define UKE_GENI_CGC_CTRL                   0x0028U
#define UKE_GENI_STATUS                     0x0040U
#define UKE_GENI_STATUS_M_ACTIVE            (1U << 0)
#define UKE_GENI_SER_M_CLK_CFG              0x0048U
#define UKE_GENI_DMA_IF_EN_RO               0x0064U
#define UKE_GENI_IF_DISABLE_RO              0x0068U
#define UKE_GENI_FW_REVISION_RO             0x0068U
#define UKE_GENI_CLK_SEL                    0x007CU
#define UKE_GENI_BYTE_GRANULARITY           0x0254U
#define UKE_GENI_DMA_MODE_EN                0x0258U
#define UKE_SPI_TRANS_CFG                   0x025CU
#define UKE_GENI_S_IRQ_STATUS               0x0640U
#define UKE_GENI_S_IRQ_EN                   0x0644U
#define UKE_GENI_S_IRQ_CLEAR                0x0648U
#define UKE_GENI_IOS                        0x0908U
#define UKE_SE_DMA_TX_PTR_L                 0x0C30U
#define UKE_SE_DMA_TX_PTR_H                 0x0C34U
#define UKE_SE_DMA_TX_ATTR                  0x0C38U
#define UKE_SE_DMA_TX_LEN                   0x0C3CU
#define UKE_SE_DMA_TX_IRQ_STAT              0x0C40U
#define UKE_SE_DMA_TX_IRQ_CLR               0x0C44U
#define UKE_SE_DMA_TX_IRQ_EN                0x0C48U
#define UKE_SE_DMA_TX_IRQ_EN_SET            0x0C4CU
#define UKE_SE_DMA_TX_IRQ_EN_CLR            0x0C50U
#define UKE_SE_DMA_TX_LEN_IN                0x0C54U
#define UKE_SE_DMA_TX_FSM_RST               0x0C58U
#define UKE_SE_DMA_RX_PTR_L                 0x0D30U
#define UKE_SE_DMA_RX_PTR_H                 0x0D34U
#define UKE_SE_DMA_RX_ATTR                  0x0D38U
#define UKE_SE_DMA_RX_LEN                   0x0D3CU
#define UKE_SE_DMA_RX_IRQ_STAT              0x0D40U
#define UKE_SE_DMA_RX_IRQ_CLR               0x0D44U
#define UKE_SE_DMA_RX_IRQ_EN                0x0D48U
#define UKE_SE_DMA_RX_IRQ_EN_SET            0x0D4CU
#define UKE_SE_DMA_RX_IRQ_EN_CLR            0x0D50U
#define UKE_SE_DMA_RX_LEN_IN                0x0D54U
#define UKE_SE_DMA_RX_FSM_RST               0x0D58U
#define UKE_SE_DMA_GENERAL_CFG              0x0E30U

#define UKE_SE_DMA_DONE                     (1U << 0)
#define UKE_SE_DMA_EOT                      (1U << 1)
#define UKE_SE_DMA_AHB_ERR                  (1U << 2)
#define UKE_SE_DMA_RESET_DONE               (1U << 3)
#define UKE_SE_DMA_TX_ATTR_EOT_BUF          (1U << 0)
#define UKE_SPI_TRANS_CFG_CS_TOGGLE         (1U << 1)

/* SM7675 apps_smmu@15000000 & QUP0 SE4 SID 0xA3 (verified from uke DT) */
#define UKE_SM7675_APPS_SMMU_BASE           0x15000000ULL
#define UKE_SM7675_APPS_SMMU_SIZE           0x00100000ULL
#define UKE_SM7675_QUP0_SMMU_SID            0x00A3U
#define UKE_SMMU_GR0_IDR0                   0x0020U
#define UKE_SMMU_GR0_IDR1                   0x0024U
#define UKE_SMMU_GR0_SMR_BASE               0x0800U
#define UKE_SMMU_GR0_S2CR_BASE              0x0C00U
#define UKE_SMMU_GR1_CBAR_BASE              0x0000U
#define UKE_SMMU_GR1_CBA2R_BASE             0x0800U
#define UKE_SMMU_CB_SCTLR                   0x0000U
#define UKE_SMMU_CB_FSR                     0x0058U
#define UKE_SMMU_SMR_VALID                  0x80000000U
#define UKE_SMMU_SMR_ID_MASK                0x00007FFFU
#define UKE_SMMU_CBAR_TYPE_S1_BYPASS_S2     0x00010000U
#define UKE_SMMU_CBA2R_VA64                 0x00000001U

#define UKE_QUP_WRAP0_BASE                  0x00AC0000ULL
#define UKE_QUP_WRAP_HW_VER_REG             0x0004U

#define UKE_GCC_QUPV3_WRAP0_M_AHB_CBCR      0x23000U
#define UKE_GCC_QUPV3_WRAP0_S_AHB_CBCR      0x23004U
#define UKE_GCC_QUPV3_WRAP0_CORE_CBCR       0x23008U
#define UKE_GCC_QUPV3_WRAP0_CORE_2X_CBCR    0x23018U
#define UKE_GCC_APCS_PLL_ENA_VOTE           0x52020U
#define UKE_GCC_GPLL0_VOTE_BIT              (1U << 0)
#define UKE_GCC_CBCR_CLK_OFF                0x80000000U
#define UKE_GCC_CBCR_HW_CTL                 (1U << 1)
#define UKE_GCC_CFG_RCGR_RATE_MASK          0x0000371FU
#define UKE_RCG2_DFS_CTRL_OFFSET            0x14U
#define UKE_RCG2_DFS_EN                     (1U << 0)
#define UKE_RCG2_DFS_SLOTS                  8U
#define UKE_RCG2_PERF_DFS_CFG_BASE          0x1CU
#define UKE_RCG2_PERF_DFS_M_BASE            0x5CU
#define UKE_RCG2_PERF_DFS_N_BASE            0x9CU
#define UKE_GENI_CLK_SEL_MASK               0x7U

#define UKE_GENI_INIT_M_IRQ_EN              0x33C0007EU
#define UKE_GENI_INIT_S_IRQ_EN              0x03003E3EU
#define UKE_GENI_TX_PACKING_CFG0            0x0260U
#define UKE_GENI_TX_PACKING_CFG1            0x0264U
#define UKE_GENI_RX_PACKING_CFG0            0x0284U
#define UKE_GENI_RX_PACKING_CFG1            0x0288U
#define UKE_GENI_M_CMD0                     0x0600U
#define UKE_GENI_M_CMD_CTRL_REG             0x0604U
#define UKE_GENI_M_IRQ_STATUS               0x0610U
#define UKE_GENI_M_IRQ_EN                   0x0614U
#define UKE_GENI_M_IRQ_CLEAR                0x0618U
#define UKE_GENI_TX_FIFO0                   0x0700U
#define UKE_GENI_RX_FIFO0                   0x0780U
#define UKE_GENI_TX_FIFO_STATUS             0x0800U
#define UKE_GENI_RX_FIFO_STATUS             0x0804U
#define UKE_GENI_TX_WATERMARK               0x080CU
#define UKE_GENI_RX_WATERMARK               0x0810U
#define UKE_GENI_RX_RFR_WATERMARK           0x0814U
#define UKE_GENI_GSI_EVENT_EN               0x0E18U
#define UKE_GENI_SE_IRQ_EN                  0x0E1CU
#define UKE_GENI_HW_PARAM_0                 0x0E24U
#define UKE_GENI_HW_PARAM_1                 0x0E28U
#define UKE_GENI_QUP_HW_VER                 0x0E40U

/* GENI SPI Specific Registers */
#define UKE_SPI_CPHA                        0x0224U
#define UKE_SPI_LOOPBACK                    0x022CU
#define UKE_SPI_CPOL                        0x0230U
#define UKE_SPI_DEMUX_OUTPUT_INV            0x024CU
#define UKE_SPI_DEMUX_SEL                   0x0250U
#define UKE_SPI_WORD_LEN                    0x0268U
#define UKE_SPI_TX_TRANS_LEN                0x026CU
#define UKE_SPI_RX_TRANS_LEN                0x0270U
#define UKE_SPI_DELAY_COUNTERS              0x0278U

/* Bit Definitions */
#define UKE_GENI_PROTO_SPI                  1U
#define UKE_GENI_PROTO_UART                 2U
#define UKE_GENI_PROTO_I2C                  3U

#define UKE_SE_MODE_FIFO                    1U
#define UKE_SE_MODE_SE_DMA                  2U
#define UKE_SE_MODE_GPI_DMA                 3U
#define UKE_GENI_M_IRQ_FIFO_DONE_MASK       0x4C000001U
#define UKE_GENI_GSI_EVENT_EN_ALL           0x0000000FU

/* QUPv3 GSI / GPI DMA Hardware Constants (verified from msm_gpi.ko, spi-msm-geni.ko, GpiDxe, dts, devcfg, hyp) */
#define UKE_GSI_PHYS_BASE                   0x00A00000ULL
#define UKE_GSI_SPAN                        0x00060000U
#define UKE_GSI_EE_OFFSET                   0x00010000U
#define UKE_GSI_GPII_STRIDE                 0x00004000U
#define UKE_GSI_CH_STRIDE                   0x00000080U
#define UKE_GSI_DEFAULT_GPII                4U
#define UKE_GSI_SE_INDEX_SPI4               4U
#define UKE_GSI_PROTO_SPI                   1U
#define UKE_GSI_MAX_HLOS_GPII               5U
#define UKE_GSI_HLOS_GPII_MASK              0x0000001EU /* qcom,gpii-mask=<0x1e> (GPII 1..4); GPII 0 is static-gpii-mask=<0x01> */
#define UKE_GSI_HLOS_MIN_GPII               1U
#define UKE_GSI_HLOS_MAX_GPII               4U
#define UKE_GSI_HLOS_MIN_OFF                0x00014000U /* EE0 GPII 1 base = 0x00A14000 */
#define UKE_GSI_HLOS_MAX_OFF                0x00024000U /* Exclusive upper bound past GPII 4 (0x00A23FFF) */
#define UKE_GSI_HLOS_PHYS_BASE              (UKE_GSI_PHYS_BASE + UKE_GSI_HLOS_MIN_OFF)
#define UKE_GSI_HLOS_SPAN                   (UKE_GSI_HLOS_MAX_OFF - UKE_GSI_HLOS_MIN_OFF)
#define UKE_GSI_INVALID_GPII                0xFFFFFFFFU
#define UKE_GSI_CH_TX                       0U
#define UKE_GSI_CH_RX                       1U
#define UKE_GSI_EV_CH_0                     0U
#define UKE_GSI_DIR_RX                      0U
#define UKE_GSI_DIR_TX                      1U
#define UKE_GSI_TRE_SIZE                    16U
#define UKE_GSI_RING_ELEMS                  64U
#define UKE_GSI_RING_BYTES                  (UKE_GSI_RING_ELEMS * UKE_GSI_TRE_SIZE)

/* Top-level GSI Debug / Firmware Registers in QUP_0C (0x00A05000..0x00A0CFFF) - TZ/Hyp protected, NEVER read/map from HLOS */
#define UKE_GSI_DEBUG_PC                    0x5048U
#define UKE_GSI_QSB_LOG_SEL                 0x5050U
#define UKE_GSI_QSB_LOG_CLR                 0x5058U
#define UKE_GSI_QSB_LOG_ERR_TRNS_ID         0x5060U
#define UKE_GSI_QSB_LOG_0                   0x5064U
#define UKE_GSI_QSB_LOG_1                   0x5068U
#define UKE_GSI_QSB_LOG_2                   0x506CU
#define UKE_GSI_LAST_MISC_ID_0              0x5070U
#define UKE_GSI_SW_RF_10                    0x5128U
#define UKE_GSI_SW_RF_11                    0x512CU
#define UKE_GSI_SW_RF_12                    0x5130U
#define UKE_GSI_SW_RF_21                    0x5154U

/* Per-GPII Channel Context Register Offsets (base = 0x10000 + gpii*0x4000 + ch*0x80) */
#define UKE_GSI_CH_BASE_OFF                 0x10000U
#define UKE_GSI_CH_CONFIG                   0x00U
#define UKE_GSI_CH_R_LENGTH                 0x04U
#define UKE_GSI_CH_BASE_LSB                 0x08U
#define UKE_GSI_CH_BASE_MSB                 0x0CU
#define UKE_GSI_CH_RP_LSB                   0x10U
#define UKE_GSI_CH_RP_MSB                   0x14U
#define UKE_GSI_CH_WP_LSB                   0x18U
#define UKE_GSI_CH_WP_MSB                   0x1CU
#define UKE_GSI_CH_SCRATCH_0                0x5CU
#define UKE_GSI_CH_SCRATCH_1                0x60U
#define UKE_GSI_CH_SCRATCH_2                0x64U
#define UKE_GSI_CH_SCRATCH_3                0x68U
#define UKE_GSI_CH_SCRATCH_4                0x6CU

/* Per-GPII Event Ring Context Register Offsets (base = 0x11000 + gpii*0x4000) */
#define UKE_GSI_EV_BASE_OFF                 0x11000U
#define UKE_GSI_EV_CONFIG                   0x00U
#define UKE_GSI_EV_R_LENGTH                 0x04U
#define UKE_GSI_EV_BASE_LSB                 0x08U
#define UKE_GSI_EV_BASE_MSB                 0x0CU
#define UKE_GSI_EV_RP_LSB                   0x10U
#define UKE_GSI_EV_RP_MSB                   0x14U
#define UKE_GSI_EV_WP_LSB                   0x18U
#define UKE_GSI_EV_WP_MSB                   0x1CU
#define UKE_GSI_EV_INT_MOD                  0x20U
#define UKE_GSI_EV_INTVEC                   0x24U
#define UKE_GSI_EV_MSI_LSB                  0x28U
#define UKE_GSI_EV_MSI_MSB                  0x2CU
#define UKE_GSI_EV_RP_UPDATE_LSB            0x30U
#define UKE_GSI_EV_RP_UPDATE_MSB            0x34U

/* Doorbells & Commands (relative to UKE_GSI_PHYS_BASE) */
#define UKE_GSI_CH_DB_BASE_OFF              0x12000U
#define UKE_GSI_EV_DB_BASE_OFF              0x12100U
#define UKE_GSI_CMD_BASE_OFF                0x13000U
#define UKE_GSI_CNTXT_GSI_STATUS            0x000U
#define UKE_GSI_STATUS_ENABLED_BIT          (1U << 0)
#define UKE_GSI_EE_CH_CMD                   0x008U
#define UKE_GSI_EE_EV_CH_CMD                0x010U
#define UKE_GSI_CNTXT_TYPE_IRQ              0x080U
#define UKE_GSI_CNTXT_TYPE_IRQ_MSK          0x088U
#define UKE_GSI_CNTXT_SRC_CH_IRQ            0x090U
#define UKE_GSI_CNTXT_SRC_EV_CH_IRQ         0x094U
#define UKE_GSI_CNTXT_SRC_CH_IRQ_MSK        0x098U
#define UKE_GSI_CNTXT_SRC_EV_CH_IRQ_MSK     0x09CU
#define UKE_GSI_CNTXT_SRC_CH_IRQ_CLR        0x0A0U
#define UKE_GSI_CNTXT_SRC_EV_CH_IRQ_CLR     0x0A4U
#define UKE_GSI_CNTXT_GLOB_IRQ_STTS         0x0B0U
#define UKE_GSI_CNTXT_GLOB_IRQ_EN           0x0B8U
#define UKE_GSI_CNTXT_GLOB_IRQ_CLR          0x0C0U
#define UKE_GSI_CNTXT_GSI_IRQ_STTS          0x100U
#define UKE_GSI_CNTXT_GSI_IRQ_EN            0x108U
#define UKE_GSI_CNTXT_GSI_IRQ_CLR           0x110U
#define UKE_GSI_CNTXT_SRC_IEOB_IRQ          0x118U
#define UKE_GSI_CNTXT_SRC_IEOB_IRQ_MSK      0x120U
#define UKE_GSI_CNTXT_SRC_IEOB_IRQ_CLR      0x128U
#define UKE_GSI_CNTXT_INTSET                0x180U /* 0=MSI, 1=IRQ (verified GpiDxe 0x4fb0 & msm_gpi.ko 0x8228) */
#define UKE_GSI_CNTXT_MSI_BASE_LSB          0x188U
#define UKE_GSI_CNTXT_MSI_BASE_MSB          0x18CU
#define UKE_GSI_CNTXT_INT_VEC               0x190U
#define UKE_GSI_CNTXT_ERROR_LOG             0x200U
#define UKE_GSI_CNTXT_ERROR_LOG_CLR         0x210U
#define UKE_GSI_CNTXT_SCRATCH_0             0x400U
#define UKE_GSI_CNTXT_SCRATCH_1             0x404U

#define UKE_GSI_INTSET_IRQ                  0x00000001U
#define UKE_GSI_TYPE_IRQ_MSK_POLL           0x0000004FU /* CH_CTRL|EV_CTRL|GSI_IRQ|GLOB_EE|IEOB (msm_gpi.ko 0x8198) */
#define UKE_GSI_GLOB_IRQ_EN_POLL            0x00000001U /* ERROR_INT */
#define UKE_GSI_SRC_CH_IRQ_MSK_POLL         0x00000003U /* CH0|CH1 */
#define UKE_GSI_SRC_EV_IRQ_MSK_POLL         0x00000001U /* EV0 */
#define UKE_GSI_GSI_IRQ_EN_POLL             0x0000000FU /* GSI error bits [3:0] */
#define UKE_GSI_SRC_IEOB_IRQ_MSK_POLL       0x0000000FU

/* GSI Channel / Event Command Opcodes & States (verified from msm_gpi.ko .rodata+0x3230 & GpiDxe) */
#define UKE_GSI_CMD_ALLOC                   0x00U
#define UKE_GSI_CMD_START                   0x01U
#define UKE_GSI_CMD_STOP                    0x02U
#define UKE_GSI_CMD_RESET                   0x09U
#define UKE_GSI_CMD_DEALLOC                 0x0AU

#define UKE_GSI_STATE_NOT_ALLOCATED         0U
#define UKE_GSI_STATE_ALLOCATED             1U
#define UKE_GSI_STATE_STARTED               2U
#define UKE_GSI_STATE_STOPPED               3U
#define UKE_GSI_STATE_STOP_IN_PROC          4U
#define UKE_GSI_STATE_ERROR                 15U
#define UKE_GSI_STATE_SHIFT                 20U
#define UKE_GSI_STATE_MASK                  0xFU

/* GSI TRE Types & Flags (verified from spi-msm-geni.ko 0x2ce4..0x31d8 & msm_gpi.ko) */
#define UKE_GSI_TRE_DW3_DMA_TX              0x00100200U /* type=DMA(1<<20), IEOT=1(bit9) */
#define UKE_GSI_TRE_DW3_DMA_RX              0x00100000U /* type=DMA(1<<20) */
#define UKE_GSI_TRE_DW3_GO_BASE             0x00200000U /* type=GO(0x20<<16) */
#define UKE_GSI_TRE_DW3_CONFIG0             0x00220001U /* type=CONFIG0(0x22<<16), CHAIN=1(bit0) */
#define UKE_GSI_TRE_FLAG_CHAIN              (1U << 0)
#define UKE_GSI_TRE_FLAG_IEOB               (1U << 8)
#define UKE_GSI_TRE_FLAG_IEOT               (1U << 9)
#define UKE_GSI_TRE_FLAG_BEI                (1U << 10)
#define UKE_GSI_TRE_FLAG_LINK_RX            (1U << 11)

/* GSI Event Ring Codes & Types (verified from msm_gpi.ko 0x7320..0x7c20) */
#define UKE_GSI_EV_TYPE_XFER_COMP           0x22U
#define UKE_GSI_EV_TYPE_IMMED_DATA          0x30U
#define UKE_GSI_EV_CODE_EOT                 1U
#define UKE_GSI_EV_CODE_OVERFLOW            2U
#define UKE_GSI_EV_CODE_EOB                 4U
#define UKE_GSI_EV_CODE_ERROR               16U

#define UKE_SPI_CPOL_BIT                    (1U << 2)
#define UKE_SPI_CPHA_BIT                    (1U << 0)

#define UKE_SPI_M_CMD_TX_ONLY               1U
#define UKE_SPI_M_CMD_RX_ONLY               2U
#define UKE_SPI_M_CMD_TX_AND_RX             3U
#define UKE_SPI_M_PARAM_FRAGMENTATION       0x00000004U

#define UKE_GENI_M_CMD_ABORT                (1U << 1)
#define UKE_GENI_M_CMD_CANCEL               (1U << 2)

#define UKE_M_IRQ_CMD_DONE                  (1U << 0)
#define UKE_M_IRQ_CMD_OVERRUN               (1U << 1)
#define UKE_M_IRQ_ILLEGAL_CMD               (1U << 2)
#define UKE_M_IRQ_CMD_FAILURE               (1U << 3)
#define UKE_M_IRQ_CMD_CANCEL                (1U << 4)
#define UKE_M_IRQ_CMD_ABORT                 (1U << 5)
#define UKE_M_IRQ_RX_FIFO_WM                (1U << 26)
#define UKE_M_IRQ_RX_FIFO_LAST              (1U << 27)
#define UKE_M_IRQ_TX_FIFO_WM                (1U << 30)

#define UKE_SPI_M_IRQ_ERROR_MASK            (UKE_M_IRQ_CMD_OVERRUN | UKE_M_IRQ_ILLEGAL_CMD | UKE_M_IRQ_CMD_FAILURE)
#define UKE_SE_IRQ_DMA_RX                   (1U << 0)
#define UKE_SE_IRQ_DMA_TX                   (1U << 1)
#define UKE_SE_IRQ_MASTER                   (1U << 2)
#define UKE_SPI_DMA_IRQ_MASK                (UKE_SE_DMA_DONE | UKE_SE_DMA_AHB_ERR)

/* Only outstanding sources are routed. A TX-only transfer must also drain
 * the shift engine before the next segment can change CS. */
typedef struct _UKE_SPI_DMA_IRQ {
    uke_u32 Tx;
    uke_u32 Rx;
    uke_u32 Master;
} UKE_SPI_DMA_IRQ;

typedef enum _UKE_SPI_DMA_RESULT {
    UkeSpiDmaNoSource,
    UkeSpiDmaProgress,
    UkeSpiDmaComplete,
    UkeSpiDmaError
} UKE_SPI_DMA_RESULT;

UKE_SPI_DMA_IRQ UkeSpiDmaSources(uke_u8 mode);
uke_u32 UkeSpiDmaRoutes(const UKE_SPI_DMA_IRQ *sources);
UKE_SPI_DMA_RESULT UkeSpiDmaConsume(UKE_SPI_DMA_IRQ *sources, uke_u32 tx,
                                    uke_u32 rx, uke_u32 master);

/* Check the latched result without changing the live ISR mask. */
UKE_SPI_DMA_RESULT UkeSpiDmaAtDeadline(UKE_SPI_DMA_IRQ pending, uke_u32 tx,
                                       uke_u32 rx, uke_u32 master, uke_u32 geni);

typedef enum _UKE_SPI_PHASE {
    UkeSpiIdle,
    UkeSpiDelay,
    UkeSpiRunning,
    UkeSpiCancelPending,
    UkeSpiRecovering,
    UkeSpiFinishing
} UKE_SPI_PHASE;

typedef struct _UKE_SPI_SEQUENCE {
    UKE_SPI_PHASE Phase;
    uke_u32 CurSegment;
    uke_u32 NumSegments;
    uke_u64 Deadline;
    uke_u64 TimerDue;
    int TransferStarted;
} UKE_SPI_SEQUENCE;

typedef enum _UKE_SPI_TIMER_ACTION {
    UkeSpiTimerIgnore,
    UkeSpiTimerRearm,
    UkeSpiTimerLaunch,
    UkeSpiTimerCheckDma,
    UkeSpiTimerExpire
} UKE_SPI_TIMER_ACTION;

void UkeSpiCopyRx(uke_u8 *dst, const volatile uke_u8 *src, uke_u32 bytes);
void UkeSpiSequenceBegin(UKE_SPI_SEQUENCE *sequence, uke_u32 count);
void UkeSpiSequenceArm(UKE_SPI_SEQUENCE *sequence, UKE_SPI_PHASE phase,
                       uke_u64 now, uke_u64 interval);
void UkeSpiSequenceSetDmaCheck(UKE_SPI_SEQUENCE *sequence, uke_u64 now,
                               uke_u32 bytes, uke_u8 bitsPerWord, uke_u32 serialHz);
UKE_SPI_TIMER_ACTION UkeSpiSequenceTimer(const UKE_SPI_SEQUENCE *sequence, uke_u64 now);
void UkeSpiSequenceEnd(UKE_SPI_SEQUENCE *sequence, int cancelPending, int failed);

/* Packing Constants for 8-bit 4 words/FIFO MSB-first (verified in SPIDxe/I2CDxe) */
#define UKE_PACKING_8BIT_CFG0               0x0007F8FEU
#define UKE_PACKING_8BIT_CFG1               0x000FFEFEU

/* SM7675 GCC & TLMM Hardware Constants (verified from gcc-cliffs.c / pinctrl-cliffs.c) */
#define UKE_SM7675_GCC_BASE                 0x00100000ULL
#define UKE_SM7675_TLMM_BASE                0x0F100000ULL
#define UKE_SM7675_XO_HZ                    19200000U
#define UKE_SM7675_GPLL0_HZ                 600000000ULL
#define UKE_SM7675_GPLL0_EVEN_HZ            300000000ULL
#define UKE_SPI_MAX_VALID_CORE_HZ           120000000U
#define UKE_TLMM_PIN_STRIDE                 0x1000U
#define UKE_TLMM_MAX_PINS                   4U

#define UKE_ACPI_SERIAL_BUS_TAG             0x8EU
#define UKE_ACPI_SERIAL_BUS_I2C             1U
#define UKE_ACPI_SERIAL_BUS_SPI             2U

typedef struct _UKE_QUP_PIN_SPEC {
    uke_u16 Pin;
    uke_u8  Func;
    uke_u8  Pull;
    uke_u8  DriveIdx; /* 0=2mA, 1=4mA, 2=6mA, 3=8mA */
} UKE_QUP_PIN_SPEC;

typedef struct _UKE_SPI_HW_CONFIG {
    uke_u64 SePhysBase;
    uke_u32 VoteRegOffset;
    uke_u32 VoteMask;
    uke_u32 HaltRegOffset;
    uke_u32 CmdRcgrOffset;
    uke_u32 PinCount;
    uke_u8  SeIndex;
    uke_u8  GsiProto;
    uke_u8  DefaultGpii;
    uke_u8  Reserved;
    UKE_QUP_PIN_SPEC Pins[UKE_TLMM_MAX_PINS];
} UKE_SPI_HW_CONFIG;

typedef struct _UKE_GSI_TRE {
    uke_u32 Dw[4];
} UKE_GSI_TRE;

typedef struct _UKE_GSI_EV_INFO {
    uke_u64 TrePtr;
    uke_u32 XferLen;
    uke_u16 Status;
    uke_u8  Code;
    uke_u8  Type;
    uke_u8  ChId;
} UKE_GSI_EV_INFO;

typedef struct _UKE_SPI_DFS_SLOT {
    uke_u32 CfgRcgr;
    uke_u32 MVal;
    uke_u32 NVal;
    uke_u32 RateHz;
} UKE_SPI_DFS_SLOT;

typedef struct _UKE_SPI_DFS_SELECTION {
    uke_u32 Slot;
    uke_u32 CoreHz;
    uke_u32 ClkDiv;
    uke_u32 ActualHz;
} UKE_SPI_DFS_SELECTION;

typedef struct _UKE_SPI_TARGET_PARAMS {
    uke_u32 ConnectionSpeed;
    uke_u16 DeviceSelection;
    uke_u8  DataBitLength;
    uke_u8  ClockPhase;
    uke_u8  ClockPolarity;
    uke_u8  CsActiveHigh;
    uke_u8  ThreeWire;
} UKE_SPI_TARGET_PARAMS;

int UkeSpiLookupHardwareConfig(uke_u64 sePhysBase, UKE_SPI_HW_CONFIG *outCfg);
uke_u32 UkeSpiCalcClkCfg(uke_u32 srcClkHz, uke_u32 targetHz, uke_u32 oversampling, uke_u32 *outDiv);
uke_u32 UkeSpiCalcWordLenReg(uke_u8 bitsPerWord);
void UkeSpiCalcPacking(
    uke_u8 bitsPerWord,
    uke_u32 *outTxCfg0,
    uke_u32 *outTxCfg1,
    uke_u32 *outRxCfg0,
    uke_u32 *outRxCfg1
);
uke_u32 UkeSpiBuildCpolReg(uke_u32 oldVal, uke_u8 cpolHigh);
uke_u32 UkeSpiBuildCphaReg(uke_u8 cphaSecondEdge);
uke_u32 UkeSpiBuildDemuxInv(uke_u16 cs, uke_u8 csActiveHigh);
uke_u32 UkeSpiBuildDemuxSel(uke_u16 cs);
uke_u32 UkeSpiBuildMCmd0(uke_u8 mCmd, uke_u8 fragmentation);
uke_u32 UkeSpiBytesToTransLen(uke_u32 byteLen, uke_u8 bitsPerWord);
uke_u32 UkeSpiPackFifoWord(const uke_u8 *buf, uke_u32 availBytes);
void UkeSpiUnpackFifoWord(uke_u32 word, uke_u8 *buf, uke_u32 wantBytes);
uke_u32 UkeSpiDecodeFifoDepth(uke_u32 qupHwVer, uke_u32 hwParamVal);
uke_u32 UkeSpiBuildTlmmCtl(uke_u32 oldCtl, const UKE_QUP_PIN_SPEC *pin);
int UkeSpiParseAcpiConnectionDescriptor(
    const uke_u8 *buf,
    uke_u32 len,
    UKE_SPI_TARGET_PARAMS *outParams
);
int UkeSpiParseRhConnectionProperties(
    const uke_u8 *rhBuf,
    uke_u32 rhBufBytes,
    UKE_SPI_TARGET_PARAMS *outParams
);

uke_u32 UkeGsiChRegOffset(uke_u32 gpii, uke_u32 ch, uke_u32 regOff);
uke_u32 UkeGsiEvRegOffset(uke_u32 gpii, uke_u32 regOff);
uke_u32 UkeGsiChDoorbellOffset(uke_u32 gpii, uke_u32 ch, uke_u8 isMsb);
uke_u32 UkeGsiEvDoorbellOffset(uke_u32 gpii, uke_u8 isMsb);
uke_u32 UkeGsiCmdRegOffset(uke_u32 gpii, uke_u32 regOff);
uke_u32 UkeGsiBuildChConfig(uke_u8 dirTx, uke_u32 erIndex);
uke_u32 UkeGsiBuildEvConfig(void);
uke_u32 UkeGsiBuildChScratch1(uke_u8 dirTx, uke_u8 seIdx, uke_u8 proto, uke_u8 irqMode);
uke_u32 UkeGsiBuildCmd(uke_u8 opcode, uke_u8 chOrEvId);
uke_u32 UkeGsiExtractState(uke_u32 cfgRegVal);
void UkeGsiBuildConfig0Tre(
    uke_u8 bitsPerWord,
    uke_u8 cpolHigh,
    uke_u8 cphaSecondEdge,
    uke_u8 loopback,
    uke_u8 csClkDelay,
    uke_u8 interWordDelay,
    uke_u16 dfsIdx,
    uke_u16 clkDiv,
    UKE_GSI_TRE *outTre
);
void UkeGsiBuildGoTre(
    uke_u8 cmd,
    uke_u16 cs,
    uke_u8 fragment,
    uke_u32 transLenWords,
    uke_u8 hasTx,
    uke_u8 hasRx,
    UKE_GSI_TRE *outTre
);
void UkeGsiBuildDmaTre(
    uke_u64 bufPhysAddr,
    uke_u32 byteLen,
    uke_u8 isTx,
    UKE_GSI_TRE *outTre
);
/* Evaluate a single bounded batch against its immutable producer snapshot. */
#define UKE_GSI_BATCH_COMPLETE  0
#define UKE_GSI_BATCH_CONSUME   1
#define UKE_GSI_BATCH_TIMEOUT  -1

static inline int UkeGsiEventBatchStep(uke_u32 consumer, uke_u32 snapshot, uke_u32 count,
                                      uke_u64 now, uke_u64 deadline)
{
    if (consumer == snapshot || count >= UKE_GSI_RING_ELEMS) {
        return UKE_GSI_BATCH_COMPLETE;
    }
    return now >= deadline ? UKE_GSI_BATCH_TIMEOUT : UKE_GSI_BATCH_CONSUME;
}

int UkeGsiEventProducerIndex(uke_u64 ringPa, uke_u64 producerPa, uke_u32 *producerIndex);
void UkeGsiDecodeEv(const UKE_GSI_TRE *rawEv, UKE_GSI_EV_INFO *outInfo);
int UkeGsiIsHlosGpiiAllowed(uke_u32 gpii);
int UkeGsiIsHlosOffsetSafe(uke_u32 offset);
int UkeSpiIsBranchClockReady(uke_u32 cbcrVal, int allowHwCtl);
int UkeSpiIsEngineUsable(uke_u32 fwRevisionRo);
int UkeSpiRcgSrcNeedsGpll0(uke_u32 cfgRcgr);
uke_u32 UkeSpiEstimateFreqFromRcg(uke_u32 cfgRcgr, uke_u32 mReg, uke_u32 nReg);
int UkeSpiSelectDfsSlot(
    const UKE_SPI_DFS_SLOT *slots,
    uke_u32 slotCount,
    uke_u32 targetHz,
    UKE_SPI_DFS_SELECTION *outSel
);
uke_u32 UkeSmmuBuildSmr(uke_u32 sid);
uke_u32 UkeSmmuBuildS2crTranslate(uke_u32 bank);
int UkeSmmuDecodeGeometry(
    uke_u32 idr0,
    uke_u32 idr1,
    uke_u32 *outNumSmrg,
    uke_u32 *outNumCb,
    uke_u32 *outPageSize,
    uke_u32 *outGlobalSize
);
