// SPDX-License-Identifier: MIT
#include "uke_camera_hw_internal.h"

/* =========================================================================
 * CCI0 Master 1 Queue 1 Polled I2C Engine (100 kHz Standard Mode @ 37.5 MHz)
 * ========================================================================= */

void UkeCamCciClearIrqs(volatile uke_u8 *cciBase)
{
    UkeCamWr32(cciBase, UKE_CCI_IRQ_CLEAR_0, 0xFFFFFFFFU);
    UkeCamWr32(cciBase, UKE_CCI_IRQ_CLEAR_1, 0xFFFFFFFFU);
    UkeCamWr32(cciBase, UKE_CCI_IRQ_GLOBAL_CLEAR, 1U);
    UkeCamBarrier();
}

uke_u32 UkeCamCciWaitIrq0(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 waitMask,
    uke_u32 *outIrq0
)
{
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CCI_TIMEOUT_MS * 1000ULL);
    uke_u32 irq0 = 0U;

    for (;;) {
        irq0 = UkeCamRd32(ctx->Mmio.CciBase, UKE_CCI_IRQ_STATUS_0);
        if (irq0 == 0xFFFFFFFFU) {
            *outIrq0 = irq0;
            return UKE_CAM_HW_ERR_CCI_BUS_ERROR;
        }
        if ((irq0 & waitMask) != 0U) {
            *outIrq0 = irq0;
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            *outIrq0 = irq0;
            return UKE_CAM_HW_ERR_CCI_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_CCI_POLL_STEP_US, &fallbackUs);
    }
}

static uke_u32 UkeCamCciSoftReset(UKE_CAM_HW_CTX *ctx, int fullReset, uke_u32 *outIrq0)
{
    volatile uke_u8 *cci = ctx->Mmio.CciBase;
    uke_u32 err;

    /* Polled mode: keep GIC IRQ outputs masked to avoid unhandled IRQ storms */
    UkeCamWr32(cci, UKE_CCI_IRQ_MASK_0, 0U);
    UkeCamWr32(cci, UKE_CCI_IRQ_MASK_1, 0U);
    UkeCamCciClearIrqs(cci);

    if (fullReset) {
        UkeCamWr32(cci, UKE_CCI_RESET_CMD, UKE_CCI_RESET_ALL_RMSK);
        UkeCamWr32(cci, UKE_CCI_RESET_CMD, 1U);
    } else {
        UkeCamWr32(cci, UKE_CCI_RESET_CMD, UkeCamCciResetMask(g_UkeCamRear.CciMaster));
    }
    UkeCamBarrier();

    err = UkeCamCciWaitIrq0(ctx, UKE_CCI_IRQ_RST_DONE_ACK, outIrq0);
    UkeCamCciClearIrqs(cci);
    return (err == UKE_CAM_HW_OK) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_CCI_RESET_TIMEOUT;
}

static void UkeCamCciProgramM1StdTiming(volatile uke_u8 *cciBase)
{
    uke_u8 m = g_UkeCamRear.CciMaster;
    const UKE_CCI_TIMING *t = &g_UkeCciStdTiming;

    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_SCL_CTL),
               ((uke_u32)t->Thigh << 16U) | (uke_u32)t->Tlow);
    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_SDA_CTL_0),
               ((uke_u32)t->TsuSto << 16U) | (uke_u32)t->TsuSta);
    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_SDA_CTL_1),
               ((uke_u32)t->ThdDat << 16U) | (uke_u32)t->ThdSta);
    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_SDA_CTL_2),
               (uke_u32)t->Tbuf);
    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_MISC_CTL),
               ((uke_u32)t->SclStretchEn << 8U) | ((uke_u32)t->TrdHld << 4U) | (uke_u32)t->Tsp);
    UkeCamWr32(cciBase, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_RD_THRESH),
               UKE_CCI_RD_THRESH_VAL);
    UkeCamBarrier();
}

