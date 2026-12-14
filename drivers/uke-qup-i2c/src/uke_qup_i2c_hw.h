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

/* QUPv3 GENI SE Common + I2C Specific MMIO Registers (verified from i2c-msm-geni.ko / I2CDxe.efi) */
#define UKE_I2C_POGO_BASE                   0x00A8C000ULL
#define UKE_GENI_SE_SPAN                    0x4000U
#define UKE_GENI_FORCE_DEFAULT_REG          0x0020U
#define UKE_GENI_OUTPUT_CTRL                0x0024U
#define UKE_GENI_CGC_CTRL                   0x0028U
#define UKE_GENI_STATUS                     0x0040U
#define UKE_GENI_SER_M_CLK_CFG              0x0048U
#define UKE_GENI_DMA_IF_EN_RO               0x0064U
#define UKE_GENI_IF_DISABLE_RO              0x0068U
#define UKE_GENI_CLK_SEL                    0x007CU
#define UKE_GENI_DMA_MODE_EN                0x0258U
#define UKE_GENI_TX_PACKING_CFG0            0x0260U
#define UKE_GENI_TX_PACKING_CFG1            0x0264U
#define UKE_I2C_TX_TRANS_LEN                0x026CU
#define UKE_I2C_RX_TRANS_LEN                0x0270U
#define UKE_I2C_SCL_COUNTERS                0x0278U
#define UKE_GENI_RX_PACKING_CFG0            0x0284U
#define UKE_GENI_RX_PACKING_CFG1            0x0288U
#define UKE_GENI_M_CMD0                     0x0600U
#define UKE_GENI_M_CMD_CTRL_REG             0x0604U
#define UKE_GENI_M_IRQ_STATUS               0x0610U
#define UKE_GENI_M_IRQ_EN                   0x0614U
#define UKE_GENI_M_IRQ_CLEAR                0x0618U
#define UKE_GENI_S_IRQ_STATUS               0x0640U
#define UKE_GENI_S_IRQ_EN                   0x0644U
#define UKE_GENI_S_IRQ_CLEAR                0x0648U
#define UKE_GENI_TX_FIFO0                   0x0700U
#define UKE_GENI_RX_FIFO0                   0x0780U
#define UKE_GENI_TX_FIFO_STATUS             0x0800U
#define UKE_GENI_RX_FIFO_STATUS             0x0804U
#define UKE_GENI_RX_FIFO_WORD_COUNT         0x01FFFFFFU
#define UKE_GENI_RX_FIFO_LAST               (1U << 31)
#define UKE_GENI_RX_FIFO_LAST_BYTES_MASK    (7U << 28)
#define UKE_GENI_RX_FIFO_LAST_BYTES_SHIFT   28U
#define UKE_GENI_TX_WATERMARK               0x080CU
#define UKE_GENI_RX_WATERMARK               0x0810U
#define UKE_GENI_RX_RFR_WATERMARK           0x0814U
#define UKE_GENI_IOS                        0x0908U
#define UKE_SE_DMA_TX_PTR_L                 0x0C30U
#define UKE_SE_DMA_TX_PTR_H                 0x0C34U
#define UKE_SE_DMA_TX_ATTR                  0x0C38U
#define UKE_SE_DMA_TX_LEN                   0x0C3CU
#define UKE_SE_DMA_TX_IRQ_STAT              0x0C40U
#define UKE_SE_DMA_TX_IRQ_CLR               0x0C44U
#define UKE_SE_DMA_TX_IRQ_EN                0x0C48U
#define UKE_SE_DMA_TX_IRQ_EN_SET            0x0C4CU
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
#define UKE_SE_DMA_RX_LEN_IN                0x0D54U
#define UKE_SE_DMA_RX_FSM_RST               0x0D58U
#define UKE_GENI_GSI_EVENT_EN               0x0E18U
#define UKE_GENI_SE_IRQ_EN                  0x0E1CU
#define UKE_GENI_HW_PARAM_0                 0x0E24U
#define UKE_GENI_HW_PARAM_1                 0x0E28U
#define UKE_SE_DMA_GENERAL_CFG              0x0E30U

#define UKE_QUP_WRAP0_BASE                  0x00AC0000ULL
#define UKE_QUP_WRAP1_BASE                  0x008C0000ULL
#define UKE_QUP_WRAP_HW_VER_REG             0x0004U

#define UKE_GENI_INIT_M_IRQ_EN              0x33C0007EU
#define UKE_GENI_INIT_S_IRQ_EN              0x03003E3EU

