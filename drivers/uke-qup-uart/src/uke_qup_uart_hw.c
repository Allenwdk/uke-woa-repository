// SPDX-License-Identifier: MIT
#include "uke_qup_uart_hw.h"

/*
 * Known QUPv3 UART SE controller hardware tables verified against
 * UkePeripherals.asl, uke-cliffs7-board.dts, pinctrl-cliffs.c, and gcc-cliffs.c.
 */
static const UKE_UART_HW_CONFIG g_UkeUartConfigs[] = {
    {
        /* UAR6 (ACPI\UKEU0006): QUPv3_0 SE5 debug 2-wire UART @ 0x00A94000 */
        UKE_UART_UAR6_BASE_PHYS,
        0x52008U,
        (1U << 18) | (1U << 19) | (1U << 20) | (1U << 21) | (1U << 27),
        0x18500U,
        0x184F4U,
        UKE_FALSE,
        UKE_TRUE,
        2U,
        {
            { 22U, 1U, 0U, 0U, 0U }, /* GPIO 22: qup0_se5_l2 TX, func 1, bias-disable, 2mA */
            { 23U, 1U, 0U, 0U, 0U }, /* GPIO 23: qup0_se5_l3 RX, func 1, bias-disable, 2mA */
            { 0U,  0U, 0U, 0U, 0U },
            { 0U,  0U, 0U, 0U, 0U },
        }
    },
    {
        /* BT HSUART: QUPv3_1 SE2 4-wire UART @ 0x00888000 */
        UKE_UART_BT_BASE_PHYS,
        0x52010U,
        (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 6),
        0x1E280U,
        0x1E274U,
        UKE_TRUE,
        UKE_FALSE,
        4U,
        {
            { 40U, 1U, 0U, 0U, 0U }, /* GPIO 40: qup1_se2_l0 CTS, func 1 */
            { 41U, 1U, 0U, 0U, 0U }, /* GPIO 41: qup1_se2_l1 RTS, func 1 */
            { 42U, 1U, 0U, 0U, 0U }, /* GPIO 42: qup1_se2_l2 TX,  func 1 */
            { 43U, 1U, 0U, 0U, 0U }, /* GPIO 43: qup1_se2_l3 RX,  func 1 */
        }
    }
};

/*
 * ftbl_gcc_qupv3_wrap0_s3_clk_src / wrap1_s2_clk_src verified in gcc-cliffs.c:
 *   parent 0 = BI_TCXO       (19.2 MHz)
 *   parent 1 = GPLL0_MAIN    (600 MHz)
 *   parent 6 = GPLL0_EVEN    (300 MHz)
 */
static const UKE_UART_RCG_ENTRY g_UkeUartRcgTable[] = {
    {  7372800U, 6U, 1U,  384U, 15625U },
    { 14745600U, 6U, 1U,  768U, 15625U },
    { 19200000U, 0U, 1U,    0U,     0U },
    { 29491200U, 6U, 1U, 1536U, 15625U },
    { 32000000U, 6U, 1U,    8U,    75U },
    { 48000000U, 6U, 1U,    4U,    25U },
    { 51200000U, 6U, 1U,   64U,   375U },
    { 64000000U, 6U, 1U,   16U,    75U },
    { 75000000U, 6U, 4U,    0U,     0U },
    { 80000000U, 6U, 1U,    4U,    15U },
    { 96000000U, 6U, 1U,    8U,    25U },
    {100000000U, 1U, 6U,    0U,     0U }
};

static uke_u32 UkeUartPackVec10(
    _In_ uke_u32 StartBit,
    _In_ uke_bool MsbToLsb,
    _In_ uke_u32 WordLenBits,
    _In_ uke_bool StopBit
    )
{
    return ((StartBit & 0x1FU) << 5) |
           ((MsbToLsb ? 1U : 0U) << 4) |
           (((WordLenBits - 1U) & 0x7U) << 1) |
           (StopBit ? 1U : 0U);
}

