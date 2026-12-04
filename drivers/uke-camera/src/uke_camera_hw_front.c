// SPDX-License-Identifier: MIT
#include "uke_camera_hw_internal.h"

/* =========================================================================
 * Front OV08D10: GCC QUPv3_1 Clocks (wasOn-safe APCS Vote2 + RCG2)
 * ========================================================================= */


static int UkeCamGccBranchReady(uke_u32 cbcrVal, int allowHwCtl)
{
    if ((cbcrVal & UKE_GCC_CBCR_CLK_OFF) == 0U) {
        return 1;
    }
    if (allowHwCtl != 0 && (cbcrVal & UKE_GCC_CBCR_HW_CTL) != 0U) {
        return 1;
    }
    return 0;
}

uke_u32 UkeCamQup1ClocksEnable(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_QUP1_CLK_STATE *st,
    uke_u32 *ioClkEnMask
)
{
    volatile uke_u8 *gccS0   = ctx->Mmio.GccQup1S0PageBase;
    volatile uke_u8 *gccWrap = ctx->Mmio.GccQup1WrapPageBase;
    volatile uke_u8 *gccVote = ctx->Mmio.GccVotePageBase;
    uke_u32 dfsCtrl;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    UkeCamZeroMem(st, (uke_u32)sizeof(*st));
    if (gccS0 == 0 || gccWrap == 0 || gccVote == 0 ||
        ctx->Mmio.GccQup1S0PageSize < UKE_CAM_GCC_QUP1_S0_PAGE_SIZE ||
        ctx->Mmio.GccQup1WrapPageSize < UKE_CAM_GCC_QUP1_WR_PAGE_SIZE ||
        ctx->Mmio.GccVotePageSize < UKE_CAM_GCC_VOTE_PAGE_SIZE) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }

    /* Configure gcc_qupv3_wrap1_s0_clk_src to 19.2 MHz bi_tcxo when DFS is disabled */
    dfsCtrl = UkeCamRd32(gccS0, UKE_GCC_QUP1_S0_DFS_CTRL_OFF);
    if ((dfsCtrl & 1U) == 0U) {
        uke_u32 cfg;
        uke_u32 cmd;
        UkeCamWr32(gccS0, UKE_GCC_QUP1_S0_M_OFF, 0U);
        UkeCamWr32(gccS0, UKE_GCC_QUP1_S0_N_OFF, 0U);
        UkeCamWr32(gccS0, UKE_GCC_QUP1_S0_D_OFF, 0U);
        cfg = UkeCamRd32(gccS0, UKE_GCC_QUP1_S0_CFG_RCGR_OFF);
        cfg = (cfg & ~UKE_GCC_CFG_RCGR_RATE_MASK) | 1U; /* src=0 (bi_tcxo), hid_div=1 (19.2 MHz) */
        UkeCamWr32(gccS0, UKE_GCC_QUP1_S0_CFG_RCGR_OFF, cfg);
        UkeCamBarrier();

        cmd = UkeCamRd32(gccS0, UKE_GCC_QUP1_S0_CMD_RCGR_OFF);
        UkeCamWr32(gccS0, UKE_GCC_QUP1_S0_CMD_RCGR_OFF, cmd | 1U);
        UkeCamBarrier();

        deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
        for (;;) {
            cmd = UkeCamRd32(gccS0, UKE_GCC_QUP1_S0_CMD_RCGR_OFF);
            if ((cmd & 1U) == 0U) {
                break;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                return UKE_CAM_HW_ERR_CLK_TIMEOUT;
            }
            UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
        }
    }

    /* Vote wrap1 + S0 bits in GCC_APCS_CLOCK_BRANCH_ENA_VOTE_2 (0x00152010) via uke-soc-arb */
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        if (arb == NULL || !arb->Connected) {
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        st->VoteBefore = UkeCamRd32(gccVote, UKE_GCC_APCS_VOTE2_OFF);
        st->WeVotedBits = UKE_GCC_QUP1_SE0_VOTE_MASK & ~st->VoteBefore;
        if (!NT_SUCCESS(UkeArbClkVote(arb, UKE_GCC_VOTE_REG_BRANCH_2, UKE_GCC_QUP1_SE0_VOTE_MASK, TRUE))) {
            return UKE_CAM_HW_ERR_CLK_TIMEOUT;
        }
    }
#else
    {
        uke_u32 voteNow = UkeCamRd32(gccVote, UKE_GCC_APCS_VOTE2_OFF);
        st->VoteBefore  = voteNow;
        st->WeVotedBits = UKE_GCC_QUP1_SE0_VOTE_MASK & ~voteNow;
        if (st->WeVotedBits != 0U) {
            UkeCamWr32(gccVote, UKE_GCC_APCS_VOTE2_OFF, voteNow | UKE_GCC_QUP1_SE0_VOTE_MASK);
            UkeCamBarrier();
        }
    }
