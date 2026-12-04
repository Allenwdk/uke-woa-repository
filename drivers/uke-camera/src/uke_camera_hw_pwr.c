// SPDX-License-Identifier: MIT
#include "uke_camera_hw_internal.h"

void UkeCamHwInit(UKE_CAM_HW_CTX *ctx, const UKE_CAM_HW_MMIO *mmio, const UKE_CAM_HW_OPS *ops)
{
    if (ctx == 0) {
        return;
    }
    UkeCamZeroMem(ctx, (uke_u32)sizeof(*ctx));
    if (mmio != 0) {
        ctx->Mmio = *mmio;
    }
    if (ops != 0) {
        ctx->Ops = *ops;
    }
    ctx->PreferredTcsIdx = UKE_CAM_RSC_TCS_SECOND; /* TCS 4 (disjoint from uke-wpss TCS 3) */
}

/* =========================================================================
 * AOP CmdDb Parser & ARC hlvl Lookup
 * ========================================================================= */

static int UkeCamKeyMatch8(const volatile uke_u8 *rawKey, const char *key)
{
    uke_u32 i;
    int ended = 0;

    for (i = 0U; i < 8U; ++i) {
        uke_u8 want = 0U;
        if (!ended) {
            if (key[i] == '\0') {
                ended = 1;
            } else {
                want = (uke_u8)key[i];
            }
        }
        if (rawKey[i] != want) {
            return 0;
        }
    }
    return (!ended && key[8] != '\0') ? 0 : 1;
}

uke_u32 UkeCamCmdDbLookup(
    const volatile uke_u8 *cmdDbBase,
    uke_u32 cmdDbSize,
    const char *key,
    UKE_CAM_CMDDB_ENTRY *outEntry
)
{
    uke_u32 ver;
    uke_u32 magic;
    uke_u32 s;

    if (cmdDbBase == 0 || key == 0 || outEntry == 0 || cmdDbSize < UKE_CAM_CMDDB_HDR_SIZE) {
        return UKE_CAM_HW_ERR_CMDDB_INVALID;
    }
    UkeCamZeroMem(outEntry, (uke_u32)sizeof(*outEntry));

    ver   = UkeCamRd32(cmdDbBase, 0x00U);
    magic = UkeCamRd32(cmdDbBase, 0x04U);
    if (ver != UKE_CAM_CMDDB_VERSION || magic != UKE_CAM_CMDDB_MAGIC) {
        return UKE_CAM_HW_ERR_CMDDB_INVALID;
    }

    for (s = 0U; s < UKE_CAM_CMDDB_MAX_SLAVES; ++s) {
        uke_u32 shOff   = 0x08U + (s * 16U);
        uke_u16 slvId   = UkeCamRd16(cmdDbBase, shOff + 0U);
        uke_u16 hdrOff  = UkeCamRd16(cmdDbBase, shOff + 2U);
        uke_u16 dataOff = UkeCamRd16(cmdDbBase, shOff + 4U);
        uke_u16 cnt     = UkeCamRd16(cmdDbBase, shOff + 6U);
        uke_u32 i;

        if (slvId == 0U) {
            break;
        }
        if (cnt == 0U) {
            continue;
        }
        for (i = 0U; i < (uke_u32)cnt; ++i) {
            uke_u32 eOff = UKE_CAM_CMDDB_HDR_SIZE + (uke_u32)hdrOff + (i * 24U);
            if (eOff + 24U > cmdDbSize) {
                return UKE_CAM_HW_ERR_CMDDB_INVALID;
            }
            if (UkeCamKeyMatch8(cmdDbBase + eOff, key)) {
                /* Qualcomm CmdDb entry_header (24B): id[8], priority[2](+8,+12), addr(+16), len(+20), offset(+22) */
                uke_u32 addr   = UkeCamRd32(cmdDbBase, eOff + 0x10U);
                uke_u16 auxLen = UkeCamRd16(cmdDbBase, eOff + 0x14U);
                uke_u16 auxOff = UkeCamRd16(cmdDbBase, eOff + 0x16U);
                uke_u32 copyLen = auxLen;
                uke_u32 aPos = UKE_CAM_CMDDB_HDR_SIZE + (uke_u32)dataOff + (uke_u32)auxOff;
                uke_u32 k;

                if (copyLen > UKE_CAM_CMDDB_AUX_MAX_BYTES) {
                    copyLen = UKE_CAM_CMDDB_AUX_MAX_BYTES;
                }
                if (copyLen > 0U && (aPos + copyLen > cmdDbSize)) {
                    return UKE_CAM_HW_ERR_CMDDB_INVALID;
                }
                outEntry->Found  = 1U;
                outEntry->SlvId  = slvId;
                outEntry->Addr   = addr;
                outEntry->AuxLen = (uke_u16)copyLen;
                for (k = 0U; k < copyLen; ++k) {
                    outEntry->AuxData[k] = cmdDbBase[aPos + k];
                }
                return UKE_CAM_HW_OK;
            }
        }
    }

    return UKE_CAM_HW_ERR_CMDDB_MISSING_KEY;
}

uke_u32 UkeCamLookupArcHlvl(
    const UKE_CAM_CMDDB_ENTRY *entry,
    uke_u16 targetVlvl,
    uke_u32 *outHlvl
)
{
    uke_u32 maxEntries;
    uke_u32 i;
    uke_u32 firstGe = 0xFFFFFFFFU;

    if (entry == 0 || outHlvl == 0 || entry->Found == 0U || entry->SlvId != UKE_CAM_CMDDB_SLV_ARC) {
        return UKE_CAM_HW_ERR_CMDDB_BAD_SLV;
    }

    maxEntries = entry->AuxLen;
    if (maxEntries > UKE_CAM_CMDDB_AUX_MAX_BYTES) {
        maxEntries = UKE_CAM_CMDDB_AUX_MAX_BYTES;
    }
    maxEntries /= 2U;
    if (maxEntries == 0U) {
        return UKE_CAM_HW_ERR_ARC_VLVL_NOT_FOUND;
    }

    for (i = 0U; i < maxEntries; ++i) {
        uke_u16 vlvl = (uke_u16)((uke_u16)entry->AuxData[i * 2U] |
                                 ((uke_u16)entry->AuxData[(i * 2U) + 1U] << 8U));
        if (i > 0U && vlvl == 0U) {
            break;
        }
        if (vlvl == targetVlvl) {
            *outHlvl = i;
            return UKE_CAM_HW_OK;
        }
        if (vlvl > targetVlvl && firstGe == 0xFFFFFFFFU) {
            firstGe = i;
        }
    }

    if (firstGe != 0xFFFFFFFFU) {
        *outHlvl = firstGe;
        return UKE_CAM_HW_OK;
    }
    return UKE_CAM_HW_ERR_ARC_VLVL_NOT_FOUND;
}

