// SPDX-License-Identifier: MIT
#include "uke_camera_hw_internal.h"
#include "uke_camera_stage1_tables.h"

/* =========================================================================
 * Stage 1: Rear OV13B10 Mode 2 (2104x1184 RAW10) -> CSIPHY1 -> CSID-Lite0
 *          -> IFE-Lite0 Bus-WR WM0 -> DDR Single-Frame Capture
 * ========================================================================= */

static uke_u32 UkeCamCciWrite16OnM1Q1(
    UKE_CAM_HW_CTX *ctx,
    uke_u8 sid7,
    uke_u16 reg16,
    uke_u8 val8,
    uke_u32 *outIrq0
)
{
    volatile uke_u8 *cci = ctx->Mmio.CciBase;
    uke_u8 m = g_UkeCamRear.CciMaster;
    uke_u8 q = UKE_CCI_READ_QUEUE_DEFAULT;
    uke_u32 words[5];
    uke_u32 i;
    uke_u32 irq0 = 0U;
    uke_u32 err;
    uke_u32 repIrq = UkeCamCciReportIrq(m, q);
    uke_u32 errMask = UkeCamCciErrorIrq(m);

    /* Qualcomm cam_cci_core.c:1203: byte0 = ((len - 1) << 4) | CCI_I2C_WRITE_CMD (len=4 -> 0x30) */
    words[0] = UKE_CCI_CMD_LOCK;
    words[1] = UkeCamCciSetParam(sid7, 1U);
    words[2] = ((3U << 4U) | (uke_u32)UKE_CCI_CMD_WRITE) |
               (((uke_u32)(reg16 >> 8U) & 0xFFU) << 8U) |
               (((uke_u32)(reg16 & 0xFFU)) << 16U) |
               (((uke_u32)val8) << 24U);
    words[3] = (uke_u32)UKE_CCI_CMD_REPORT_VAL | (1U << 8U) | (1U << 9U);
    words[4] = UKE_CCI_CMD_UNLOCK;

    UkeCamCciClearIrqs(cci);
    for (i = 0U; i < 5U; ++i) {
        UkeCamWr32(cci, UkeCamCciRegOffset(m, q, UKE_CCI_REG_QUEUE_LOAD_DATA), words[i]);
    }
    UkeCamWr32(cci, UkeCamCciRegOffset(m, q, UKE_CCI_REG_QUEUE_EXEC_WORDS), 5U);
    UkeCamWr32(cci, UKE_CCI_QUEUE_START, UkeCamCciQueueStartBit(m, q));
    UkeCamBarrier();

    err = UkeCamCciWaitIrq0(ctx, repIrq | errMask, &irq0);
    UkeCamCciClearIrqs(cci);
    if (outIrq0 != 0) {
        *outIrq0 = irq0;
    }
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    if ((irq0 & errMask) != 0U) {
        return UKE_CAM_HW_ERR_SENSOR_WR;
    }
    if ((irq0 & repIrq) == 0U) {
        return UKE_CAM_HW_ERR_CCI_TIMEOUT;
    }
    return UKE_CAM_HW_OK;
}

static uke_u32 UkeCamCciRead1OnM1Q1(
    UKE_CAM_HW_CTX *ctx,
    uke_u8 sid7,
    uke_u16 reg16,
    uke_u8 *outVal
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
    uke_u32 raw;

    if (!UkeCamBuildRead16WithSid(sid7, reg16, 1U, &seq)) {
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
    if (err != UKE_CAM_HW_OK || (irq0 & errMask) != 0U || (irq0 & rdDone) == 0U) {
        return UKE_CAM_HW_ERR_CCI_BUS_ERROR;
    }
    raw = UkeCamRd32(cci, UkeCamCciRegOffset(m, 0U, UKE_CCI_REG_READ_DATA));
    /* Byte 0 is SID echo (0x21), byte 1 is first read data byte */
    if (outVal != 0) {
        *outVal = (uke_u8)((raw >> 8U) & 0xFFU);
    }
    return UKE_CAM_HW_OK;
}

static uke_u32 UkeCamVoteSharedRailOn(UKE_CAM_HW_CTX *ctx, const char *cmdDbName, uke_u32 mv, uke_u32 mode)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
    UKE_ARB_VRM_VOTE vote;
    if (arb == NULL || !arb->Connected) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    RtlZeroMemory(&vote, sizeof(vote));
    vote.RailName  = cmdDbName;
    vote.VoltageMv = mv;
    vote.HasMode   = 1U;
    vote.Mode      = (UINT8)mode;
    vote.Enable    = 1U;
    return NT_SUCCESS(UkeArbVoteVrm(arb, &vote)) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_RSC_TIMEOUT;
#else
    UKE_CAM_CMDDB_ENTRY ent;
    UKE_CAM_RSC_CMD cmds[3];
    uke_u32 err;

    err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, cmdDbName, &ent);
    if (err != UKE_CAM_HW_OK || ent.SlvId != UKE_CAM_CMDDB_SLV_VRM || ent.Addr == 0U) {
        return (err != UKE_CAM_HW_OK) ? err : UKE_CAM_HW_ERR_CMDDB_BAD_SLV;
    }
    /* Shared rail (ldob2 / ldob4): vote ON only; NEVER vote EN=0 on unwind! */
    cmds[0].Addr = ent.Addr + UKE_CAM_VRM_REG_VOLTAGE;
    cmds[0].Data = mv;
    cmds[1].Addr = ent.Addr + UKE_CAM_VRM_REG_MODE;
    cmds[1].Data = mode;
    cmds[2].Addr = ent.Addr + UKE_CAM_VRM_REG_ENABLE;
    cmds[2].Data = 1U;
    return UkeCamRscSendAmcBatch(ctx, cmds, 3U);
#endif
}

static void UkeCamCsiphyProgram2Ph(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *phy,
    uke_u32 laneEnable,
    uke_u32 settleCnt
)
{
    uke_u64 dummyUs = 0ULL;
    uke_u32 i;
    static const struct { uke_u16 Off; uke_u8 Val; uke_u8 DelayUs; } kCommon[4] = {
        { 0x1084U, 0x00U, 0U },
        { 0x108CU, 0x00U, 1U },
        { 0x101CU, 0x7AU, 0U },
        { 0x1018U, 0x01U, 0U },
    };
    static const struct { uke_u16 Off; uke_u8 Val; uke_u8 DelayUs; } kIrq[11] = {
        { 0x102CU, 0xFFU, 0U },
        { 0x1030U, 0xFFU, 0U },
        { 0x1034U, 0xFBU, 0U },
        { 0x1038U, 0xFFU, 0U },
        { 0x103CU, 0x7FU, 0U },
        { 0x1040U, 0xFFU, 0U },
        { 0x1044U, 0xFFU, 0U },
        { 0x1048U, 0xEFU, 0U },
        { 0x104CU, 0xFFU, 0U },
        { 0x1050U, 0xFFU, 0U },
        { 0x1054U, 0xFFU, 0x64U },
    };

    /* 1. Enter reset (cam_csiphy_reset) */
    UkeCamWr32(phy, 0x1000U, 0x01U);
    UkeCamBarrier();
    UkeCamDelay(ctx, 10U, &dummyUs);

    /* 2. Lane enable: 4-lane D-PHY (0xD5) or 2-lane D-PHY (0x85) */
    UkeCamWr32(phy, 0x1014U, laneEnable);
    UkeCamBarrier();

    /* 3. Common registers */
    for (i = 0U; i < 4U; ++i) {
        UkeCamWr32(phy, kCommon[i].Off, kCommon[i].Val);
        UkeCamBarrier();
        if (kCommon[i].DelayUs > 0U) {
            UkeCamDelay(ctx, kCommon[i].DelayUs, &dummyUs);
        }
    }

    /* 4. 2-phase D-PHY v2.2.1 register table (103 entries) */
    for (i = 0U; i < UKE_CSIPHY_2PH_V221_COUNT; ++i) {
        const UKE_CSIPHY_REG_ENTRY *e = &g_UkeCsiphy2phV221Regs[i];
        uke_u32 v = e->Val;
        if (e->ParamType == UKE_CSIPHY_PARAM_LANE_ENABLE) {
            v = laneEnable;
        } else if (e->ParamType == UKE_CSIPHY_PARAM_SETTLE_LO) {
            v = settleCnt & 0xFFU;
        } else if (e->ParamType == UKE_CSIPHY_PARAM_SETTLE_HI) {
            v = (settleCnt >> 8U) & 0xFFU;
        } else if (e->ParamType == UKE_CSIPHY_PARAM_SKEW_CAL) {
            v = 0x00U; /* < 1.5 Gbps/lane: no deskew calibration */
        }
        UkeCamWr32(phy, e->Off, v);
        UkeCamBarrier();
        if (e->DelayUs > 0U) {
            UkeCamDelay(ctx, e->DelayUs, &dummyUs);
        }
    }

    /* 5. IRQ masks */
    for (i = 0U; i < 11U; ++i) {
        UkeCamWr32(phy, kIrq[i].Off, kIrq[i].Val);
        UkeCamBarrier();
        if (kIrq[i].DelayUs > 0U) {
            UkeCamDelay(ctx, kIrq[i].DelayUs, &dummyUs);
        }
    }

    /* 6. Release reset into 2-phase D-PHY mission mode (0x1000 = 0x02, NOT 0x00!) */
    UkeCamWr32(phy, 0x1000U, 0x02U);
    UkeCamBarrier();
    UkeCamDelay(ctx, 10U, &dummyUs);
}