#endif
    st->Voted = 1U;

    /* Poll all 5 QUPv3_1 CBCRs until ready */
    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        uke_u32 mAhb   = UkeCamRd32(gccWrap, UKE_GCC_QUP1_M_AHB_CBCR_OFF);
        uke_u32 sAhb   = UkeCamRd32(gccWrap, UKE_GCC_QUP1_S_AHB_CBCR_OFF);
        uke_u32 core2x = UkeCamRd32(gccWrap, UKE_GCC_QUP1_CORE_2X_CBCR_OFF);
        uke_u32 core   = UkeCamRd32(gccWrap, UKE_GCC_QUP1_CORE_CBCR_OFF);
        uke_u32 s0     = UkeCamRd32(gccS0,   UKE_GCC_QUP1_S0_CBCR_OFF);

        int mOk  = UkeCamGccBranchReady(mAhb,   1);
        int sOk  = UkeCamGccBranchReady(sAhb,   1);
        int c2Ok = UkeCamGccBranchReady(core2x, 0);
        int cOk  = UkeCamGccBranchReady(core,   0);
        int s0Ok = UkeCamGccBranchReady(s0,     0);

        if (mOk)  *ioClkEnMask |= UKE_CAM_FCLK_BIT_QUP1_M_AHB;
        if (sOk)  *ioClkEnMask |= UKE_CAM_FCLK_BIT_QUP1_S_AHB;
        if (c2Ok) *ioClkEnMask |= UKE_CAM_FCLK_BIT_QUP1_CORE_2X;
        if (cOk)  *ioClkEnMask |= UKE_CAM_FCLK_BIT_QUP1_CORE;
        if (s0Ok) *ioClkEnMask |= UKE_CAM_FCLK_BIT_QUP1_S0;

        if (mOk && sOk && c2Ok && cOk && s0Ok) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CLK_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
}

void UkeCamQup1ClocksUnwind(
    UKE_CAM_HW_CTX *ctx,
    const UKE_CAM_QUP1_CLK_STATE *st,
    uke_u32 *outVoteAfter
)
{
    volatile uke_u8 *gccVote = ctx->Mmio.GccVotePageBase;
    uke_u32 voteCur;
    uke_u32 clearMask;

    if (gccVote == 0 || ctx->Mmio.GccVotePageSize < UKE_CAM_GCC_VOTE_PAGE_SIZE) {
        return;
    }

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    (void)clearMask;
    if (st->Voted != 0U && ctx->ArbSession != 0) {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        (VOID)UkeArbClkVote(arb, UKE_GCC_VOTE_REG_BRANCH_2, UKE_GCC_QUP1_SE0_VOTE_MASK, FALSE);
    }
    voteCur = UkeCamRd32(gccVote, UKE_GCC_APCS_VOTE2_OFF);
#else
    {
        voteCur = UkeCamRd32(gccVote, UKE_GCC_APCS_VOTE2_OFF);
        if (st->Voted != 0U && st->WeVotedBits != 0U) {
            clearMask = st->WeVotedBits;
            if ((voteCur & UKE_GCC_QUP1_OTHER_SE_MASK) != 0U) {
                clearMask &= ~UKE_GCC_QUP1_WRAP_VOTE_MASK;
            }
            if (clearMask != 0U) {
                UkeCamWr32(gccVote, UKE_GCC_APCS_VOTE2_OFF, voteCur & ~clearMask);
                voteCur = UkeCamRd32(gccVote, UKE_GCC_APCS_VOTE2_OFF);
                UkeCamBarrier();
            }
        }
    }
#endif
    if (outVoteAfter != 0) {
        *outVoteAfter = voteCur;
    }
}

/* =========================================================================
 * Front OV08D10: QUPv3_1 SE0 GENI I2C (FIFO + SE_DMA @ 100 kHz Standard Mode)
 * ========================================================================= */