uke_u32 UkeCamHwResolveCmdDb(UKE_CAM_HW_CTX *ctx)
{
    UKE_CAM_CMDDB_ENTRY ent;
    uke_u32 i;
    uke_u32 err;

    if (ctx == 0 || ctx->Mmio.CmdDbBase == 0 || ctx->Mmio.CmdDbSize < UKE_CAM_CMDDB_HDR_SIZE) {
        return UKE_CAM_HW_ERR_CMDDB_INVALID;
    }

    /* Resolve all 5 rear OV13B10 VRM rails dynamically */
    for (i = 0U; i < UKE_CAM_REAR_RAIL_COUNT; ++i) {
        err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize,
                                g_UkeCamRearVrmRails[i].CmdDbName, &ent);
        if (err != UKE_CAM_HW_OK) {
            return err;
        }
        if (ent.SlvId != UKE_CAM_CMDDB_SLV_VRM || ent.Addr == 0U) {
            return UKE_CAM_HW_ERR_CMDDB_BAD_SLV;
        }
        ctx->RailAddrs[i] = ent.Addr;
    }

    /* Resolve mmcx.lvl (ARC, target NOM = 0x0100) */
    err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, "mmcx.lvl", &ent);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    err = UkeCamLookupArcHlvl(&ent, UKE_ARC_VLVL_NOM, &ctx->MmCxNomHlvl);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    ctx->MmCxAddr = ent.Addr;

    /* Resolve mxc.lvl (ARC, target NOM = 0x0100) */
    err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, "mxc.lvl", &ent);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    err = UkeCamLookupArcHlvl(&ent, UKE_ARC_VLVL_NOM, &ctx->MxcNomHlvl);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    ctx->MxcAddr = ent.Addr;

    ctx->CmdDbResolved = 1U;
    return UKE_CAM_HW_OK;
}

uke_u32 UkeCamHwResolveFrontCmdDb(UKE_CAM_HW_CTX *ctx)
{
    UKE_CAM_CMDDB_ENTRY ent;
    uke_u32 i;
    uke_u32 err;

    if (ctx == 0 || ctx->Mmio.CmdDbBase == 0 || ctx->Mmio.CmdDbSize < UKE_CAM_CMDDB_HDR_SIZE) {
        return UKE_CAM_HW_ERR_CMDDB_INVALID;
    }

    /* Resolve all 4 front OV08D10 VRM rails dynamically (ldob20, ldoc3, smpb2, bobb1) */
    for (i = 0U; i < UKE_CAM_FRONT_RAIL_COUNT; ++i) {
        err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize,
                                g_UkeCamFrontVrmRails[i].CmdDbName, &ent);
        if (err != UKE_CAM_HW_OK) {
            return err;
        }
        if (ent.SlvId != UKE_CAM_CMDDB_SLV_VRM || ent.Addr == 0U ||
            (ent.Addr & 0xFFFF00FFU) != 0x00040000U) {
            return UKE_CAM_HW_ERR_CMDDB_BAD_SLV;
        }
        ctx->FrontRailAddrs[i] = ent.Addr;
    }

    /* Resolve mmcx.lvl (ARC, target NOM = 0x0100) */
    err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, "mmcx.lvl", &ent);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    err = UkeCamLookupArcHlvl(&ent, UKE_ARC_VLVL_NOM, &ctx->MmCxNomHlvl);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    ctx->MmCxAddr = ent.Addr;

    /* Resolve mxc.lvl (ARC, target NOM = 0x0100) */
    err = UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, "mxc.lvl", &ent);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    err = UkeCamLookupArcHlvl(&ent, UKE_ARC_VLVL_NOM, &ctx->MxcNomHlvl);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    ctx->MxcAddr = ent.Addr;

    ctx->FrontCmdDbResolved = 1U;
    return UKE_CAM_HW_OK;
}

/* =========================================================================
 * APPS RSC drv-2 (0x17A20000) Synchronous AMC Engine (TCS 4 / 3)
 * ========================================================================= */


static uke_u32 UkeCamRscPollEq(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 regOff,
    uke_u32 mask,
    uke_u32 expected,
    uke_u64 deadlineUs,
    uke_u64 *fallbackUs
)
{
    for (;;) {
        uke_u32 v = UkeCamRd32(ctx->Mmio.RscBase, regOff);
        if ((v & mask) == expected) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, *fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_RSC_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, fallbackUs);
    }
}

