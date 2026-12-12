// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uke_qup_i2c_hw.h"

int main(void)
{
    UKE_I2C_HW_CONFIG hw;
    UKE_I2C_TIMING_SPEC ts;
    UKE_I2C_TARGET_PARAMS tp;
    uke_u32 w;
    uke_u8 rx[4] = {0};
    const uke_u8 pkt[4] = {0x57U, 0x00U, 0x39U, 0xA5U};

    /* Actual I2cSerialBusV2 descriptor bytes extracted from UkePeripherals.aml (I2C3 Nanosic @ 0x4c) */
    const uke_u8 acpiI2c3Desc[] = {
        0x8E, 0x19, 0x00, 0x02, 0x00, 0x01, 0x02, 0x00,
        0x00, 0x01, 0x06, 0x00,
        0x80, 0x1A, 0x06, 0x00, /* 400,000 Hz */
        0x4C, 0x00              /* 0x4C slave address */
    };
    /* Front camera descriptor extracted from the current UkeCamResources.aml. */
    const uke_u8 acpiI2c8Desc[] = {
        0x8E, 0x19, 0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00,
        0x80, 0x1A, 0x06, 0x00, 0x10, 0x00,
        0x5C, 0x5F, 0x53, 0x42, 0x2E, 0x49, 0x32, 0x43, 0x38, 0x00,
    };

    /* Verify all 4 I2C controller mappings */
    assert(UkeI2cLookupHardwareConfig(0x00A80000ULL, &hw) == 1 && hw.Pins[0].Pin == 52U && hw.Pins[0].Func == 1U);
    assert(UkeI2cLookupHardwareConfig(0x00A8C000ULL, &hw) == 1);
    assert(hw.VoteRegOffset == 0x52008U && hw.HaltRegOffset == 0x18284U && hw.CmdRcgrOffset == 0x18290U);
    assert(hw.Pins[0].Pin == 12U && hw.Pins[0].Func == 2U && hw.Pins[1].Pin == 13U && hw.Pins[1].Func == 2U);
    assert(UkeI2cBuildTlmmCtl(0U, &hw.Pins[0]) == (2U << 2));
    assert(UkeI2cLookupHardwareConfig(0x00880000ULL, &hw) == 1);
    assert(hw.VoteRegOffset == 0x52010U && hw.VoteMask == 0x1FU &&
           hw.HaltRegOffset == 0x1E004U && hw.CmdRcgrOffset == 0x1E010U);
    assert(hw.Pins[0].Pin == 0U && hw.Pins[1].Pin == 1U &&
           UkeI2cBuildTlmmCtl(0U, &hw.Pins[0]) == (1U << 2));
    assert(UkeI2cLookupHardwareConfig(0x0088C000ULL, &hw) == 1 && hw.VoteRegOffset == 0x52010U && hw.Pins[0].Pin == 44U);
    assert(UkeI2cLookupHardwareConfig(0x00890000ULL, &hw) == 1 && hw.VoteRegOffset == 0x52010U && hw.Pins[0].Pin == 176U);

    /* A lost TX watermark on the keyboard must never replay an SPB request. */
    assert(!UkeI2cCanRetryPolled(0x00A8C000ULL, 17U, 17U, UKE_M_IRQ_TX_FIFO_WM));
    assert(!UkeI2cCanRetryPolled(0x00A8C000ULL, 0U, 0U, UKE_M_IRQ_CMD_DONE));
    assert(UkeI2cCanRetryPolled(0x00880000ULL, 17U, 17U, UKE_M_IRQ_TX_FIFO_WM));
    assert(!UkeI2cCanRetryPolled(0x00880000ULL, 17U, 18U, UKE_M_IRQ_TX_FIFO_WM));
    assert(!UkeI2cCanRetryPolled(0x00880000ULL, 17U, 17U, 0U));

    /* Verify GENI .rodata I2C timing table */
    UkeI2cSelectTiming(100000U, &ts);
    assert(UkeI2cBuildSerClkCfg(&ts) == 0x71U);
    assert(UkeI2cBuildSclCounters(&ts) == ((10U << 20) | (11U << 10) | 26U));

    UkeI2cSelectTiming(400000U, &ts);
    assert(UkeI2cBuildSerClkCfg(&ts) == 0x21U);
    assert(UkeI2cBuildSclCounters(&ts) == ((7U << 20) | (10U << 10) | 24U));

    UkeI2cSelectTiming(1000000U, &ts);
    assert(UkeI2cBuildSerClkCfg(&ts) == 0x11U);
    assert(UkeI2cBuildSclCounters(&ts) == ((2U << 20) | (8U << 10) | 18U));

    /* M_CMD0 with 7-bit address + stop stretch */
    assert(UkeI2cBuildMCmd0(UKE_I2C_M_CMD_WRITE, 0x4CU, 1U) == (0x08000000U | (0x4CU << 9) | 0x4U));
    assert(UkeI2cBuildMCmd0(UKE_I2C_M_CMD_READ, 0x4CU, 0U) == (0x10000000U | (0x4CU << 9)));

    /* FIFO packing */
    w = UkeI2cPackFifoWord(pkt, 4U);
    assert(w == 0xA5390057U);
    UkeI2cUnpackFifoWord(w, rx, 4U);
    assert(memcmp(rx, pkt, 4U) == 0);

    /* ACPI descriptor parse */
    assert(UkeI2cParseAcpiConnectionDescriptor(acpiI2c3Desc, sizeof(acpiI2c3Desc), &tp) == 1);
    assert(tp.ConnectionSpeed == 400000U && tp.SlaveAddress == 0x4CU && tp.TenBitAddressing == 0U);
    assert(UkeI2cParseAcpiConnectionDescriptor(acpiI2c8Desc, sizeof(acpiI2c8Desc), &tp) == 1);
    assert(tp.ConnectionSpeed == 400000U && tp.SlaveAddress == 0x10U && tp.TenBitAddressing == 0U);

    /* SpbCx RH_QUERY_CONNECTION_PROPERTIES_OUTPUT_BUFFER unwrapping */
    {
        uke_u8 rhBuf[8U + sizeof(acpiI2c3Desc)];
        UKE_I2C_TARGET_PARAMS tpRh;
        rhBuf[0] = 1U; rhBuf[1] = 0U; rhBuf[2] = 0U; rhBuf[3] = 0U;
        rhBuf[4] = (uke_u8)sizeof(acpiI2c3Desc); rhBuf[5] = 0U; rhBuf[6] = 0U; rhBuf[7] = 0U;
        memcpy(rhBuf + 8U, acpiI2c3Desc, sizeof(acpiI2c3Desc));

        memset(&tpRh, 0, sizeof(tpRh));
        assert(UkeI2cParseRhConnectionProperties(rhBuf, sizeof(rhBuf), &tpRh) == 1);
        assert(tpRh.ConnectionSpeed == 400000U && tpRh.SlaveAddress == 0x4CU && tpRh.TenBitAddressing == 0U);
        assert(UkeI2cParseRhConnectionProperties(acpiI2c3Desc, sizeof(acpiI2c3Desc), &tpRh) == 0);
        assert(UkeI2cParseRhConnectionProperties(rhBuf, 19U, &tpRh) == 0);
        rhBuf[0] = 0U;
        assert(UkeI2cParseRhConnectionProperties(rhBuf, sizeof(rhBuf), &tpRh) == 0);
    }

    /* GENI_M_IRQ_STATUS bit positions (verified from i2c-msm-geni.ko geni_i2c_irq) */
    assert(UKE_M_IRQ_CMD_DONE == (1U << 0));
    assert(UKE_M_IRQ_CMD_OVERRUN == (1U << 1));
    assert(UKE_M_IRQ_ILLEGAL_CMD == (1U << 2));
    assert(UKE_M_IRQ_CMD_FAILURE == (1U << 3));
    assert(UKE_M_IRQ_CMD_CANCEL == (1U << 4));
    assert(UKE_M_IRQ_CMD_ABORT == (1U << 5));
    assert(UKE_M_IRQ_GP_IRQ_1_NACK == (1U << 10));
    assert(UKE_M_IRQ_GP_IRQ_3_BUS_PROTO == (1U << 12));
    assert(UKE_M_IRQ_GP_IRQ_4_ARB_LOST == (1U << 13));
    assert(UKE_M_IRQ_RX_FIFO_WM == (1U << 26));
    assert(UKE_M_IRQ_RX_FIFO_LAST == (1U << 27));
    assert(UKE_M_IRQ_TX_FIFO_WM == (1U << 30));
    assert(UKE_I2C_M_IRQ_FIFO_CTRL_MASK == 0x4C000001U);

    /* RX_FIFO_STATUS counts actual received bytes, including a partial last word. */
    {
        uke_u32 count, last;
        assert(UkeI2cDecodeRxFifoStatus(0U, 16U, &count, &last) && count == 0U && last == 0U);
        assert(UkeI2cDecodeRxFifoStatus(0x20000001U, 16U, &count, &last) && count == 1U && last == 4U);
        assert(UkeI2cDecodeRxFifoStatus(0x80000001U, 16U, &count, &last) && count == 1U && last == 4U);
        assert(UkeI2cDecodeRxFifoStatus(0xC0000001U, 16U, &count, &last) && count == 1U && last == 4U);
        assert(UkeI2cDecodeRxFifoStatus(0xB0000001U, 16U, &count, &last) && count == 1U && last == 3U);
        /* Pogo request for 68 bytes must not count a padded 66-byte frame as complete. */
        assert(UkeI2cDecodeRxFifoStatus(0xA0000003U, 16U, &count, &last) &&
               56U + (count - 1U) * 4U + last == 66U);
        assert(!UkeI2cDecodeRxFifoStatus(17U, 16U, &count, &last));
        assert(!UkeI2cDecodeRxFifoStatus(0xFFFFFFFFU, 16U, &count, &last));
        assert(!UkeI2cDecodeRxFifoStatus(0xD0000001U, 16U, &count, &last));
    }

    /* SE_DMA register offsets and constants (verified from i2c-msm-geni.ko / boot.img geni_se) */
    assert(UKE_GENI_DMA_MODE_EN == 0x0258U);
    assert(UKE_GENI_GSI_EVENT_EN == 0x0E18U);
    assert(UKE_GENI_SE_IRQ_EN == 0x0E1CU);
    assert(UKE_SE_DMA_TX_PTR_L == 0x0C30U && UKE_SE_DMA_TX_PTR_H == 0x0C34U);
    assert(UKE_SE_DMA_TX_ATTR == 0x0C38U && UKE_SE_DMA_TX_LEN == 0x0C3CU);
    assert(UKE_SE_DMA_TX_IRQ_STAT == 0x0C40U && UKE_SE_DMA_TX_IRQ_CLR == 0x0C44U);
    assert(UKE_SE_DMA_TX_IRQ_EN == 0x0C48U && UKE_SE_DMA_TX_IRQ_EN_SET == 0x0C4CU);
    assert(UKE_SE_DMA_TX_LEN_IN == 0x0C54U && UKE_SE_DMA_TX_FSM_RST == 0x0C58U);
    assert(UKE_SE_DMA_RX_PTR_L == 0x0D30U && UKE_SE_DMA_RX_PTR_H == 0x0D34U);
    assert(UKE_SE_DMA_RX_ATTR == 0x0D38U && UKE_SE_DMA_RX_LEN == 0x0D3CU);
    assert(UKE_SE_DMA_RX_IRQ_STAT == 0x0D40U && UKE_SE_DMA_RX_IRQ_CLR == 0x0D44U);
    assert(UKE_SE_DMA_RX_IRQ_EN == 0x0D48U && UKE_SE_DMA_RX_IRQ_EN_SET == 0x0D4CU);
    assert(UKE_SE_DMA_RX_LEN_IN == 0x0D54U && UKE_SE_DMA_RX_FSM_RST == 0x0D58U);
    assert(UKE_I2C_DMA_THRESHOLD == 32U && UKE_I2C_DMA_BUF_BYTES == 4096U);
    assert(UKE_SE_DMA_TX_ATTR_EOT_BUF == 1U && UKE_SE_DMA_RX_ATTR_DEFAULT == 0U);
    assert(UKE_SE_DMA_IRQ_DONE == 1U && UKE_SE_DMA_IRQ_EN_MASK == 7U);
    assert(UKE_SE_DMA_RX_IRQ_ERR_MASK == 0x340U && UKE_SE_DMA_FSM_RESET == 1U);

    /* FIFO-only mode (UkeI2cShouldUseDma == 0) and M_IRQ_EN mode masking */
    assert(UkeI2cShouldUseDma(0U) == 0);
    assert(UkeI2cShouldUseDma(1U) == 0);
    assert(UKE_I2C_DMA_THRESHOLD == 32U && UkeI2cShouldUseDma(32U) == 0);
    assert(UkeI2cShouldUseDma(33U) == 0);
    assert(UkeI2cShouldUseDma(68U) == 0);
    assert(UkeI2cShouldUseDma(4096U) == 0);

    {
        uke_u32 fifoMask = UkeI2cSelectMIrqMask(0);
        uke_u32 dmaMask = UkeI2cSelectMIrqMask(1);
        assert((fifoMask & UKE_I2C_M_IRQ_FIFO_CTRL_MASK) == UKE_I2C_M_IRQ_FIFO_CTRL_MASK);
        assert((fifoMask & UKE_I2C_M_IRQ_ERROR_MASK) == UKE_I2C_M_IRQ_ERROR_MASK);
        assert((dmaMask & UKE_I2C_M_IRQ_FIFO_CTRL_MASK) == 0U);
        assert((dmaMask & UKE_I2C_M_IRQ_ERROR_MASK) == UKE_I2C_M_IRQ_ERROR_MASK);
        assert((dmaMask & UKE_M_IRQ_CMD_CANCEL) == UKE_M_IRQ_CMD_CANCEL);
    }

    /* QUPv3_0 & QUPv3_1 wrapper clock specs and GCC branch/HWCG readiness */
    {
        UKE_I2C_WRAP_CLOCK_SPEC ws;
        assert(UkeI2cGetWrapClockSpec(0x00A80000ULL, &ws) == 1);
        assert(ws.WrapPhysBase == 0x00AC0000ULL);
        assert(ws.MAhbCbcrOffset == 0x23000U && ws.SAhbCbcrOffset == 0x23004U);
        assert(ws.CoreCbcrOffset == 0x23008U && ws.Core2xCbcrOffset == 0x23018U);

        assert(UkeI2cGetWrapClockSpec(0x00A8C000ULL, &ws) == 1 && ws.WrapPhysBase == 0x00AC0000ULL);
        assert(UkeI2cGetWrapClockSpec(0x00880000ULL, &ws) == 1 && ws.WrapPhysBase == 0x008C0000ULL);
        assert(UkeI2cGetWrapClockSpec(0x0088C000ULL, &ws) == 1);
        assert(ws.WrapPhysBase == 0x008C0000ULL);
        assert(ws.MAhbCbcrOffset == 0x23150U && ws.SAhbCbcrOffset == 0x23154U);
        assert(ws.CoreCbcrOffset == 0x23158U && ws.Core2xCbcrOffset == 0x23168U);

        assert(UkeI2cGetWrapClockSpec(0x00890000ULL, &ws) == 1 && ws.WrapPhysBase == 0x008C0000ULL);
        assert(UkeI2cGetWrapClockSpec(0x00A90000ULL, &ws) == 0);
        assert(UkeI2cGetWrapClockSpec(0x0088C000ULL, NULL) == 0);

        assert(UkeI2cIsBranchClockReady(0x00004000U, 0) == 1);
        assert(UkeI2cIsBranchClockReady(0x80000000U, 0) == 0);
        assert(UkeI2cIsBranchClockReady(0x80000002U, 0) == 0);
        assert(UkeI2cIsBranchClockReady(0x80000002U, 1) == 1);
        assert(UkeI2cIsBranchClockReady(0x80000000U, 1) == 0);
    }

    /* Engine usability gate (0x0068 GENI_FW_REVISION_RO [15:8]=proto, [7:0]=minor + 0x0064 DMA_IF_EN_RO) */
    assert(UkeI2cIsEngineUsable((3U << 8), 0U) == 1);
    assert(UkeI2cIsEngineUsable(((3U << 8) | 1U), 0U) == 1);
    assert(UkeI2cIsEngineUsable(((3U << 8) | 0xA5U), 0U) == 1);
    assert(UkeI2cIsEngineUsable((0x22U << 8), 0U) == 0);
    assert(UkeI2cIsEngineUsable((3U << 8), 1U) == 0);
    assert(UkeI2cIsEngineUsable(0xFFFFFFFFU, 0xFFFFFFFFU) == 0);
    assert(UKE_SE_DMA_IRQ_EOT == 2U && UKE_SE_DMA_IRQ_SBE == 4U && UKE_SE_DMA_IRQ_RESET_DONE == 8U);
    assert(UKE_SE_DMA_TX_IRQ_ERR_MASK == 4U && UKE_GENI_STATUS_M_ACTIVE == 1U);

    printf("UKE_QUP_I2C_HOST_TEST=PASS (110 assertions passed)\n");
    return 0;
}
