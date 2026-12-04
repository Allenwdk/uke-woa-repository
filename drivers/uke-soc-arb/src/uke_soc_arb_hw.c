// SPDX-License-Identifier: MIT
#include "uke_soc_arb_hw.h"
#include "../../common/tier0_hdr/uke_buf.h"
#include "../../common/tier0_hdr/uke_endian.h"

static uke_u32 ReadVol32(const volatile uke_u8 *base, uke_u32 off)
{
    uke_u8 b[4];
    b[0] = base[off + 0U];
    b[1] = base[off + 1U];
    b[2] = base[off + 2U];
    b[3] = base[off + 3U];
    return UkeReadLe32(b);
}

static uke_u16 ReadVol16(const volatile uke_u8 *base, uke_u32 off)
{
    uke_u8 b[2];
    b[0] = base[off + 0U];
    b[1] = base[off + 1U];
    return UkeReadLe16(b);
}

static void ArbBarrier(const UKE_ARB_MMIO_OPS *ops)
{
    if (ops != NULL && ops->Barrier != NULL) {
        ops->Barrier(ops->Ctx);
    }
}

static void ArbDelay(const UKE_ARB_MMIO_OPS *ops, uke_u32 us)
{
    if (ops != NULL && ops->DelayUs != NULL) {
        ops->DelayUs(ops->Ctx, us);
    }
}

UKE_STATUS UkeArbCmdDbLookupRaw(
    const volatile uke_u8 *cmdDbBase,
    uke_u32 cmdDbSize,
    const char *name,
    UKE_ARB_CMDDB_ENTRY *outEntry
)
{
    uke_u32 magic;
    uke_u32 slv;
    uke_u8 key[8];
    uke_u32 k;

    if (cmdDbBase == NULL || cmdDbSize < UKE_ARB_CMDDB_HDR_SIZE || name == NULL || outEntry == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }

    magic = ReadVol32(cmdDbBase, 4U);
    if (magic != UKE_ARB_CMDDB_MAGIC) {
        return UKE_STATUS_HW_FAULT;
    }

    UkeBufZero(key, sizeof(key));
    for (k = 0U; k < 8U && name[k] != '\0'; ++k) {
        key[k] = (uke_u8)name[k];
    }

    for (slv = 0U; slv < 8U; ++slv) {
        uke_u32 hdrOff = 0x08U + (slv * 0x10U);
        uke_u16 slvId = ReadVol16(cmdDbBase, hdrOff + 0U);
        uke_u16 hdrOffset = ReadVol16(cmdDbBase, hdrOff + 2U);
        uke_u16 dataOffset = ReadVol16(cmdDbBase, hdrOff + 4U);
        uke_u16 cnt = ReadVol16(cmdDbBase, hdrOff + 6U);
        uke_u32 e;

        if (slvId == 0U || cnt == 0U) {
            continue;
        }
        for (e = 0U; e < (uke_u32)cnt; ++e) {
            uke_u32 entOff = UKE_ARB_CMDDB_HDR_SIZE + (uke_u32)hdrOffset + (e * 0x18U);
            uke_bool match = UKE_TRUE;
            if (entOff + 0x18U > cmdDbSize) {
                break;
            }
            for (k = 0U; k < 8U; ++k) {
                if (cmdDbBase[entOff + k] != key[k]) {
                    match = UKE_FALSE;
                    break;
                }
            }
            if (match != UKE_FALSE) {
                /* Exact Qualcomm CmdDb v1 entry_header (24 B): id[8], prio[2], addr(+0x10), len(+0x14), off(+0x16) */
                uke_u32 addr = ReadVol32(cmdDbBase, entOff + 0x10U);
                uke_u16 auxLen = ReadVol16(cmdDbBase, entOff + 0x14U);
                uke_u16 auxOff = ReadVol16(cmdDbBase, entOff + 0x16U);
                uke_u32 dataBase = UKE_ARB_CMDDB_HDR_SIZE + (uke_u32)dataOffset + (uke_u32)auxOff;
                uke_u32 copyLen = (auxLen > 64U) ? 64U : (uke_u32)auxLen;

                UkeBufZero(outEntry, sizeof(*outEntry));
                outEntry->Addr = addr;
                outEntry->SlvId = (uke_u32)slvId;
                outEntry->AuxLen = copyLen;
                if (copyLen > 0U && (dataBase + copyLen) <= cmdDbSize) {
                    for (k = 0U; k < copyLen; ++k) {
                        outEntry->AuxData[k] = cmdDbBase[dataBase + k];
                    }
                }
                return UKE_STATUS_OK;
            }
        }
    }

    return UKE_STATUS_NOT_FOUND;
}