static uke_u32 UkeCamCciRead3OnM1Q1(
    UKE_CAM_HW_CTX *ctx,
    uke_u8 sid7,
    uke_u16 reg16,
    UKE_CAM_REAR_PROBE_RESULT *res,
    int *outGotNack
)
{
    volatile uke_u8 *cci = ctx->Mmio.CciBase;
    uke_u8 m = g_UkeCamRear.CciMaster;
    uke_u8 q = UKE_CCI_READ_QUEUE_DEFAULT;
    UKE_CCI_SEQ seq;
    uke_u32 i;
    uke_u32 irq0 = 0U;
    uke_u32 err;
    uke_u32 rdDone = UkeCamCciRdDoneIrq(m);
    uke_u32 errMask = UkeCamCciErrorIrq(m);
    uke_u32 nackBit = UkeCamCciNackIrq(m, q);

    *outGotNack = 0;
    if (!UkeCamBuildRead16WithSid(sid7, reg16, g_UkeCamRear.IdLen, &seq)) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }

    UkeCamCciClearIrqs(cci);
    for (i = 0U; i < seq.Count; ++i) {
        UkeCamWr32(cci, UkeCamCciRegOffset(m, q, UKE_CCI_REG_QUEUE_LOAD_DATA), seq.Words[i]);
    }
    UkeCamWr32(cci, UkeCamCciRegOffset(m, q, UKE_CCI_REG_QUEUE_EXEC_WORDS), seq.Count);
    UkeCamWr32(cci, UKE_CCI_QUEUE_START, UkeCamCciQueueStartBit(m, q));
    UkeCamBarrier();

    err = UkeCamCciWaitIrq0(ctx, rdDone | errMask, &irq0);
    UkeCamCciClearIrqs(cci);
    res->CciIrqStatus = irq0;

    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    if ((irq0 & errMask) != 0U) {
        if ((irq0 & nackBit) != 0U) {
            *outGotNack = 1;
            return UKE_CAM_HW_ERR_CCI_NACK;
        }
        return UKE_CAM_HW_ERR_CCI_BUS_ERROR;
    }
    if ((irq0 & rdDone) == 0U) {
        return UKE_CAM_HW_ERR_CCI_TIMEOUT;
    }

    res->CciReadLevel = UkeCamRd32(cci, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_READ_BUF_LEVEL));
    if (res->CciReadLevel == 0U || res->CciReadLevel > 4U) {
        return UKE_CAM_HW_ERR_CCI_BAD_LEVEL;
    }

    res->RawWord0 = UkeCamRd32(cci, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_READ_DATA));
    {
        uke_u8 sidEcho = 0U;
        uke_u8 idBytes[3] = { 0U, 0U, 0U };
        UkeCamUnpackCciRead3(res->RawWord0, &sidEcho, idBytes);
        res->SidUsed = sid7;
        res->SidEcho = sidEcho;
        res->SensId  = UkeCamIdValue(idBytes, 3U);
        res->IdMatch = UkeCamCheckChipId(&g_UkeCamRear, idBytes, 3U) ? 1U : 0U;
    }
    return (res->IdMatch != 0U) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_ID_MISMATCH;
}

uke_u32 UkeCamHwCciResetAndReadOv13b10(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_REAR_PROBE_RESULT *res
)
{
    uke_u32 cciVer;
    uke_u32 rstIrq = 0U;
    uke_u32 err;
    const uke_u8 sids[2] = { g_UkeCamRear.Addr7, g_UkeCamRear.AltAddr7 };
    uke_u32 attempt;

    if (ctx == 0 || res == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    if (ctx->Mmio.CciBase == 0 || ctx->Mmio.CciSize < UKE_CAM_CCI0_SIZE) {
        res->HwError  = UKE_CAM_HW_ERR_NOT_MAPPED;
        res->LastStep = 60U;
        return res->HwError;
    }

    cciVer = UkeCamRd32(ctx->Mmio.CciBase, UKE_CCI_HW_VERSION);
    res->CciVersion = cciVer;
    if (cciVer == 0U || cciVer == 0xFFFFFFFFU) {
        res->HwError  = UKE_CAM_HW_ERR_CCI_BAD_VERSION;
        res->LastStep = 61U;
        return res->HwError;
    }

    err = UkeCamCciSoftReset(ctx, 1, &rstIrq);
    res->CciIrqStatus = rstIrq;
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 62U;
        return err;
    }

    UkeCamCciProgramM1StdTiming(ctx->Mmio.CciBase);

    for (attempt = 0U; attempt < 2U; ++attempt) {
        int gotNack = 0;
        if (sids[attempt] == 0U) {
            break;
        }
        if (attempt > 0U) {
            uke_u32 r2 = 0U;
            err = UkeCamCciSoftReset(ctx, 0, &r2);
            res->CciIrqStatus = r2;
            if (err != UKE_CAM_HW_OK) {
                res->HwError  = err;
                res->LastStep = 63U;
                return err;
            }
            UkeCamCciProgramM1StdTiming(ctx->Mmio.CciBase);
        }
        err = UkeCamCciRead3OnM1Q1(ctx, sids[attempt], g_UkeCamRear.IdReg, res, &gotNack);
        if (err == UKE_CAM_HW_OK) {
            res->HwError  = UKE_CAM_HW_OK;
            res->LastStep = 0U;
            return UKE_CAM_HW_OK;
        }
        /* Only fall back to alt SID 0x36 on I2C NACK */
        if (!gotNack) {
            break;
        }
    }

    res->HwError  = err;
    res->LastStep = 64U;
    return err;
}

