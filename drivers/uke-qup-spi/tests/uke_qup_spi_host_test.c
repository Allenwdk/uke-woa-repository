// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uke_qup_spi_hw.h"

static void TestRxCopy(void)
{
    uke_u8 src[5456];
    uke_u8 dst[5456];
    uke_u32 i, in, out, length;

    for (i = 0U; i < sizeof(src); ++i) {
        src[i] = (uke_u8)((i * 17U + 31U) & 0xffU);
    }
    for (in = 0U; in < 8U; ++in) {
        for (out = 1U; out <= 8U; ++out) {
            for (length = 0U; length <= 72U; ++length) {
                memset(dst, 0xCD, sizeof(dst));
                UkeSpiCopyRx(dst + out, src + in, length);
                assert(!memcmp(dst + out, src + in, length));
                assert(dst[out - 1U] == 0xCDU && dst[out + length] == 0xCDU);
            }
            memset(dst, 0xCD, sizeof(dst));
            UkeSpiCopyRx(dst + out, src + in, 5434U);
            assert(!memcmp(dst + out, src + in, 5434U));
            assert(dst[out - 1U] == 0xCDU && dst[out + 5434U] == 0xCDU);
        }
    }
    /* RX segments spanning arbitrary MDL boundaries. */
    UkeSpiCopyRx(dst, src, 13U);
    UkeSpiCopyRx(dst + 13, src + 13, 4084U);
    UkeSpiCopyRx(dst + 4097, src + 4097, 1337U);
    assert(!memcmp(dst, src, 5434U));
}

static void TestDmaIrqs(void)
{
    UKE_SPI_DMA_IRQ irq;
    uke_u32 bit;

    /* Hardware positions are independent of the symbolic masks under test. */
    assert(UKE_SPI_M_IRQ_ERROR_MASK == 0x0EU);
    assert(UKE_M_IRQ_CMD_CANCEL == 0x10U && UKE_M_IRQ_CMD_ABORT == 0x20U);
    assert(UKE_SPI_DMA_IRQ_MASK == 5U);
    assert(UKE_SE_DMA_TX_IRQ_EN_CLR == 0xC50U && UKE_SE_DMA_RX_IRQ_EN_CLR == 0xD50U);

    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    assert(UkeSpiDmaRoutes(&irq) == 7U && irq.Master == 0x0EU);
    assert(UkeSpiDmaConsume(&irq, 2U, 2U, 1U) == UkeSpiDmaNoSource);
    assert(UkeSpiDmaConsume(&irq, 1U, 0U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaRoutes(&irq) == 5U);
    assert(UkeSpiDmaConsume(&irq, 1U, 0U, 0U) == UkeSpiDmaNoSource);
    assert(UkeSpiDmaConsume(&irq, 0U, 3U, 0U) == UkeSpiDmaComplete);
    assert(UkeSpiDmaRoutes(&irq) == 0U);
    assert(UkeSpiDmaConsume(&irq, 1U, 1U, 0U) == UkeSpiDmaNoSource);

    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    assert(UkeSpiDmaConsume(&irq, 0U, 1U, 1U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaRoutes(&irq) == 6U);
    assert(UkeSpiDmaConsume(&irq, 1U, 0U, 0U) == UkeSpiDmaComplete);
    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    assert(UkeSpiDmaConsume(&irq, 3U, 3U, 1U) == UkeSpiDmaComplete);

    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_ONLY);
    assert(UkeSpiDmaRoutes(&irq) == 6U && irq.Master == 0x0FU);
    assert(UkeSpiDmaConsume(&irq, 1U, 4U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaRoutes(&irq) == 4U);
    assert(UkeSpiDmaConsume(&irq, 0U, 0U, 1U) == UkeSpiDmaComplete);
    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_ONLY);
    assert(UkeSpiDmaConsume(&irq, 0U, 0U, 1U) == UkeSpiDmaProgress);
    assert(irq.Master == UKE_SPI_M_IRQ_ERROR_MASK);
    assert(UkeSpiDmaConsume(&irq, 1U, 0U, 0U) == UkeSpiDmaComplete);

    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_RX_ONLY);
    assert(UkeSpiDmaRoutes(&irq) == 5U && irq.Tx == 0U);
    assert(UkeSpiDmaConsume(&irq, 4U, 1U, 0U) == UkeSpiDmaComplete);
    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    assert(UkeSpiDmaConsume(&irq, 5U, 1U, 0U) == UkeSpiDmaError);
    assert(UkeSpiDmaRoutes(&irq) == 0U);
    irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    assert(UkeSpiDmaConsume(&irq, 1U, 0U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaConsume(&irq, 0U, 4U, 0U) == UkeSpiDmaError);
    for (bit = 2U; bit <= 8U; bit <<= 1) {
        irq = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_ONLY);
        assert(UkeSpiDmaConsume(&irq, 1U, 0U, bit | 1U) == UkeSpiDmaError);
        assert(UkeSpiDmaRoutes(&irq) == 0U);
    }
}