/*
 * CAM_CESTA (0x0ADD7000) SW DRV 0 helpers for CRM-managed clocks:
 *   - CRMC VCD 7: cam_cc_cphy_rx_clk_src -> cam_cc_csiphy1_clk + cam_cc_ife_lite_cphy_rx_clk
 *   - CRMB ND 0 (VCD 8): cam_cc_camnoc_axi_rt_clk_src -> cam_cc_camnoc_axi_rt/nrt_clk
 */
static uke_u32 UkeCamCestaVoteVcd7(UKE_CAM_HW_CTX *ctx, uke_u32 enable)
{
    volatile uke_u8 *cesta = ctx->Mmio.CamCestaBase;
    uke_u32 ol = 0U;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    if (cesta == 0 || ctx->Mmio.CamCestaSize < UKE_CAM_CESTA_SIZE) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    if (enable != 0U) {
        /* Scan AOP LUT for 400 MHz entry (0x0105 / 0x0205 / 0x0301); fallback to ol=3 (400 MHz) */
        uke_u32 k;
        ol = 3U;
        for (k = 1U; k <= 7U; ++k) {
            uke_u32 lutCfg = UkeCamRd32(cesta, UKE_CESTA_VCD7_LUT_BASE + (k * 4U)) & 0x071FU;
            if (lutCfg == 0x0105U || lutCfg == 0x0205U || lutCfg == 0x0301U) {
                ol = k;
                break;
            }
        }
    }

    UkeCamWr32(cesta, UKE_CESTA_VCD7_IRQ_EN, 1U);
    UkeCamWr32(cesta, UKE_CESTA_VCD7_IRQ_CLR, 1U);
    UkeCamBarrier();
    UkeCamWr32(cesta, UKE_CESTA_VCD7_ACTIVE, ol);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        if ((UkeCamRd32(cesta, UKE_CESTA_VCD7_IRQ_STS) & 1U) != 0U) {
            break;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CESTA_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
    UkeCamWr32(cesta, UKE_CESTA_VCD7_IRQ_CLR, 1U);
    UkeCamWr32(cesta, UKE_CESTA_VCD7_SLEEP, ol);
    UkeCamWr32(cesta, UKE_CESTA_VCD7_WAKE, ol);
    UkeCamBarrier();
    return UKE_CAM_HW_OK;
}

static uke_u32 UkeCamCestaVoteNd0(UKE_CAM_HW_CTX *ctx, uke_u32 cmdVal)
{
    volatile uke_u8 *cesta = ctx->Mmio.CamCestaBase;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    if (cesta == 0 || ctx->Mmio.CamCestaSize < UKE_CAM_CESTA_SIZE) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }

    UkeCamWr32(cesta, UKE_CESTA_ND0_IRQ_EN, 1U);
    UkeCamWr32(cesta, UKE_CESTA_ND0_IRQ_CLR, 1U);
    UkeCamBarrier();
    UkeCamWr32(cesta, UKE_CESTA_ND0_ACTIVE, cmdVal);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        if ((UkeCamRd32(cesta, UKE_CESTA_ND0_IRQ_STS) & 1U) != 0U) {
            break;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CESTA_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
    UkeCamWr32(cesta, UKE_CESTA_ND0_IRQ_CLR, 1U);
    UkeCamWr32(cesta, UKE_CESTA_ND0_SLEEP, cmdVal);
    UkeCamWr32(cesta, UKE_CESTA_ND0_WAKE, cmdVal);
    UkeCamBarrier();
    return UKE_CAM_HW_OK;
}

static uke_u32 UkeCamCpasQChannelOpen(UKE_CAM_HW_CTX *ctx)
{
    volatile uke_u8 *cpas = ctx->Mmio.CpasTopBase;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    if (cpas == 0 || ctx->Mmio.CpasTopSize < UKE_CAM_CPAS_TOP_SIZE) {
        return UKE_CAM_HW_OK; /* optional in unit mocks */
    }
    /* Match cam_cpastop_qchannel_handshake: poll 0x60&1 first without writing 0x5C, then force_on=1 */
    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 12500ULL;
    for (;;) {
        if ((UkeCamRd32(cpas, UKE_CPAS_TOP_QCHANNEL_STATUS) & 1U) != 0U) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            break;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
    UkeCamWr32(cpas, UKE_CPAS_TOP_QCHANNEL_CTRL, 1U);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 12500ULL;
    for (;;) {
        if ((UkeCamRd32(cpas, UKE_CPAS_TOP_QCHANNEL_STATUS) & 1U) != 0U) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CPAS_QCH_TO;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
}

static int UkeCamCpasQChannelClose(UKE_CAM_HW_CTX *ctx)
{
    volatile uke_u8 *cpas = ctx->Mmio.CpasTopBase;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;
    uke_u32 st = 0U;
    int closedOk = 0;

    if (cpas == 0 || ctx->Mmio.CpasTopSize < UKE_CAM_CPAS_TOP_SIZE) {
        return 1;
    }
    /* Quiesce CAMNOC (QREQn=0) BEFORE disabling Stage 1 clocks & collapsing titan_top_gdsc! */
    (void)UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_CBCR, 0, 0);
    UkeCamWr32(cpas, UKE_CPAS_TOP_QCHANNEL_CTRL, 0U);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 12500ULL;
    for (;;) {
        st = UkeCamRd32(cpas, UKE_CPAS_TOP_QCHANNEL_STATUS);
        if ((st & 0x3U) == 0U) {
            closedOk = 1;
            break;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            break;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
    if (!closedOk && (st & 0x2U) != 0U) {
        UkeCamDelay(ctx, 1000U, &fallbackUs);
        deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 12500ULL;
        for (;;) {
            if ((UkeCamRd32(cpas, UKE_CPAS_TOP_QCHANNEL_STATUS) & 0x3U) == 0U) {
                closedOk = 1;
                break;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                break;
            }
            UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
        }
    }
    UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_CBCR);
    return closedOk;
}


/* =========================================================================
 * Unified Stage 1 / Stage 2 MIPI CSI-2 Streaming & Capture (Rear + Front)
 * ========================================================================= */

static uke_u32 UkeCamGeniWriteReg8(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *seBase,
    uke_u32 useDma,
    volatile uke_u8 *qupDmaVa,
    uke_u64 qupDmaPa,
    uke_u8 sid7,
    uke_u8 reg8,
    uke_u8 val8
)
{
    uke_u8 buf[2];
    uke_u32 mStat = 0U, dStat = 0U;
    int gotNack = 0;
    buf[0] = reg8;
    buf[1] = val8;
    return UkeCamGeniI2cSegment(ctx, seBase, useDma, qupDmaVa, qupDmaPa, sid7,
                                0, 0, buf, 2U, &mStat, &dStat, &gotNack);
}

static uke_u32 UkeCamGeniReadReg8(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *seBase,
    uke_u32 useDma,
    volatile uke_u8 *qupDmaVa,
    uke_u64 qupDmaPa,
    uke_u8 sid7,
    uke_u8 reg8,
    uke_u8 *outBuf,
    uke_u32 len,
    int *outGotNack
)
{
    uke_u8 regCmd[1];
    uke_u32 mStat = 0U, dStat = 0U;
    int gotNack = 0;
    uke_u32 err;

    regCmd[0] = reg8;
    err = UkeCamGeniI2cSegment(ctx, seBase, useDma, qupDmaVa, qupDmaPa, sid7,
                               0, 1, regCmd, 1U, &mStat, &dStat, &gotNack);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamGeniI2cSegment(ctx, seBase, useDma, qupDmaVa, qupDmaPa, sid7,
                                   1, 0, outBuf, len, &mStat, &dStat, &gotNack);
    }
    if (outGotNack != 0) {
        *outGotNack = gotNack;
    }
    return err;
}

static void UkeCamStreamSmmuSave(
    const UKE_CAM_SMMU_BYPASS *src,
    uke_u32 *cfg, uke_u32 *owned, uke_u32 *slot, uke_u32 *bank, uke_u32 *pg
)
{
    *cfg   = src->Configured;
    *owned = src->OwnedSlot;
    *slot  = src->Slot;
    *bank  = src->Bank;
    *pg    = src->PageSize;
}

static void UkeCamStreamSmmuRelease(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 *cfg, uke_u32 *owned, uke_u32 slot, uke_u32 bank, uke_u32 pg
)
{
    UKE_CAM_SMMU_BYPASS tmp;
    UkeCamZeroMem(&tmp, (uke_u32)sizeof(tmp));
    tmp.Configured = *cfg;
    tmp.OwnedSlot  = *owned;
    tmp.Slot       = slot;
    tmp.Bank       = bank;
    tmp.PageSize   = pg;
    UkeCamSmmuReleaseBypass(ctx, &tmp);
    *cfg   = 0U;
    *owned = 0U;
}

uke_u32 UkeCamHwStreamStop(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_STREAM_SESSION *sess
)
{
    static const UKE_CAM_REG8_WRITE kFrontStreamOff[3] = {
        {0xFDU,0x00U,0U}, {0x20U,0x0BU,0U}, {0xA0U,0x00U,0U},
    };
    uke_u32 unwOk = 1U;
    uke_u32 qchClosedOk = 0U;
    uke_u32 gdscCollapsedOk = 0U;
    uke_u32 i;
    uke_u64 dummyUs = 0ULL;

    if (ctx == 0 || sess == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }

    if (sess->SensorStreaming != 0U) {
        if (sess->IsFront == 0U) {
            (void)UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x0100U, 0x00U, 0);
        } else if (ctx->Mmio.Qup1Se0Base != 0) {
            for (i = 0U; i < 3U; ++i) {
                (void)UkeCamGeniWriteReg8(ctx, ctx->Mmio.Qup1Se0Base, sess->QupUseDma,
                                          sess->QupDmaVa, sess->QupDmaPa, sess->Sid7,
                                          kFrontStreamOff[i].Reg, kFrontStreamOff[i].Val);
            }
        }
        UkeCamDelay(ctx, 5000U, &dummyUs);
        sess->SensorStreaming = 0U;
    }

    if (sess->CsidActive != 0U && ctx->Mmio.IfeLite0Base != 0) {
        volatile uke_u8 *ife = ctx->Mmio.IfeLite0Base;
        uke_u32 rWait;
        UkeCamWr32(ife, UKE_CSID_RDI0_CFG0, 0x00000000U);
        UkeCamWr32(ife, UKE_CSID_RDI0_CTRL, 0x00000000U);
        UkeCamWr32(ife, UKE_VFELITE_WM0_CFG, 0x00000000U);
        UkeCamWr32(ife, UKE_CSID_TOP_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_IRQ_CMD, 0x00000001U);
        UkeCamWr32(ife, UKE_CSID_TOP_IRQ_MASK, 0x00000001U);
        UkeCamWr32(ife, UKE_CSID_RESET_CFG, 0x00000011U);
        UkeCamWr32(ife, UKE_CSID_RESET_CMD, 0x00000002U);
        UkeCamBarrier();
        for (rWait = 0U; rWait < 200U; ++rWait) {
            if ((UkeCamRd32(ife, UKE_CSID_TOP_IRQ_STATUS) & 0x00000001U) != 0U) {
                break;
            }
            UkeCamDelay(ctx, 100U, &dummyUs);
        }
        UkeCamWr32(ife, UKE_CSID_TOP_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_IRQ_CMD, 0x00000001U);
        UkeCamBarrier();
        sess->CsidActive = 0U;
    }

    if (sess->PhyActive != 0U) {
        volatile uke_u8 *phyBase = (sess->IsFront != 0U) ? ctx->Mmio.Csiphy4Base : ctx->Mmio.Csiphy1Base;
        if (phyBase != 0) {
            UkeCamWr32(phyBase, 0x1000U, 0x01U);
            UkeCamWr32(phyBase, 0x1014U, 0x00U);
            UkeCamBarrier();
        }
        sess->PhyActive = 0U;
    }

    if (sess->IcpClksOn != 0U) {
        qchClosedOk = (uke_u32)UkeCamCpasQChannelClose(ctx);
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_AHB_CBCR);
        sess->IcpClksOn = 0U;
    }

    UkeCamStreamSmmuRelease(ctx, &sess->IfeSmmuConfigured, &sess->IfeSmmuOwned,
                            sess->IfeSmmuSlot, sess->IfeSmmuBank, sess->IfeSmmuPageSize);
    UkeCamStreamSmmuRelease(ctx, &sess->QupSmmuConfigured, &sess->QupSmmuOwned,
                            sess->QupSmmuSlot, sess->QupSmmuBank, sess->QupSmmuPageSize);
    if (sess->QupDmaVa != 0 && ctx->Ops.FreeDmaPage != 0) {
        ctx->Ops.FreeDmaPage(ctx->Ops.UserCtx, sess->QupDmaVa, UKE_CAM_GENI_DMA_PAGE_BYTES);
        sess->QupDmaVa = 0;
        sess->QupDmaPa = 0ULL;
    }

    if (sess->IsFront == 0U) {
        if ((sess->PinMask & UKE_CAM_PIN_BIT_RST) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_PIN_BIT_AVDD) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_WIDE, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_PIN_BIT_SCL1) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SCL1, 1U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_PIN_BIT_SDA1) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SDA1, 1U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_PIN_BIT_MCLK0) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK0, 1U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
    } else {
        if ((sess->PinMask & UKE_CAM_FPIN_BIT_RST) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_FPIN_BIT_AVDD) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_FRONT, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_FPIN_BIT_SCL) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SCL, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_FPIN_BIT_SDA) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SDA, 0U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
        if ((sess->PinMask & UKE_CAM_FPIN_BIT_MCLK4) != 0U) {
            if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK4, 1U, UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        }
    }
    sess->PinMask = 0U;

    if ((sess->S1ClkMask & (1U << 19U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_QDSS_DEBUG_XO_CBCR);
    if ((sess->S1ClkMask & (1U << 15U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_IFE_LITE_CBCR);
    if ((sess->S1ClkMask & (1U << 14U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CBCR);
    if (sess->CestaActive == 0U && (sess->S1ClkMask & (1U << 13U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CPHY_CBCR);
    if ((sess->S1ClkMask & (1U << 12U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CSID_CBCR);
    if ((sess->S1ClkMask & (1U << 11U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_AHB_CBCR);
    if (sess->CestaActive == 0U && (sess->S1ClkMask & (1U << 10U)) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, (sess->IsFront != 0U) ? UKE_CAMCC_CSIPHY4_CBCR : UKE_CAMCC_CSIPHY1_CBCR);
    }
    if ((sess->S1ClkMask & (1U << 9U)) != 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, (sess->IsFront != 0U) ? UKE_CAMCC_CSI4PHYTIMER_CBCR : UKE_CAMCC_CSI1PHYTIMER_CBCR);
    }
    if (sess->CestaVcd7Voted != 0U) {
        if (UkeCamCestaVoteVcd7(ctx, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
        sess->CestaVcd7Voted = 0U;
    }
    if ((sess->S1ClkMask & (1U << 7U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_XO_CBCR);
    if ((sess->S1ClkMask & (1U << 6U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_DCD_XO_CBCR);
    if (sess->CestaNd0Voted != 0U) {
        if (UkeCamCestaVoteNd0(ctx, UKE_CESTA_CRMB_OFF) != UKE_CAM_HW_OK) unwOk = 0U;
        sess->CestaNd0Voted = 0U;
    } else {
        if ((sess->S1ClkMask & (1U << 5U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_NRT_CBCR);
        if ((sess->S1ClkMask & (1U << 4U)) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_RT_CBCR);
    }
    if ((sess->S1ClkMask & (1U << 3U)) != 0U && sess->GccSfAxiWasOn == 0U) UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_SF_AXI_OFF);
    if ((sess->S1ClkMask & (1U << 2U)) != 0U && sess->GccHfAxiWasOn == 0U) UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_HF_AXI_OFF);
    if ((sess->S1ClkMask & (1U << 1U)) != 0U && sess->GccQmipRtWasOn == 0U) UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_QMIP_RT_AHB_CBCR_OFF);
    if ((sess->S1ClkMask & (1U << 0U)) != 0U && sess->GccQmipNrtWasOn == 0U) UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_QMIP_NRT_AHB_CBCR_OFF);
    sess->S1ClkMask = 0U;

    if (sess->QupClksUp != 0U) {
        UKE_CAM_QUP1_CLK_STATE qst;
        qst.VoteBefore  = sess->QupVoteBefore;
        qst.WeVotedBits = sess->QupWeVotedBits;
        qst.Voted       = sess->QupVoted;
        UkeCamQup1ClocksUnwind(ctx, &qst, 0);
        sess->QupClksUp = 0U;
    }

    if ((sess->FClkMask & UKE_CAM_FCLK_BIT_MCLK4) != 0U && sess->Mclk4WasOn == 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK4_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_MCLK0) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK0_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_CCI0) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CCI_0_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_CPAS_FAST_AHB) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_FAST_AHB_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_CORE_AHB) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CORE_AHB_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_CPAS_AHB) != 0U) UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_AHB_CBCR);
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_TITAN_GDSC) != 0U && sess->GdscWasOn == 0U &&
        sess->CestaActive == 0U && sess->QchOpenedOk != 0U && qchClosedOk != 0U) {
        gdscCollapsedOk = (uke_u32)UkeCamTitanGdscDisable(ctx);
        if (gdscCollapsedOk == 0U) {
            unwOk = 0U;
        }
    }
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_PLL0) != 0U && sess->Pll0WeEnabled != 0U && sess->CestaActive == 0U) {
        UkeCamPll0Disable(ctx);
    }
    if ((sess->ClkEnMask & UKE_CAM_CLK_BIT_GCC_AHB) != 0U && sess->GccAhbWasOn == 0U &&
        ((sess->ClkEnMask & UKE_CAM_CLK_BIT_TITAN_GDSC) == 0U || gdscCollapsedOk != 0U)) {
        UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF);
    }
    sess->ClkEnMask = 0U;
    sess->FClkMask  = 0U;

    if (sess->IsFront == 0U) {
        for (i = UKE_CAM_REAR_RAIL_COUNT; i > 0U; --i) {
            uke_u32 idx = i - 1U;
            if ((sess->RailDedicatedMask & (1U << idx)) != 0U) {
                if (UkeCamHwVoteVrmRail(ctx, idx, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
            }
        }
    } else {
        for (i = UKE_CAM_FRONT_RAIL_COUNT; i > 0U; --i) {
            uke_u32 idx = i - 1U;
            if ((sess->RailDedicatedMask & (1U << idx)) != 0U) {
                if (UkeCamHwVoteFrontVrmRail(ctx, idx, 0U) != UKE_CAM_HW_OK) unwOk = 0U;
            }
        }
    }
    sess->RailDedicatedMask = 0U;
    sess->Active            = 0U;
    return (unwOk != 0U) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_CLK_TIMEOUT;
}

static uke_u32 UkeCamHwStreamStartEx(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 isFront,
    uke_u32 flags,
    uke_u32 settleCntOverride,
    uke_u64 dmaPa0,
    uke_u64 dmaPa1,
    uke_u32 dmaBytes,
    UKE_CAM_STREAM_SESSION *sess,
    UKE_CAM_STAGE1_RESULT *diag
)
{
    static const uke_u8 kFrontSids[3] = {
        UKE_CAM_OV08D10_SID_PRIMARY,
        UKE_CAM_OV08D10_SID_ALT1,
        UKE_CAM_OV08D10_SID_ALT2
    };
    static const UKE_CAM_REG8_WRITE kFrontStreamOn[8] = {
        {0xFDU,0x00U,0U}, {0x20U,0x0FU,0U}, {0xE7U,0x03U,0U}, {0xE7U,0x00U,0U},
        {0xFDU,0x01U,0U}, {0x01U,0x03U,0U}, {0xFDU,0x00U,0U}, {0xA0U,0x01U,0U},
    };
    const uke_u32 needBytes = (isFront != 0U) ? (4080U * 2448U) : (2640U * 1184U);
    const uke_u32 settleCnt = (settleCntOverride != 0U)
        ? settleCntOverride
        : ((isFront != 0U) ? UKE_CSIPHY_FRONT_SETTLE_200 : UKE_CSIPHY_DEFAULT_SETTLE_200);
    uke_u32 err = UKE_CAM_HW_OK;
    uke_u32 i;
    uke_u64 dummyUs = 0ULL;
    UKE_CAM_SMMU_BYPASS ifeSmmu;

    if (ctx == 0 || sess == 0 || dmaPa0 == 0ULL || dmaPa1 == 0ULL || dmaBytes < needBytes) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    UkeCamZeroMem(sess, (uke_u32)sizeof(*sess));
    UkeCamZeroMem(&ifeSmmu, (uke_u32)sizeof(ifeSmmu));
    sess->IsFront       = (isFront != 0U) ? 1U : 0U;
    sess->FrameBytes    = needBytes;
    sess->BufPa[0]      = dmaPa0;
    sess->BufPa[1]      = dmaPa1;
    sess->ActiveBufIdx  = 0U;
    sess->IfeSmmuSlot   = UKE_CAM_SMMU_INVALID_IDX;
    sess->IfeSmmuBank   = UKE_CAM_SMMU_INVALID_IDX;
    sess->QupSmmuSlot   = UKE_CAM_SMMU_INVALID_IDX;
    sess->QupSmmuBank   = UKE_CAM_SMMU_INVALID_IDX;

    if (ctx->Mmio.CmdDbBase == 0 || ctx->Mmio.RscBase == 0 ||
        ctx->Mmio.GccCamPageBase == 0 || ctx->Mmio.CamCcBase == 0 ||
        ctx->Mmio.TlmmBase == 0 || ctx->Mmio.SmmuBase == 0 ||
        ctx->Mmio.IfeLite0Base == 0 || ctx->Mmio.IfeLite0Size < UKE_CAM_IFE_LITE0_SIZE) {
        sess->LastStep = 1U; sess->LastHwError = UKE_CAM_HW_ERR_NOT_MAPPED;
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    if (isFront == 0U) {
        if (ctx->Mmio.CciBase == 0 || ctx->Mmio.Csiphy1Base == 0 || ctx->Mmio.Csiphy1Size < UKE_CAM_CSIPHY1_SIZE) {
            sess->LastStep = 2U; sess->LastHwError = UKE_CAM_HW_ERR_NOT_MAPPED;
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        if (ctx->CmdDbResolved == 0U) {
            err = UkeCamHwResolveCmdDb(ctx);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 10U; sess->LastHwError = err; return err; }
        }
    } else {
        if (ctx->Mmio.GccQup1S0PageBase == 0 || ctx->Mmio.GccQup1WrapPageBase == 0 ||
            ctx->Mmio.GccVotePageBase == 0 || ctx->Mmio.Qup1Se0Base == 0 ||
            ctx->Mmio.Csiphy4Base == 0 || ctx->Mmio.Csiphy4Size < UKE_CAM_CSIPHY4_SIZE) {
            sess->LastStep = 3U; sess->LastHwError = UKE_CAM_HW_ERR_NOT_MAPPED;
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        if (ctx->FrontCmdDbResolved == 0U) {
            err = UkeCamHwResolveFrontCmdDb(ctx);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 10U; sess->LastHwError = err; return err; }
        }
    }

    if (isFront == 0U) {
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 20U; goto fail; }
        sess->PinMask |= UKE_CAM_PIN_BIT_RST;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_WIDE, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 21U; goto fail; }
        sess->PinMask |= UKE_CAM_PIN_BIT_AVDD;

        for (i = 0U; i < UKE_CAM_REAR_RAIL_COUNT; ++i) {
            err = UkeCamHwVoteVrmRail(ctx, i, 1U);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 30U + i; goto fail; }
            if (g_UkeCamRearVrmRails[i].Dedicated != 0U) sess->RailDedicatedMask |= (1U << i);
        }
    } else {
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 20U; goto fail; }
        sess->PinMask |= UKE_CAM_FPIN_BIT_RST;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_FRONT, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 21U; goto fail; }
        sess->PinMask |= UKE_CAM_FPIN_BIT_AVDD;

        for (i = 0U; i < UKE_CAM_FRONT_RAIL_COUNT; ++i) {
            err = UkeCamHwVoteFrontVrmRail(ctx, i, 1U);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 30U + i; goto fail; }
            if (g_UkeCamFrontVrmRails[i].Dedicated != 0U) sess->RailDedicatedMask |= (1U << i);
        }
    }
    err = UkeCamVoteSharedRailOn(ctx, "ldob2", 880U, UKE_PMIC5_LDO_MODE_NPM);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 35U; goto fail; }
    err = UkeCamVoteSharedRailOn(ctx, "ldob4", 1200U, UKE_PMIC5_LDO_MODE_NPM);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 36U; goto fail; }
    UkeCamDelay(ctx, UKE_CAM_DELAY_RAILS_US, &dummyUs);

    err = UkeCamHwConfigTlmmPin(ctx, (isFront != 0U) ? UKE_CAM_GPIO_AVDD_FRONT : UKE_CAM_GPIO_AVDD_WIDE,
                                0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 37U; goto fail; }
    UkeCamDelay(ctx, UKE_CAM_DELAY_VANA_RAMP_US, &dummyUs);

    err = UkeCamHwPinMmCxFloor(ctx);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 38U; goto fail; }

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF, 0, &sess->GccAhbWasOn);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 40U; goto fail; }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_GCC_AHB;

    {
        uke_u32 preGdsc = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_GDSCR);
        uke_u32 preCfg  = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_CFG_GDSCR);
        uke_u32 gdscSnap = 0U;
        sess->GdscWasOn = ((preGdsc & UKE_CAMCC_GDSC_SW_COLLAPSE) == 0U &&
                           UkeCamTitanGdscIsOn(preGdsc, preCfg)) ? 1U : 0U;
        err = UkeCamTitanGdscEnable(ctx, &gdscSnap);
        if (err != UKE_CAM_HW_OK) {
            sess->LastStep = 41U;
            if (diag != 0) {
                diag->CsidHwVer   = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_GDSCR);
                diag->VfeTopHwVer = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_CFG_GDSCR);
            }
            goto fail;
        }
    }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_TITAN_GDSC;

    err = UkeCamPll0Enable(ctx, &sess->Pll0WeEnabled);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 42U; goto fail; }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_PLL0;

    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_SLOW_AHB_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_AHB_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 43U; goto fail; }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_CPAS_AHB;

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CORE_AHB_CBCR, 1, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 44U; goto fail; }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_CORE_AHB;

    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_FAST_AHB_CMD_RCGR, UKE_CAMCC_RCG_CFG_PLL0_200M, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_FAST_AHB_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 45U; goto fail; }
    sess->ClkEnMask |= UKE_CAM_CLK_BIT_CPAS_FAST_AHB;

    if (isFront == 0U) {
        err = UkeCamRcgConfigure(ctx, UKE_CAMCC_CCI_0_CMD_RCGR, UKE_CAMCC_RCG_CFG_CCI0_37P5, 1);
        if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CCI_0_CBCR, 0, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 46U; goto fail; }
        sess->ClkEnMask |= UKE_CAM_CLK_BIT_CCI0;

        err = UkeCamRcgConfigure(ctx, UKE_CAMCC_MCLK0_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 1);
        if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK0_CBCR, 0, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 47U; goto fail; }
        sess->ClkEnMask |= UKE_CAM_CLK_BIT_MCLK0;
    } else {
        UKE_CAM_QUP1_CLK_STATE qst;
        UkeCamZeroMem(&qst, (uke_u32)sizeof(qst));
        err = UkeCamRcgConfigure(ctx, UKE_CAMCC_MCLK4_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 1);
        if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK4_CBCR, 0, &sess->Mclk4WasOn);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 47U; goto fail; }
        sess->FClkMask |= UKE_CAM_FCLK_BIT_MCLK4;

        err = UkeCamQup1ClocksEnable(ctx, &qst, &sess->FClkMask);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 48U; goto fail; }
        sess->QupVoteBefore  = qst.VoteBefore;
        sess->QupWeVotedBits = qst.WeVotedBits;
        sess->QupVoted       = qst.Voted;
        sess->QupClksUp      = 1U;
    }

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_QMIP_NRT_AHB_CBCR_OFF, 1, &sess->GccQmipNrtWasOn);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 70U; goto fail; }
    sess->S1ClkMask |= (1U << 0U);
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_QMIP_RT_AHB_CBCR_OFF, 1, &sess->GccQmipRtWasOn);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 71U; goto fail; }
    sess->S1ClkMask |= (1U << 1U);
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_HF_AXI_OFF, 1, &sess->GccHfAxiWasOn);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 72U; goto fail; }
    sess->S1ClkMask |= (1U << 2U);
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_SF_AXI_OFF, 1, &sess->GccSfAxiWasOn);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 73U; goto fail; }
    sess->S1ClkMask |= (1U << 3U);

    if (ctx->Mmio.CamCestaBase != 0 && ctx->Mmio.CamCestaSize >= UKE_CAM_CESTA_SIZE &&
        UkeCamRd32(ctx->Mmio.CamCestaBase, UKE_CESTA_ENABLE_REG) != 0U) {
        sess->CestaActive = 1U;
    }
    if (sess->CestaActive != 0U) {
        err = UkeCamCestaVoteNd0(ctx, UKE_CESTA_CRMB_200M);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 74U; goto fail; }
        sess->CestaNd0Voted = 1U;
        sess->S1ClkMask |= (1U << 4U) | (1U << 5U);
    } else {
        err = UkeCamRcgConfigure(ctx, UKE_CAMCC_CAMNOC_RT_CMD_RCGR, UKE_CAMCC_RCG_CFG_PLL0_200M, 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_RT_CBCR, 1, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 74U; goto fail; }
        sess->S1ClkMask |= (1U << 4U);
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_NRT_CBCR, 1, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 75U; goto fail; }
        sess->S1ClkMask |= (1U << 5U);
    }

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_DCD_XO_CBCR, 1, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 76U; goto fail; }
    sess->S1ClkMask |= (1U << 6U);
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_XO_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 77U; goto fail; }
    sess->S1ClkMask |= (1U << 7U);

    if (sess->CestaActive != 0U) {
        err = UkeCamCestaVoteVcd7(ctx, 1U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 78U; goto fail; }
        sess->CestaVcd7Voted = 1U;
        sess->S1ClkMask |= (1U << 8U) | (1U << 10U) | (1U << 13U);
    } else {
        err = UkeCamRcgConfigure(ctx, UKE_CAMCC_CPHY_RX_CMD_RCGR, UKE_CAMCC_RCG_CFG_PLL0_400M, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 78U; goto fail; }
        sess->S1ClkMask |= (1U << 8U);
    }

    err = UkeCamRcgConfigure(ctx, (isFront != 0U) ? UKE_CAMCC_CSI4PHYTIMER_RCGR : UKE_CAMCC_CSI1PHYTIMER_RCGR,
                             UKE_CAMCC_RCG_CFG_PLL0_400M, 0);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase,
                               (isFront != 0U) ? UKE_CAMCC_CSI4PHYTIMER_CBCR : UKE_CAMCC_CSI1PHYTIMER_CBCR, 0, 0);
    }
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 79U; goto fail; }
    sess->S1ClkMask |= (1U << 9U);

    if (sess->CestaActive == 0U) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase,
                               (isFront != 0U) ? UKE_CAMCC_CSIPHY4_CBCR : UKE_CAMCC_CSIPHY1_CBCR, 1, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 80U; goto fail; }
        sess->S1ClkMask |= (1U << 10U);
    }

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_AHB_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 81U; goto fail; }
    sess->S1ClkMask |= (1U << 11U);

    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_IFE_LITE_CSID_RCGR, UKE_CAMCC_RCG_CFG_PLL0_400M, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CSID_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 82U; goto fail; }
    sess->S1ClkMask |= (1U << 12U);

    if (sess->CestaActive == 0U) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CPHY_CBCR, 1, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 83U; goto fail; }
        sess->S1ClkMask |= (1U << 13U);
    }

    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_IFE_LITE_CMD_RCGR, UKE_CAMCC_RCG_CFG_PLL0_400M, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_IFE_LITE_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 84U; goto fail; }
    sess->S1ClkMask |= (1U << 14U);

    err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_CPAS_IFE_LITE_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 85U; goto fail; }
    sess->S1ClkMask |= (1U << 15U);

    if (UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_QDSS_DEBUG_XO_CBCR, 1, 0) == UKE_CAM_HW_OK) {
        sess->S1ClkMask |= (1U << 19U);
    }
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_ICP_CMD_RCGR, UKE_CAMCC_RCG_CFG_PLL0_ODD_400M, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_CBCR, 0, 0);
    if (err == UKE_CAM_HW_OK) err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_AHB_CBCR, 0, 0);
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 87U; goto fail; }
    sess->IcpClksOn = 1U;
    sess->S1ClkMask |= (1U << 16U);

    if (UkeCamCpasQChannelOpen(ctx) == UKE_CAM_HW_OK) {
        sess->QchOpenedOk = 1U;
        sess->S1ClkMask |= (1U << 18U);
    }
    if (sess->CestaActive != 0U) {
        sess->S1ClkMask |= (1U << 17U);
    }
    if (diag != 0) {
        if (ctx->Mmio.CpasTopBase != 0 && ctx->Mmio.CpasTopSize >= UKE_CAM_CPAS_TOP_SIZE) {
            diag->QchStatus = UkeCamRd32(ctx->Mmio.CpasTopBase, UKE_CPAS_TOP_QCHANNEL_STATUS);
        }
        diag->CamnocRtCbcr  = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_RT_CBCR);
        diag->CamnocNrtCbcr = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_CAMNOC_NRT_CBCR);
        diag->GccHfAxiCbcr  = UkeCamRd32(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_HF_AXI_OFF);
        diag->GccSfAxiCbcr  = UkeCamRd32(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_SF_AXI_OFF);
        if (ctx->Mmio.CamCestaBase != 0 && ctx->Mmio.CamCestaSize >= UKE_CAM_CESTA_SIZE) {
            diag->CestaNd0Sts = UkeCamRd32(ctx->Mmio.CamCestaBase, UKE_CESTA_CRMB_STS0);
        }
    }
    UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_ICP_CBCR);

    if (isFront != 0U) {
        volatile uke_u8 *seBase = ctx->Mmio.Qup1Se0Base;
        uke_u32 fwRev = UkeCamRd32(seBase, UKE_GENI_FW_REVISION_RO);
        uke_u32 dmaIf = UkeCamRd32(seBase, UKE_GENI_DMA_IF_EN_RO);
        if (fwRev == 0U || fwRev == 0xFFFFFFFFU || ((fwRev >> 8U) & 0xFFU) != UKE_GENI_PROTO_I2C) {
            err = UKE_CAM_HW_ERR_GENI_BAD_PROTO; sess->LastStep = 61U; goto fail;
        }
        sess->QupUseDma = ((dmaIf & 1U) != 0U) ? 1U : 0U;
        if (sess->QupUseDma != 0U) {
            UKE_CAM_SMMU_BYPASS qupSmmu;
            UkeCamZeroMem(&qupSmmu, (uke_u32)sizeof(qupSmmu));
            err = UkeCamSmmuConfigureBypass(ctx, UKE_CAM_QUP1_SMMU_SID, &qupSmmu);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 62U; goto fail; }
            UkeCamStreamSmmuSave(&qupSmmu, &sess->QupSmmuConfigured, &sess->QupSmmuOwned,
                                 &sess->QupSmmuSlot, &sess->QupSmmuBank, &sess->QupSmmuPageSize);
            if (ctx->Ops.AllocDmaPage == 0 ||
                !ctx->Ops.AllocDmaPage(ctx->Ops.UserCtx, UKE_CAM_GENI_DMA_PAGE_BYTES, &sess->QupDmaVa, &sess->QupDmaPa) ||
                sess->QupDmaVa == 0 || sess->QupDmaPa == 0ULL || sess->QupDmaPa > 0xFFFFFFFFULL) {
                err = UKE_CAM_HW_ERR_DMA_ALLOC; sess->LastStep = 63U; goto fail;
            }
        }
        UkeCamGeniSeInit(seBase, sess->QupUseDma);
    }

    err = UkeCamSmmuConfigureBypassEx(ctx, UKE_CAM_IFE_SMMU_SID, UKE_CAM_IFE_SMMU_SID_MASK, &ifeSmmu);
    if (diag != 0) {
        diag->SmmuSlot = ifeSmmu.Slot;
        diag->SmmuBank = ifeSmmu.Bank;
    }
    if (err != UKE_CAM_HW_OK) { sess->LastStep = 86U; goto fail; }
    UkeCamStreamSmmuSave(&ifeSmmu, &sess->IfeSmmuConfigured, &sess->IfeSmmuOwned,
                         &sess->IfeSmmuSlot, &sess->IfeSmmuBank, &sess->IfeSmmuPageSize);

    if (isFront == 0U) {
        UKE_CAM_REAR_PROBE_RESULT probeRes;
        UkeCamZeroMem(&probeRes, (uke_u32)sizeof(probeRes));

        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK0, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 1U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 50U; goto fail; }
        sess->PinMask |= UKE_CAM_PIN_BIT_MCLK0;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SDA1, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 51U; goto fail; }
        sess->PinMask |= UKE_CAM_PIN_BIT_SDA1;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_CCI0_SCL1, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_4MA, 0U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 52U; goto fail; }
        sess->PinMask |= UKE_CAM_PIN_BIT_SCL1;
        UkeCamDelay(ctx, UKE_CAM_DELAY_MCLK_SETTLE_US, &dummyUs);

        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_WIDE, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 53U; goto fail; }
        UkeCamDelay(ctx, UKE_CAM_DELAY_RST_SETTLE_US, &dummyUs);

        err = UkeCamHwCciResetAndReadOv13b10(ctx, &probeRes);
        if (diag != 0) {
            diag->SensId  = probeRes.SensId;
            diag->SidUsed = probeRes.SidUsed;
        }
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 60U; goto fail; }
        sess->Sid7 = (uke_u8)probeRes.SidUsed;

        for (i = 0U; i < UKE_OV13B10_INIT_REG_COUNT; ++i) {
            err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, g_UkeOv13b10InitRegs[i].Reg, g_UkeOv13b10InitRegs[i].Val, 0);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 90U; goto fail; }
            if (diag != 0) diag->RegsWritten++;
            if (g_UkeOv13b10InitRegs[i].DelayMs > 0U) UkeCamDelay(ctx, (uke_u32)g_UkeOv13b10InitRegs[i].DelayMs * 1000U, &dummyUs);
        }
        for (i = 0U; i < UKE_OV13B10_MODE2_REG_COUNT; ++i) {
            err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, g_UkeOv13b10Mode2Regs[i].Reg, g_UkeOv13b10Mode2Regs[i].Val, 0);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 91U; goto fail; }
            if (diag != 0) diag->RegsWritten++;
            if (g_UkeOv13b10Mode2Regs[i].DelayMs > 0U) UkeCamDelay(ctx, (uke_u32)g_UkeOv13b10Mode2Regs[i].DelayMs * 1000U, &dummyUs);
        }
        err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x380EU, 0x0CU, 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x380FU, 0x7CU, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 92U; goto fail; }
        if (diag != 0) diag->RegsWritten += 2U;

        if ((flags & 1U) != 0U) {
            err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x5080U, 0x80U, 0);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 93U; goto fail; }
            if (diag != 0) diag->RegsWritten += 1U;
        } else {
            err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x5080U, 0x00U, 0);
            if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3501U, (uke_u8)(1800U >> 8U), 0);
            if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3502U, (uke_u8)(1800U & 0xFFU), 0);
            if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3508U, 0x02U, 0);
            if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3509U, 0x00U, 0);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 93U; goto fail; }
            if (diag != 0) diag->RegsWritten += 5U;
        }
    } else {
        volatile uke_u8 *seBase = ctx->Mmio.Qup1Se0Base;
        uke_u32 attempt;
        int idOk = 0;

        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK4, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 50U; goto fail; }
        sess->PinMask |= UKE_CAM_FPIN_BIT_MCLK4;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SDA, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 51U; goto fail; }
        sess->PinMask |= UKE_CAM_FPIN_BIT_SDA;
        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SCL, 1U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 52U; goto fail; }
        sess->PinMask |= UKE_CAM_FPIN_BIT_SCL;
        UkeCamDelay(ctx, UKE_CAM_DELAY_MCLK_SETTLE_US, &dummyUs);

        err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U, UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 53U; goto fail; }
        UkeCamDelay(ctx, UKE_CAM_DELAY_RST_SETTLE_US, &dummyUs);

        for (attempt = 0U; attempt < 3U; ++attempt) {
            uke_u8 rx[4] = { 0U, 0U, 0U, 0U };
            int gotNack = 0;
            sess->Sid7 = kFrontSids[attempt];
            err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0xFDU, 0x00U);
            if (err == UKE_CAM_HW_OK) {
                err = UkeCamGeniReadReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x00U, rx, 4U, &gotNack);
            }
            if (err == UKE_CAM_HW_OK) {
                if (diag != 0) {
                    diag->SidUsed = sess->Sid7;
                    diag->SensId  = ((uke_u32)rx[0] << 16U) | ((uke_u32)rx[1] << 8U) | (uke_u32)rx[2];
                }
                if (UkeCamCheckChipId(&g_UkeCamFront, rx, 3U)) { idOk = 1; break; }
                err = UKE_CAM_HW_ERR_ID_MISMATCH;
                break;
            }
            if (!gotNack && err != UKE_CAM_HW_ERR_GENI_NACK) break;
        }
        if (!idOk) {
            err = (err != UKE_CAM_HW_OK) ? err : UKE_CAM_HW_ERR_ID_MISMATCH;
            sess->LastStep = 60U; goto fail;
        }

        for (i = 0U; i < UKE_OV08D10_MODE0_REG_COUNT; ++i) {
            err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7,
                                      g_UkeOv08d10Mode0Regs[i].Reg, g_UkeOv08d10Mode0Regs[i].Val);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 90U; goto fail; }
            if (diag != 0) diag->RegsWritten++;
            if (g_UkeOv08d10Mode0Regs[i].DelayMs > 0U) UkeCamDelay(ctx, (uke_u32)g_UkeOv08d10Mode0Regs[i].DelayMs * 1000U, &dummyUs);
        }
        err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0xFDU, 0x01U);
        if ((flags & 1U) != 0U) {
            if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x12U, 0x01U);
            if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x01U, 0x01U);
            if (diag != 0) diag->RegsWritten += 3U;
        } else {
            if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x12U, 0x00U);
            if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x24U, 0x48U);
            if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x01U, 0x01U);
            if (diag != 0) diag->RegsWritten += 4U;
        }
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 93U; goto fail; }
    }

    UkeCamCsiphyProgram2Ph(ctx,
                           (isFront != 0U) ? ctx->Mmio.Csiphy4Base : ctx->Mmio.Csiphy1Base,
                           (isFront != 0U) ? UKE_CSIPHY_LANE_EN_2LN_DPHY : UKE_CSIPHY_LANE_EN_4LN_DPHY,
                           settleCnt);
    sess->PhyActive = 1U;

    {
        volatile uke_u8 *ife = ctx->Mmio.IfeLite0Base;
        uke_u32 waited;
        uke_u32 topIrq = 0U;

        if (diag != 0) {
            diag->CsidHwVer   = UkeCamRd32(ife, UKE_CSID_HW_VERSION);
            diag->VfeTopHwVer = UkeCamRd32(ife, UKE_VFELITE_TOP_HW_VER);
            diag->VfeBusHwVer = UkeCamRd32(ife, UKE_VFELITE_BUS_HW_VER);
        }

        UkeCamWr32(ife, UKE_CSID_TOP_IRQ_MASK, 0x00000001U);
        UkeCamWr32(ife, UKE_CSID_RESET_CFG, 0x00000011U);
        UkeCamWr32(ife, UKE_CSID_RESET_CMD, 0x00000002U);
        UkeCamBarrier();
        for (waited = 0U; waited < 500U; ++waited) {
            topIrq = UkeCamRd32(ife, UKE_CSID_TOP_IRQ_STATUS);
            if ((topIrq & 0x00000001U) != 0U) break;
            UkeCamDelay(ctx, 100U, &dummyUs);
        }
        if ((topIrq & 0x00000001U) == 0U) {
            err = UKE_CAM_HW_ERR_CSID_RESET_TO; sess->LastStep = 100U; goto fail;
        }
        UkeCamWr32(ife, UKE_CSID_TOP_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_RX_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_RDI0_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_BUFDONE_IRQ_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_IRQ_CMD, 0x00000001U);
        UkeCamBarrier();

        UkeCamWr32(ife, UKE_CSID_RDI0_CFG0, 0x002B2240U);
        UkeCamWr32(ife, UKE_CSID_RDI0_CFG1, 0x00008008U);
        UkeCamWr32(ife, UKE_CSID_RDI0_CFG0, 0x802B2240U);
        UkeCamWr32(ife, UKE_CSID_RDI0_ERR_REC_CFG0, 0x00000009U);
        UkeCamWr32(ife, UKE_CSID_RDI0_FMT_MEAS_CFG0, 0x0000000FU);
        UkeCamWr32(ife, UKE_CSID_RX_IRQ_MASK, 0x07FFFFFFU);
        UkeCamWr32(ife, UKE_CSID_RDI0_IRQ_MASK, 0x3FFFFFFFU);
        UkeCamWr32(ife, UKE_CSID_BUFDONE_IRQ_MASK, 0x0000001FU);

        UkeCamWr32(ife, UKE_VFELITE_TOP_DEBUG_CFG, 0x00000003U);
        UkeCamWr32(ife, UKE_VFELITE_BUS_OVF_CLEAR, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_VFELITE_BUS_IRQ_CLEAR0, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_VFELITE_BUS_IRQ_CMD, 0x00000001U);
        UkeCamWr32(ife, UKE_VFELITE_BUS_IRQ_MASK0, 0xFFFFFFFFU);

        UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_ADDR, (uke_u32)(dmaPa0 >> 8U));
        UkeCamWr32(ife, UKE_VFELITE_WM0_ADDR_CFG, (uke_u32)(dmaPa0 & 0xFFU));
        UkeCamWr32(ife, UKE_VFELITE_WM0_FRAME_INCR, needBytes >> 8U);
        if ((flags & 2U) != 0U) {
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG0, 0x0000FFFFU);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG1, 0x00000000U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG2, 0x0000FFFFU);
        } else if (isFront == 0U) {
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG0, (1184U << 16U) | 165U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG1, 0x00000000U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG2, 2640U);
        } else {
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG0, (2448U << 16U) | 255U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG1, 0x00000000U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_CFG2, 4080U);
        }
        UkeCamWr32(ife, UKE_VFELITE_WM0_PACKER_CFG, 0x00000000U);
        UkeCamWr32(ife, UKE_VFELITE_WM0_MMU_PREF_CFG, 0x00000001U);
        UkeCamWr32(ife, UKE_VFELITE_WM0_MMU_PREF_MAX, 0xFFFFFFFFU);
        UkeCamWr32(ife, UKE_VFELITE_WM0_DBG_STAT_CFG, 0x00000B00U);
        UkeCamWr32(ife, UKE_VFELITE_WM0_CFG, ((flags & 2U) != 0U) ? 0x00010001U : 0x00000001U);

        UkeCamWr32(ife, UKE_CSID_RDI0_CTRL, 0x00000001U);
        UkeCamWr32(ife, UKE_CSID_RUP_AUP_CMD, 0x00100010U);
        UkeCamBarrier();

        UkeCamWr32(ife, UKE_CSID_CSI2_RX_CFG0, (isFront != 0U) ? 0x00500101U : 0x00232103U);
        UkeCamWr32(ife, UKE_CSID_CSI2_RX_CFG1, 0x00000041U);
        UkeCamBarrier();
        sess->CsidActive = 1U;
    }

    if (isFront == 0U) {
        uke_u8 rb = 0U;
        err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x0100U, 0x01U, 0);
        if (err != UKE_CAM_HW_OK) { sess->LastStep = 105U; goto fail; }
        if (diag != 0) {
            diag->RegsWritten++;
            if (UkeCamCciRead1OnM1Q1(ctx, sess->Sid7, 0x0100U, &rb) == UKE_CAM_HW_OK) {
                diag->StreamOnReadback = rb;
            }
        }
    } else {
        uke_u8 rb = 0U;
        for (i = 0U; i < 8U; ++i) {
            err = UkeCamGeniWriteReg8(ctx, ctx->Mmio.Qup1Se0Base, sess->QupUseDma,
                                      sess->QupDmaVa, sess->QupDmaPa, sess->Sid7,
                                      kFrontStreamOn[i].Reg, kFrontStreamOn[i].Val);
            if (err != UKE_CAM_HW_OK) { sess->LastStep = 105U; goto fail; }
            if (diag != 0) diag->RegsWritten++;
        }
        if (diag != 0 &&
            UkeCamGeniReadReg8(ctx, ctx->Mmio.Qup1Se0Base, sess->QupUseDma,
                               sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0xA0U, &rb, 1U, 0) == UKE_CAM_HW_OK) {
            diag->StreamOnReadback = rb;
        }
    }
    sess->SensorStreaming = 1U;
    sess->Active          = 1U;
    sess->LastStep        = 0U;
    sess->LastHwError     = UKE_CAM_HW_OK;
    return UKE_CAM_HW_OK;