#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
static uke_u32 UkeCamRscSendAmcBatchLocked(
    UKE_CAM_HW_CTX *ctx,
    const UKE_CAM_RSC_CMD *cmds,
    uke_u32 cmdCount
)
{
    uke_u32 rscId;
    uke_u32 majorVer;
    uke_u32 tcsIdx;
    uke_u32 altIdx;
    uke_u32 tcsBase;
    uke_u32 waitOff;
    uke_u32 ctrlOff;
    uke_u32 statOff;
    uke_u32 enOff;
    uke_u32 tcsBit;
    uke_u32 cmdMask;
    uke_u32 ctrl;
    uke_u32 c;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;
    uke_u32 err;

    if (ctx == 0 || cmds == 0 || cmdCount == 0U || cmdCount > 16U) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    if (ctx->Mmio.RscBase == 0 ||
        ctx->Mmio.RscSize < (UKE_CAM_RSC_TCS_BASE + (5U * UKE_CAM_RSC_TCS_STRIDE))) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }

    rscId = UkeCamRd32(ctx->Mmio.RscBase, UKE_CAM_RSC_REG_DRV_ID);
    ctx->RscId = rscId;
    majorVer = (rscId >> 16U) & 0xFFU;
    if (majorVer < 3U) {
        return UKE_CAM_HW_ERR_RSC_BAD_VERSION;
    }

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_RSC_TIMEOUT_MS * 1000ULL);
    tcsIdx = (ctx->PreferredTcsIdx == UKE_CAM_RSC_TCS_FIRST)
        ? UKE_CAM_RSC_TCS_FIRST
        : UKE_CAM_RSC_TCS_SECOND;
    altIdx = (tcsIdx == UKE_CAM_RSC_TCS_FIRST)
        ? UKE_CAM_RSC_TCS_SECOND
        : UKE_CAM_RSC_TCS_FIRST;

    for (;;) {
        uke_u32 stPref = UkeCamRd32(
            ctx->Mmio.RscBase,
            UKE_CAM_RSC_TCS_BASE + (tcsIdx * UKE_CAM_RSC_TCS_STRIDE) + UKE_CAM_RSC_TCS_STATUS);
        if ((stPref & UKE_CAM_RSC_STATUS_IDLE) != 0U) {
            break;
        }
        {
            uke_u32 stAlt = UkeCamRd32(
                ctx->Mmio.RscBase,
                UKE_CAM_RSC_TCS_BASE + (altIdx * UKE_CAM_RSC_TCS_STRIDE) + UKE_CAM_RSC_TCS_STATUS);
            if ((stAlt & UKE_CAM_RSC_STATUS_IDLE) != 0U) {
                tcsIdx = altIdx;
                break;
            }
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_RSC_BUSY;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }

    tcsBase = UKE_CAM_RSC_TCS_BASE + (tcsIdx * UKE_CAM_RSC_TCS_STRIDE);
    waitOff = tcsBase + UKE_CAM_RSC_TCS_WAIT_CMPL;
    ctrlOff = tcsBase + UKE_CAM_RSC_TCS_CONTROL;
    statOff = tcsBase + UKE_CAM_RSC_TCS_STATUS;
    enOff   = tcsBase + UKE_CAM_RSC_TCS_CMD_ENABLE;
    tcsBit  = (1U << tcsIdx);

    UkeCamWr32(ctx->Mmio.RscBase, enOff, 0U);
    err = UkeCamRscPollEq(ctx, enOff, 0xFFFFFFFFU, 0U, deadlineUs, &fallbackUs);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }
    UkeCamWr32(ctx->Mmio.RscBase, waitOff, 0U);
    err = UkeCamRscPollEq(ctx, waitOff, 0xFFFFFFFFU, 0U, deadlineUs, &fallbackUs);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }

    UkeCamWr32(ctx->Mmio.RscBase, UKE_CAM_RSC_REG_IRQ_CLEAR, tcsBit);
    UkeCamBarrier();

    for (c = 0U; c < cmdCount; ++c) {
        uke_u32 slotOff = tcsBase + (c * UKE_CAM_RSC_CMD_STRIDE);
        UkeCamWr32(ctx->Mmio.RscBase, slotOff + UKE_CAM_RSC_CMD_MSGID, UKE_CAM_RSC_MSGID_WR_RESP);
        UkeCamWr32(ctx->Mmio.RscBase, slotOff + UKE_CAM_RSC_CMD_ADDR, cmds[c].Addr);
        UkeCamWr32(ctx->Mmio.RscBase, slotOff + UKE_CAM_RSC_CMD_DATA, cmds[c].Data);
    }

    cmdMask = (1U << cmdCount) - 1U;
    UkeCamWr32(ctx->Mmio.RscBase, waitOff, cmdMask);
    UkeCamWr32(ctx->Mmio.RscBase, enOff, cmdMask);
    UkeCamBarrier();

    /* Exact __tcs_set_trigger sequence */
    ctrl = UkeCamRd32(ctx->Mmio.RscBase, ctrlOff);
    ctrl &= ~UKE_CAM_RSC_AMC_TRIGGER;
    UkeCamWr32(ctx->Mmio.RscBase, ctrlOff, ctrl);
    err = UkeCamRscPollEq(ctx, ctrlOff, UKE_CAM_RSC_AMC_TRIGGER, 0U, deadlineUs, &fallbackUs);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }

    ctrl &= ~(UKE_CAM_RSC_AMC_ENABLE | UKE_CAM_RSC_AMC_TRIGGER);
    UkeCamWr32(ctx->Mmio.RscBase, ctrlOff, ctrl);
    err = UkeCamRscPollEq(ctx, ctrlOff,
                          UKE_CAM_RSC_AMC_ENABLE | UKE_CAM_RSC_AMC_TRIGGER,
                          0U, deadlineUs, &fallbackUs);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }

    UkeCamWr32(ctx->Mmio.RscBase, ctrlOff, UKE_CAM_RSC_AMC_ENABLE);
    err = UkeCamRscPollEq(ctx, ctrlOff,
                          UKE_CAM_RSC_AMC_ENABLE | UKE_CAM_RSC_AMC_TRIGGER,
                          UKE_CAM_RSC_AMC_ENABLE, deadlineUs, &fallbackUs);
    if (err != UKE_CAM_HW_OK) {
        return err;
    }

    UkeCamWr32(ctx->Mmio.RscBase, ctrlOff, UKE_CAM_RSC_AMC_ENABLE | UKE_CAM_RSC_AMC_TRIGGER);
    UkeCamBarrier();

    {
        uke_u32 settled = 0U;
        for (;;) {
            uke_u32 irqStat = UkeCamRd32(ctx->Mmio.RscBase, UKE_CAM_RSC_REG_IRQ_STATUS);
            uke_u32 tcsStat = UkeCamRd32(ctx->Mmio.RscBase, statOff);
            if ((irqStat & tcsBit) != 0U) {
                break;
            }
            if (settled != 0U && (tcsStat & UKE_CAM_RSC_STATUS_IDLE) != 0U) {
                break;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                UkeCamWr32(ctx->Mmio.RscBase, enOff, 0U);
                UkeCamWr32(ctx->Mmio.RscBase, waitOff, 0U);
                UkeCamWr32(ctx->Mmio.RscBase, UKE_CAM_RSC_REG_IRQ_CLEAR, tcsBit);
                return UKE_CAM_HW_ERR_RSC_TIMEOUT;
            }
            UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
            settled = 1U;
        }
    }

    UkeCamWr32(ctx->Mmio.RscBase, enOff, 0U);
    UkeCamWr32(ctx->Mmio.RscBase, waitOff, 0U);
    UkeCamWr32(ctx->Mmio.RscBase, UKE_CAM_RSC_REG_IRQ_CLEAR, tcsBit);
    UkeCamBarrier();
    return UKE_CAM_HW_OK;
}

uke_u32 UkeCamRscSendAmcBatch(
    UKE_CAM_HW_CTX *ctx,
    const UKE_CAM_RSC_CMD *cmds,
    uke_u32 cmdCount
)
{
    return UkeCamRscSendAmcBatchLocked(ctx, cmds, cmdCount);
}
#endif

uke_u32 UkeCamHwVoteVrmRail(UKE_CAM_HW_CTX *ctx, uke_u32 railIdx, uke_u32 enable)
{
    const UKE_CAM_VRM_RAIL_SPEC *spec;
    uke_u32 addr;

    if (ctx == 0 || railIdx >= UKE_CAM_REAR_RAIL_COUNT) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    if (ctx->CmdDbResolved == 0U) {
        uke_u32 err = UkeCamHwResolveCmdDb(ctx);
        if (err != UKE_CAM_HW_OK) {
            return err;
        }
    }
    spec = &g_UkeCamRearVrmRails[railIdx];
    addr = ctx->RailAddrs[railIdx];
    if (addr == 0U) {
        return UKE_CAM_HW_ERR_CMDDB_MISSING_KEY;
    }

    if (enable == 0U) {
        /* HARD SHARED-RAIL SAFETY INVARIANT: NEVER vote EN=0 on smpb2 or bobb1! */
        if (spec->Dedicated == 0U) {
            return UKE_CAM_HW_ERR_SHARED_RAIL_OFF;
        }
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        {
            PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
            UKE_ARB_VRM_VOTE vote;
            if (arb == NULL || !arb->Connected) {
                return UKE_CAM_HW_ERR_NOT_MAPPED;
            }
            RtlZeroMemory(&vote, sizeof(vote));
            vote.RailName = spec->CmdDbName;
            vote.Enable   = 0U;
            return NT_SUCCESS(UkeArbVoteVrm(arb, &vote)) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_RSC_TIMEOUT;
        }
#else
        {
            UKE_CAM_RSC_CMD cmds[1];
            cmds[0].Addr = addr + UKE_CAM_VRM_REG_ENABLE;
            cmds[0].Data = 0U;
            return UkeCamRscSendAmcBatch(ctx, cmds, 1U);
        }
#endif
    }

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        UKE_ARB_VRM_VOTE vote;
        if (arb == NULL || !arb->Connected) {
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        RtlZeroMemory(&vote, sizeof(vote));
        vote.RailName  = spec->CmdDbName;
        vote.VoltageMv = spec->Millivolts;
        vote.HasMode   = 1U;
        vote.Mode      = (UINT8)spec->Pmic5Mode;
        vote.Enable    = 1U;
        return NT_SUCCESS(UkeArbVoteVrm(arb, &vote)) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_RSC_TIMEOUT;
    }
#else
    {
        UKE_CAM_RSC_CMD cmds[3];
        /* Turning ON: VOLTAGE -> PMIC5 MODE -> ENABLE=1 strictly LAST */
        cmds[0].Addr = addr + UKE_CAM_VRM_REG_VOLTAGE;
        cmds[0].Data = spec->Millivolts;
        cmds[1].Addr = addr + UKE_CAM_VRM_REG_MODE;
        cmds[1].Data = spec->Pmic5Mode;
        cmds[2].Addr = addr + UKE_CAM_VRM_REG_ENABLE;
        cmds[2].Data = 1U;
        return UkeCamRscSendAmcBatch(ctx, cmds, 3U);
    }
#endif
}