static void TestDmaDeadline(void)
{
    UKE_SPI_DMA_IRQ tx = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_ONLY);
    UKE_SPI_DMA_IRQ both = UkeSpiDmaSources(UKE_SPI_M_CMD_TX_AND_RX);
    UKE_SPI_DMA_IRQ rx = UkeSpiDmaSources(UKE_SPI_M_CMD_RX_ONLY);

    /* Pad 7 missed TX interrupt: route 6, TX DONE+EOT, master DONE, idle. */
    assert(UkeSpiDmaRoutes(&tx) == 6U);
    assert(UkeSpiDmaAtDeadline(tx, 3U, 0U, 1U, 0U) == UkeSpiDmaComplete);
    assert(UkeSpiDmaAtDeadline(tx, 3U, 0U, 1U, 1U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaAtDeadline(tx, 3U, 0U, 0U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaAtDeadline(tx, 0U, 0U, 1U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaAtDeadline(tx, 0U, 0U, 0U, 0U) == UkeSpiDmaNoSource);
    assert(UkeSpiDmaAtDeadline(tx, 7U, 0U, 1U, 0U) == UkeSpiDmaError);
    assert(UkeSpiDmaAtDeadline(tx, 3U, 0U, 9U, 0U) == UkeSpiDmaError);
    assert(UkeSpiDmaAtDeadline(rx, 0U, 3U, 0U, 0U) == UkeSpiDmaComplete);
    assert(UkeSpiDmaAtDeadline(both, 3U, 0U, 1U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaAtDeadline(both, 3U, 3U, 1U, 0U) == UkeSpiDmaComplete);
    assert(UkeSpiDmaConsume(&both, 1U, 0U, 0U) == UkeSpiDmaProgress);
    assert(UkeSpiDmaAtDeadline(both, 0U, 1U, 0U, 0U) == UkeSpiDmaComplete);
    assert(UkeSpiDmaAtDeadline(both, 0U, 5U, 0U, 0U) == UkeSpiDmaError);
    assert(UkeSpiDmaRoutes(&both) == 5U);
}

static void TestDmaTimer(void)
{
    UKE_SPI_SEQUENCE seq;

    UkeSpiSequenceBegin(&seq, 2U);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 100U, 5000000U);
    UkeSpiSequenceSetDmaCheck(&seq, 100U, 3U, 8U, 19200000U);
    assert(seq.TimerDue == 10113U && seq.Deadline == 5000100U);
    assert(UkeSpiSequenceTimer(&seq, 10112U) == UkeSpiTimerRearm);
    assert(UkeSpiSequenceTimer(&seq, 10113U) == UkeSpiTimerCheckDma);
    assert(UkeSpiSequenceTimer(&seq, 5000100U) == UkeSpiTimerExpire);
    seq.TimerDue = seq.Deadline;
    assert(UkeSpiSequenceTimer(&seq, 10114U) == UkeSpiTimerRearm);
    assert(UkeSpiSequenceTimer(&seq, 5000100U) == UkeSpiTimerExpire);

    seq.CurSegment++;
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 12000U, 5000000U);
    UkeSpiSequenceSetDmaCheck(&seq, 12000U, 5434U, 8U, 19200000U);
    assert(seq.TimerDue == 44642U);
    assert(UkeSpiSequenceTimer(&seq, 12001U) == UkeSpiTimerRearm);
    assert(UkeSpiSequenceTimer(&seq, 44642U) == UkeSpiTimerCheckDma);
    UkeSpiSequenceEnd(&seq, 1, 0);
    assert(UkeSpiSequenceTimer(&seq, 44642U) == UkeSpiTimerIgnore);

    UkeSpiSequenceBegin(&seq, 1U);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 50000U, 5000000U);
    UkeSpiSequenceSetDmaCheck(&seq, 50000U, 1048576U, 16U, 1000000U);
    assert(seq.TimerDue == seq.Deadline);
    assert(UkeSpiSequenceTimer(&seq, 5050000U) == UkeSpiTimerExpire);
}