uke_bool UkeUartLookupConfig(_In_ uke_u64 SeBasePhys, _Out_ UKE_UART_HW_CONFIG *OutCfg)
{
    uke_u32 i;
    uke_u32 count = (uke_u32)(sizeof(g_UkeUartConfigs) / sizeof(g_UkeUartConfigs[0]));

    if (OutCfg == 0) {
        return UKE_FALSE;
    }

    for (i = 0; i < count; ++i) {
        if (g_UkeUartConfigs[i].SeBasePhys == SeBasePhys) {
            *OutCfg = g_UkeUartConfigs[i];
            return UKE_TRUE;
        }
    }

    return UKE_FALSE;
}

uke_bool UkeUartGetWrapClockSpec(_In_ uke_u64 SeBasePhys, _Out_ UKE_UART_WRAP_CLOCK_SPEC *OutSpec)
{
    if (OutSpec == 0) {
        return UKE_FALSE;
    }

    if (SeBasePhys == UKE_UART_UAR6_BASE_PHYS) {
        OutSpec->MAhbCbcrOffset = UKE_GCC_QUPV3_WRAP0_M_AHB_CBCR;
        OutSpec->SAhbCbcrOffset = UKE_GCC_QUPV3_WRAP0_S_AHB_CBCR;
        OutSpec->CoreCbcrOffset = UKE_GCC_QUPV3_WRAP0_CORE_CBCR;
        OutSpec->Core2xCbcrOffset = UKE_GCC_QUPV3_WRAP0_CORE_2X_CBCR;
        return UKE_TRUE;
    }

    if (SeBasePhys == UKE_UART_BT_BASE_PHYS) {
        OutSpec->MAhbCbcrOffset = UKE_GCC_QUPV3_WRAP1_M_AHB_CBCR;
        OutSpec->SAhbCbcrOffset = UKE_GCC_QUPV3_WRAP1_S_AHB_CBCR;
        OutSpec->CoreCbcrOffset = UKE_GCC_QUPV3_WRAP1_CORE_CBCR;
        OutSpec->Core2xCbcrOffset = UKE_GCC_QUPV3_WRAP1_CORE_2X_CBCR;
        return UKE_TRUE;
    }

    return UKE_FALSE;
}

uke_bool UkeUartIsBranchClockReady(_In_ uke_u32 CbcrVal, _In_ uke_bool AllowHwCtl)
{
    if ((CbcrVal & UKE_GCC_CBCR_CLK_OFF) == 0U) {
        return UKE_TRUE;
    }
    if (AllowHwCtl && ((CbcrVal & UKE_GCC_CBCR_HW_CTL) != 0U)) {
        return UKE_TRUE;
    }
    return UKE_FALSE;
}

uke_u32 UkeUartBuildTlmmPinConfig(_In_ const UKE_UART_PIN_SPEC *PinSpec)
{
    if (PinSpec == 0) {
        return 0U;
    }

    return (((uke_u32)PinSpec->OutputEnable & 0x1U) << 9) |
           (((uke_u32)PinSpec->DriveIdx & 0x7U) << 6) |
           (((uke_u32)PinSpec->Func & 0xFU) << 2) |
           ((uke_u32)PinSpec->Pull & 0x3U);
}

uke_u32 UkeUartBuildTlmmCtl(_In_ uke_u32 OldCtl, _In_ const UKE_UART_PIN_SPEC *PinSpec)
{
    return (OldCtl & ~UKE_TLMM_CFG_MASK) | (UkeUartBuildTlmmPinConfig(PinSpec) & UKE_TLMM_CFG_MASK);
}