uke_u32 UkeCamHwVoteFrontVrmRail(UKE_CAM_HW_CTX *ctx, uke_u32 railIdx, uke_u32 enable)
{
    const UKE_CAM_VRM_RAIL_SPEC *spec;
    uke_u32 addr;

    if (ctx == 0 || railIdx >= UKE_CAM_FRONT_RAIL_COUNT) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    if (ctx->FrontCmdDbResolved == 0U) {
        uke_u32 err = UkeCamHwResolveFrontCmdDb(ctx);
        if (err != UKE_CAM_HW_OK) {
            return err;
        }
    }
    spec = &g_UkeCamFrontVrmRails[railIdx];
    addr = ctx->FrontRailAddrs[railIdx];
    if (addr == 0U) {
        return UKE_CAM_HW_ERR_CMDDB_MISSING_KEY;
    }

    if (enable == 0U) {
        /* HARD SHARED/PROXY-RAIL SAFETY INVARIANT: NEVER vote EN=0 on ldoc3, smpb2, or bobb1! */
        if (spec->Dedicated == 0U) {
            return UKE_CAM_HW_ERR_SHARED_RAIL_OFF;
        }
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        {
            PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
            UKE_ARB_VRM_VOTE vote;
            if (arb == NULL || !arb->Connected) {
                return UKE_CAM_HW_ERR_NOT_MAPPED;
            }
            RtlZeroMemory(&vote, sizeof(vote));
            vote.RailName = spec->CmdDbName;
            vote.Enable   = 0U;
            return NT_SUCCESS(UkeArbVoteVrm(arb, &vote)) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_RSC_TIMEOUT;
        }
#else
        {
            UKE_CAM_RSC_CMD cmds[1];
            cmds[0].Addr = addr + UKE_CAM_VRM_REG_ENABLE;
            cmds[0].Data = 0U;
            return UkeCamRscSendAmcBatch(ctx, cmds, 1U);
        }
#endif
    }

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        UKE_ARB_VRM_VOTE vote;
        if (arb == NULL || !arb->Connected) {
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        RtlZeroMemory(&vote, sizeof(vote));
        vote.RailName  = spec->CmdDbName;
        vote.VoltageMv = spec->Millivolts;
        vote.HasMode   = 1U;
        vote.Mode      = (UINT8)spec->Pmic5Mode;
        vote.Enable    = 1U;
        return NT_SUCCESS(UkeArbVoteVrm(arb, &vote)) ? UKE_CAM_HW_OK : UKE_CAM_HW_ERR_RSC_TIMEOUT;
    }
#else
    {
        UKE_CAM_RSC_CMD cmds[3];
        /* Turning ON: VOLTAGE -> PMIC5 MODE -> ENABLE=1 strictly LAST */
        cmds[0].Addr = addr + UKE_CAM_VRM_REG_VOLTAGE;
        cmds[0].Data = spec->Millivolts;
        cmds[1].Addr = addr + UKE_CAM_VRM_REG_MODE;
        cmds[1].Data = spec->Pmic5Mode;
        cmds[2].Addr = addr + UKE_CAM_VRM_REG_ENABLE;
        cmds[2].Data = 1U;
        return UkeCamRscSendAmcBatch(ctx, cmds, 3U);
    }
#endif
}

uke_u32 UkeCamHwPinMmCxFloor(UKE_CAM_HW_CTX *ctx)
{
    uke_u32 err;

    if (ctx == 0) {
        return UKE_CAM_HW_ERR_INVALID_PARAM;
    }
    if (ctx->CmdDbResolved == 0U && ctx->FrontCmdDbResolved == 0U) {
        err = UkeCamHwResolveCmdDb(ctx);
        if (err != UKE_CAM_HW_OK) {
            return err;
        }
    }
    if (ctx->MmCxAddr == 0U || ctx->MxcAddr == 0U) {
        return UKE_CAM_HW_ERR_CMDDB_MISSING_KEY;
    }

    /*
     * CRITICAL DISPLAY FLOOR: Pin mmcx.lvl and mxc.lvl to NOM (0x0100) BEFORE
     * enabling cam_cc_titan_top_gdsc, and NEVER drop them on unwind.
     */
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        if (arb == NULL || !arb->Connected) {
            return UKE_CAM_HW_ERR_NOT_MAPPED;
        }
        if (!NT_SUCCESS(UkeArbVoteArcHlvlByAddr(arb, ctx->MmCxAddr, ctx->MmCxNomHlvl)) ||
            !NT_SUCCESS(UkeArbVoteArcHlvlByAddr(arb, ctx->MxcAddr, ctx->MxcNomHlvl))) {
            return UKE_CAM_HW_ERR_RSC_TIMEOUT;
        }
        err = UKE_CAM_HW_OK;
    }
#else
    {
        UKE_CAM_RSC_CMD cmds[2];
        cmds[0].Addr = ctx->MmCxAddr;
        cmds[0].Data = ctx->MmCxNomHlvl;
        cmds[1].Addr = ctx->MxcAddr;
        cmds[1].Data = ctx->MxcNomHlvl;
        err = UkeCamRscSendAmcBatch(ctx, cmds, 2U);
    }
#endif
    if (err == UKE_CAM_HW_OK) {
        static const struct {
            const char *Name;
            uke_u32     Vote;
        } kCamBcms[6] = {
            { "MM0", 0x60000200U },
            { "MM1", 0x60000200U },
            { "SH0", 0x60000200U },
            { "MC0", 0x60000200U },
            { "CN0", 0x60000200U },
            { "ACV", 0x60000001U },
        };
        uke_u32 bi;
        for (bi = 0U; bi < 6U; ++bi) {
            UKE_CAM_CMDDB_ENTRY bcm;
            if (UkeCamCmdDbLookup(ctx->Mmio.CmdDbBase, ctx->Mmio.CmdDbSize, kCamBcms[bi].Name, &bcm) == UKE_CAM_HW_OK &&
                bcm.SlvId == UKE_CAM_CMDDB_SLV_BCM && bcm.Addr != 0U) {
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
                PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
                (void)UkeArbVoteBcmByAddr(
                    arb,
                    bcm.Addr,
                    (kCamBcms[bi].Vote >> 14U) & 0x3FFFU,
                    kCamBcms[bi].Vote & 0x3FFFU
                );
#else
                UKE_CAM_RSC_CMD bcmCmd;
                bcmCmd.Addr = bcm.Addr;
                bcmCmd.Data = kCamBcms[bi].Vote;
                (void)UkeCamRscSendAmcBatch(ctx, &bcmCmd, 1U);
#endif
            }
        }
        ctx->MmCxPinned = 1U;
    }
    return err;
}

/* =========================================================================
 * TLMM Direct Pinmux & GPIO Control (EGPIO-Safe, Reserved-Pin Guarded)
 * ========================================================================= */

static int UkeCamIsReservedTlmmPin(uke_u32 pin)
{
    /* DTS qcom,gpios-reserved: GPIO 8..11, 56..60 (TZ/XPU owned) */
    if ((pin >= 8U && pin <= 11U) || (pin >= 56U && pin <= 60U)) {
        return 1;
    }
    return 0;
}