void UkeArbCmdDbBindAll(
    const volatile uke_u8 *cmdDbBase,
    uke_u32 cmdDbSize,
    UKE_RPMH_AGG *agg,
    uke_u32 *outVrmCount,
    uke_u32 *outArcCount,
    uke_u32 *outBcmCount
)
{
    uke_u32 i;
    uke_u32 vrmCnt = 0U;
    uke_u32 arcCnt = 0U;
    uke_u32 bcmCnt = 0U;
    UKE_ARB_CMDDB_ENTRY ent;

    if (cmdDbBase == NULL || agg == NULL) {
        return;
    }

    for (i = 0U; i < UKE_RPMH_MAX_VRM_RAILS; ++i) {
        const UKE_RPMH_VRM_SPEC *sp = UkeRpmhGetVrmSpec(i);
        if (sp != NULL &&
            UkeArbCmdDbLookupRaw(cmdDbBase, cmdDbSize, sp->Name, &ent) == UKE_STATUS_OK &&
            ent.SlvId == UKE_ARB_CMDDB_SLV_VRM) {
            if (UkeRpmhBindVrmAddr(agg, sp->Name, ent.Addr) == UKE_STATUS_OK) {
                vrmCnt++;
            }
        }
    }

    for (i = 0U; i < UKE_RPMH_MAX_ARC_RAILS; ++i) {
        const UKE_RPMH_ARC_SPEC *sp = UkeRpmhGetArcSpec(i);
        if (sp != NULL &&
            UkeArbCmdDbLookupRaw(cmdDbBase, cmdDbSize, sp->Name, &ent) == UKE_STATUS_OK &&
            ent.SlvId == UKE_ARB_CMDDB_SLV_ARC &&
            ent.AuxLen >= 2U) {
            uke_u16 lut[16];
            uke_u32 cnt = ent.AuxLen / 2U;
            uke_u32 j;
            if (cnt > 16U) {
                cnt = 16U;
            }
            for (j = 0U; j < cnt; ++j) {
                lut[j] = UkeReadLe16(&ent.AuxData[j * 2U]);
            }
            if (UkeRpmhBindArcAddr(agg, sp->Name, ent.Addr, lut, cnt) == UKE_STATUS_OK) {
                arcCnt++;
            }
        }
    }

    for (i = 0U; i < UKE_RPMH_MAX_BCM_NODES; ++i) {
        const UKE_RPMH_BCM_SPEC *sp = UkeRpmhGetBcmSpec(i);
        if (sp != NULL &&
            UkeArbCmdDbLookupRaw(cmdDbBase, cmdDbSize, sp->Name, &ent) == UKE_STATUS_OK &&
            ent.SlvId == UKE_ARB_CMDDB_SLV_BCM) {
            if (UkeRpmhBindBcmAddr(agg, sp->Name, ent.Addr) == UKE_STATUS_OK) {
                bcmCnt++;
            }
        }
    }

    if (outVrmCount != NULL) *outVrmCount = vrmCnt;
    if (outArcCount != NULL) *outArcCount = arcCnt;
    if (outBcmCount != NULL) *outBcmCount = bcmCnt;
}

static UKE_STATUS PollMaskEq(
    const UKE_ARB_MMIO_OPS *ops,
    uke_u32 off,
    uke_u32 mask,
    uke_u32 expected,
    uke_u32 timeoutUs
)
{
    uke_u32 elapsed = 0U;
    for (;;) {
        if ((ops->Read32(ops->Ctx, off) & mask) == expected) {
            return UKE_STATUS_OK;
        }
        if (elapsed >= timeoutUs) {
            return UKE_STATUS_TIMEOUT;
        }
        ArbDelay(ops, 10U);
        elapsed += 10U;
    }
}