void UkeCamGeniSeInit(volatile uke_u8 *seBase, uke_u32 useDma)
{
    UkeCamWr32(seBase, UKE_GENI_GSI_EVENT_EN, 0U);
    UkeCamWr32(seBase, UKE_GENI_SE_IRQ_EN, 0U);
    UkeCamWr32(seBase, UKE_GENI_M_IRQ_EN, 0U);
    UkeCamWr32(seBase, UKE_GENI_S_IRQ_EN, 0U);
    UkeCamWr32(seBase, UKE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_TX_IRQ_CLR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_RX_IRQ_CLR, 0xFFFFFFFFU);

    UkeCamWr32(seBase, UKE_GENI_CGC_CTRL, UkeCamRd32(seBase, UKE_GENI_CGC_CTRL) | 0x7FU);
    UkeCamWr32(seBase, UKE_SE_DMA_GENERAL_CFG, UkeCamRd32(seBase, UKE_SE_DMA_GENERAL_CFG) | 0xFU);
    UkeCamWr32(seBase, UKE_GENI_OUTPUT_CTRL, 0x7FU);
    UkeCamWr32(seBase, UKE_GENI_FORCE_DEFAULT_REG, 1U);

    UkeCamWr32(seBase, UKE_GENI_TX_PACKING_CFG0, UKE_GENI_PACKING_8BIT_CFG0);
    UkeCamWr32(seBase, UKE_GENI_TX_PACKING_CFG1, UKE_GENI_PACKING_8BIT_CFG1);
    UkeCamWr32(seBase, UKE_GENI_RX_PACKING_CFG0, UKE_GENI_PACKING_8BIT_CFG0);
    UkeCamWr32(seBase, UKE_GENI_RX_PACKING_CFG1, UKE_GENI_PACKING_8BIT_CFG1);

    UkeCamWr32(seBase, UKE_GENI_CLK_SEL, 0U);
    UkeCamWr32(seBase, UKE_GENI_SER_M_CLK_CFG, UKE_GENI_I2C_100K_SER_CLK_CFG);
    UkeCamWr32(seBase, UKE_I2C_SCL_COUNTERS, UKE_GENI_I2C_100K_SCL_CNTRS);
    UkeCamWr32(seBase, UKE_GENI_DMA_MODE_EN, (useDma != 0U) ? 1U : 0U);
    UkeCamDsbSy();
}

static void UkeCamGeniCancelAndReset(UKE_CAM_HW_CTX *ctx, volatile uke_u8 *seBase, uke_u32 useDma)
{
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;
    int idle = 0;

    UkeCamWr32(seBase, UKE_GENI_TX_WATERMARK, 0U);
    UkeCamWr32(seBase, UKE_GENI_M_IRQ_CLEAR, UKE_GENI_M_IRQ_CMD_CANCEL | UKE_GENI_M_IRQ_CMD_ABORT);
    if ((UkeCamRd32(seBase, UKE_GENI_STATUS) & UKE_GENI_STATUS_M_ACTIVE) != 0U) {
        UkeCamWr32(seBase, UKE_GENI_M_CMD_CTRL_REG, UKE_GENI_M_CMD_CANCEL);
        UkeCamBarrier();
        deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 5000ULL;
        for (;;) {
            uke_u32 ms = UkeCamRd32(seBase, UKE_GENI_M_IRQ_STATUS);
            if ((ms & UKE_GENI_M_IRQ_CMD_CANCEL) != 0U ||
                (UkeCamRd32(seBase, UKE_GENI_STATUS) & UKE_GENI_STATUS_M_ACTIVE) == 0U) {
                idle = 1;
                break;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                break;
            }
            UkeCamDelay(ctx, 25U, &fallbackUs);
        }
        if (!idle) {
            UkeCamWr32(seBase, UKE_GENI_M_CMD_CTRL_REG, UKE_GENI_M_CMD_ABORT);
            UkeCamBarrier();
            deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 5000ULL;
            for (;;) {
                uke_u32 ms = UkeCamRd32(seBase, UKE_GENI_M_IRQ_STATUS);
                if ((ms & UKE_GENI_M_IRQ_CMD_ABORT) != 0U ||
                    (UkeCamRd32(seBase, UKE_GENI_STATUS) & UKE_GENI_STATUS_M_ACTIVE) == 0U) {
                    break;
                }
                if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                    break;
                }
                UkeCamDelay(ctx, 25U, &fallbackUs);
            }
        }
    }

    if (useDma != 0U) {
        UkeCamWr32(seBase, UKE_SE_DMA_TX_FSM_RST, 1U);
        UkeCamWr32(seBase, UKE_SE_DMA_RX_FSM_RST, 1U);
        UkeCamBarrier();
        deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 5000ULL;
        for (;;) {
            uke_u32 ts = UkeCamRd32(seBase, UKE_SE_DMA_TX_IRQ_STAT);
            uke_u32 rs = UkeCamRd32(seBase, UKE_SE_DMA_RX_IRQ_STAT);
            if ((ts & UKE_SE_DMA_IRQ_RESET_DONE) != 0U &&
                (rs & UKE_SE_DMA_IRQ_RESET_DONE) != 0U) {
                break;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                break;
            }
            UkeCamDelay(ctx, 25U, &fallbackUs);
        }
    }

    UkeCamWr32(seBase, UKE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_TX_IRQ_CLR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_RX_IRQ_CLR, 0xFFFFFFFFU);
    UkeCamBarrier();
}