static void TestAsyncSequence(void)
{
    UKE_SPI_SEQUENCE seq;

    UkeSpiSequenceBegin(&seq, 2U);
    assert(UkeSpiSequenceTimer(&seq, 0U) == UkeSpiTimerIgnore);
    UkeSpiSequenceArm(&seq, UkeSpiDelay, 100U, 25U);
    assert(UkeSpiSequenceTimer(&seq, 124U) == UkeSpiTimerRearm);
    assert(UkeSpiSequenceTimer(&seq, 125U) == UkeSpiTimerLaunch);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 125U, 500U);
    seq.CurSegment++;
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 500U, 500U);
    /* First segment's queued timeout cannot abort the second segment. */
    assert(UkeSpiSequenceTimer(&seq, 625U) == UkeSpiTimerRearm);
    assert(UkeSpiSequenceTimer(&seq, 1000U) == UkeSpiTimerExpire);
    UkeSpiSequenceEnd(&seq, 0, 1);
    assert(seq.Phase == UkeSpiRecovering);
    assert(UkeSpiSequenceTimer(&seq, 1001U) == UkeSpiTimerIgnore);

    UkeSpiSequenceBegin(&seq, 1U);
    assert(!seq.TransferStarted && seq.CurSegment == 0U && seq.NumSegments == 1U);
    UkeSpiSequenceArm(&seq, UkeSpiDelay, 2000U, 10U);
    UkeSpiSequenceEnd(&seq, 0, 1);
    assert(seq.Phase == UkeSpiIdle);
    assert(UkeSpiSequenceTimer(&seq, 2010U) == UkeSpiTimerIgnore);

    UkeSpiSequenceBegin(&seq, 2U);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 3000U, 500U);
    UkeSpiSequenceArm(&seq, UkeSpiDelay, 3010U, 30U);
    /* D0 exit between fragments must release CS. */
    UkeSpiSequenceEnd(&seq, 0, 1);
    assert(seq.Phase == UkeSpiRecovering);

    UkeSpiSequenceBegin(&seq, 1U);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 4000U, 500U);
    UkeSpiSequenceEnd(&seq, 1, 0);
    assert(seq.Phase == UkeSpiCancelPending);
    assert(UkeSpiSequenceTimer(&seq, 4501U) == UkeSpiTimerIgnore);
    UkeSpiSequenceEnd(&seq, 0, 1);
    assert(seq.Phase == UkeSpiRecovering);

    UkeSpiSequenceBegin(&seq, 1U);
    UkeSpiSequenceArm(&seq, UkeSpiRunning, 5000U, 500U);
    UkeSpiSequenceEnd(&seq, 0, 0);
    assert(seq.Phase == UkeSpiIdle);
    assert(UkeSpiSequenceTimer(&seq, 5500U) == UkeSpiTimerIgnore);
}

