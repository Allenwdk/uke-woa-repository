// SPDX-License-Identifier: MIT
#include "uke_smmu_alloc.h"
#include "../tier0_hdr/uke_buf.h"

static void SmmuBarrier(const UKE_SMMU_ALLOC *alloc)
{
    if (alloc->Ops.Barrier != NULL) {
        alloc->Ops.Barrier(alloc->Ops.Ctx);
    }
}

static UKE_STATUS SmmuTlbiAndSync(UKE_SMMU_ALLOC *alloc, uke_u32 cbIdx)
{
    uke_u32 spin;
    alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_TLBIALL, 0U);
    SmmuBarrier(alloc);
    alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_TLBSYNC, 0U);
    SmmuBarrier(alloc);
    for (spin = 0U; spin < 1000U; ++spin) {
        if ((alloc->Ops.ReadCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_TLBSTATUS) & 1U) == 0U) {
            SmmuBarrier(alloc);
            return UKE_STATUS_OK;
        }
    }
    return UKE_STATUS_TIMEOUT;
}

static uke_u32 StreamMatch(uke_u16 sid, uke_u16 mask)
{
    return UKE_SMMU_SMR_VALID | ((uke_u32)(mask & 0x7FFFU) << 16) | (sid & 0x7FFFU);
}

/* A masked SID aliases another stream when all bits significant to both
 * match. Consult the software ledger even after S4 has cleared GR0. */
static uke_bool StreamQuarantined(const UKE_SMMU_ALLOC *alloc, uke_u32 smr)
{
    uke_u32 i;
    for (i = 0U; i < alloc->NumSmrs; ++i) {
        uke_u32 saved = alloc->QuarantinedSmr[i];
        if (saved != 0U && ((smr ^ saved) & ~((smr | saved) >> 16) & 0x7FFFU) == 0U) {
            return UKE_TRUE;
        }
    }
    return UKE_FALSE;
}

static void QuarantineStreams(UKE_SMMU_ALLOC *alloc, const UKE_SMMU_HANDLE_REC *h, uke_u64 bytes)
{
    uke_u32 i;
    if (alloc->CbQuarantined[h->CbIdx] == 0U) {
        alloc->CbQuarantined[h->CbIdx] = 1U;
        alloc->QuarantinedRegions++;
    }
    alloc->QuarantinedBytes += bytes;
    alloc->QuarantinedSmr[h->SmrIdx] = StreamMatch(h->Sid, h->SidMask);
    for (i = 0U; i < h->ExtraSmrCount; ++i) {
        alloc->QuarantinedSmr[h->ExtraSmrIdx[i]] = h->ExtraSmrVal[i];
    }
}

static uke_bool RangesOverlap(uke_u64 baseA, uke_u64 sizeA, uke_u64 baseB, uke_u64 sizeB)
{
    uke_u64 endA;
    uke_u64 endB;
    if (sizeA == 0U || sizeB == 0U) {
        return UKE_FALSE;
    }
    endA = (baseA + sizeA < baseA) ? 0xFFFFFFFFFFFFFFFFULL : (baseA + sizeA);
    endB = (baseB + sizeB < baseB) ? 0xFFFFFFFFFFFFFFFFULL : (baseB + sizeB);
    return (baseA < endB && baseB < endA) ? UKE_TRUE : UKE_FALSE;
}

static uke_bool CheckSevenInvariants(
    const UKE_SMMU_ALLOC *alloc,
    uke_u32 cbIdx,
    const UKE_SMMU_ALLOC_REQ *req
)
{
    uke_u32 i;
    uke_bool sawAny = UKE_FALSE;

    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        const UKE_SMMU_HANDLE_REC *h = &alloc->Handles[i];
        if (h->Active == 0U || h->CbIdx != cbIdx) {
            continue;
        }
        sawAny = UKE_TRUE;
        /* Invariant 1: Translation mode must match */
        if (h->TransMode != req->TransMode) {
            return UKE_FALSE;
        }
        /* Invariant 2: Stage-1 IOVA windows must be strictly disjoint */
        if (req->TransMode == UKE_SMMU_ALLOC_STAGE1_LPAE &&
            RangesOverlap(h->IovaBase, h->IovaSize, req->IovaBase, req->IovaSize)) {
            return UKE_FALSE;
        }
        /* Invariant 3: Security / CBAR attributes must match */
        if (h->CbarAttr != req->CbarAttr) {
            return UKE_FALSE;
        }
        /* Invariant 4: Exact (SID, MASK) stream-match equivalence */
        if (h->Sid != req->Sid || h->SidMask != req->SidMask) {
            return UKE_FALSE;
        }
        /* Invariant 5: Cache coherency (MAIR) must match */
        if (h->MairAttr != req->MairAttr) {
            return UKE_FALSE;
        }
        /* Invariant 6: TLB invalidation domain must match */
        if (h->TlbDomain != req->TlbDomain) {
            return UKE_FALSE;
        }
        /* Invariant 7: Distinct or tracked owner handle slot checked by caller */
    }
    return sawAny;
}