uke_u32 UkeCamGeniI2cSegment(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *seBase,
    uke_u32 useDma,
    volatile uke_u8 *dmaVa,
    uke_u64 dmaPa,
    uke_u8 sid7,
    int isRead,
    int stretch,
    uke_u8 *buf,
    uke_u32 len,
    uke_u32 *outMStat,
    uke_u32 *outDmaStat,
    int *outGotNack
)
{
    uke_u32 mCmd0;
    uke_u32 mStat = 0U;
    uke_u32 dStat = 0U;
    int mDone = 0;
    int dDone = (useDma == 0U) ? 1 : 0;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;
    uke_u32 i;

    *outMStat   = 0U;
    *outDmaStat = 0U;
    *outGotNack = 0;

    if (len == 0U || len > 4U || (useDma != 0U && (dmaVa == 0 || dmaPa == 0ULL))) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }

    UkeCamWr32(seBase, UKE_GENI_M_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_GENI_S_IRQ_CLEAR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_TX_IRQ_CLR, 0xFFFFFFFFU);
    UkeCamWr32(seBase, UKE_SE_DMA_RX_IRQ_CLR, 0xFFFFFFFFU);

    if (isRead) {
        UkeCamWr32(seBase, UKE_I2C_TX_TRANS_LEN, 0U);
        UkeCamWr32(seBase, UKE_I2C_RX_TRANS_LEN, len);
        if (useDma == 0U) {
            UkeCamWr32(seBase, UKE_GENI_RX_WATERMARK, 0U);
            UkeCamWr32(seBase, UKE_GENI_TX_WATERMARK, 0U);
        } else {
            for (i = 0U; i < len; ++i) {
                dmaVa[i] = 0xA5U;
            }
            UkeCamDsbSy();
        }
    } else {
        UkeCamWr32(seBase, UKE_I2C_TX_TRANS_LEN, len);
        UkeCamWr32(seBase, UKE_I2C_RX_TRANS_LEN, 0U);
        if (useDma != 0U) {
            for (i = 0U; i < len; ++i) {
                dmaVa[i] = buf[i];
            }
            UkeCamDsbSy();
        }
    }

    mCmd0 = (((uke_u32)(isRead ? UKE_I2C_M_CMD_READ : UKE_I2C_M_CMD_WRITE)) << 27U) |
            (((uke_u32)sid7 & 0x7FU) << 9U) |
            (stretch ? UKE_I2C_M_PARAM_STRETCH : 0U);
    UkeCamWr32(seBase, UKE_GENI_M_CMD0, mCmd0);
    UkeCamDsbSy();

    if (useDma == 0U) {
        if (!isRead) {
            uke_u32 word = 0U;
            for (i = 0U; i < len; ++i) {
                word |= ((uke_u32)buf[i]) << (i * 8U);
            }
            UkeCamWr32(seBase, UKE_GENI_TX_FIFO0, word);
            UkeCamWr32(seBase, UKE_GENI_TX_WATERMARK, 0U);
            UkeCamBarrier();
        }
    } else {
        if (isRead) {
            UkeCamWr32(seBase, UKE_SE_DMA_RX_IRQ_EN_SET, UKE_SE_DMA_IRQ_EN_MASK);
            UkeCamWr32(seBase, UKE_SE_DMA_RX_PTR_L, (uke_u32)(dmaPa & 0xFFFFFFFFULL));
            UkeCamWr32(seBase, UKE_SE_DMA_RX_PTR_H, (uke_u32)(dmaPa >> 32U));
            UkeCamWr32(seBase, UKE_SE_DMA_RX_ATTR, 0U);
            UkeCamWr32(seBase, UKE_SE_DMA_RX_LEN, len);
        } else {
            UkeCamWr32(seBase, UKE_SE_DMA_TX_IRQ_EN_SET, UKE_SE_DMA_IRQ_EN_MASK);
            UkeCamWr32(seBase, UKE_SE_DMA_TX_PTR_L, (uke_u32)(dmaPa & 0xFFFFFFFFULL));
            UkeCamWr32(seBase, UKE_SE_DMA_TX_PTR_H, (uke_u32)(dmaPa >> 32U));
            UkeCamWr32(seBase, UKE_SE_DMA_TX_ATTR, UKE_SE_DMA_TX_ATTR_EOT_BUF);
            UkeCamWr32(seBase, UKE_SE_DMA_TX_LEN, len);
        }
        UkeCamDsbSy();
    }

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CCI_TIMEOUT_MS * 1000ULL);
    for (;;) {
        uke_u32 ms = UkeCamRd32(seBase, UKE_GENI_M_IRQ_STATUS);
        if (ms == 0xFFFFFFFFU) {
            mStat = ms;
            break;
        }
        if (ms != 0U) {
            mStat |= ms;
            UkeCamWr32(seBase, UKE_GENI_M_IRQ_CLEAR, ms);
        }
        if (useDma != 0U) {
            uke_u32 ds = UkeCamRd32(seBase, isRead ? UKE_SE_DMA_RX_IRQ_STAT : UKE_SE_DMA_TX_IRQ_STAT);
            if (ds == 0xFFFFFFFFU) {
                dStat = ds;
                break;
            }
            if (ds != 0U) {
                dStat |= ds;
                UkeCamWr32(seBase, isRead ? UKE_SE_DMA_RX_IRQ_CLR : UKE_SE_DMA_TX_IRQ_CLR, ds);
            }
            if ((dStat & (isRead ? UKE_SE_DMA_RX_ERR_MASK : UKE_SE_DMA_IRQ_SBE)) != 0U) {
                break;
            }
            if ((dStat & UKE_SE_DMA_IRQ_DONE) != 0U) {
                dDone = 1;
            }
        }
        if ((mStat & UKE_GENI_I2C_M_IRQ_ERR_MASK) != 0U) {
            break;
        }
        if ((mStat & UKE_GENI_M_IRQ_CMD_DONE) != 0U) {
            mDone = 1;
        }
        if (mDone && dDone) {
            break;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            break;
        }
        UkeCamDelay(ctx, UKE_CAM_CCI_POLL_STEP_US, &fallbackUs);
    }

    *outMStat   = mStat;
    *outDmaStat = dStat;
    *outGotNack = ((mStat & UKE_GENI_M_IRQ_GP_IRQ_1_NACK) != 0U) ? 1 : 0;

    if (mStat == 0xFFFFFFFFU || dStat == 0xFFFFFFFFU) {
        UkeCamGeniCancelAndReset(ctx, seBase, useDma);
        return UKE_CAM_HW_ERR_GENI_BUS_ERROR;
    }
    if ((mStat & UKE_GENI_M_IRQ_GP_IRQ_1_NACK) != 0U) {
        UkeCamGeniCancelAndReset(ctx, seBase, useDma);
        return UKE_CAM_HW_ERR_GENI_NACK;
    }
    if ((mStat & UKE_GENI_I2C_M_IRQ_ERR_MASK) != 0U) {
        UkeCamGeniCancelAndReset(ctx, seBase, useDma);
        return UKE_CAM_HW_ERR_GENI_BUS_ERROR;
    }
    if (useDma != 0U && (dStat & (isRead ? UKE_SE_DMA_RX_ERR_MASK : UKE_SE_DMA_IRQ_SBE)) != 0U) {
        UkeCamGeniCancelAndReset(ctx, seBase, useDma);
        return UKE_CAM_HW_ERR_GENI_DMA_ERROR;
    }
    if (!mDone || !dDone) {
        UkeCamGeniCancelAndReset(ctx, seBase, useDma);
        return UKE_CAM_HW_ERR_GENI_TIMEOUT;
    }

    if (isRead) {
        if (useDma == 0U) {
            uke_u32 rxSt = UkeCamRd32(seBase, UKE_GENI_RX_FIFO_STATUS);
            uke_u32 wc = rxSt & 0x01FFFFFFU;
            uke_u32 word;
            if (wc == 0U) {
                return UKE_CAM_HW_ERR_GENI_BUS_ERROR;
            }
            word = UkeCamRd32(seBase, UKE_GENI_RX_FIFO0);
            for (i = 0U; i < len; ++i) {
                buf[i] = (uke_u8)((word >> (i * 8U)) & 0xFFU);
            }
        } else {
            UkeCamDsbSy();
            for (i = 0U; i < len; ++i) {
                buf[i] = dmaVa[i];
            }
        }
    }

    return UKE_CAM_HW_OK;
}