#define UKE_GCC_QUPV3_WRAP0_M_AHB_CBCR      0x23000U
#define UKE_GCC_QUPV3_WRAP0_S_AHB_CBCR      0x23004U
#define UKE_GCC_QUPV3_WRAP0_CORE_CBCR       0x23008U
#define UKE_GCC_QUPV3_WRAP0_CORE_2X_CBCR    0x23018U

#define UKE_GCC_QUPV3_WRAP1_M_AHB_CBCR      0x23150U
#define UKE_GCC_QUPV3_WRAP1_S_AHB_CBCR      0x23154U
#define UKE_GCC_QUPV3_WRAP1_CORE_CBCR       0x23158U
#define UKE_GCC_QUPV3_WRAP1_CORE_2X_CBCR    0x23168U

#define UKE_GCC_CBCR_CLK_OFF                0x80000000U
#define UKE_GCC_CBCR_HW_CTL                 (1U << 1)

#define UKE_GENI_PROTO_I2C                  3U
#define UKE_GENI_STATUS_M_ACTIVE            (1U << 0)

#define UKE_I2C_M_CMD_WRITE                 1U
#define UKE_I2C_M_CMD_READ                  2U
#define UKE_I2C_M_PARAM_STOP_STRETCH        0x00000004U

#define UKE_GENI_M_CMD_ABORT                (1U << 1)
#define UKE_GENI_M_CMD_CANCEL               (1U << 2)

#define UKE_M_IRQ_CMD_DONE                  (1U << 0)
#define UKE_M_IRQ_CMD_OVERRUN               (1U << 1)
#define UKE_M_IRQ_ILLEGAL_CMD               (1U << 2)
#define UKE_M_IRQ_CMD_FAILURE               (1U << 3)
#define UKE_M_IRQ_CMD_CANCEL                (1U << 4)
#define UKE_M_IRQ_CMD_ABORT                 (1U << 5)
#define UKE_M_IRQ_GP_IRQ_1_NACK             (1U << 10)
#define UKE_M_IRQ_GP_IRQ_3_BUS_PROTO        (1U << 12)
#define UKE_M_IRQ_GP_IRQ_4_ARB_LOST         (1U << 13)
#define UKE_M_IRQ_RX_FIFO_WM                (1U << 26)
#define UKE_M_IRQ_RX_FIFO_LAST              (1U << 27)
#define UKE_M_IRQ_TX_FIFO_WM                (1U << 30)

#define UKE_I2C_M_IRQ_ERROR_MASK            (UKE_M_IRQ_CMD_OVERRUN | UKE_M_IRQ_ILLEGAL_CMD | \
                                             UKE_M_IRQ_CMD_FAILURE | UKE_M_IRQ_CMD_ABORT | \
                                             UKE_M_IRQ_GP_IRQ_1_NACK | \
                                             UKE_M_IRQ_GP_IRQ_3_BUS_PROTO | \
                                             UKE_M_IRQ_GP_IRQ_4_ARB_LOST)
#define UKE_I2C_M_IRQ_FIFO_CTRL_MASK        (UKE_M_IRQ_CMD_DONE | UKE_M_IRQ_RX_FIFO_WM | \
                                             UKE_M_IRQ_RX_FIFO_LAST | UKE_M_IRQ_TX_FIFO_WM)
#define UKE_I2C_M_IRQ_ENABLE_ALL            (UKE_I2C_M_IRQ_FIFO_CTRL_MASK | UKE_I2C_M_IRQ_ERROR_MASK | \
                                             UKE_M_IRQ_CMD_CANCEL)
#define UKE_I2C_M_IRQ_DMA_ENABLE            ((UKE_GENI_INIT_M_IRQ_EN | UKE_I2C_M_IRQ_ERROR_MASK | \
                                             UKE_M_IRQ_CMD_CANCEL) & ~UKE_I2C_M_IRQ_FIFO_CTRL_MASK)

/* SE_DMA threshold & control constants (verified from i2c-msm-geni.ko / boot.img geni_se) */
#define UKE_I2C_DMA_THRESHOLD               32U
#define UKE_I2C_DMA_BUF_BYTES               4096U
#define UKE_SE_DMA_TX_ATTR_EOT_BUF          1U
#define UKE_SE_DMA_RX_ATTR_DEFAULT          0U
#define UKE_SE_DMA_IRQ_DONE                 (1U << 0)
#define UKE_SE_DMA_IRQ_EOT                  (1U << 1)
#define UKE_SE_DMA_IRQ_SBE                  (1U << 2)
#define UKE_SE_DMA_IRQ_RESET_DONE           (1U << 3)
#define UKE_SE_DMA_IRQ_EN_MASK              0x00000007U
#define UKE_SE_DMA_TX_IRQ_ERR_MASK          UKE_SE_DMA_IRQ_SBE
#define UKE_SE_DMA_RX_IRQ_ERR_MASK          0x00000340U
#define UKE_SE_DMA_FSM_RESET                1U