void UkeUartBuildPacking8Bit(
    _In_ uke_bool MsbToLsb,
    _Out_ uke_u32 *OutCfg0,
    _Out_ uke_u32 *OutCfg1
    )
{
    uke_u32 v[4];
    uke_u32 i;

    for (i = 0; i < 4U; ++i) {
        uke_u32 startBit = MsbToLsb ? (((i + 1U) * 8U) - 1U) : (i * 8U);
        v[i] = UkeUartPackVec10(startBit, MsbToLsb, 8U, (i == 3U) ? UKE_TRUE : UKE_FALSE);
    }

    if (OutCfg0 != 0) {
        *OutCfg0 = v[0] | (v[1] << 10);
    }
    if (OutCfg1 != 0) {
        *OutCfg1 = v[2] | (v[3] << 10);
    }
}

uke_u32 UkeUartComputeDivForSourceClock(
    _In_ uke_u32 SourceHz,
    _In_ uke_u32 BaudRate,
    _Out_opt_ uke_u32 *OutSerClkCfg
    )
{
    uke_u64 reqCore = (uke_u64)BaudRate * (uke_u64)UKE_UART_OVERSAMPLING;
    uke_u32 div;

    if (SourceHz == 0U || BaudRate == 0U || reqCore == 0ULL) {
        if (OutSerClkCfg != 0) {
            *OutSerClkCfg = 0U;
        }
        return 0U;
    }

    div = (uke_u32)(((uke_u64)SourceHz + (reqCore / 2ULL)) / reqCore);
    if (div == 0U) {
        div = 1U;
    }
    /* Match hardware 12-bit divider field safely */
    if (div > 0x0FFFU) {
        div = 0x0FFFU;
    }

    if (OutSerClkCfg != 0) {
        *OutSerClkCfg = (div << UKE_SER_CLK_DIV_SHIFT) | UKE_SER_CLK_EN;
    }

    return div;
}

uke_bool UkeUartPlanBaudClock(
    _In_ uke_u32 BaudRate,
    _Out_ UKE_UART_CLOCK_PLAN *OutPlan
    )
{
    uke_u64 reqCore64;
    uke_u32 reqCore;
    uke_u32 count = (uke_u32)(sizeof(g_UkeUartRcgTable) / sizeof(g_UkeUartRcgTable[0]));
    uke_u32 bestIdx = 0U;
    uke_u64 bestErrScaled = 0xFFFFFFFFFFFFFFFFULL;
    uke_u32 bestDiv = 1U;
    uke_u32 i;

    if (OutPlan == 0 || BaudRate < 110U || BaudRate > 4000000U) {
        return UKE_FALSE;
    }

    reqCore64 = (uke_u64)BaudRate * (uke_u64)UKE_UART_OVERSAMPLING;
    if (reqCore64 > 100000000ULL) {
        return UKE_FALSE;
    }
    reqCore = (uke_u32)reqCore64;

    /* Select lowest-frequency RCG2 table entry >= reqCore that minimizes baud error */
    for (i = 0; i < count; ++i) {
        uke_u32 freq = g_UkeUartRcgTable[i].FreqHz;
        uke_u32 div;
        uke_u64 actual;
        uke_u64 diff;
        uke_u64 errScaled;

        if (freq < reqCore) {
            continue;
        }

        div = (uke_u32)(((uke_u64)freq + (reqCore / 2ULL)) / reqCore);
        if (div == 0U || div > 0x0FFFU) {
            continue;
        }

        actual = (uke_u64)freq / ((uke_u64)div * (uke_u64)UKE_UART_OVERSAMPLING);
        diff = (actual >= (uke_u64)BaudRate) ? (actual - (uke_u64)BaudRate) : ((uke_u64)BaudRate - actual);
        /* Scaled error in ppm * 16 + tiny tie-break favoring lowest matching clock freq */
        errScaled = ((diff * 1000000ULL) / (uke_u64)BaudRate) * 16ULL + (uke_u64)i;
        if (errScaled < bestErrScaled) {
            bestErrScaled = errScaled;
            bestIdx = i;
            bestDiv = div;
        }
    }

    if (bestErrScaled == 0xFFFFFFFFFFFFFFFFULL) {
        return UKE_FALSE;
    }

    {
        const UKE_UART_RCG_ENTRY *e = &g_UkeUartRcgTable[bestIdx];
        uke_u32 hidDiv = (e->PreDiv > 0U) ? ((2U * (uke_u32)e->PreDiv) - 1U) : 0U;
        uke_u32 mode = (e->N != 0U) ? 2U : 0U;

        OutPlan->BaudRate = BaudRate;
        OutPlan->ReqCoreHz = reqCore;
        OutPlan->RcgFreqHz = e->FreqHz;
        OutPlan->CfgRcgr = ((mode & 0x3U) << 12) |
                           (((uke_u32)e->SrcSel & 0x7U) << 8) |
                           (hidDiv & 0x1FU);
        OutPlan->MVal = (uke_u32)e->M;
        OutPlan->NVal = (e->N != 0U) ? ((~(uke_u32)(e->N - e->M)) & 0xFFFFU) : 0U;
        OutPlan->DVal = (e->N != 0U) ? ((~(uke_u32)e->N) & 0xFFFFU) : 0U;
        OutPlan->SerClkDiv = bestDiv;
        OutPlan->SerClkCfg = (bestDiv << UKE_SER_CLK_DIV_SHIFT) | UKE_SER_CLK_EN;
        OutPlan->ActualBaud = e->FreqHz / (bestDiv * UKE_UART_OVERSAMPLING);
    }

    return UKE_TRUE;
}