UKE_STATUS UkeArbRscEmitBatch(
    const UKE_ARB_MMIO_OPS *rscOps,
    const UKE_RPMH_CMD *cmds,
    uke_u32 count,
    uke_u32 timeoutUs
)
{
    uke_u32 rscId;
    uke_u32 tcsIdx = 3U;
    uke_u32 elapsed = 0U;
    uke_u32 tcsBase;
    uke_u32 waitOff, ctrlOff, statOff, enOff, tcsBit;
    uke_u32 cmdMask, ctrl, c;
    uke_u32 settled = 0U;
    UKE_STATUS err;

    if (rscOps == NULL || rscOps->Read32 == NULL || rscOps->Write32 == NULL ||
        cmds == NULL || count == 0U || count > 16U) {
        return UKE_STATUS_INVALID_PARAM;
    }
    if (timeoutUs == 0U || timeoutUs > 1000000U) {
        timeoutUs = 1000000U;
    }

    rscId = rscOps->Read32(rscOps->Ctx, UKE_ARB_RSC_DRV_ID);
    if (((rscId >> 16U) & 0xFFU) < 3U) {
        return UKE_STATUS_HW_FAULT;
    }

    /* Strictly pick idle Active TCS 3 or 4 on drv-2. */
    for (;;) {
        uke_u32 st3 = rscOps->Read32(rscOps->Ctx, UKE_ARB_RSC_TCS_BASE + (3U * UKE_ARB_RSC_TCS_STRIDE) + UKE_ARB_RSC_TCS_STATUS);
        if ((st3 & UKE_ARB_RSC_IDLE_BIT) != 0U) {
            tcsIdx = 3U;
            break;
        }
        {
            uke_u32 st4 = rscOps->Read32(rscOps->Ctx, UKE_ARB_RSC_TCS_BASE + (4U * UKE_ARB_RSC_TCS_STRIDE) + UKE_ARB_RSC_TCS_STATUS);
            if ((st4 & UKE_ARB_RSC_IDLE_BIT) != 0U) {
                tcsIdx = 4U;
                break;
            }
        }
        if (elapsed >= timeoutUs) {
            return UKE_STATUS_BUSY;
        }
        ArbDelay(rscOps, 20U);
        elapsed += 20U;
    }

    tcsBase = UKE_ARB_RSC_TCS_BASE + (tcsIdx * UKE_ARB_RSC_TCS_STRIDE);
    waitOff = tcsBase + UKE_ARB_RSC_TCS_WAIT;
    ctrlOff = tcsBase + UKE_ARB_RSC_TCS_CTRL;
    statOff = tcsBase + UKE_ARB_RSC_TCS_STATUS;
    enOff   = tcsBase + UKE_ARB_RSC_TCS_CMD_EN;
    tcsBit  = (1U << tcsIdx);

    rscOps->Write32(rscOps->Ctx, enOff, 0U);
    err = PollMaskEq(rscOps, enOff, 0xFFFFFFFFU, 0U, timeoutUs);
    if (err != UKE_STATUS_OK) return err;

    rscOps->Write32(rscOps->Ctx, waitOff, 0U);
    err = PollMaskEq(rscOps, waitOff, 0xFFFFFFFFU, 0U, timeoutUs);
    if (err != UKE_STATUS_OK) return err;

    rscOps->Write32(rscOps->Ctx, UKE_ARB_RSC_IRQ_CLEAR, tcsBit);
    ArbBarrier(rscOps);

    for (c = 0U; c < count; ++c) {
        uke_u32 slotOff = tcsBase + (c * UKE_ARB_RSC_CMD_STRIDE);
        rscOps->Write32(rscOps->Ctx, slotOff + UKE_ARB_RSC_CMD_MSGID, UKE_ARB_RSC_MSGID_WR_RESP);
        rscOps->Write32(rscOps->Ctx, slotOff + UKE_ARB_RSC_CMD_ADDR, cmds[c].Addr);
        rscOps->Write32(rscOps->Ctx, slotOff + UKE_ARB_RSC_CMD_DATA, cmds[c].Data);
    }

    cmdMask = (1U << count) - 1U;
    rscOps->Write32(rscOps->Ctx, waitOff, cmdMask);
    rscOps->Write32(rscOps->Ctx, enOff, cmdMask);
    ArbBarrier(rscOps);

    /* Exact __tcs_set_trigger sequence */
    ctrl = rscOps->Read32(rscOps->Ctx, ctrlOff);
    ctrl &= ~UKE_ARB_RSC_AMC_TRIG;
    rscOps->Write32(rscOps->Ctx, ctrlOff, ctrl);
    err = PollMaskEq(rscOps, ctrlOff, UKE_ARB_RSC_AMC_TRIG, 0U, timeoutUs);
    if (err != UKE_STATUS_OK) return err;

    ctrl &= ~(UKE_ARB_RSC_AMC_EN | UKE_ARB_RSC_AMC_TRIG);
    rscOps->Write32(rscOps->Ctx, ctrlOff, ctrl);
    err = PollMaskEq(rscOps, ctrlOff, UKE_ARB_RSC_AMC_EN | UKE_ARB_RSC_AMC_TRIG, 0U, timeoutUs);
    if (err != UKE_STATUS_OK) return err;

    rscOps->Write32(rscOps->Ctx, ctrlOff, UKE_ARB_RSC_AMC_EN);
    err = PollMaskEq(rscOps, ctrlOff, UKE_ARB_RSC_AMC_EN | UKE_ARB_RSC_AMC_TRIG, UKE_ARB_RSC_AMC_EN, timeoutUs);
    if (err != UKE_STATUS_OK) return err;

    rscOps->Write32(rscOps->Ctx, ctrlOff, UKE_ARB_RSC_AMC_EN | UKE_ARB_RSC_AMC_TRIG);
    ArbBarrier(rscOps);

    elapsed = 0U;
    for (;;) {
        uke_u32 irqStat = rscOps->Read32(rscOps->Ctx, UKE_ARB_RSC_IRQ_STATUS);
        uke_u32 tcsStat = rscOps->Read32(rscOps->Ctx, statOff);
        if ((irqStat & tcsBit) != 0U) {
            break;
        }
        if (settled != 0U && (tcsStat & UKE_ARB_RSC_IDLE_BIT) != 0U) {
            break;
        }
        if (elapsed >= timeoutUs) {
            rscOps->Write32(rscOps->Ctx, enOff, 0U);
            rscOps->Write32(rscOps->Ctx, waitOff, 0U);
            rscOps->Write32(rscOps->Ctx, UKE_ARB_RSC_IRQ_CLEAR, tcsBit);
            return UKE_STATUS_TIMEOUT;
        }
        ArbDelay(rscOps, 25U);
        elapsed += 25U;
        settled = 1U;
    }

    rscOps->Write32(rscOps->Ctx, enOff, 0U);
    rscOps->Write32(rscOps->Ctx, waitOff, 0U);
    rscOps->Write32(rscOps->Ctx, UKE_ARB_RSC_IRQ_CLEAR, tcsBit);
    ArbBarrier(rscOps);
    return UKE_STATUS_OK;
}