/* =========================================================================
 * Complete Atomic Rear OV13B10 Bring-Up -> READ_ID -> Reverse Unwind
 * ========================================================================= */

uke_u32 UkeCamHwProbeRearOv13b10(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_REAR_PROBE_RESULT *res
)
{
    uke_u32 err = UKE_CAM_HW_OK;
    uke_u32 railEnMask = 0U;      /* all rails voted ON (for telemetry) */
    uke_u32 railDedicatedMask = 0U; /* ONLY dedicated rails R1/R2/R4 to unwind */
    uke_u32 clkEnMask = 0U;
    uke_u32 pinMask = 0U;
    uke_u32 gccAhbWasOn = 0U;
    uke_u32 gdscWasOn = 0U;
    uke_u32 pll0WeEnabled = 0U;
    uke_u32 unwOk = 1U;
    uke_u32 i;
    uke_u64 dummyUs = 0ULL;

    if (ctx == 0 || res == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    UkeCamZeroMem(res, (uke_u32)sizeof(*res));

    if (ctx->Mmio.CmdDbBase == 0 || ctx->Mmio.RscBase == 0 ||
        ctx->Mmio.GccCamPageBase == 0 || ctx->Mmio.CamCcBase == 0 ||
        ctx->Mmio.TlmmBase == 0 || ctx->Mmio.CciBase == 0) {
        res->HwError  = UKE_CAM_HW_ERR_NOT_MAPPED;
        res->LastStep = 1U;
        return res->HwError;
    }

    /* Stage 1: Resolve CmdDb entries if not already done */
    if (ctx->CmdDbResolved == 0U) {
        err = UkeCamHwResolveCmdDb(ctx);
        if (err != UKE_CAM_HW_OK) {
            res->HwError  = err;
            res->LastStep = 10U;
            return err;
        }
    }

    /* Stage 2: Drive GPIO14 (RESET) & GPIO79 (VANA) LOW before powering rails */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 20U;
        goto unwind;
    }
    pinMask |= UKE_CAM_PIN_BIT_RST;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_WIDE, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 21U;
        goto unwind;
    }
    pinMask |= UKE_CAM_PIN_BIT_AVDD;

    /* Stage 3: Enable 5 rear-camera VRM rails in live-proven order */
    for (i = 0U; i < UKE_CAM_REAR_RAIL_COUNT; ++i) {
        err = UkeCamHwVoteVrmRail(ctx, i, 1U);
        if (err != UKE_CAM_HW_OK) {
            res->HwError  = err;
            res->LastStep = 30U + i;
            goto unwind;
        }
        railEnMask |= (1U << i);
        if (g_UkeCamRearVrmRails[i].Dedicated != 0U) {
            railDedicatedMask |= (1U << i);
        }
    }
    UkeCamDelay(ctx, UKE_CAM_DELAY_RAILS_US, &dummyUs);

    /* Stage 4: Enable GPIO79 VANA (2.8V external LDO) + 1 ms ramp */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_WIDE, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 36U;
        goto unwind;
    }
    UkeCamDelay(ctx, UKE_CAM_DELAY_VANA_RAMP_US, &dummyUs);

    /* Stage 5: CRITICAL DISPLAY FLOOR - Pin mmcx.lvl & mxc.lvl to NOM BEFORE GDSC! */
    err = UkeCamHwPinMmCxFloor(ctx);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 38U;
        goto unwind;
    }

    /* Stage 6: Enable clocks in exact proven order */
    /* 6.1 gcc_camera_ahb_clk (0x00126004) */
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF, 0, &gccAhbWasOn);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 40U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_GCC_AHB;

    /* 6.2 cam_cc_titan_top_gdsc (0x0ADF32BC / CFG 0x0ADF32C0) */
    {
        uke_u32 preGdsc = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_GDSCR);
        uke_u32 preCfg  = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_CFG_GDSCR);
        gdscWasOn = ((preGdsc & UKE_CAMCC_GDSC_SW_COLLAPSE) == 0U &&
                     UkeCamTitanGdscIsOn(preGdsc, preCfg)) ? 1U : 0U;
    }
    err = UkeCamTitanGdscEnable(ctx, &res->GdscStatus);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 41U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_TITAN_GDSC;

    /* 6.3 cam_cc_pll0 (Lucid OLE 1200 MHz, out_even = 600 MHz) */
    err = UkeCamPll0Enable(ctx, &pll0WeEnabled);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 42U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_PLL0;

    /* 6.4 cam_cc_slow_ahb_clk_src (19.2 MHz XO) + cam_cc_cpas_ahb_clk */
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_SLOW_AHB_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 0);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_AHB_CBCR, 0, 0);
    }
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 43U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_CPAS_AHB;

    /* 6.5 cam_cc_core_ahb_clk (BRANCH_HALT_DELAY) */
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CORE_AHB_CBCR, 1, 0);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 44U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_CORE_AHB;

    /* 6.6 cam_cc_fast_ahb_clk_src (19.2 MHz XO) + cam_cc_cpas_fast_ahb_clk */
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_FAST_AHB_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 0);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_FAST_AHB_CBCR, 0, 0);
    }
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 45U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_CPAS_FAST_AHB;

    /* 6.7 cam_cc_cci_0_clk_src (37.5 MHz = PLL0_OUT_EVEN / 16) + cam_cc_cci_0_clk */
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_CCI_0_CMD_RCGR, UKE_CAMCC_RCG_CFG_CCI0_37P5, 1);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CCI_0_CBCR, 0, 0);
    }
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 46U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_CCI0;

    /* 6.8 cam_cc_mclk0_clk_src (19.2 MHz bi_tcxo) + cam_cc_mclk0_clk */
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_MCLK0_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 1);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK0_CBCR, 0, 0);
    }
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 47U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_CLK_BIT_MCLK0;

    /* Stage 7: Configure MCLK0 (GPIO64), CCI0 M1 SDA (GPIO72), SCL (GPIO73), deassert RESET (GPIO14) */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK0, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 1U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 50U;
        goto unwind;
    }
    pinMask |= UKE_CAM_PIN_BIT_MCLK0;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SDA1, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 51U;
        goto unwind;
    }
    pinMask |= UKE_CAM_PIN_BIT_SDA1;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SCL1, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 52U;
        goto unwind;
    }
    pinMask |= UKE_CAM_PIN_BIT_SCL1;

    UkeCamDelay(ctx, UKE_CAM_DELAY_MCLK_SETTLE_US, &dummyUs);

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 53U;
        goto unwind;
    }
    UkeCamDelay(ctx, UKE_CAM_DELAY_RST_SETTLE_US, &dummyUs);

    /* Stage 8: CCI0 HW_VERSION + Soft Reset + M1 Q1 OV13B10 READ_ID */
    err = UkeCamHwCciResetAndReadOv13b10(ctx, res);