fail:
    sess->LastHwError = err;
    if (diag != 0) {
        diag->HwError       = err;
        diag->LastStep      = sess->LastStep;
        diag->Stage1ClkMask = sess->S1ClkMask;
    }
    (void)UkeCamHwStreamStop(ctx, sess);
    return err;
}

uke_u32 UkeCamHwStreamStart(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 isFront,
    uke_u64 dmaPa0,
    uke_u64 dmaPa1,
    uke_u32 dmaBytes,
    UKE_CAM_STREAM_SESSION *sess
)
{
    return UkeCamHwStreamStartEx(ctx, isFront, 0U, 0U, dmaPa0, dmaPa1, dmaBytes, sess, 0);
}

uke_u32 UkeCamHwStreamWaitFrame(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_STREAM_SESSION *sess,
    uke_u32 timeoutMs,
    const volatile uke_u32 *stopFlag,
    uke_u32 *outCompletedBufIdx
)
{
    volatile uke_u8 *ife;
    uke_u32 elapsed;
    uke_u32 limitMs = (timeoutMs != 0U) ? timeoutMs : 1000U;
    uke_u64 dummyUs = 0ULL;

    if (ctx == 0 || sess == 0 || sess->Active == 0U || ctx->Mmio.IfeLite0Base == 0 || outCompletedBufIdx == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    ife = ctx->Mmio.IfeLite0Base;

    for (elapsed = 0U; elapsed < limitMs; ++elapsed) {
        uke_u32 busSt, rdiSt, bufSt;
        int frameHit = 0;

        if (stopFlag != 0 && *stopFlag != 0U) {
            return UKE_CAM_HW_ERR_CAPTURE_TO;
        }

        busSt = UkeCamRd32(ife, UKE_VFELITE_BUS_IRQ_STATUS0);
        rdiSt = UkeCamRd32(ife, UKE_CSID_RDI0_IRQ_STATUS);
        bufSt = UkeCamRd32(ife, UKE_CSID_BUFDONE_IRQ_STATUS);
        if ((busSt & 0x00000002U) != 0U || (bufSt & 0x00000002U) != 0U) {
            frameHit = 1;
        } else if ((rdiSt & 0x00000008U) != 0U) {
            UkeCamDelay(ctx, 2000U, &dummyUs);
            frameHit = 1;
        }

        if (frameHit) {
            uke_u32 completedIdx = sess->ActiveBufIdx;
            uke_u32 nextIdx      = completedIdx ^ 1U;
            uke_u64 nextPa       = sess->BufPa[nextIdx];

            UkeCamWr32(ife, UKE_CSID_RDI0_IRQ_CLEAR, 0xFFFFFFFFU);
            UkeCamWr32(ife, UKE_CSID_BUFDONE_IRQ_CLEAR, 0xFFFFFFFFU);
            UkeCamWr32(ife, UKE_CSID_IRQ_CMD, 0x00000001U);
            UkeCamWr32(ife, UKE_VFELITE_BUS_IRQ_CLEAR0, 0xFFFFFFFFU);
            UkeCamWr32(ife, UKE_VFELITE_BUS_IRQ_CMD, 0x00000001U);
            UkeCamWr32(ife, UKE_VFELITE_WM0_IMAGE_ADDR, (uke_u32)(nextPa >> 8U));
            UkeCamWr32(ife, UKE_VFELITE_WM0_ADDR_CFG, (uke_u32)(nextPa & 0xFFU));
            UkeCamWr32(ife, UKE_CSID_RUP_AUP_CMD, 0x00100010U);
            UkeCamDsbSy();

            sess->ActiveBufIdx = nextIdx;
            sess->FramesCaptured++;
            *outCompletedBufIdx = completedIdx;
            return UKE_CAM_HW_OK;
        }

        UkeCamDelay(ctx, 1000U, &dummyUs);
    }

    return UKE_CAM_HW_ERR_CAPTURE_TO;
}

uke_u32 UkeCamHwStreamSetExpGain(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_STREAM_SESSION *sess,
    uke_u32 expLines,
    uke_u32 gainReg
)
{
    uke_u32 err;

    if (ctx == 0 || sess == 0 || sess->Active == 0U) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }

    if (sess->IsFront == 0U) {
        err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3208U, 0x00U, 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3501U, (uke_u8)((expLines >> 8U) & 0xFFU), 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3502U, (uke_u8)(expLines & 0xFFU), 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3508U, (uke_u8)((gainReg >> 8U) & 0x1FU), 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3509U, (uke_u8)(gainReg & 0xF0U), 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3208U, 0x10U, 0);
        if (err == UKE_CAM_HW_OK) err = UkeCamCciWrite16OnM1Q1(ctx, sess->Sid7, 0x3208U, 0xA0U, 0);
        return err;
    } else {
        volatile uke_u8 *seBase = ctx->Mmio.Qup1Se0Base;
        uke_u32 e2 = expLines << 1U;
        if (seBase == 0) return UKE_CAM_HW_ERR_NOT_MAPPED;
        err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0xFDU, 0x01U);
        if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x02U, (uke_u8)((e2 >> 16U) & 0x7FU));
        if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x03U, (uke_u8)((e2 >> 8U) & 0xFFU));
        if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x04U, (uke_u8)(e2 & 0xFEU));
        if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x24U, (uke_u8)(gainReg & 0xFFU));
        if (err == UKE_CAM_HW_OK) err = UkeCamGeniWriteReg8(ctx, seBase, sess->QupUseDma, sess->QupDmaVa, sess->QupDmaPa, sess->Sid7, 0x01U, 0x01U);
        return err;
    }
}