uke_u32 UkeCamHwBuildTlmmCtl(uke_u32 oldCtl, uke_u8 func, uke_u8 pull, uke_u8 drv, uke_u8 oe)
{
    uke_u32 ctl = oldCtl;
    ctl &= ~((0x3U << 0U) | (0xFU << 2U) | (0x7U << 6U) | UKE_CAM_TLMM_OE_BIT);
    ctl |= ((uke_u32)(pull & 0x3U) << 0U);
    ctl |= ((uke_u32)(func & 0xFU) << 2U);
    ctl |= ((uke_u32)(drv  & 0x7U) << 6U);
    if (oe != 0U) {
        ctl |= UKE_CAM_TLMM_OE_BIT;
    }
    if ((oldCtl & UKE_CAM_TLMM_EGPIO_PRESENT) != 0U) {
        ctl |= UKE_CAM_TLMM_EGPIO_ENABLE;
    }
    return ctl;
}

uke_u32 UkeCamHwConfigTlmmPin(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 pin,
    uke_u8 func,
    uke_u8 pull,
    uke_u8 drv,
    uke_u8 oe,
    uke_u8 setOut,
    uke_u8 outVal
)
{
    uke_u32 baseOff;
    uke_u32 oldCtl;
    uke_u32 newCtl;

    if (ctx == 0 || ctx->Mmio.TlmmBase == 0) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    if (pin >= 179U || UkeCamIsReservedTlmmPin(pin)) {
        return UKE_CAM_HW_ERR_TLMM_RESERVED;
    }
    baseOff = pin * UKE_CAM_TLMM_PIN_STRIDE;
    if (baseOff + 8U > ctx->Mmio.TlmmSize) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }

    oldCtl = UkeCamRd32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_CTL);
    newCtl = UkeCamHwBuildTlmmCtl(oldCtl, func, pull, drv, oe);

    /* Claim APPS EGPIO ownership first when EGPIO_PRESENT is set */
    if ((oldCtl & UKE_CAM_TLMM_EGPIO_PRESENT) != 0U &&
        (oldCtl & UKE_CAM_TLMM_EGPIO_ENABLE) == 0U) {
        UkeCamWr32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_CTL,
                   oldCtl | UKE_CAM_TLMM_EGPIO_ENABLE);
        (void)UkeCamRd32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_CTL);
    }

    if (setOut != 0U) {
        UkeCamWr32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_IO,
                   (outVal != 0U) ? UKE_CAM_TLMM_IO_OUT_BIT : 0U);
    }
    UkeCamWr32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_CTL, newCtl);
    (void)UkeCamRd32(ctx->Mmio.TlmmBase, baseOff + UKE_CAM_TLMM_REG_CTL);
    UkeCamBarrier();
    return UKE_CAM_HW_OK;
}

/* =========================================================================
 * GCC & CAMCC Direct Clock / GDSC / Lucid OLE PLL0 Helpers
 * ========================================================================= */

static int UkeCamCbcrIsOn(uke_u32 cbcrVal)
{
    /* Matches ClockDxe_rev57 0xF8A4: (val >> 28) == 0 || (val >> 28) == 2 */
    uke_u32 fsm = cbcrVal >> 28U;
    return (fsm == 0U || fsm == 2U) ? 1 : 0;
}

uke_u32 UkeCamCbcrEnable(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *base,
    uke_u32 offset,
    int haltDelayOnly,
    uke_u32 *outWasOn
)
{
    uke_u32 val;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    val = UkeCamRd32(base, offset);
    if (outWasOn != 0) {
        *outWasOn = ((val & UKE_CAMCC_CBCR_CLK_ENABLE) != 0U) ? 1U : 0U;
    }
    if ((val & UKE_CAMCC_CBCR_CLK_ENABLE) == 0U) {
        UkeCamWr32(base, offset, val | UKE_CAMCC_CBCR_CLK_ENABLE);
        UkeCamBarrier();
    }

    if (haltDelayOnly) {
        UkeCamDelay(ctx, 50U, &fallbackUs);
        return UKE_CAM_HW_OK;
    }

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        val = UkeCamRd32(base, offset);
        if (UkeCamCbcrIsOn(val)) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CLK_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
}

void UkeCamCbcrDisable(volatile uke_u8 *base, uke_u32 offset)
{
    uke_u32 val = UkeCamRd32(base, offset);
    UkeCamWr32(base, offset, val & ~UKE_CAMCC_CBCR_CLK_ENABLE);
    (void)UkeCamRd32(base, offset);
    UkeCamBarrier();
}