unwind:
    res->RailEnMask = railEnMask;
    res->ClkEnMask  = clkEnMask;
    res->PinMask    = pinMask;

    /* Unwind Stage A: Pins in reverse (RESET LOW -> VANA LOW -> SCL1/SDA1/MCLK0 suspend) */
    if ((pinMask & UKE_CAM_PIN_BIT_RST) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_PIN_BIT_AVDD) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_WIDE, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_PIN_BIT_SCL1) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SCL1, 1U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_PIN_BIT_SDA1) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SDA1, 1U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_PIN_BIT_MCLK0) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK0, 1U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }

    /* Unwind Stage B: Clocks in strict reverse order */
    if ((clkEnMask & UKE_CAM_CLK_BIT_MCLK0) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK0_CBCR);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_CCI0) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CCI_0_CBCR);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_CPAS_FAST_AHB) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_FAST_AHB_CBCR);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_CORE_AHB) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CORE_AHB_CBCR);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_CPAS_AHB) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_AHB_CBCR);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_PLL0) != 0U && pll0WeEnabled != 0U) {
        UkeCamPll0Disable(ctx);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_TITAN_GDSC) != 0U && gdscWasOn == 0U) {
        UkeCamTitanGdscDisable(ctx);
    }
    if ((clkEnMask & UKE_CAM_CLK_BIT_GCC_AHB) != 0U && gccAhbWasOn == 0U) {
        UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF);
    }

    /*
     * Unwind Stage C: Dedicated VRM rails ONLY in reverse order (R4 ldob14 -> R2 ldoe6 -> R1 ldob20).
     * Shared rails R5 (bobb1) and R3 (smpb2) are NEVER voted EN=0.
     * MMCX/MXC NOM floor is NEVER dropped (Display safety).
     */
    for (i = UKE_CAM_REAR_RAIL_COUNT; i > 0U; --i) {
        uke_u32 idx = i - 1U;
        if ((railDedicatedMask & (1U << idx)) == 0U) {
            continue;
        }
        if (UkeCamHwVoteVrmRail(ctx, idx, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }

    res->UnwindOk = unwOk;
    return err;
}