UKE_STATUS UkeSmmuAllocInit(UKE_SMMU_ALLOC *alloc, const UKE_SMMU_HW_OPS *ops, uke_u32 displayCbIdx)
{
    uke_u32 idr0;
    uke_u32 idr1;

    if (alloc == NULL || ops == NULL ||
        ops->ReadGr0 == NULL || ops->WriteGr0 == NULL ||
        ops->ReadGr1 == NULL || ops->WriteGr1 == NULL ||
        ops->ReadCb == NULL || ops->WriteCb == NULL || ops->MapCb == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }

    UkeBufZero(alloc, sizeof(*alloc));
    alloc->Ops = *ops;
    alloc->DisplayHandoffCb = displayCbIdx;
    alloc->NextHandleId = 1U;

    idr0 = ops->ReadGr0(ops->Ctx, UKE_SMMU_GR0_IDR0);
    idr1 = ops->ReadGr0(ops->Ctx, UKE_SMMU_GR0_IDR1);

    alloc->NumSmrs = idr0 & 0xFFU;
    alloc->NumCbs = idr1 & 0xFFU;
    if (alloc->NumSmrs == 0U || alloc->NumSmrs > UKE_SMMU_MAX_SMRS) {
        alloc->NumSmrs = UKE_SMMU_MAX_SMRS;
    }
    if (alloc->NumCbs == 0U || alloc->NumCbs > UKE_SMMU_MAX_CBS) {
        alloc->NumCbs = UKE_SMMU_MAX_CBS;
    }

    /* Protect Display handoff CB unconditionally.
     * Other active UEFI/external/S1-OFF CBs are protected dynamically via live
     * GR0.SMR/S2CR inspection in IsCbPhysicallyBusy (without probing CB.SCTLR,
     * which faults on TZ/HYP-restricted context banks on SM7675). */
    if (displayCbIdx < alloc->NumCbs) {
        alloc->CbReservedHw[displayCbIdx] = 1U;
    }

    return UKE_STATUS_OK;
}

static uke_bool IsCbPhysicallyBusy(const UKE_SMMU_ALLOC *alloc, uke_u32 cbIdx)
{
    uke_u32 i;
    if (cbIdx >= alloc->NumCbs) {
        return UKE_TRUE;
    }
    if (alloc->CbReservedHw[cbIdx] != 0U ||
        alloc->CbExternalOwned[cbIdx] != 0U ||
        alloc->CbQuarantined[cbIdx] != 0U ||
        alloc->CbRefCount[cbIdx] != 0U) {
        return UKE_TRUE;
    }
    /* Dynamically check live GR0 SMR/S2CR so no active UEFI/external S1-OFF CB can be stolen.
     * NEVER read CB[cb].SCTLR here: untouched TZ/HYP CBs trigger ARM64 SError (WHEA 0x124)! */
    for (i = 0U; i < alloc->NumSmrs; ++i) {
        uke_u32 smr = alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(i));
        if ((smr & UKE_SMMU_SMR_VALID) != 0U) {
            uke_u32 s2cr = alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(i));
            if ((s2cr & UKE_SMMU_S2CR_TYPE_MASK) == UKE_SMMU_S2CR_TYPE_TRANS &&
                (s2cr & UKE_SMMU_S2CR_CBNDX_MASK) == cbIdx) {
                return UKE_TRUE;
            }
        }
    }
    return UKE_FALSE;
}