uke_u32 UkeCamRcgConfigure(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 cmdRcgrOff,
    uke_u32 cfgVal,
    int hasMnd
)
{
    uke_u32 cmd;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    if (hasMnd) {
        UkeCamWr32(ctx->Mmio.CamCcBase, cmdRcgrOff + 0x08U, 0U);
        UkeCamWr32(ctx->Mmio.CamCcBase, cmdRcgrOff + 0x0CU, 0U);
        UkeCamWr32(ctx->Mmio.CamCcBase, cmdRcgrOff + 0x10U, 0U);
    }
    UkeCamWr32(ctx->Mmio.CamCcBase, cmdRcgrOff + 0x04U, cfgVal);
    UkeCamBarrier();

    cmd = UkeCamRd32(ctx->Mmio.CamCcBase, cmdRcgrOff);
    UkeCamWr32(ctx->Mmio.CamCcBase, cmdRcgrOff, cmd | 1U);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        cmd = UkeCamRd32(ctx->Mmio.CamCcBase, cmdRcgrOff);
        if ((cmd & 1U) == 0U) {
            return UKE_CAM_HW_OK;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return UKE_CAM_HW_ERR_CLK_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
}

static void UkeCamEnsureGdscInfraClks(volatile uke_u8 *camCcBase)
{
    /* Exact camcc-cliffs.ko cam_cc_cliffs_probe (0x174..0x1fc) always-on CBCRs */
    static const uke_u32 kInfraCbcrs[4] = {
        UKE_CAMCC_DRV_AHB_CBCR,
        UKE_CAMCC_DRV_XO_CBCR,
        UKE_CAMCC_GDSC_CBCR,
        UKE_CAMCC_SLEEP_CBCR,
    };
    uke_u32 i;
    for (i = 0U; i < 4U; ++i) {
        uke_u32 v = UkeCamRd32(camCcBase, kInfraCbcrs[i]);
        if ((v & UKE_CAMCC_CBCR_CLK_ENABLE) == 0U) {
            UkeCamWr32(camCcBase, kInfraCbcrs[i], v | UKE_CAMCC_CBCR_CLK_ENABLE);
            (void)UkeCamRd32(camCcBase, kInfraCbcrs[i]);
        }
    }
    UkeCamBarrier();
}

int UkeCamTitanGdscIsOn(uke_u32 gdscr, uke_u32 cfgGdscr)
{
    if (cfgGdscr != 0xFFFFFFFFU && (cfgGdscr & UKE_CAMCC_CFG_GDSC_PWR_UP) != 0U) {
        return 1;
    }
    return ((gdscr & UKE_CAMCC_GDSC_PWR_ON) != 0U) ? 1 : 0;
}

static int UkeCamTitanGdscIsOff(uke_u32 gdscr, uke_u32 cfgGdscr)
{
    if (cfgGdscr != 0xFFFFFFFFU && cfgGdscr != 0U) {
        return ((cfgGdscr & UKE_CAMCC_CFG_GDSC_PWR_DOWN) != 0U) ? 1 : 0;
    }
    return ((gdscr & UKE_CAMCC_GDSC_PWR_ON) == 0U) ? 1 : 0;
}

int UkeCamTitanGdscDisable(UKE_CAM_HW_CTX *ctx)
{
    volatile uke_u8 *b = ctx->Mmio.CamCcBase;
    uke_u32 val;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    /* Match gdsc-regulator.ko gdsc_disable (0x1c9c..0x1ec4) + ClockDxe 0x45a0 */
    UkeCamDelay(ctx, 2U, &fallbackUs);
    val = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
    UkeCamWr32(b, UKE_CAMCC_TITAN_TOP_GDSCR, val | UKE_CAMCC_GDSC_SW_COLLAPSE);
    (void)UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
    UkeCamBarrier();
    UkeCamDelay(ctx, 2U, &fallbackUs);

    /* MUST wait for collapse completion (up to 50 ms) BEFORE gating gcc_camera_ahb_clk! */
    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + 50000ULL;
    for (;;) {
        uke_u32 g = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
        uke_u32 c = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_CFG_GDSCR);
        if (UkeCamTitanGdscIsOff(g, c)) {
            return 1;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            return 0;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }
}

uke_u32 UkeCamTitanGdscEnable(UKE_CAM_HW_CTX *ctx, uke_u32 *outGdscVal)
{
    volatile uke_u8 *b = ctx->Mmio.CamCcBase;
    uke_u32 val = 0U;
    uke_u32 cfg = 0U;
    uke_u32 attempt;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    /* HARD DISPLAY SAFETY GUARD: refuse GDSC enable if MMCX/MXC NOM floor is not active! */
    if (ctx->MmCxPinned == 0U) {
        return UKE_CAM_HW_ERR_MMCX_NOT_PINNED;
    }

    /* Ensure cam_cc_gdsc_clk / cam_cc_sleep_clk / drv clocks are ON before GDSC FSM toggle */
    UkeCamEnsureGdscInfraClks(b);

    for (attempt = 0U; attempt < 2U; ++attempt) {
        val = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
        /* Match gdsc_probe (0xea8) & gdsc_enable (0x1af4): clear SW_COLLAPSE, HW_CONTROL, SW_OVERRIDE */
        val &= ~(UKE_CAMCC_GDSC_SW_COLLAPSE | UKE_CAMCC_GDSC_HW_CONTROL | UKE_CAMCC_GDSC_SW_OVERRIDE);
        UkeCamWr32(b, UKE_CAMCC_TITAN_TOP_GDSCR, val);
        (void)UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
        UkeCamBarrier();
        UkeCamDelay(ctx, 2U, &fallbackUs);

        deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
        for (;;) {
            val = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
            cfg = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_CFG_GDSCR);
            if (UkeCamTitanGdscIsOn(val, cfg)) {
                /* Match gdsc_enable (0x1b80..0x1ba0): qcom,retain-regs -> ensure RETAIN_FF_ENABLE (bit 11) */
                if ((val & UKE_CAMCC_GDSC_RETAIN_FF_EN) == 0U) {
                    UkeCamWr32(b, UKE_CAMCC_TITAN_TOP_GDSCR, val | UKE_CAMCC_GDSC_RETAIN_FF_EN);
                    val = UkeCamRd32(b, UKE_CAMCC_TITAN_TOP_GDSCR);
                    UkeCamBarrier();
                }
                UkeCamDelay(ctx, 2U, &fallbackUs);
                if (outGdscVal != 0) {
                    *outGdscVal = val;
                }
                return UKE_CAM_HW_OK;
            }
            if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
                break;
            }
            UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
        }

        /* Recovery if wedged mid-FSM (e.g. 0x6822f800 from prior unpolled collapse): clean collapse + retry once */
        if (attempt == 0U) {
            UkeCamTitanGdscDisable(ctx);
        }
    }

    if (outGdscVal != 0) {
        *outGdscVal = val;
    }
    return UKE_CAM_HW_ERR_GDSC_TIMEOUT;
}

uke_u32 UkeCamPll0Enable(UKE_CAM_HW_CTX *ctx, uke_u32 *outWeEnabled)
{
    volatile uke_u8 *b = ctx->Mmio.CamCcBase;
    uke_u32 mode;
    uke_u32 lval;
    uke_u32 alpha;
    uke_u32 uctl;
    uke_u64 fallbackUs = 0ULL;
    uke_u64 deadlineUs;

    *outWeEnabled = 0U;
    mode  = UkeCamRd32(b, UKE_CAMCC_PLL0_MODE);
    lval  = UkeCamRd32(b, UKE_CAMCC_PLL0_L_VAL);
    alpha = UkeCamRd32(b, UKE_CAMCC_PLL0_ALPHA_VAL);
    uctl  = UkeCamRd32(b, UKE_CAMCC_PLL0_USER_CTL);

    /* Idempotent fast path if PLL0 is already locked at 1200 MHz / EVEN=600 MHz */
    if ((mode & (UKE_CAMCC_PLL0_MODE_LOCK_DET | UKE_CAMCC_PLL0_MODE_RESET_N | UKE_CAMCC_PLL0_MODE_OUTCTRL)) ==
            (UKE_CAMCC_PLL0_MODE_LOCK_DET | UKE_CAMCC_PLL0_MODE_RESET_N | UKE_CAMCC_PLL0_MODE_OUTCTRL) &&
        (lval & 0xFFU) == 0x3EU &&
        (alpha & 0xFFFFU) == 0x8000U &&
        (uctl & 0x3C02U) == 0x0402U) {
        return UKE_CAM_HW_OK;
    }

    /* Put Lucid OLE PLL0 in standby/reset before programming config words */
    mode &= ~(UKE_CAMCC_PLL0_MODE_OUTCTRL | UKE_CAMCC_PLL0_MODE_RESET_N);
    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode);
    UkeCamWr32(b, UKE_CAMCC_PLL0_OPMODE, UKE_CAMCC_PLL0_OPMODE_STANDBY);
    UkeCamBarrier();

    /* Exact ClockDxe_rev57 (0x15CB0) & camcc-cliffs.ko (cam_cc_pll0_config) values */
    UkeCamWr32(b, UKE_CAMCC_PLL0_CONFIG_CTL,    UKE_CAMCC_PLL0_CFG_CTL_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_CONFIG_CTL_U,  UKE_CAMCC_PLL0_CFG_CTL_U_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_CONFIG_CTL_U1, UKE_CAMCC_PLL0_CFG_CTL_U1_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_CONFIG_CTL_U2, UKE_CAMCC_PLL0_CFG_CTL_U2_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_TEST_CTL,      UKE_CAMCC_PLL0_TEST_CTL_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_TEST_CTL_U,    UKE_CAMCC_PLL0_TEST_CTL_U_VAL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_TEST_CTL_U1,   UKE_CAMCC_PLL0_TEST_CTL_U1_VAL);

    UkeCamWr32(b, UKE_CAMCC_PLL0_L_VAL,         UKE_CAMCC_PLL0_L_CFG);
    UkeCamWr32(b, UKE_CAMCC_PLL0_ALPHA_VAL,     UKE_CAMCC_PLL0_ALPHA_CFG);
    UkeCamWr32(b, UKE_CAMCC_PLL0_USER_CTL,      UKE_CAMCC_PLL0_USER_CTL_CFG);
    UkeCamWr32(b, UKE_CAMCC_PLL0_USER_CTL_U,    UKE_CAMCC_PLL0_USER_CTL_U_CFG);
    UkeCamBarrier();

    /* Matches ClockDxe_rev57 0x104D4: BYPASSNL -> RESET_N -> OPMODE=RUN -> poll LOCK_DET -> OUTCTRL */
    mode = UkeCamRd32(b, UKE_CAMCC_PLL0_MODE);
    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode | UKE_CAMCC_PLL0_MODE_BYPASSNL);
    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode | UKE_CAMCC_PLL0_MODE_BYPASSNL | UKE_CAMCC_PLL0_MODE_RESET_N);
    UkeCamWr32(b, UKE_CAMCC_PLL0_OPMODE, UKE_CAMCC_PLL0_OPMODE_RUN);
    UkeCamBarrier();

    deadlineUs = UkeCamNowUs(ctx, fallbackUs) + ((uke_u64)UKE_CAM_CLK_TIMEOUT_MS * 1000ULL);
    for (;;) {
        mode = UkeCamRd32(b, UKE_CAMCC_PLL0_MODE);
        if ((mode & UKE_CAMCC_PLL0_MODE_LOCK_DET) != 0U) {
            break;
        }
        if (UkeCamNowUs(ctx, fallbackUs) >= deadlineUs) {
            UkeCamWr32(b, UKE_CAMCC_PLL0_OPMODE, UKE_CAMCC_PLL0_OPMODE_STANDBY);
            UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode & ~(UKE_CAMCC_PLL0_MODE_OUTCTRL |
                                                        UKE_CAMCC_PLL0_MODE_RESET_N |
                                                        UKE_CAMCC_PLL0_MODE_BYPASSNL));
            return UKE_CAM_HW_ERR_PLL_TIMEOUT;
        }
        UkeCamDelay(ctx, UKE_CAM_POLL_STEP_US, &fallbackUs);
    }

    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode | UKE_CAMCC_PLL0_MODE_OUTCTRL);
    UkeCamBarrier();
    *outWeEnabled = 1U;
    return UKE_CAM_HW_OK;
}