uke_u32 UkeCamHwQup1ReadOv08d10(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_FRONT_PROBE_RESULT *res
)
{
    volatile uke_u8 *seBase;
    UKE_CAM_SMMU_BYPASS smmuCtx;
    volatile uke_u8 *dmaVa = 0;
    uke_u64 dmaPa = 0ULL;
    uke_u32 fwRev;
    uke_u32 dmaIf;
    uke_u32 ios;
    uke_u32 proto;
    uke_u32 useDma;
    uke_u32 err = UKE_CAM_HW_OK;
    const uke_u8 sids[3] = {
        UKE_CAM_OV08D10_SID_PRIMARY,
        UKE_CAM_OV08D10_SID_ALT1,
        UKE_CAM_OV08D10_SID_ALT2
    };
    uke_u32 attempt;

    if (ctx == 0 || res == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    UkeCamZeroMem(&smmuCtx, (uke_u32)sizeof(smmuCtx));
    res->SmmuSlot = UKE_CAM_SMMU_INVALID_IDX;
    res->SmmuBank = UKE_CAM_SMMU_INVALID_IDX;

    if (ctx->Mmio.Qup1Se0Base == 0 || ctx->Mmio.Qup1Se0Size < UKE_CAM_QUP1_SE0_SIZE) {
        res->HwError  = UKE_CAM_HW_ERR_NOT_MAPPED;
        res->LastStep = 60U;
        return res->HwError;
    }

    seBase = ctx->Mmio.Qup1Se0Base;
    fwRev  = UkeCamRd32(seBase, UKE_GENI_FW_REVISION_RO);
    dmaIf  = UkeCamRd32(seBase, UKE_GENI_DMA_IF_EN_RO);
    ios    = UkeCamRd32(seBase, UKE_GENI_IOS);
    proto  = (fwRev >> 8U) & 0xFFU;
    useDma = ((dmaIf & 1U) != 0U) ? 1U : 0U;

    res->GeniFwRev = fwRev;
    res->GeniDmaIf = dmaIf;
    res->GeniIos   = ios;

    if (fwRev == 0U || fwRev == 0xFFFFFFFFU || proto != UKE_GENI_PROTO_I2C) {
        res->HwError  = UKE_CAM_HW_ERR_GENI_BAD_PROTO;
        res->LastStep = 61U;
        return res->HwError;
    }

    if (useDma != 0U) {
        err = UkeCamSmmuConfigureBypass(ctx, UKE_CAM_QUP1_SMMU_SID, &smmuCtx);
        res->SmmuSlot  = smmuCtx.Slot;
        res->SmmuBank  = smmuCtx.Bank;
        res->SmmuOwned = smmuCtx.OwnedSlot;
        if (err != UKE_CAM_HW_OK) {
            res->HwError  = err;
            res->LastStep = 62U;
            return err;
        }
        if (ctx->Ops.AllocDmaPage == 0 ||
            !ctx->Ops.AllocDmaPage(ctx->Ops.UserCtx, UKE_CAM_GENI_DMA_PAGE_BYTES, &dmaVa, &dmaPa) ||
            dmaVa == 0 || dmaPa == 0ULL || dmaPa > 0xFFFFFFFFULL) {
            err = UKE_CAM_HW_ERR_DMA_ALLOC;
            res->HwError  = err;
            res->LastStep = 63U;
            goto cleanup;
        }
    }

    UkeCamGeniSeInit(seBase, useDma);

    for (attempt = 0U; attempt < 3U; ++attempt) {
        uke_u8 sid7 = sids[attempt];
        uke_u8 pageCmd[2] = { 0xFDU, 0x00U };
        uke_u8 regCmd[1]  = { 0x00U };
        uke_u8 rx[4]      = { 0U, 0U, 0U, 0U };
        uke_u32 mStat = 0U;
        uke_u32 dStat = 0U;
        int gotNack = 0;

        /* Stage 1: OV08D10 Page 0 select (0xFD = 0x00) */
        res->ProbeStage = 1U;
        err = UkeCamGeniI2cSegment(ctx, seBase, useDma, dmaVa, dmaPa, sid7,
                                   0, 0, pageCmd, 2U, &mStat, &dStat, &gotNack);
        res->GeniMStat   = mStat;
        res->GeniDmaStat = dStat;
        if (err == UKE_CAM_HW_OK) {
            /* Stage 2: Set register pointer 0x00 with repeated-START stretch */
            res->ProbeStage = 2U;
            err = UkeCamGeniI2cSegment(ctx, seBase, useDma, dmaVa, dmaPa, sid7,
                                       0, 1, regCmd, 1U, &mStat, &dStat, &gotNack);
            res->GeniMStat   = mStat;
            res->GeniDmaStat = dStat;
        }
        if (err == UKE_CAM_HW_OK) {
            /* Stage 3: Read 4 bytes from regs 0x00..0x03 (releases bus with STOP) */
            res->ProbeStage = 3U;
            err = UkeCamGeniI2cSegment(ctx, seBase, useDma, dmaVa, dmaPa, sid7,
                                       1, 0, rx, 4U, &mStat, &dStat, &gotNack);
            res->GeniMStat   = mStat;
            res->GeniDmaStat = dStat;
        }

        if (err == UKE_CAM_HW_OK) {
            res->SidUsed = sid7;
            res->SensId  = ((uke_u32)rx[0] << 16U) | ((uke_u32)rx[1] << 8U) | (uke_u32)rx[2];
            res->Id4     = ((uke_u32)rx[0] << 24U) | ((uke_u32)rx[1] << 16U) |
                           ((uke_u32)rx[2] << 8U)  | (uke_u32)rx[3];
            res->IdMatch = UkeCamCheckChipId(&g_UkeCamFront, rx, 3U) ? 1U : 0U;
            err = (res->IdMatch != 0U) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_ID_MISMATCH;
            res->HwError  = err;
            res->LastStep = (err == UKE_CAM_HW_OK) ? 0U : 64U;
            goto cleanup;
        }

        /* Only fall back to alt SIDs (0x36, 0x20) on I2C NACK */
        if (!gotNack) {
            break;
        }
    }

    res->HwError  = err;
    res->LastStep = 64U;

cleanup:
    if (smmuCtx.Configured != 0U) {
        UkeCamSmmuReleaseBypass(ctx, &smmuCtx);
    }
    if (dmaVa != 0 && ctx->Ops.FreeDmaPage != 0) {
        ctx->Ops.FreeDmaPage(ctx->Ops.UserCtx, dmaVa, UKE_CAM_GENI_DMA_PAGE_BYTES);
    }
    return err;
}

/* =========================================================================
 * Complete Atomic Front OV08D10 Bring-Up -> READ_ID -> Reverse Unwind
 * ========================================================================= */

uke_u32 UkeCamHwProbeFrontOv08d10(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_FRONT_PROBE_RESULT *res
)
{
    uke_u32 err = UKE_CAM_HW_OK;
    uke_u32 railEnMask = 0U;
    uke_u32 railDedicatedMask = 0U; /* ONLY R1 ldob20 (NEVER ldoc3 / smpb2 / bobb1!) */
    uke_u32 clkEnMask = 0U;
    uke_u32 pinMask = 0U;
    uke_u32 gccAhbWasOn = 0U;
    uke_u32 gdscWasOn = 0U;
    uke_u32 mclk4WasOn = 0U;
    uke_u32 unwOk = 1U;
    uke_u32 i;
    uke_u64 dummyUs = 0ULL;
    UKE_CAM_QUP1_CLK_STATE qupClkState;

    if (ctx == 0 || res == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    UkeCamZeroMem(res, (uke_u32)sizeof(*res));
    UkeCamZeroMem(&qupClkState, (uke_u32)sizeof(qupClkState));
    res->SmmuSlot = UKE_CAM_SMMU_INVALID_IDX;
    res->SmmuBank = UKE_CAM_SMMU_INVALID_IDX;

    if (ctx->Mmio.CmdDbBase == 0 || ctx->Mmio.RscBase == 0 ||
        ctx->Mmio.GccCamPageBase == 0 || ctx->Mmio.CamCcBase == 0 ||
        ctx->Mmio.TlmmBase == 0 || ctx->Mmio.GccQup1S0PageBase == 0 ||
        ctx->Mmio.GccQup1WrapPageBase == 0 || ctx->Mmio.GccVotePageBase == 0 ||
        ctx->Mmio.Qup1Se0Base == 0) {
        res->HwError  = UKE_CAM_HW_ERR_NOT_MAPPED;
        res->LastStep = 1U;
        return res->HwError;
    }

    /* Stage 1: Resolve Front CmdDb entries (4 rails + mmcx.lvl + mxc.lvl) */
    if (ctx->FrontCmdDbResolved == 0U) {
        err = UkeCamHwResolveFrontCmdDb(ctx);
        if (err != UKE_CAM_HW_OK) {
            res->HwError  = err;
            res->LastStep = 10U;
            return err;
        }
    }

    /* Stage 2: Drive GPIO3 (RESET) & GPIO160 (AVDD) LOW before powering rails */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 20U;
        goto unwind;
    }
    pinMask |= UKE_CAM_FPIN_BIT_RST;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_FRONT, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 21U;
        goto unwind;
    }
    pinMask |= UKE_CAM_FPIN_BIT_AVDD;

    /* Stage 3: Enable 4 front-camera VRM rails (ldob20, ldoc3, smpb2, bobb1) */
    for (i = 0U; i < UKE_CAM_FRONT_RAIL_COUNT; ++i) {
        err = UkeCamHwVoteFrontVrmRail(ctx, i, 1U);
        if (err != UKE_CAM_HW_OK) {
            res->HwError  = err;
            res->LastStep = 30U + i;
            goto unwind;
        }
        railEnMask |= (1U << i);
        if (g_UkeCamFrontVrmRails[i].Dedicated != 0U) {
            railDedicatedMask |= (1U << i);
        }
    }
    UkeCamDelay(ctx, UKE_CAM_DELAY_RAILS_US, &dummyUs);

    /* Stage 4: Enable GPIO160 VANA (2.8V external LDO) + 1 ms ramp (>= 100 us DTS) */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_FRONT, 0U,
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

    /* Stage 6: Enable CAMCC (AHB -> GDSC -> MCLK4 19.2 MHz) + GCC QUPv3_1 SE0 clocks */
    /* 6.1 gcc_camera_ahb_clk (0x00126004) */
    err = UkeCamCbcrEnable(ctx, ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF, 0, &gccAhbWasOn);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 40U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_FCLK_BIT_GCC_AHB;

    /* 6.2 cam_cc_titan_top_gdsc (0x0ADF32BC) */
    {
        uke_u32 preGdsc = UkeCamRd32(ctx->Mmio.CamCcBase, UKE_CAMCC_TITAN_TOP_GDSCR);
        gdscWasOn = ((preGdsc & UKE_CAMCC_GDSC_SW_COLLAPSE) == 0U &&
                     (preGdsc & UKE_CAMCC_GDSC_PWR_ON) != 0U) ? 1U : 0U;
    }
    err = UkeCamTitanGdscEnable(ctx, &res->GdscStatus);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 41U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_FCLK_BIT_TITAN_GDSC;

    /* 6.3 cam_cc_mclk4_clk_src (0x15070, 19.2 MHz bi_tcxo) + cam_cc_mclk4_clk (0x15088) */
    err = UkeCamRcgConfigure(ctx, UKE_CAMCC_MCLK4_CMD_RCGR, UKE_CAMCC_RCG_CFG_XO_19P2, 1);
    if (err == UKE_CAM_HW_OK) {
        err = UkeCamCbcrEnable(ctx, ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK4_CBCR, 0, &mclk4WasOn);
    }
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 42U;
        goto unwind;
    }
    clkEnMask |= UKE_CAM_FCLK_BIT_MCLK4;

    /* 6.4 QUPv3_1 wrap + SE0 clocks (GCC 0x00152010 vote2 + 0x0011E010 RCG2) */
    err = UkeCamQup1ClocksEnable(ctx, &qupClkState, &clkEnMask);
    res->QupVoteBefore = qupClkState.VoteBefore;
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 43U;
        goto unwind;
    }

    /* Stage 7: Configure MCLK4 (GPIO68), QUP1_SE0 SDA (GPIO0), SCL (GPIO1), deassert RESET (GPIO3) */
    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK4, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 50U;
        goto unwind;
    }
    pinMask |= UKE_CAM_FPIN_BIT_MCLK4;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SDA, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 51U;
        goto unwind;
    }
    pinMask |= UKE_CAM_FPIN_BIT_SDA;

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SCL, 1U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 52U;
        goto unwind;
    }
    pinMask |= UKE_CAM_FPIN_BIT_SCL;

    UkeCamDelay(ctx, UKE_CAM_DELAY_MCLK_SETTLE_US, &dummyUs);

    err = UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U,
                                UKE_CAM_TLMM_PULL_NONE, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 1U);
    if (err != UKE_CAM_HW_OK) {
        res->HwError  = err;
        res->LastStep = 53U;
        goto unwind;
    }
    UkeCamDelay(ctx, UKE_CAM_DELAY_RST_SETTLE_US, &dummyUs);

    /* Stage 8: QUP1_SE0 GENI I2C (FIFO or SE_DMA + SMMU bypass) OV08D10 READ_ID */
    err = UkeCamHwQup1ReadOv08d10(ctx, res);