static uke_u32 PickFreeCb(const UKE_SMMU_ALLOC *alloc, uke_u8 preferHint)
{
    uke_u32 cb;

    if (preferHint != 0xFFU && (uke_u32)preferHint < alloc->NumCbs) {
        if (!IsCbPhysicallyBusy(alloc, (uke_u32)preferHint)) {
            return (uke_u32)preferHint;
        }
    }

    /* Pass 1: prefer untouched CB (CBAR == 0 && !busy). */
    for (cb = 0U; cb < alloc->NumCbs; ++cb) {
        if (cb == alloc->DisplayHandoffCb) {
            continue;
        }
        if (!IsCbPhysicallyBusy(alloc, cb) &&
            alloc->Ops.ReadGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBAR(cb)) == 0U) {
            return cb;
        }
    }

    /* Pass 2 (EL2 CB reclamation): reclaim unused non-display CB even if EL2 left sticky CBAR != 0. */
    for (cb = 0U; cb < alloc->NumCbs; ++cb) {
        if (cb == alloc->DisplayHandoffCb) {
            continue;
        }
        if (!IsCbPhysicallyBusy(alloc, cb)) {
            return cb;
        }
    }

    return UKE_SMMU_INVALID_IDX;
}

static uke_u32 PickFreeSmr(const UKE_SMMU_ALLOC *alloc)
{
    uke_u32 s;
    for (s = 0U; s < alloc->NumSmrs; ++s) {
        if (alloc->SmrRefCount[s] != 0U || alloc->QuarantinedSmr[s] != 0U) {
            continue;
        }
        if ((alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(s)) & UKE_SMMU_SMR_VALID) == 0U) {
            return s;
        }
    }
    return UKE_SMMU_INVALID_IDX;
}