void UkeCamPll0Disable(UKE_CAM_HW_CTX *ctx)
{
    volatile uke_u8 *b = ctx->Mmio.CamCcBase;
    uke_u32 mode = UkeCamRd32(b, UKE_CAMCC_PLL0_MODE);
    uke_u64 dummy = 0ULL;

    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode & ~UKE_CAMCC_PLL0_MODE_OUTCTRL);
    UkeCamDelay(ctx, 5U, &dummy);
    UkeCamWr32(b, UKE_CAMCC_PLL0_OPMODE, UKE_CAMCC_PLL0_OPMODE_STANDBY);
    UkeCamWr32(b, UKE_CAMCC_PLL0_MODE, mode & ~(UKE_CAMCC_PLL0_MODE_OUTCTRL |
                                                UKE_CAMCC_PLL0_MODE_RESET_N |
                                                UKE_CAMCC_PLL0_MODE_BYPASSNL));
    UkeCamBarrier();
}


/* =========================================================================
 * Front OV08D10: apps_smmu (0x15000000) Temporary Stage-1-Off Bypass
 * ========================================================================= */


#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
static uke_u32 UkeCamSmmuConfigureBypassExLocked(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 sid,
    uke_u32 sidMask,
    UKE_CAM_SMMU_BYPASS *outCtx
)
{
    volatile uke_u8 *smmu = ctx->Mmio.SmmuBase;
    volatile uke_u8 *gr1;
    volatile uke_u8 *cb;
    uke_u32 idr0;
    uke_u32 idr1;
    uke_u32 numSmrg;
    uke_u32 numCb;
    uke_u32 pageSize;
    uke_u32 numPageNdxb;
    uke_u32 globalSize;
    uke_u32 slot = UKE_CAM_SMMU_INVALID_IDX;
    uke_u32 existing = UKE_CAM_SMMU_INVALID_IDX;
    uke_u32 existingBank = UKE_CAM_SMMU_INVALID_IDX;
    uke_u32 bank = UKE_CAM_SMMU_INVALID_IDX;
    uke_u32 smrWant = UKE_CAM_SMMU_SMR_VALID |
                      ((sidMask & UKE_CAM_SMMU_SMR_ID_MASK) << 16U) |
                      (sid & UKE_CAM_SMMU_SMR_ID_MASK);
    uke_u8  usedCb[128];
    uke_u32 i;

    UkeCamZeroMem(outCtx, (uke_u32)sizeof(*outCtx));
    outCtx->Slot = UKE_CAM_SMMU_INVALID_IDX;
    outCtx->Bank = UKE_CAM_SMMU_INVALID_IDX;

    if (smmu == 0 || ctx->Mmio.SmmuSize < 0x2000U) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }

    idr0 = UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_IDR0);
    idr1 = UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_IDR1);
    if (idr0 == 0U || idr0 == 0xFFFFFFFFU || idr1 == 0U || idr1 == 0xFFFFFFFFU) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    numSmrg     = idr0 & 0xFFU;
    numCb       = idr1 & 0xFFU;
    pageSize    = ((idr1 >> 31U) & 1U) ? 0x10000U : 0x1000U;
    numPageNdxb = (idr1 >> 28U) & 7U;
    if (numSmrg == 0U || numSmrg > 128U || numCb == 0U || numCb > 128U || numPageNdxb > 6U) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    globalSize = pageSize << (numPageNdxb + 1U);
    if ((uke_u64)globalSize + ((uke_u64)numCb * (uke_u64)pageSize) > (uke_u64)ctx->Mmio.SmmuSize) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    UkeCamZeroMem(usedCb, (uke_u32)sizeof(usedCb));
    for (i = 0U; i < numSmrg; ++i) {
        uke_u32 smr = UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_SMR_BASE + (i * 4U));
        if ((smr & UKE_CAM_SMMU_SMR_VALID) != 0U) {
            uke_u32 s2cr = UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_S2CR_BASE + (i * 4U));
            if (((s2cr >> 16U) & 0x3U) == 0U) {
                uke_u32 cbIdx = s2cr & 0xFFU;
                if (cbIdx < 128U) {
                    usedCb[cbIdx] = 1U;
                }
            }
            if ((smr & UKE_CAM_SMMU_SMR_ID_MASK) == (sid & UKE_CAM_SMMU_SMR_ID_MASK) &&
                ((smr >> 16U) & UKE_CAM_SMMU_SMR_ID_MASK) == (sidMask & UKE_CAM_SMMU_SMR_ID_MASK)) {
                existing = i;
                existingBank = s2cr & 0xFFU;
            }
        } else {
            /* Pick highest free SMR slot (leaves low Display/WPSS slots untouched) */
            slot = i;
        }
    }

    if (existing != UKE_CAM_SMMU_INVALID_IDX) {
        /* Pre-existing valid SMR for SID 0x423: reuse without mutating or tearing down */
        outCtx->Configured = 1U;
        outCtx->OwnedSlot  = 0U;
        outCtx->Slot       = existing;
        outCtx->Bank       = existingBank;
        outCtx->PageSize   = pageSize;
        outCtx->GlobalSize = globalSize;
        return UKE_CAM_HW_OK;
    }
    if (slot == UKE_CAM_SMMU_INVALID_IDX) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    /* Pick highest free CB bank (unused by any valid S2CR AND SCTLR.M == 0; never CB 0) */
    for (i = numCb; i > 1U; --i) {
        uke_u32 cand = i - 1U;
        uke_u32 sctlr;
        if (usedCb[cand] != 0U) {
            continue;
        }
        sctlr = UkeCamRd32(smmu + globalSize + (cand * pageSize), UKE_CAM_SMMU_CB_SCTLR);
        if ((sctlr & 1U) == 0U) {
            bank = cand;
            break;
        }
    }
    if (bank == UKE_CAM_SMMU_INVALID_IDX) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    gr1 = smmu + pageSize;
    cb  = smmu + globalSize + (bank * pageSize);

    /*
     * hyp.img EL2-safe programming order (matching live-proven uke_qup_spi & uke_wpss_smmu):
     *   1. CB[bank].SCTLR=0 (Stage-1 OFF identity pass-through), FSR=0xFFFFFFFF
     *   2. GR1.CBA2R[bank]=VA64, GR1.CBAR[bank]=TYPE=1 (EL2 upgrades to TYPE=3)
     *   3. GR0.S2CR[slot]=TYPE=0 TRANSLATION -> bank (NEVER TYPE=1 Bypass!)
     *   4. GR0.SMR[slot]=VALID | SID LAST
     */
    UkeCamWr32(cb, UKE_CAM_SMMU_CB_SCTLR, 0U);
    UkeCamWr32(cb, UKE_CAM_SMMU_CB_FSR, 0xFFFFFFFFU);
    UkeCamDsbSy();

    UkeCamWr32(gr1, UKE_CAM_SMMU_GR1_CBA2R_BASE + (bank * 4U), UKE_CAM_SMMU_CBA2R_VA64);
    UkeCamWr32(gr1, UKE_CAM_SMMU_GR1_CBAR_BASE  + (bank * 4U), UKE_CAM_SMMU_CBAR_S1_BYPASS);
    UkeCamDsbSy();

    UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_S2CR_BASE + (slot * 4U),
               UKE_CAM_SMMU_S2CR_TYPE_TRANS | (bank & 0xFFU));
    UkeCamDsbSy();

    UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_SMR_BASE  + (slot * 4U), smrWant);
    UkeCamDsbSy();

    if (UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_SMR_BASE + (slot * 4U)) != smrWant ||
        (UkeCamRd32(smmu, UKE_CAM_SMMU_GR0_S2CR_BASE + (slot * 4U)) & 0x000300FFU) != (bank & 0xFFU) ||
        (UkeCamRd32(cb, UKE_CAM_SMMU_CB_SCTLR) & 1U) != 0U) {
        UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_S2CR_BASE + (slot * 4U), UKE_CAM_SMMU_S2CR_TYPE_FAULT);
        UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_SMR_BASE  + (slot * 4U), 0U);
        UkeCamWr32(gr1,  UKE_CAM_SMMU_GR1_CBA2R_BASE + (bank * 4U), 0U);
        UkeCamDsbSy();
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }

    outCtx->Configured = 1U;
    outCtx->OwnedSlot  = 1U;
    outCtx->Slot       = slot;
    outCtx->Bank       = bank;
    outCtx->PageSize   = pageSize;
    outCtx->GlobalSize = globalSize;
    return UKE_CAM_HW_OK;
}
#endif