unwind:
    res->RailEnMask = railEnMask;
    res->ClkEnMask  = clkEnMask;
    res->PinMask    = pinMask;

    /* Unwind Stage A: Pins in reverse (RESET LOW -> AVDD LOW -> SCL/SDA func0 PD -> MCLK4 IN PD) */
    if ((pinMask & UKE_CAM_FPIN_BIT_RST) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_RESET_FRONT, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_FPIN_BIT_AVDD) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_AVDD_FRONT, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 1U, 1U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_FPIN_BIT_SCL) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SCL, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_FPIN_BIT_SDA) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_QUP1_SE0_SDA, 0U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }
    if ((pinMask & UKE_CAM_FPIN_BIT_MCLK4) != 0U) {
        if (UkeCamHwConfigTlmmPin(ctx, UKE_CAM_GPIO_MCLK4, 1U,
                                  UKE_CAM_TLMM_PULL_DOWN, UKE_CAM_TLMM_DRV_2MA, 0U, 0U, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }

    /* Unwind Stage B: Clocks in strict reverse (wasOn-safe; NEVER disable shared QUP1 clocks!) */
    UkeCamQup1ClocksUnwind(ctx, &qupClkState, &res->QupVoteAfterUnw);
    if ((clkEnMask & UKE_CAM_FCLK_BIT_MCLK4) != 0U && mclk4WasOn == 0U) {
        UkeCamCbcrDisable(ctx->Mmio.CamCcBase, UKE_CAMCC_MCLK4_CBCR);
    }
    if ((clkEnMask & UKE_CAM_FCLK_BIT_TITAN_GDSC) != 0U && gdscWasOn == 0U) {
        UkeCamTitanGdscDisable(ctx);
    }
    if ((clkEnMask & UKE_CAM_FCLK_BIT_GCC_AHB) != 0U && gccAhbWasOn == 0U) {
        UkeCamCbcrDisable(ctx->Mmio.GccCamPageBase, UKE_GCC_CAMERA_AHB_CBCR_OFF);
    }

    /*
     * Unwind Stage C: Dedicated VRM rails ONLY (R1 ldob20 ONLY!).
     * Proxy/shared rails R2 (ldoc3), R3 (smpb2), R4 (bobb1) are NEVER voted EN=0.
     * MMCX/MXC NOM floor is NEVER dropped (Display safety).
     */
    for (i = UKE_CAM_FRONT_RAIL_COUNT; i > 0U; --i) {
        uke_u32 idx = i - 1U;
        if ((railDedicatedMask & (1U << idx)) == 0U) {
            continue;
        }
        if (UkeCamHwVoteFrontVrmRail(ctx, idx, 0U) != UKE_CAM_HW_OK) {
            unwOk = 0U;
        }
    }

    res->UnwindOk = unwOk;
    return err;
}