UKE_STATUS UkeSmmuAcquire(
    UKE_SMMU_ALLOC *alloc,
    const UKE_SMMU_ALLOC_REQ *req,
    uke_u32 *outHandleId,
    uke_u32 *outSmrIdx,
    uke_u32 *outCbIdx,
    uke_u8  *outShared
)
{
    uke_u32 slot = UKE_SMMU_INVALID_IDX;
    uke_u32 i;
    uke_u32 smrIdx = UKE_SMMU_INVALID_IDX;
    uke_u32 cbIdx = UKE_SMMU_INVALID_IDX;
    uke_u8 shared = 0U;
    uke_u8 externalOwned = 0U;
    uke_u32 smrVal;

    if (alloc == NULL || req == NULL || outHandleId == NULL ||
        outSmrIdx == NULL || outCbIdx == NULL || outShared == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }

    smrVal = StreamMatch(req->Sid, req->SidMask);
    if (StreamQuarantined(alloc, smrVal)) {
        return UKE_STATUS_QUARANTINED;
    }

    /* Reserve a free handle slot first. */
    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        if (alloc->Handles[i].Active == 0U) {
            slot = i;
            break;
        }
    }
    if (slot == UKE_SMMU_INVALID_IDX) {
        return UKE_STATUS_NO_RESOURCES;
    }

    /* Check if an existing managed handle matches this exact (Sid, SidMask). */
    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        const UKE_SMMU_HANDLE_REC *h = &alloc->Handles[i];
        if (h->Active == 0U) {
            continue;
        }
        /* A driver-added secondary match is never a firmware route. */
        for (uke_u32 k = 0U; k < h->ExtraSmrCount; ++k) {
            if (h->ExtraSmrVal[k] == smrVal) return UKE_STATUS_BUSY;
        }
        if (h->Sid == req->Sid && h->SidMask == req->SidMask) {
            if (req->AllowShare == 0U || alloc->CbQuarantined[h->CbIdx] != 0U) {
                return UKE_STATUS_INCOMPATIBLE;
            }
            if (!CheckSevenInvariants(alloc, h->CbIdx, req)) {
                return UKE_STATUS_INCOMPATIBLE;
            }
            smrIdx = h->SmrIdx;
            cbIdx = h->CbIdx;
            shared = 1U;
            externalOwned = (h->ExternalOwned != 0U || alloc->CbExternalOwned[cbIdx] != 0U) ? 1U : 0U;
            break;
        }
    }

    /* Optionally adopt a pre-existing UEFI SMR/CB matching exact (Sid, SidMask) without disturbing HW. */
    if (shared == 0U && req->AllowReuseExisting != 0U) {
        for (i = 0U; i < alloc->NumSmrs; ++i) {
            uke_u32 curSmr = alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(i));
            if (curSmr == smrVal) {
                uke_u32 curS2cr = alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(i));
                uke_u32 curCb = curS2cr & UKE_SMMU_S2CR_CBNDX_MASK;
                if (alloc->QuarantinedSmr[i] != 0U ||
                    (curCb < alloc->NumCbs && alloc->CbQuarantined[curCb] != 0U)) {
                    return UKE_STATUS_QUARANTINED;
                }
                if ((curS2cr & UKE_SMMU_S2CR_TYPE_MASK) == UKE_SMMU_S2CR_TYPE_TRANS &&
                    curCb < alloc->NumCbs && alloc->CbReservedHw[curCb] == 0U) {
                    smrIdx = i;
                    cbIdx = curCb;
                    shared = 1U;
                    externalOwned = 1U;
                    alloc->CbExternalOwned[curCb] = 1U;
                    break;
                }
                return UKE_STATUS_BUSY;
            }
        }
    }

    if (shared == 0U) {
        cbIdx = PickFreeCb(alloc, req->PreferCbHint);
        if (cbIdx == UKE_SMMU_INVALID_IDX) {
            return UKE_STATUS_NO_RESOURCES;
        }
        smrIdx = PickFreeSmr(alloc);
        if (smrIdx == UKE_SMMU_INVALID_IDX) {
            return UKE_STATUS_NO_RESOURCES;
        }

        /* Claiming the bank is irreversible until teardown. Require its
         * mapping before publishing any route, including stage-1 clients. */
        {
            UKE_STATUS st = alloc->Ops.MapCb(alloc->Ops.Ctx, cbIdx);
            if (st != UKE_STATUS_OK) return st;
        }

        /* Program CBA2R before CBAR (claims CB for NS-EL1 under hyp.img), then clear
         * SCTLR/FSR for S1-OFF bypass, then S2CR BEFORE SMR (H3). */
        alloc->Ops.WriteGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBA2R(cbIdx), 1U); /* VA64 */
        alloc->Ops.WriteGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBAR(cbIdx), req->CbarAttr);
        SmmuBarrier(alloc);

        if (req->TransMode == UKE_SMMU_ALLOC_BYPASS_S1_OFF) {
            alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_SCTLR, 0U);
            alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_FSR, 0xFFFFFFFFU);
            SmmuBarrier(alloc);
        }

        alloc->Ops.WriteGr0(
            alloc->Ops.Ctx,
            UKE_SMMU_GR0_S2CR(smrIdx),
            UKE_SMMU_S2CR_TYPE_TRANS | (cbIdx & UKE_SMMU_S2CR_CBNDX_MASK)
        );
        SmmuBarrier(alloc);

        alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(smrIdx), smrVal);
        SmmuBarrier(alloc);
    }

    alloc->CbRefCount[cbIdx]++;
    alloc->SmrRefCount[smrIdx]++;
    alloc->ActiveHandleCount++;

    alloc->Handles[slot].Active = 1U;
    alloc->Handles[slot].Shared = shared;
    alloc->Handles[slot].ExternalOwned = externalOwned;
    alloc->Handles[slot].ExtraSmrCount = 0U;
    alloc->Handles[slot].Sid = req->Sid;
    alloc->Handles[slot].SidMask = req->SidMask;
    alloc->Handles[slot].HandleId = alloc->NextHandleId++;
    if (alloc->NextHandleId == 0U) {
        alloc->NextHandleId = 1U;
    }
    alloc->Handles[slot].ClientId = req->ClientId;
    alloc->Handles[slot].SmrIdx = smrIdx;
    alloc->Handles[slot].CbIdx = cbIdx;
    alloc->Handles[slot].TransMode = req->TransMode;
    alloc->Handles[slot].IovaBase = req->IovaBase;
    alloc->Handles[slot].IovaSize = req->IovaSize;
    alloc->Handles[slot].CbarAttr = req->CbarAttr;
    alloc->Handles[slot].MairAttr = req->MairAttr;
    alloc->Handles[slot].TlbDomain = req->TlbDomain;

    *outHandleId = alloc->Handles[slot].HandleId;
    *outSmrIdx = smrIdx;
    *outCbIdx = cbIdx;
    *outShared = shared;
    return UKE_STATUS_OK;
}