uke_u32 UkeUartEstimateFreqFromRcg(
    _In_ uke_u32 CfgRcgr,
    _In_ uke_u32 MReg,
    _In_ uke_u32 NReg
    )
{
    uke_u32 srcSel = (CfgRcgr >> 8) & 0x7U;
    uke_u32 hidDiv = CfgRcgr & 0x1FU;
    uke_u32 mode = (CfgRcgr >> 12) & 0x3U;
    uke_u64 parentHz = 0ULL;
    uke_u64 rate;

    if (srcSel == 0U) {
        parentHz = 19200000ULL;
    } else if (srcSel == 1U) {
        parentHz = 600000000ULL;
    } else if (srcSel == 6U) {
        parentHz = 300000000ULL;
    } else {
        return 0U;
    }

    /* RCG2 half-integer divider: hidDiv 0 or 1 means bypass (/1); otherwise (hidDiv + 1) / 2 */
    rate = (hidDiv <= 1U) ? parentHz : ((parentHz * 2ULL) / (uke_u64)(hidDiv + 1U));

    if (mode != 0U) {
        uke_u32 m = MReg & 0xFFFFU;
        uke_u32 nMinusM = (~NReg) & 0xFFFFU;
        uke_u32 n = m + nMinusM;
        if (m > 0U && n > 0U) {
            rate = (rate * (uke_u64)m) / (uke_u64)n;
        }
    }

    return (uke_u32)rate;
}