UKE_STATUS UkeArbQmpSendJson(
    const UKE_ARB_MMIO_OPS *qmpOps,
    const UKE_ARB_MMIO_OPS *ipccOps,
    const char *jsonMsg,
    uke_u32 jsonLen,
    uke_u32 timeoutUs
)
{
    uke_u32 magic, mboxSize, mboxOff;
    uke_u8 padded[UKE_ARB_QMP_MSG_BYTES];
    uke_u32 i;
    UKE_STATUS err;

    if (qmpOps == NULL || ipccOps == NULL || jsonMsg == NULL ||
        jsonLen == 0U || jsonLen > UKE_ARB_QMP_MSG_BYTES) {
        return UKE_STATUS_INVALID_PARAM;
    }
    if (timeoutUs == 0U || timeoutUs > 1000000U) {
        timeoutUs = 1000000U;
    }

    magic = qmpOps->Read32(qmpOps->Ctx, 0x00U);
    if (magic != UKE_ARB_QMP_MAGIC) {
        return UKE_STATUS_HW_FAULT;
    }

    /*
     * Exact qcom_aoss.ko::qmp_open handshake (live-verified on SM7675 Pad 7):
     *   0x0C=UCORE_LINK, 0x10=MCORE_LINK, 0x14=UCORE_CH, 0x18=MCORE_CH,
     *   0x24=MCORE_LINK_ACK, 0x28=UCORE_LINK_ACK, 0x2C=MCORE_CH_ACK, 0x30=UCORE_CH_ACK.
     */
    {
        uke_u32 ucoreLink = qmpOps->Read32(qmpOps->Ctx, 0x0CU);
        if (qmpOps->Read32(qmpOps->Ctx, 0x10U) != ucoreLink ||
            qmpOps->Read32(qmpOps->Ctx, 0x24U) != UKE_ARB_QMP_CONNECTED ||
            qmpOps->Read32(qmpOps->Ctx, 0x28U) != UKE_ARB_QMP_CONNECTED) {
            qmpOps->Write32(qmpOps->Ctx, 0x10U, ucoreLink);
            qmpOps->Write32(qmpOps->Ctx, 0x24U, UKE_ARB_QMP_CONNECTED);
            ArbBarrier(qmpOps);
            ipccOps->Write32(ipccOps->Ctx, UKE_ARB_IPCC_SEND_ID, 0U);
            err = PollMaskEq(qmpOps, 0x28U, 0xFFFFFFFFU, UKE_ARB_QMP_CONNECTED, timeoutUs);
            if (err != UKE_STATUS_OK) return err;
        }
        if (qmpOps->Read32(qmpOps->Ctx, 0x2CU) != UKE_ARB_QMP_CONNECTED ||
            qmpOps->Read32(qmpOps->Ctx, 0x14U) != UKE_ARB_QMP_CONNECTED ||
            qmpOps->Read32(qmpOps->Ctx, 0x18U) != UKE_ARB_QMP_CONNECTED ||
            qmpOps->Read32(qmpOps->Ctx, 0x30U) != UKE_ARB_QMP_CONNECTED) {
            qmpOps->Write32(qmpOps->Ctx, 0x2CU, UKE_ARB_QMP_CONNECTED);
            ArbBarrier(qmpOps);
            ipccOps->Write32(ipccOps->Ctx, UKE_ARB_IPCC_SEND_ID, 0U);
            err = PollMaskEq(qmpOps, 0x14U, 0xFFFFFFFFU, UKE_ARB_QMP_CONNECTED, timeoutUs);
            if (err != UKE_STATUS_OK) return err;

            qmpOps->Write32(qmpOps->Ctx, 0x18U, UKE_ARB_QMP_CONNECTED);
            ArbBarrier(qmpOps);
            ipccOps->Write32(ipccOps->Ctx, UKE_ARB_IPCC_SEND_ID, 0U);
            err = PollMaskEq(qmpOps, 0x30U, 0xFFFFFFFFU, UKE_ARB_QMP_CONNECTED, timeoutUs);
            if (err != UKE_STATUS_OK) return err;
        }
    }

    mboxSize = qmpOps->Read32(qmpOps->Ctx, 0x34U);
    mboxOff  = qmpOps->Read32(qmpOps->Ctx, 0x38U);
    if (mboxSize < (UKE_ARB_QMP_MSG_BYTES + 4U) || mboxOff < 0x40U || (mboxOff + mboxSize) > UKE_ARB_QMP_SIZE) {
        return UKE_STATUS_HW_FAULT;
    }

    /* Wait for previous message length word to clear to 0 */
    err = PollMaskEq(qmpOps, mboxOff, 0xFFFFFFFFU, 0U, timeoutUs);
    if (err != UKE_STATUS_OK) {
        return UKE_STATUS_BUSY;
    }

    UkeBufZero(padded, sizeof(padded));
    UkeBufCopy(padded, jsonMsg, jsonLen);
    for (i = 0U; i < UKE_ARB_QMP_MSG_BYTES; i += 4U) {
        qmpOps->Write32(qmpOps->Ctx, mboxOff + 4U + i, UkeReadLe32(&padded[i]));
    }
    ArbBarrier(qmpOps);
    qmpOps->Write32(qmpOps->Ctx, mboxOff, UKE_ARB_QMP_MSG_BYTES);
    ArbBarrier(qmpOps);
    ipccOps->Write32(ipccOps->Ctx, UKE_ARB_IPCC_SEND_ID, 0U);

    return PollMaskEq(qmpOps, mboxOff, 0xFFFFFFFFU, 0U, timeoutUs);
}