UKE_STATUS UkeSmmuBindExtraSid(
    UKE_SMMU_ALLOC *alloc,
    uke_u32 clientId,
    uke_u32 primaryHandleId,
    uke_u16 extraSid,
    uke_u16 extraSidMask,
    uke_u32 *outExtraSmrIdx
)
{
    uke_u32 i;
    UKE_SMMU_HANDLE_REC *h = NULL;
    uke_u32 smrIdx;
    uke_u32 smrVal;

    if (alloc == NULL || primaryHandleId == 0U || outExtraSmrIdx == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        if (alloc->Handles[i].Active != 0U &&
            alloc->Handles[i].HandleId == primaryHandleId &&
            alloc->Handles[i].ClientId == clientId) {
            h = &alloc->Handles[i];
            break;
        }
    }
    if (h == NULL) {
        return UKE_STATUS_NOT_FOUND;
    }
    smrVal = StreamMatch(extraSid, extraSidMask);
    if (alloc->CbQuarantined[h->CbIdx] != 0U || StreamQuarantined(alloc, smrVal)) {
        return UKE_STATUS_QUARANTINED;
    }
    if (smrVal == StreamMatch(h->Sid, h->SidMask)) {
        *outExtraSmrIdx = h->SmrIdx;
        return UKE_STATUS_OK;
    }
    for (i = 0U; i < h->ExtraSmrCount; ++i) {
        if (h->ExtraSmrVal[i] == smrVal) {
            *outExtraSmrIdx = h->ExtraSmrIdx[i];
            return UKE_STATUS_OK;
        }
    }
    if (h->ExtraSmrCount >= 4U) {
        return UKE_STATUS_NO_RESOURCES;
    }

    /* Reuse exact matching SMR only if already targeting this CB and not HW-reserved */
    smrIdx = UKE_SMMU_INVALID_IDX;
    for (i = 0U; i < alloc->NumSmrs; ++i) {
        if (alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(i)) == smrVal) {
            uke_u32 curS2cr = alloc->Ops.ReadGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(i));
            uke_u32 curCb = curS2cr & UKE_SMMU_S2CR_CBNDX_MASK;
            if (alloc->QuarantinedSmr[i] != 0U) {
                return UKE_STATUS_QUARANTINED;
            }
            if (alloc->SmrRefCount[i] == 0U ||
                (curS2cr & UKE_SMMU_S2CR_TYPE_MASK) != UKE_SMMU_S2CR_TYPE_TRANS ||
                curCb != h->CbIdx || alloc->CbReservedHw[curCb] != 0U) {
                return UKE_STATUS_BUSY;
            }
            smrIdx = i;
            break;
        }
    }
    if (smrIdx == UKE_SMMU_INVALID_IDX) {
        smrIdx = PickFreeSmr(alloc);
        if (smrIdx == UKE_SMMU_INVALID_IDX) {
            return UKE_STATUS_NO_RESOURCES;
        }
    }

    /* S2CR BEFORE SMR (mandatory H3 ordering) */
    alloc->Ops.WriteGr0(
        alloc->Ops.Ctx,
        UKE_SMMU_GR0_S2CR(smrIdx),
        UKE_SMMU_S2CR_TYPE_TRANS | (h->CbIdx & UKE_SMMU_S2CR_CBNDX_MASK)
    );
    SmmuBarrier(alloc);
    alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(smrIdx), smrVal);
    SmmuBarrier(alloc);

    alloc->SmrRefCount[smrIdx]++;
    h->ExtraSmrVal[h->ExtraSmrCount] = smrVal;
    h->ExtraSmrIdx[h->ExtraSmrCount++] = smrIdx;
    *outExtraSmrIdx = smrIdx;
    return UKE_STATUS_OK;
}