uke_bool UkeUartSelectDfsSlot(
    _In_ const uke_u32 CfgRegs[UKE_RCG2_DFS_SLOTS],
    _In_ const uke_u32 MRegs[UKE_RCG2_DFS_SLOTS],
    _In_ const uke_u32 NRegs[UKE_RCG2_DFS_SLOTS],
    _In_ uke_u32 BaudRate,
    _Out_ UKE_UART_DFS_SLOT_SELECT *OutSelect
    )
{
    uke_u64 reqCore;
    uke_u64 bestScore = 0xFFFFFFFFFFFFFFFFULL;
    UKE_UART_DFS_SLOT_SELECT best;
    uke_bool found = UKE_FALSE;
    uke_u32 slot;

    if (CfgRegs == 0 || MRegs == 0 || NRegs == 0 || OutSelect == 0 ||
        BaudRate < 110U || BaudRate > 4000000U) {
        return UKE_FALSE;
    }

    reqCore = (uke_u64)BaudRate * (uke_u64)UKE_UART_OVERSAMPLING;
    best.Slot = 0U;
    best.CoreHz = 0U;
    best.SerClkDiv = 0U;
    best.SerClkCfg = 0U;
    best.ActualBaud = 0U;

    for (slot = 0U; slot < UKE_RCG2_DFS_SLOTS; ++slot) {
        uke_u32 slotHz = UkeUartEstimateFreqFromRcg(CfgRegs[slot], MRegs[slot], NRegs[slot]);
        uke_u32 serClkCfg = 0U;
        uke_u32 div;
        uke_u64 actual;
        uke_u64 diff;
        uke_u64 errPpm;
        uke_u64 underPenalty;
        uke_u64 khzTerm;
        uke_u64 score;

        if (slotHz == 0U) {
            continue;
        }

        div = UkeUartComputeDivForSourceClock(slotHz, BaudRate, &serClkCfg);
        if (div == 0U) {
            continue;
        }

        actual = (uke_u64)slotHz / ((uke_u64)div * (uke_u64)UKE_UART_OVERSAMPLING);
        diff = (actual >= (uke_u64)BaudRate) ? (actual - (uke_u64)BaudRate) : ((uke_u64)BaudRate - actual);
        errPpm = (diff * 1000000ULL) / (uke_u64)BaudRate;
        if (errPpm > 0xFFFFFFULL) {
            errPpm = 0xFFFFFFULL;
        }
        underPenalty = ((uke_u64)slotHz < reqCore) ? (1ULL << 52) : 0ULL;
        khzTerm = (uke_u64)(slotHz / 1000U);
        if (khzTerm > 0xFFFFFFULL) {
            khzTerm = 0xFFFFFFULL;
        }
        score = underPenalty | (errPpm << 28) | (khzTerm << 4) | (uke_u64)(slot & 0xFU);

        if (!found || score < bestScore) {
            bestScore = score;
            best.Slot = slot;
            best.CoreHz = slotHz;
            best.SerClkDiv = div;
            best.SerClkCfg = serClkCfg;
            best.ActualBaud = (uke_u32)actual;
            found = UKE_TRUE;
        }
    }

    if (!found) {
        return UKE_FALSE;
    }

    *OutSelect = best;
    return UKE_TRUE;
}

uke_bool UkeUartBuildLineRegs(
    _In_ const UKE_UART_LINE_CONFIG *LineCfg,
    _Out_ UKE_UART_REG_FRAME *OutRegs
    )
{
    uke_u32 parityField = 0U;
    uke_bool parityEnable = UKE_FALSE;

    if (LineCfg == 0 || OutRegs == 0) {
        return UKE_FALSE;
    }
    if (LineCfg->BaudRate < 110U || LineCfg->BaudRate > 4000000U) {
        return UKE_FALSE;
    }
    if (LineCfg->DataBits < 5U || LineCfg->DataBits > 8U) {
        return UKE_FALSE;
    }
    if (LineCfg->StopBits > UKE_UART_STOP_2) {
        return UKE_FALSE;
    }
    if (LineCfg->StopBits == UKE_UART_STOP_1_5 && LineCfg->DataBits != 5U) {
        return UKE_FALSE;
    }
    if (LineCfg->StopBits == UKE_UART_STOP_2 && LineCfg->DataBits == 5U) {
        return UKE_FALSE;
    }

    switch (LineCfg->Parity) {
    case UKE_UART_PARITY_NONE:
        parityEnable = UKE_FALSE;
        parityField = 0U;
        break;
    case UKE_UART_PARITY_EVEN:
        parityEnable = UKE_TRUE;
        parityField = 1U;
        break;
    case UKE_UART_PARITY_ODD:
        parityEnable = UKE_TRUE;
        parityField = 3U;
        break;
    case UKE_UART_PARITY_SPACE:
        parityEnable = UKE_TRUE;
        parityField = 5U;
        break;
    case UKE_UART_PARITY_MARK:
        parityEnable = UKE_TRUE;
        parityField = 7U;
        break;
    default:
        return UKE_FALSE;
    }

    OutRegs->TxTransCfg = (parityEnable ? UKE_UART_TX_PARITY_EN : 0U) |
                          (LineCfg->CtsFlowControl ? 0U : UKE_UART_TX_CTS_MASK);
    OutRegs->RxTransCfg = parityEnable ? UKE_UART_RX_PARITY_EN : 0U;
    OutRegs->TxParityCfg = parityField;
    OutRegs->RxParityCfg = parityField;
    OutRegs->TxWordLen = (uke_u32)LineCfg->DataBits;
    OutRegs->RxWordLen = (uke_u32)LineCfg->DataBits;
    OutRegs->TxStopBitLen = (uke_u32)LineCfg->StopBits;
    OutRegs->LoopbackCfg = LineCfg->Loopback ? 3U : 0U;

    UkeUartBuildPacking8Bit(UKE_FALSE, &OutRegs->TxPackingCfg0, &OutRegs->TxPackingCfg1);
    OutRegs->RxPackingCfg0 = OutRegs->TxPackingCfg0;
    OutRegs->RxPackingCfg1 = OutRegs->TxPackingCfg1;

    return UKE_TRUE;
}