int main(void)
{
    UKE_SPI_HW_CONFIG hw;
    UKE_SPI_TARGET_PARAMS tp;
    uke_u32 tx0 = 0U, tx1 = 0U, rx0 = 0U, rx1 = 0U;
    uke_u32 div = 0U, clkCfg, w;
    uke_u8 rxBytes[4] = {0};
    const uke_u8 rawTx[4] = {0x9FU, 0x00U, 0x55U, 0xAAU};

    /* Actual SPISerialBusV2 descriptor bytes extracted from UkePeripherals.aml (SPI4 NT36532) */
    const uke_u8 acpiSpi4Desc[] = {
        0x8E, 0x1C, 0x00, 0x02, 0x00, 0x02, 0x02, 0x00,
        0x00, 0x01, 0x09, 0x00,
        0x00, 0xF8, 0x24, 0x01, /* 19,200,000 Hz */
        0x08,                   /* 8-bit */
        0x00,                   /* PhaseFirst */
        0x00,                   /* PolarityLow */
        0x00, 0x00              /* CS 0 */
    };

    assert(UkeSpiLookupHardwareConfig(0x00A90000ULL, &hw) == 1);
    assert(hw.VoteRegOffset == 0x52008U);
    assert(hw.VoteMask == ((1U << 18) | (1U << 19) | (1U << 20) | (1U << 21) | (1U << 26)));
    assert(hw.HaltRegOffset == 0x183BCU);
    assert(hw.CmdRcgrOffset == 0x183C8U);
    assert(hw.PinCount == 4U && hw.Pins[0].Pin == 16U && hw.Pins[0].Func == 1U && hw.Pins[3].Pin == 19U);
    assert(hw.SeIndex == 4U && hw.GsiProto == 1U && hw.DefaultGpii == 4U);
    assert(UkeSpiBuildTlmmCtl(0U, &hw.Pins[0]) == ((1U << 2) | (2U << 6)));

    /* GSI MMIO register offsets for EE0 GPII 0 and GPII 4 (verified against msm_gpi.ko & GpiDxe) */
    assert(UkeGsiChRegOffset(0U, 0U, UKE_GSI_CH_CONFIG) == 0x10000U);
    assert(UkeGsiChRegOffset(0U, 1U, UKE_GSI_CH_SCRATCH_1) == 0x100E0U);
    assert(UkeGsiChRegOffset(4U, 0U, UKE_GSI_CH_CONFIG) == 0x20000U);
    assert(UkeGsiChRegOffset(4U, 0U, UKE_GSI_CH_BASE_LSB) == 0x20008U);
    assert(UkeGsiChRegOffset(4U, 0U, UKE_GSI_CH_SCRATCH_0) == 0x2005CU);
    assert(UkeGsiChRegOffset(4U, 0U, UKE_GSI_CH_SCRATCH_1) == 0x20060U);
    assert(UkeGsiChRegOffset(4U, 1U, UKE_GSI_CH_CONFIG) == 0x20080U);
    assert(UkeGsiEvRegOffset(4U, UKE_GSI_EV_CONFIG) == 0x21000U);
    assert(UkeGsiEvRegOffset(4U, UKE_GSI_EV_RP_LSB) == 0x21010U);
    assert(UkeGsiEvRegOffset(4U, UKE_GSI_EV_WP_MSB) == 0x2101CU);
    assert(UkeGsiChDoorbellOffset(4U, 0U, 0U) == 0x22000U);
    assert(UkeGsiChDoorbellOffset(4U, 0U, 1U) == 0x22004U);
    assert(UkeGsiChDoorbellOffset(4U, 1U, 0U) == 0x22008U);
    assert(UkeGsiChDoorbellOffset(4U, 1U, 1U) == 0x2200CU);
    assert(UkeGsiEvDoorbellOffset(4U, 0U) == 0x22100U);
    assert(UkeGsiEvDoorbellOffset(4U, 1U) == 0x22104U);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_EE_CH_CMD) == 0x23008U);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_EE_EV_CH_CMD) == 0x23010U);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_TYPE_IRQ) == 0x23080U);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_GSI_IRQ_CLR) == 0x23110U);

    /* GSI context config words, scratch fields, commands, and state extraction */
    assert(UkeGsiBuildChConfig(1U, 0U) == 0x1000000AU);
    assert(UkeGsiBuildChConfig(0U, 0U) == 0x10000002U);
    assert(UkeGsiBuildEvConfig() == 0x10010002U);
    assert(UkeGsiBuildChScratch1(1U, 4U, 1U, 0U) == 0x00010014U);
    assert(UkeGsiBuildChScratch1(0U, 4U, 1U, 0U) == 0x00000014U);
    assert(UkeGsiBuildChScratch1(1U, 3U, 3U, 1U) == 0x00018033U);
    assert(UkeGsiBuildCmd(UKE_GSI_CMD_ALLOC, 0U) == 0x00000000U);
    assert(UkeGsiBuildCmd(UKE_GSI_CMD_START, 1U) == 0x01000001U);
    assert(UkeGsiBuildCmd(UKE_GSI_CMD_STOP, 0U) == 0x02000000U);
    assert(UkeGsiBuildCmd(UKE_GSI_CMD_RESET, 1U) == 0x09000001U);
    assert(UkeGsiBuildCmd(UKE_GSI_CMD_DEALLOC, 0U) == 0x0A000000U);
    assert(UkeGsiExtractState(0x1020000AU) == UKE_GSI_STATE_STARTED);
    assert(UkeGsiExtractState(0x10110002U) == UKE_GSI_STATE_ALLOCATED);

    /* GSI TRE CONFIG0, GO, DMA encodings & EV ring record decoding (verified against spi-msm-geni.ko / msm_gpi.ko) */
    {
        UKE_GSI_TRE tre;
        UKE_GSI_EV_INFO ev;

        UkeGsiBuildConfig0Tre(8U, 0U, 0U, 0U, 0U, 0U, 0U, 1U, &tre);
        assert(tre.Dw[0] == 0x03000004U && tre.Dw[1] == 0U && tre.Dw[2] == 0x00000001U && tre.Dw[3] == 0x00220001U);

        /* Mode 3 (CPOL=1, CPHA=1) + loopback=1 + 16-bit + dfs=2, div=4 */
        UkeGsiBuildConfig0Tre(16U, 1U, 1U, 1U, 2U, 3U, 2U, 4U, &tre);
        assert(tre.Dw[0] == 0x0300310CU && tre.Dw[1] == 0x00000302U && tre.Dw[2] == 0x00020004U && tre.Dw[3] == 0x00220001U);

        /* GO TRE: TX only, CS 0, no fragment, 64 words */
        UkeGsiBuildGoTre(UKE_SPI_M_CMD_TX_ONLY, 0U, 0U, 64U, 1U, 0U, &tre);
        assert(tre.Dw[0] == 0x00000001U && tre.Dw[1] == 0U && tre.Dw[2] == 64U && tre.Dw[3] == 0x00200001U);

        /* GO TRE: RX only, CS 1, fragment=1, 32 words */
        UkeGsiBuildGoTre(UKE_SPI_M_CMD_RX_ONLY, 1U, 1U, 32U, 0U, 1U, &tre);
        assert(tre.Dw[0] == 0x04000102U && tre.Dw[1] == 0U && tre.Dw[2] == 32U && tre.Dw[3] == 0x00200900U);

        /* GO TRE: Full Duplex, CS 0, no fragment, 16 words */
        UkeGsiBuildGoTre(UKE_SPI_M_CMD_TX_AND_RX, 0U, 0U, 16U, 1U, 1U, &tre);
        assert(tre.Dw[0] == 0x00000003U && tre.Dw[1] == 0U && tre.Dw[2] == 16U && tre.Dw[3] == 0x00200801U);

        /* TX and RX DMA TREs */
        UkeGsiBuildDmaTre(0x180123450ULL, 256U, 1U, &tre);
        assert(tre.Dw[0] == 0x80123450U && tre.Dw[1] == 0x00000001U && tre.Dw[2] == 256U && tre.Dw[3] == 0x00100200U);
        UkeGsiBuildDmaTre(0x280567890ULL, 128U, 0U, &tre);
        assert(tre.Dw[0] == 0x80567890U && tre.Dw[1] == 0x00000002U && tre.Dw[2] == 128U && tre.Dw[3] == 0x00100000U);

        /* Event ring completion decode */
        tre.Dw[0] = 0xABCDE020U;
        tre.Dw[1] = 0x00000001U;
        tre.Dw[2] = (UKE_GSI_EV_CODE_EOT << 24) | 0x00040U;
        tre.Dw[3] = (1U << 24) | (UKE_GSI_EV_TYPE_XFER_COMP << 16) | 0x0001U;
        UkeGsiDecodeEv(&tre, &ev);
        assert(ev.TrePtr == 0x00000001ABCDE020ULL);
        assert(ev.XferLen == 0x40U && ev.Code == UKE_GSI_EV_CODE_EOT);
        assert(ev.Status == 0x0001U && ev.Type == UKE_GSI_EV_TYPE_XFER_COMP && ev.ChId == 1U);
    }

    /* Packing verified against I2CDxe/SPIDxe 8-bit MSB-first constants */
    UkeSpiCalcPacking(8U, &tx0, &tx1, &rx0, &rx1);
    assert(tx0 == 0x0007F8FEU && tx1 == 0x000FFEFEU);
    assert(rx0 == 0x0007F8FEU && rx1 == 0x000FFEFEU);

    /* Clock math */
    clkCfg = UkeSpiCalcClkCfg(19200000U, 19200000U, 1U, &div);
    assert(div == 1U && clkCfg == 0x11U);
    clkCfg = UkeSpiCalcClkCfg(19200000U, 4800000U, 1U, &div);
    assert(div == 4U && clkCfg == 0x41U);
    clkCfg = UkeSpiCalcClkCfg(19200000U, 1000000U, 1U, &div);
    assert(div == 20U && clkCfg == ((20U << 4) | 1U));

    /* Word length, CPOL bit 2, CPHA bit 0, CS active high/low */
    assert(UkeSpiCalcWordLenReg(8U) == 4U);
    assert(UkeSpiCalcWordLenReg(16U) == 12U);
    assert(UkeSpiBuildCpolReg(0U, 1U) == 0x4U);
    assert(UkeSpiBuildCpolReg(0xFU, 0U) == 0xBU);
    assert(UkeSpiBuildCphaReg(1U) == 1U && UkeSpiBuildCphaReg(0U) == 0U);
    assert(UkeSpiBuildDemuxSel(2U) == 2U);
    assert(UkeSpiBuildDemuxInv(2U, 1U) == 0x4U && UkeSpiBuildDemuxInv(2U, 0U) == 0U);

    /* M_CMD0 + Fragmentation */
    assert(UkeSpiBuildMCmd0(UKE_SPI_M_CMD_TX_ONLY, 0U) == 0x08000000U);
    assert(UkeSpiBuildMCmd0(UKE_SPI_M_CMD_TX_ONLY, 1U) == 0x08000004U);
    assert(UkeSpiBuildMCmd0(UKE_SPI_M_CMD_RX_ONLY, 0U) == 0x10000000U);
    assert(UkeSpiBuildMCmd0(UKE_SPI_M_CMD_TX_AND_RX, 0U) == 0x18000000U);

    /* Little-endian FIFO packing/unpacking */
    w = UkeSpiPackFifoWord(rawTx, 4U);
    assert(w == 0xAA55009FU);
    UkeSpiUnpackFifoWord(w, rxBytes, 4U);
    assert(memcmp(rxBytes, rawTx, 4U) == 0);
    assert(UkeSpiPackFifoWord(rawTx, 3U) == 0x0055009FU);

    /* ACPI descriptor parse */
    assert(UkeSpiParseAcpiConnectionDescriptor(acpiSpi4Desc, sizeof(acpiSpi4Desc), &tp) == 1);
    assert(tp.ConnectionSpeed == 19200000U);
    assert(tp.DataBitLength == 8U);
    assert(tp.ClockPhase == 0U && tp.ClockPolarity == 0U && tp.DeviceSelection == 0U);
    assert(tp.CsActiveHigh == 0U && tp.ThreeWire == 0U);

    /* SpbCx RH_QUERY_CONNECTION_PROPERTIES_OUTPUT_BUFFER unwrapping */
    {
        uke_u8 rhBuf[8U + sizeof(acpiSpi4Desc)];
        UKE_SPI_TARGET_PARAMS tpRh;
        rhBuf[0] = 1U; rhBuf[1] = 0U; rhBuf[2] = 0U; rhBuf[3] = 0U;
        rhBuf[4] = (uke_u8)sizeof(acpiSpi4Desc); rhBuf[5] = 0U; rhBuf[6] = 0U; rhBuf[7] = 0U;
        memcpy(rhBuf + 8U, acpiSpi4Desc, sizeof(acpiSpi4Desc));

        memset(&tpRh, 0, sizeof(tpRh));
        assert(UkeSpiParseRhConnectionProperties(rhBuf, sizeof(rhBuf), &tpRh) == 1);
        assert(tpRh.ConnectionSpeed == 19200000U);
        assert(tpRh.DataBitLength == 8U && tpRh.DeviceSelection == 0U);
        assert(UkeSpiParseRhConnectionProperties(acpiSpi4Desc, sizeof(acpiSpi4Desc), &tpRh) == 0);
        assert(UkeSpiParseRhConnectionProperties(rhBuf, 19U, &tpRh) == 0);
        rhBuf[0] = 0U;
        assert(UkeSpiParseRhConnectionProperties(rhBuf, sizeof(rhBuf), &tpRh) == 0);
    }

    /* Hardware-safe HLOS GSI GPII mask (GPII 1..4 only), MMIO bounds, GCC CBCRs, and FW_REVISION_RO protocol gate */
    assert(UkeGsiIsHlosGpiiAllowed(0U) == 0);
    assert(UkeGsiIsHlosGpiiAllowed(1U) == 1);
    assert(UkeGsiIsHlosGpiiAllowed(2U) == 1);
    assert(UkeGsiIsHlosGpiiAllowed(3U) == 1);
    assert(UkeGsiIsHlosGpiiAllowed(4U) == 1);
    assert(UkeGsiIsHlosGpiiAllowed(5U) == 0);
    assert(UkeGsiIsHlosGpiiAllowed(11U) == 0);
    assert(UkeGsiIsHlosGpiiAllowed(32U) == 0);
    assert(UkeGsiIsHlosGpiiAllowed(UKE_GSI_INVALID_GPII) == 0);

    assert(UkeGsiIsHlosOffsetSafe(0x0000U) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UKE_GSI_DEBUG_PC) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UKE_GSI_SW_RF_10) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UKE_GSI_SW_RF_21) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiChRegOffset(0U, 0U, UKE_GSI_CH_CONFIG)) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiEvRegOffset(0U, UKE_GSI_EV_CONFIG)) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(0U, UKE_GSI_CNTXT_GSI_STATUS)) == 0);
    assert(UkeGsiIsHlosOffsetSafe(0x13FFCU) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiChRegOffset(1U, 0U, UKE_GSI_CH_CONFIG)) == 1);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(1U, UKE_GSI_CNTXT_GSI_STATUS)) == 1);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiChRegOffset(4U, 0U, UKE_GSI_CH_CONFIG)) == 1);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SRC_IEOB_IRQ_MSK)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SRC_IEOB_IRQ) == 0x23118U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SRC_IEOB_IRQ)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SRC_IEOB_IRQ_CLR) == 0x23128U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SRC_IEOB_IRQ_CLR)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_INTSET) == 0x23180U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_INTSET)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_MSI_BASE_LSB) == 0x23188U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_MSI_BASE_LSB)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_MSI_BASE_MSB) == 0x2318CU);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_MSI_BASE_MSB)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_INT_VEC) == 0x23190U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_INT_VEC)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_ERROR_LOG) == 0x23200U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_ERROR_LOG)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_ERROR_LOG_CLR) == 0x23210U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_ERROR_LOG_CLR)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SCRATCH_0) == 0x23400U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SCRATCH_0)) == 1);
    assert(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SCRATCH_1) == 0x23404U);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiCmdRegOffset(4U, UKE_GSI_CNTXT_SCRATCH_1)) == 1);
    assert(UkeGsiIsHlosOffsetSafe(0x23FFCU) == 1);
    assert(UkeGsiIsHlosOffsetSafe(0x14001U) == 0);
    assert(UkeGsiIsHlosOffsetSafe(0x24000U) == 0);
    assert(UkeGsiIsHlosOffsetSafe(UkeGsiChRegOffset(5U, 0U, UKE_GSI_CH_CONFIG)) == 0);

    assert(UkeSpiIsBranchClockReady(0x00004000U, 0) == 1);
    assert(UkeSpiIsBranchClockReady(0x00004000U, 1) == 1);
    assert(UkeSpiIsBranchClockReady(0x80004000U, 0) == 0);
    assert(UkeSpiIsBranchClockReady(0x80004000U, 1) == 0);
    assert(UkeSpiIsBranchClockReady(0x80000002U, 0) == 0);
    assert(UkeSpiIsBranchClockReady(0x80000002U, 1) == 1);

    assert(UkeSpiIsEngineUsable(0x00000100U) == 1);
    assert(UkeSpiIsEngineUsable(0x00000101U) == 1);
    assert(UkeSpiIsEngineUsable(0x00000000U) == 0);
    assert(UkeSpiIsEngineUsable(0x00000200U) == 0);
    assert(UkeSpiIsEngineUsable(0x00000300U) == 0);
    assert(UkeSpiIsEngineUsable(0x00002200U) == 0);

    /* GCC RCG2 DFS frequency estimation, GPLL0 vote predicate, and DFS slot matching */
    {
        UKE_SPI_DFS_SLOT dfs[UKE_RCG2_DFS_SLOTS];
        UKE_SPI_DFS_SLOT highOnly[UKE_RCG2_DFS_SLOTS];
        UKE_SPI_DFS_SELECTION sel;
        uke_u32 nReg737 = (~(15625U - 384U)) & 0xFFFFU;
        uke_u32 nReg147 = (~(15625U - 768U)) & 0xFFFFU;
        uke_u32 nReg48  = (~(25U - 4U)) & 0xFFFFU;

        memset(dfs, 0, sizeof(dfs));
        memset(highOnly, 0, sizeof(highOnly));

        assert(UkeSpiRcgSrcNeedsGpll0(0x0000U) == 0);
        assert(UkeSpiRcgSrcNeedsGpll0(0x0101U) == 1);
        assert(UkeSpiRcgSrcNeedsGpll0(0x0601U) == 1);
        assert(UkeSpiRcgSrcNeedsGpll0(0x2601U) == 1);
        assert(UkeSpiRcgSrcNeedsGpll0(0x0500U) == 0);

        assert(UkeSpiEstimateFreqFromRcg(0x0000U, 0U, 0U) == 19200000U);
        assert(UkeSpiEstimateFreqFromRcg(0x0001U, 0U, 0U) == 19200000U);
        assert(UkeSpiEstimateFreqFromRcg(0x2601U, 384U, nReg737) == 7372800U);
        assert(UkeSpiEstimateFreqFromRcg(0x2601U, 768U, nReg147) == 14745600U);
        assert(UkeSpiEstimateFreqFromRcg(0x0607U, 0U, 0U) == 75000000U);
        assert(UkeSpiEstimateFreqFromRcg(0x010BU, 0U, 0U) == 100000000U);
        assert(UkeSpiEstimateFreqFromRcg(0x0109U, 0U, 0U) == 120000000U);
        assert(UkeSpiEstimateFreqFromRcg(0x0101U, 0U, 0U) == 600000000U);

        dfs[0].CfgRcgr = 0x0101U; dfs[0].RateHz = UkeSpiEstimateFreqFromRcg(dfs[0].CfgRcgr, 0U, 0U);
        dfs[1].CfgRcgr = 0x0109U; dfs[1].RateHz = UkeSpiEstimateFreqFromRcg(dfs[1].CfgRcgr, 0U, 0U);
        dfs[2].CfgRcgr = 0x0001U; dfs[2].RateHz = UkeSpiEstimateFreqFromRcg(dfs[2].CfgRcgr, 0U, 0U);
        dfs[3].CfgRcgr = 0x2601U; dfs[3].MVal = 384U; dfs[3].NVal = nReg737; dfs[3].RateHz = UkeSpiEstimateFreqFromRcg(dfs[3].CfgRcgr, dfs[3].MVal, dfs[3].NVal);
        dfs[4].CfgRcgr = 0x2601U; dfs[4].MVal = 768U; dfs[4].NVal = nReg147; dfs[4].RateHz = UkeSpiEstimateFreqFromRcg(dfs[4].CfgRcgr, dfs[4].MVal, dfs[4].NVal);
        dfs[5].CfgRcgr = 0x2601U; dfs[5].MVal = 4U;   dfs[5].NVal = nReg48;  dfs[5].RateHz = UkeSpiEstimateFreqFromRcg(dfs[5].CfgRcgr, dfs[5].MVal, dfs[5].NVal);
        dfs[6].CfgRcgr = 0x010BU; dfs[6].RateHz = UkeSpiEstimateFreqFromRcg(dfs[6].CfgRcgr, 0U, 0U);
        dfs[7].CfgRcgr = 0x0607U; dfs[7].RateHz = UkeSpiEstimateFreqFromRcg(dfs[7].CfgRcgr, 0U, 0U);

        assert(UkeSpiSelectDfsSlot(dfs, UKE_RCG2_DFS_SLOTS, 19200000U, &sel) == 1);
        assert(sel.Slot == 2U && sel.CoreHz == 19200000U && sel.ClkDiv == 1U && sel.ActualHz == 19200000U);
        assert(UkeSpiSelectDfsSlot(dfs, UKE_RCG2_DFS_SLOTS, 9600000U, &sel) == 1);
        assert(sel.Slot == 2U && sel.CoreHz == 19200000U && sel.ClkDiv == 2U && sel.ActualHz == 9600000U);
        assert(UkeSpiSelectDfsSlot(dfs, UKE_RCG2_DFS_SLOTS, 1000000U, &sel) == 1);
        assert(sel.Slot == 5U && sel.CoreHz == 48000000U && sel.ClkDiv == 48U && sel.ActualHz == 1000000U);
        assert(UkeSpiSelectDfsSlot(dfs, UKE_RCG2_DFS_SLOTS, 50000000U, &sel) == 1);
        assert(sel.Slot == 6U && sel.CoreHz == 100000000U && sel.ClkDiv == 2U && sel.ActualHz == 50000000U);

        highOnly[0].CfgRcgr = 0x0101U;
        highOnly[0].RateHz = 600000000U;
        assert(UkeSpiSelectDfsSlot(highOnly, UKE_RCG2_DFS_SLOTS, 19200000U, &sel) == 1);
        assert(sel.Slot == 0U && sel.ClkDiv == 32U && sel.ActualHz == 18750000U);

        assert(UkeSpiSelectDfsSlot(0, UKE_RCG2_DFS_SLOTS, 19200000U, &sel) == 0);
        assert(UkeSpiSelectDfsSlot(dfs, 0U, 19200000U, &sel) == 0);
        assert(UkeSpiSelectDfsSlot(dfs, UKE_RCG2_DFS_SLOTS, 19200000U, 0) == 0);
        assert(UkeSpiSelectDfsSlot(highOnly + 1U, 1U, 19200000U, &sel) == 0);
    }

    /* GENI SE_DMA register offsets and apps_smmu SID 0xA3 bypass helpers */
    {
        uke_u32 numSmrg = 0U, numCb = 0U, pageSize = 0U, globalSize = 0U;

        assert(UKE_SE_DMA_TX_PTR_L == 0x0C30U && UKE_SE_DMA_TX_LEN == 0x0C3CU && UKE_SE_DMA_TX_FSM_RST == 0x0C58U);
        assert(UKE_SE_DMA_RX_PTR_L == 0x0D30U && UKE_SE_DMA_RX_LEN == 0x0D3CU && UKE_SE_DMA_RX_FSM_RST == 0x0D58U);
        assert(UkeSmmuBuildSmr(UKE_SM7675_QUP0_SMMU_SID) == 0x800000A3U);
        assert(UkeSmmuBuildS2crTranslate(70U) == 70U);
        /* 4KB page, NUMPAGENDXB=3 (16 pages = 0x10000), 128 SMRG, 71 CB */
        assert(UkeSmmuDecodeGeometry(128U, (3U << 28) | 71U, &numSmrg, &numCb, &pageSize, &globalSize) == 1);
        assert(numSmrg == 128U && numCb == 71U && pageSize == 0x1000U && globalSize == 0x10000U);
        /* 64KB page, NUMPAGENDXB=0 (2 pages = 0x20000), 64 SMRG, 32 CB */
        assert(UkeSmmuDecodeGeometry(64U, (1U << 31) | 32U, &numSmrg, &numCb, &pageSize, &globalSize) == 1);
        assert(numSmrg == 64U && numCb == 32U && pageSize == 0x10000U && globalSize == 0x20000U);
        /* Reject invalid 0 SMRG / 0 CB */
        assert(UkeSmmuDecodeGeometry(0U, 71U, &numSmrg, &numCb, &pageSize, &globalSize) == 0);
        assert(UkeSmmuDecodeGeometry(128U, 0U, &numSmrg, &numCb, &pageSize, &globalSize) == 0);
    }

    {
        uke_u32 index;
        const uke_u64 base = 0x1FFFFFC00ULL;
        assert(UkeGsiEventProducerIndex(base, base, &index) && index == 0U);
        assert(UkeGsiEventProducerIndex(base, base + UKE_GSI_RING_BYTES - UKE_GSI_TRE_SIZE, &index) &&
               index == UKE_GSI_RING_ELEMS - 1U);
        assert(UkeGsiEventProducerIndex(base, base, &index) && index == 0U);
        assert(!UkeGsiEventProducerIndex(base, base + 1U, &index));
        assert(!UkeGsiEventProducerIndex(base, base - UKE_GSI_TRE_SIZE, &index));
        assert(!UkeGsiEventProducerIndex(base, base + UKE_GSI_RING_BYTES, &index));
    }

    {
        uke_u32 consumer = 62U;
        const uke_u32 snapshot = 1U;
        uke_u32 activeProducer = snapshot;
        uke_u32 count = 0U;
        while (UkeGsiEventBatchStep(consumer, snapshot, count, 100U + count, 110U) ==
               UKE_GSI_BATCH_CONSUME) {
            consumer = (consumer + 1U) % UKE_GSI_RING_ELEMS;
            activeProducer = (activeProducer + 1U) % UKE_GSI_RING_ELEMS;
            ++count;
        }
        assert(consumer == 1U && count == 3U && activeProducer != snapshot);
        assert(UkeGsiEventBatchStep(consumer, activeProducer, 0U, 110U, 110U) == UKE_GSI_BATCH_TIMEOUT);
        assert(UkeGsiEventBatchStep(consumer, activeProducer, UKE_GSI_RING_ELEMS, 109U, 110U) ==
               UKE_GSI_BATCH_COMPLETE);
    }
    TestRxCopy();
    TestDmaIrqs();
    TestDmaDeadline();
    TestDmaTimer();
    TestAsyncSequence();
    printf("UKE_QUP_SPI_HOST_TEST=PASS (including DMA IRQ and request lifecycle)\n");
    return 0;
}