UKE_STATUS UkeSmmuRelease(
    UKE_SMMU_ALLOC *alloc,
    uke_u32 clientId,
    uke_u32 handleId,
    uke_bool dmaConfirmedStopped,
    uke_u64 quarantinedBytesIfUnstopped
)
{
    uke_u32 i;
    UKE_SMMU_HANDLE_REC *h = NULL;
    uke_u32 smrIdx;
    uke_u32 cbIdx;

    if (alloc == NULL || handleId == 0U) {
        return UKE_STATUS_INVALID_PARAM;
    }

    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        if (alloc->Handles[i].Active != 0U &&
            alloc->Handles[i].HandleId == handleId &&
            alloc->Handles[i].ClientId == clientId) {
            h = &alloc->Handles[i];
            break;
        }
    }
    if (h == NULL) {
        return UKE_STATUS_NOT_FOUND;
    }

    smrIdx = h->SmrIdx;
    cbIdx = h->CbIdx;
    h->Active = 0U;
    if (alloc->ActiveHandleCount > 0U) {
        alloc->ActiveHandleCount--;
    }
    if (alloc->SmrRefCount[smrIdx] > 0U) {
        alloc->SmrRefCount[smrIdx]--;
    }
    if (alloc->CbRefCount[cbIdx] > 0U) {
        alloc->CbRefCount[cbIdx]--;
    }

    if (!dmaConfirmedStopped) {
        QuarantineStreams(alloc, h, quarantinedBytesIfUnstopped);
    }

    /* Drop only the exiting handle's extra mappings. A quarantined match
     * stays reserved and points to FAULT once its last reference leaves. */
    for (i = 0U; i < h->ExtraSmrCount; ++i) {
        uke_u32 es = h->ExtraSmrIdx[i];
        if (--alloc->SmrRefCount[es] == 0U) {
            alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(es), UKE_SMMU_S2CR_TYPE_FAULT);
            SmmuBarrier(alloc);
            if (alloc->QuarantinedSmr[es] == 0U) {
                alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(es), 0U);
                SmmuBarrier(alloc);
            }
        }
    }

    /* Never change the primary route or touch CB registers owned by
     * firmware. Its unconfirmed stop still reserves the stream in software. */
    if (h->ExternalOwned != 0U || alloc->CbExternalOwned[cbIdx] != 0U ||
        alloc->CbRefCount[cbIdx] != 0U) {
        return dmaConfirmedStopped ? UKE_STATUS_OK : UKE_STATUS_QUARANTINED;
    }

    if (alloc->CbQuarantined[cbIdx] != 0U) {
        UKE_STATUS st;
        alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(smrIdx), UKE_SMMU_S2CR_TYPE_FAULT);
        SmmuBarrier(alloc);
        st = SmmuTlbiAndSync(alloc, cbIdx);
        if (st != UKE_STATUS_OK) return st;
        return dmaConfirmedStopped ? UKE_STATUS_OK : UKE_STATUS_QUARANTINED;
    }

    /* Reclaim the bank only after hardware acknowledges the invalidation. */
    alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_SCTLR, 0U);
    SmmuBarrier(alloc);
    {
        UKE_STATUS st = SmmuTlbiAndSync(alloc, cbIdx);
        alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_S2CR(smrIdx), UKE_SMMU_S2CR_TYPE_FAULT);
        SmmuBarrier(alloc);
        if (st != UKE_STATUS_OK) {
            QuarantineStreams(alloc, h, 0ULL);
            return st;
        }
    }
    alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(smrIdx), 0U);
    SmmuBarrier(alloc);
    alloc->Ops.WriteGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBA2R(cbIdx), 0U);
    SmmuBarrier(alloc);
    return UKE_STATUS_OK;
}

UKE_STATUS UkeSmmuTlbiSync(UKE_SMMU_ALLOC *alloc, uke_u32 clientId, uke_u32 handleId)
{
    uke_u32 i;
    if (alloc == NULL || handleId == 0U) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        if (alloc->Handles[i].Active != 0U &&
            alloc->Handles[i].HandleId == handleId &&
            alloc->Handles[i].ClientId == clientId) {
            if (alloc->Handles[i].ExternalOwned != 0U) return UKE_STATUS_ACCESS_DENIED;
            return SmmuTlbiAndSync(alloc, alloc->Handles[i].CbIdx);
        }
    }
    return UKE_STATUS_NOT_FOUND;
}