#define UKE_PACKING_8BIT_CFG0               0x0007F8FEU
#define UKE_PACKING_8BIT_CFG1               0x000FFEFEU

#define UKE_RCG2_DFS_CTRL_OFFSET            0x14U
#define UKE_RCG2_DFS_EN                     (1U << 0)
#define UKE_SM7675_GCC_BASE                 0x00100000ULL
#define UKE_SM7675_TLMM_BASE                0x0F100000ULL
#define UKE_TLMM_PIN_STRIDE                 0x1000U

#define UKE_ACPI_SERIAL_BUS_TAG             0x8EU
#define UKE_ACPI_SERIAL_BUS_I2C             1U

typedef struct _UKE_I2C_PIN_SPEC {
    uke_u16 Pin;
    uke_u8  Func;
    uke_u8  Pull;     /* 0=no-pull, 3=pull-up */
    uke_u8  DriveIdx; /* 0=2mA */
} UKE_I2C_PIN_SPEC;

typedef struct _UKE_I2C_HW_CONFIG {
    uke_u64 SePhysBase;
    uke_u32 VoteRegOffset;
    uke_u32 VoteMask;
    uke_u32 HaltRegOffset;
    uke_u32 CmdRcgrOffset;
    UKE_I2C_PIN_SPEC Pins[2];
} UKE_I2C_HW_CONFIG;

typedef struct _UKE_I2C_TIMING_SPEC {
    uke_u32 ClkDiv;
    uke_u32 THigh;
    uke_u32 TLow;
    uke_u32 TCycle;
} UKE_I2C_TIMING_SPEC;

typedef struct _UKE_I2C_TARGET_PARAMS {
    uke_u32 ConnectionSpeed;
    uke_u16 SlaveAddress;
    uke_u8  TenBitAddressing;
} UKE_I2C_TARGET_PARAMS;

typedef struct _UKE_I2C_WRAP_CLOCK_SPEC {
    uke_u64 WrapPhysBase;
    uke_u32 MAhbCbcrOffset;
    uke_u32 SAhbCbcrOffset;
    uke_u32 CoreCbcrOffset;
    uke_u32 Core2xCbcrOffset;
} UKE_I2C_WRAP_CLOCK_SPEC;

int UkeI2cCanRetryPolled(uke_u64 sePhysBase, uke_u32 startIsr, uke_u32 currentIsr, uke_u32 pending);
int UkeI2cLookupHardwareConfig(uke_u64 sePhysBase, UKE_I2C_HW_CONFIG *outCfg);
int UkeI2cGetWrapClockSpec(uke_u64 sePhysBase, UKE_I2C_WRAP_CLOCK_SPEC *outSpec);
int UkeI2cIsBranchClockReady(uke_u32 cbcrVal, int hasHwCtl);
int UkeI2cIsEngineUsable(uke_u32 fwRevisionRo, uke_u32 dmaIfEnRo);
void UkeI2cSelectTiming(uke_u32 speedHz, UKE_I2C_TIMING_SPEC *outTiming);
uke_u32 UkeI2cBuildSerClkCfg(const UKE_I2C_TIMING_SPEC *t);
uke_u32 UkeI2cBuildSclCounters(const UKE_I2C_TIMING_SPEC *t);
uke_u32 UkeI2cBuildMCmd0(uke_u8 mCmd, uke_u16 addr7, uke_u8 stretch);
uke_u32 UkeI2cPackFifoWord(const uke_u8 *buf, uke_u32 availBytes);
void UkeI2cUnpackFifoWord(uke_u32 word, uke_u8 *buf, uke_u32 wantBytes);
uke_u32 UkeI2cBuildTlmmCtl(uke_u32 oldCtl, const UKE_I2C_PIN_SPEC *pin);
int UkeI2cParseAcpiConnectionDescriptor(
    const uke_u8 *buf,
    uke_u32 len,
    UKE_I2C_TARGET_PARAMS *outParams
);
int UkeI2cParseRhConnectionProperties(
    const uke_u8 *rhBuf,
    uke_u32 rhBufBytes,
    UKE_I2C_TARGET_PARAMS *outParams
);
uke_u32 UkeI2cDecodeFifoDepth(uke_u32 qupHwVer, uke_u32 hwParamVal);
int UkeI2cDecodeRxFifoStatus(uke_u32 status, uke_u32 fifoDepth,
                            uke_u32 *wordCount, uke_u32 *lastWordBytes);
int UkeI2cShouldUseDma(uke_u32 byteLen);
uke_u32 UkeI2cSelectMIrqMask(int useDma);