uke_u32 UkeUartDecodeRxFifoBytes(_In_ uke_u32 RxFifoStatus)
{
    uke_u32 wc = RxFifoStatus & UKE_FIFO_WC_MASK;
    uke_u32 lastPartial = (RxFifoStatus & UKE_RX_FIFO_LAST_PARTIAL) ? 1U : 0U;
    uke_u32 lastValid = (RxFifoStatus >> UKE_RX_FIFO_LAST_VALID_SHIFT) & UKE_RX_FIFO_LAST_VALID_MASK;
    uke_u32 tailBytes;

    if (wc == 0U) {
        return 0U;
    }

    tailBytes = (lastPartial != 0U && lastValid != 0U && lastValid <= 4U) ? lastValid : 4U;
    return ((wc - 1U) * 4U) + tailBytes;
}

void UkeUartExtractFifoWord(
    _In_ uke_u32 WordVal,
    _In_ uke_u32 ValidBytes,
    _Out_writes_all_(ValidBytes) uke_u8 *Dst
    )
{
    uke_u32 i;
    uke_u32 count = (ValidBytes > 4U) ? 4U : ValidBytes;

    if (Dst == 0) {
        return;
    }

    for (i = 0; i < count; ++i) {
        Dst[i] = (uke_u8)((WordVal >> (i * 8U)) & 0xFFU);
    }
}

uke_u32 UkeUartPackTxWord(
    _In_reads_(ByteCount) const uke_u8 *Src,
    _In_ uke_u32 ByteCount
    )
{
    uke_u32 word = 0U;
    uke_u32 count = (ByteCount > 4U) ? 4U : ByteCount;
    uke_u32 i;

    if (Src == 0) {
        return 0U;
    }

    for (i = 0; i < count; ++i) {
        word |= ((uke_u32)Src[i]) << (i * 8U);
    }
    return word;
}

uke_u32 UkeUartComputeRxWatermark(_In_ uke_u32 RxFifoWords, _In_ uke_bool IsConsoleUart)
{
    if (RxFifoWords <= 2U) {
        return 1U;
    }
    if (IsConsoleUart) {
        return 2U;
    }
    return RxFifoWords / 2U;
}

uke_u32 UkeUartComputeRfrWatermark(_In_ uke_u32 RxFifoWords)
{
    if (RxFifoWords <= 4U) {
        return 1U;
    }
    return RxFifoWords - 4U;
}