UKE_STATUS UkeSmmuReleaseClient(
    UKE_SMMU_ALLOC *alloc,
    uke_u32 clientId,
    uke_bool dmaConfirmedStopped
)
{
    uke_u32 i;
    UKE_STATUS finalStatus = UKE_STATUS_OK;
    if (alloc == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        if (alloc->Handles[i].Active != 0U && alloc->Handles[i].ClientId == clientId) {
            UKE_STATUS st = UkeSmmuRelease(
                alloc,
                clientId,
                alloc->Handles[i].HandleId,
                dmaConfirmedStopped,
                alloc->Handles[i].IovaSize
            );
            if (st != UKE_STATUS_OK && finalStatus == UKE_STATUS_OK) {
                finalStatus = st;
            }
        }
    }
    return finalStatus;
}

UKE_STATUS UkeSmmuReplay(UKE_SMMU_ALLOC *alloc)
{
    uke_u8 cbReplayed[UKE_SMMU_MAX_CBS];
    uke_u32 i;
    uke_u32 k;

    if (alloc == NULL || alloc->Ops.WriteGr0 == NULL ||
        alloc->Ops.WriteGr1 == NULL || alloc->Ops.WriteCb == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }

    UkeBufZero(cbReplayed, sizeof(cbReplayed));

    for (i = 0U; i < UKE_SMMU_MAX_HANDLES; ++i) {
        const UKE_SMMU_HANDLE_REC *h = &alloc->Handles[i];
        uke_u32 cbIdx;
        uke_u32 smrIdx;
        uke_u32 smrVal;

        if (h->Active == 0U) {
            continue;
        }
        cbIdx = h->CbIdx;
        smrIdx = h->SmrIdx;
        if (cbIdx >= alloc->NumCbs || smrIdx >= alloc->NumSmrs ||
            alloc->CbQuarantined[cbIdx] != 0U) {
            continue;
        }

        if (h->ExternalOwned == 0U && alloc->CbExternalOwned[cbIdx] == 0U) {
            if (cbReplayed[cbIdx] == 0U) {
                /* Claim CB for NS-EL1 under hyp.img: CBA2R before CBAR. */
                alloc->Ops.WriteGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBA2R(cbIdx), 1U);
                alloc->Ops.WriteGr1(alloc->Ops.Ctx, UKE_SMMU_GR1_CBAR(cbIdx), h->CbarAttr);
                SmmuBarrier(alloc);
                if (h->TransMode == UKE_SMMU_ALLOC_BYPASS_S1_OFF) {
                    alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_SCTLR, 0U);
                    alloc->Ops.WriteCb(alloc->Ops.Ctx, cbIdx, UKE_SMMU_CB_FSR, 0xFFFFFFFFU);
                    SmmuBarrier(alloc);
                }
                cbReplayed[cbIdx] = 1U;
            }

            /* S2CR BEFORE SMR (mandatory H3 ordering). */
            alloc->Ops.WriteGr0(
                alloc->Ops.Ctx,
                UKE_SMMU_GR0_S2CR(smrIdx),
                UKE_SMMU_S2CR_TYPE_TRANS | (cbIdx & UKE_SMMU_S2CR_CBNDX_MASK)
            );
            SmmuBarrier(alloc);

            smrVal = StreamMatch(h->Sid, h->SidMask);
            alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(smrIdx), smrVal);
            SmmuBarrier(alloc);
        }

        for (k = 0U; k < h->ExtraSmrCount && k < 4U; ++k) {
            uke_u32 es = h->ExtraSmrIdx[k];
            if (es < alloc->NumSmrs && h->ExtraSmrVal[k] != 0U) {
                alloc->Ops.WriteGr0(
                    alloc->Ops.Ctx,
                    UKE_SMMU_GR0_S2CR(es),
                    UKE_SMMU_S2CR_TYPE_TRANS | (cbIdx & UKE_SMMU_S2CR_CBNDX_MASK)
                );
                SmmuBarrier(alloc);
                alloc->Ops.WriteGr0(alloc->Ops.Ctx, UKE_SMMU_GR0_SMR(es), h->ExtraSmrVal[k]);
                SmmuBarrier(alloc);
            }
        }
    }

    return UKE_STATUS_OK;
}