UKE_STATUS UkeArbTcsr3AcquireHw(const UKE_ARB_MMIO_OPS *tcsrOps, uke_u32 timeoutUs)
{
    uke_u32 elapsed = 0U;
    if (tcsrOps == NULL || tcsrOps->Read32 == NULL || tcsrOps->Write32 == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    if (timeoutUs == 0U || timeoutUs > 50000U) {
        timeoutUs = 50000U;
    }
    for (;;) {
        tcsrOps->Write32(tcsrOps->Ctx, 0x00U, UKE_ARB_TCSR_HOST_APPS);
        ArbBarrier(tcsrOps);
        if (tcsrOps->Read32(tcsrOps->Ctx, 0x00U) == UKE_ARB_TCSR_HOST_APPS) {
            return UKE_STATUS_OK;
        }
        if (elapsed >= timeoutUs) {
            return UKE_STATUS_TIMEOUT;
        }
        ArbDelay(tcsrOps, 5U);
        elapsed += 5U;
    }
}

void UkeArbTcsr3ReleaseHw(const UKE_ARB_MMIO_OPS *tcsrOps)
{
    if (tcsrOps != NULL && tcsrOps->Write32 != NULL) {
        ArbBarrier(tcsrOps);
        tcsrOps->Write32(tcsrOps->Ctx, 0x00U, 0U);
        ArbBarrier(tcsrOps);
    }
}