static uke_u32 UkeCamHwCaptureSingleRaw10(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 isFront,
    uke_u32 flags,
    uke_u32 settleCntOverride,
    uke_u32 timeoutMs,
    volatile uke_u8 *dmaVa,
    uke_u64 dmaPa,
    uke_u32 dmaBytes,
    UKE_CAM_STAGE1_RESULT *res
)
{
    const uke_u32 frameBytes = (isFront != 0U) ? (4080U * 2448U) : (2640U * 1184U);
    const uke_u32 maxPollMs  = (timeoutMs != 0U && timeoutMs <= 5000U) ? timeoutMs : 500U;
    const uke_u32 targetFrames = ((flags & 1U) != 0U) ? 2U : 3U;
    UKE_CAM_STREAM_SESSION sess;
    uke_u32 err, unwErr, i, f, bufIdx = 0U;
    uke_u32 gotDone = 0U;

    if (ctx == 0 || res == 0 || dmaVa == 0 || dmaPa == 0ULL || dmaBytes < frameBytes) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    UkeCamZeroMem(res, (uke_u32)sizeof(*res));
    res->FlagsUsed = flags;
    res->SmmuSlot  = UKE_CAM_SMMU_INVALID_IDX;
    res->SmmuBank  = UKE_CAM_SMMU_INVALID_IDX;

    {
        volatile uke_u32 *w = (volatile uke_u32 *)dmaVa;
        uke_u32 nWords = frameBytes / 4U;
        for (i = 0U; i < nWords; ++i) {
            w[i] = 0xA5A5A5A5U;
        }
        UkeCamDsbSy();
    }

    err = UkeCamHwStreamStartEx(ctx, isFront, flags, settleCntOverride, dmaPa, dmaPa, dmaBytes, &sess, res);
    if (err != UKE_CAM_HW_OK) {
        res->UnwindOk = 1U;
        return err;
    }

    for (f = 0U; f < targetFrames; ++f) {
        if (UkeCamHwStreamWaitFrame(ctx, &sess, maxPollMs, 0, &bufIdx) == UKE_CAM_HW_OK) {
            if ((f + 1U) == targetFrames) {
                gotDone = 1U;
            }
        } else {
            break;
        }
    }

    if (ctx->Mmio.IfeLite0Base != 0) {
        volatile uke_u8 *ife = ctx->Mmio.IfeLite0Base;
        res->RxIrqStat      = UkeCamRd32(ife, UKE_CSID_RX_IRQ_STATUS);
        res->Rdi0IrqStat    = UkeCamRd32(ife, UKE_CSID_RDI0_IRQ_STATUS);
        res->BufDoneIrqStat = UkeCamRd32(ife, UKE_CSID_BUFDONE_IRQ_STATUS);
        res->BusIrqStat     = UkeCamRd32(ife, UKE_VFELITE_BUS_IRQ_STATUS0);
        res->TotalPkts      = UkeCamRd32(ife, UKE_CSID_TOTAL_PKTS_RCVD);
        res->StatsEcc       = UkeCamRd32(ife, UKE_CSID_STATS_ECC);
        res->TotalCrcErr    = UkeCamRd32(ife, UKE_CSID_TOTAL_CRC_ERR);
        res->FormatMeasure0 = UkeCamRd32(ife, UKE_CSID_RDI0_FMT_MEAS0);
        res->ByteCntrPing   = UkeCamRd32(ife, UKE_CSID_RDI0_DBG_BYTE_PING);
        res->WmAddrStat0    = UkeCamRd32(ife, UKE_VFELITE_WM0_ADDR_STAT0);
        res->BusViolation   = UkeCamRd32(ife, UKE_VFELITE_BUS_CCIF_VIOL);
        res->BusOverflow    = UkeCamRd32(ife, UKE_VFELITE_BUS_OVF_STATUS);
        res->BusImgSizeViol = UkeCamRd32(ife, UKE_VFELITE_BUS_IMGSIZE_VIOL);
    }

    UkeCamDsbSy();
    {
        uke_u32 nonSent = 0U;
        for (i = 0U; i < frameBytes; ++i) {
            if (dmaVa[i] != 0xA5U) {
                nonSent++;
            }
        }
        res->NonSentinelBytes = nonSent;
        for (i = 0U; i < 4U; ++i) {
            res->FirstWords[i] = ((const volatile uke_u32 *)dmaVa)[i];
        }
    }
    if (!gotDone && res->NonSentinelBytes == 0U) {
        err           = UKE_CAM_HW_ERR_CAPTURE_TO;
        res->HwError  = err;
        res->LastStep = 110U;
    }

    res->Stage1ClkMask = sess.S1ClkMask;
    unwErr = UkeCamHwStreamStop(ctx, &sess);
    res->UnwindOk = (unwErr == UKE_CAM_HW_OK) ? 1U : 0U;
    return err;
}

uke_u32 UkeCamHwCaptureRearRaw10(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 flags,
    uke_u32 settleCntOverride,
    uke_u32 timeoutMs,
    volatile uke_u8 *dmaVa,
    uke_u64 dmaPa,
    uke_u32 dmaBytes,
    UKE_CAM_STAGE1_RESULT *res
)
{
    return UkeCamHwCaptureSingleRaw10(ctx, 0U, flags, settleCntOverride, timeoutMs, dmaVa, dmaPa, dmaBytes, res);
}

uke_u32 UkeCamHwCaptureFrontRaw10(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 flags,
    uke_u32 settleCntOverride,
    uke_u32 timeoutMs,
    volatile uke_u8 *dmaVa,
    uke_u64 dmaPa,
    uke_u32 dmaBytes,
    UKE_CAM_STAGE1_RESULT *res
)
{
    return UkeCamHwCaptureSingleRaw10(ctx, 1U, flags, settleCntOverride, timeoutMs, dmaVa, dmaPa, dmaBytes, res);
}