uke_u32 UkeCamSmmuConfigureBypassEx(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 sid,
    uke_u32 sidMask,
    UKE_CAM_SMMU_BYPASS *outCtx
)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    PUKE_ARB_CLIENT_SESSION arb;
    UKE_ARB_SMMU_REQ req;
    UKE_ARB_SMMU_GRANT grant;

    UkeCamZeroMem(outCtx, (uke_u32)sizeof(*outCtx));
    outCtx->Slot = UKE_CAM_SMMU_INVALID_IDX;
    outCtx->Bank = UKE_CAM_SMMU_INVALID_IDX;
    if (ctx == 0 || ctx->ArbSession == 0) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
    if (!arb->Connected) {
        return UKE_CAM_HW_ERR_NOT_MAPPED;
    }
    RtlZeroMemory(&req, sizeof(req));
    req.Sid = (UINT16)(sid & UKE_CAM_SMMU_SMR_ID_MASK);
    req.SidMask = (UINT16)(sidMask & UKE_CAM_SMMU_SMR_ID_MASK);
    req.TransMode = UKE_SMMU_MODE_BYPASS_S1_OFF;
    req.CbarAttr = 0x00010000U; /* S1-bypass-S2 (TYPE=1) */
    req.AllowShare = 0U;
    req.PreferCbHint = 0xFFU;
    req.AllowReuseExisting = 1U;
    if (!NT_SUCCESS(UkeArbSmmuAcquire(arb, &req, &grant))) {
        return UKE_CAM_HW_ERR_SMMU_CONFIG;
    }
    outCtx->Configured = 1U;
    outCtx->OwnedSlot  = 1U;
    outCtx->Slot       = grant.SmrIdx;
    outCtx->Bank       = grant.CbIdx;
    outCtx->ArbHandle  = grant.Handle;
    return UKE_CAM_HW_OK;
#else
    return UkeCamSmmuConfigureBypassExLocked(ctx, sid, sidMask, outCtx);
#endif
}

uke_u32 UkeCamSmmuConfigureBypass(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 sid,
    UKE_CAM_SMMU_BYPASS *outCtx
)
{
    return UkeCamSmmuConfigureBypassEx(ctx, sid, 0U, outCtx);
}

void UkeCamSmmuReleaseBypass(UKE_CAM_HW_CTX *ctx, UKE_CAM_SMMU_BYPASS *smmuCtx)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    if (smmuCtx != 0 && smmuCtx->Configured != 0U && smmuCtx->ArbHandle != 0U &&
        ctx != 0 && ctx->ArbSession != 0) {
        PUKE_ARB_CLIENT_SESSION arb = (PUKE_ARB_CLIENT_SESSION)ctx->ArbSession;
        (VOID)UkeArbSmmuRelease(arb, smmuCtx->ArbHandle, TRUE, 0ULL);
    }
#else
    if (smmuCtx != 0 && smmuCtx->Configured != 0U && smmuCtx->OwnedSlot != 0U &&
        ctx != 0 && ctx->Mmio.SmmuBase != 0 && smmuCtx->Slot < 128U) {
        volatile uke_u8 *smmu = ctx->Mmio.SmmuBase;
        UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_S2CR_BASE + (smmuCtx->Slot * 4U),
                   UKE_CAM_SMMU_S2CR_TYPE_FAULT);
        UkeCamWr32(smmu, UKE_CAM_SMMU_GR0_SMR_BASE  + (smmuCtx->Slot * 4U), 0U);
        if (smmuCtx->Bank < 128U && smmuCtx->PageSize != 0U &&
            ((uke_u64)smmuCtx->PageSize + UKE_CAM_SMMU_GR1_CBA2R_BASE + ((uke_u64)smmuCtx->Bank * 4ULL) + 4ULL)
                <= (uke_u64)ctx->Mmio.SmmuSize) {
            volatile uke_u8 *gr1 = smmu + smmuCtx->PageSize;
            UkeCamWr32(gr1, UKE_CAM_SMMU_GR1_CBA2R_BASE + (smmuCtx->Bank * 4U), 0U);
        }
        UkeCamDsbSy();
    }
#endif
    if (smmuCtx != 0) {
        smmuCtx->Configured = 0U;
        smmuCtx->OwnedSlot  = 0U;
        smmuCtx->ArbHandle  = 0U;
    }
}

