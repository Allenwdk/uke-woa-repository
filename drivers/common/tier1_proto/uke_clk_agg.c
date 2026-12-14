// SPDX-License-Identifier: MIT
#include "uke_clk_agg.h"
#include "../tier0_hdr/uke_buf.h"

UKE_STATUS UkeClkAggInit(UKE_CLK_AGG *agg, const UKE_CLK_HW_OPS *ops)
{
    uke_u32 r;
    if (agg == NULL || ops == NULL || ops->ReadReg == NULL || ops->WriteReg == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    UkeBufZero(agg, sizeof(*agg));
    agg->Ops = *ops;
    for (r = 0U; r < UKE_CLK_VOTE_REGS; ++r) {
        agg->BootMask[r] = agg->Ops.ReadReg(agg->Ops.Ctx, r);
    }
    return UKE_STATUS_OK;
}

static uke_u32 ComputeUnion(const UKE_CLK_AGG *agg, uke_u32 regIdx)
{
    uke_u32 u = 0U;
    uke_u32 c;
    for (c = 0U; c < UKE_CLK_MAX_CLIENTS; ++c) {
        u |= agg->ClientMask[regIdx][c];
    }
    return u;
}

static void ApplyDelta(UKE_CLK_AGG *agg, uke_u32 regIdx, uke_u32 oldUnion, uke_u32 newUnion)
{
    uke_u32 cur = agg->Ops.ReadReg(agg->Ops.Ctx, regIdx);
    /* Always enforce all active UnionMask bits in HW (covers S4 cold-boot reset where
     * oldUnion already contained the bit, or any external/boot register reset). */
    uke_u32 setBits = newUnion & (~cur);
    /* Never clear GCC vote bits that were already enabled by UEFI/boot before init. */
    uke_u32 clrBits = oldUnion & (~newUnion) & (~agg->BootMask[regIdx]);
    if (setBits != 0U || clrBits != 0U) {
        uke_u32 next = (cur | setBits) & (~clrBits);
        agg->Ops.WriteReg(agg->Ops.Ctx, regIdx, next);
    }
    agg->UnionMask[regIdx] = newUnion;
}

UKE_STATUS UkeClkAggVote(
    UKE_CLK_AGG *agg,
    uke_u32 clientId,
    uke_u32 regIdx,
    uke_u32 bitMask,
    uke_bool enable
)
{
    uke_u32 oldUnion;
    uke_u32 newUnion;

    if (agg == NULL || clientId >= UKE_CLK_MAX_CLIENTS || regIdx >= UKE_CLK_VOTE_REGS) {
        return UKE_STATUS_INVALID_PARAM;
    }
    if (bitMask == 0U) {
        return UKE_STATUS_OK;
    }

    oldUnion = agg->UnionMask[regIdx];
    if (enable != UKE_FALSE) {
        agg->ClientMask[regIdx][clientId] |= bitMask;
    } else {
        agg->ClientMask[regIdx][clientId] &= ~bitMask;
    }
    newUnion = ComputeUnion(agg, regIdx);
    ApplyDelta(agg, regIdx, oldUnion, newUnion);
    agg->VoteOps++;
    return UKE_STATUS_OK;
}

UKE_STATUS UkeClkAggUnregisterClient(UKE_CLK_AGG *agg, uke_u32 clientId)
{
    uke_u32 r;
    if (agg == NULL || clientId >= UKE_CLK_MAX_CLIENTS) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (r = 0U; r < UKE_CLK_VOTE_REGS; ++r) {
        if (agg->ClientMask[r][clientId] != 0U) {
            uke_u32 oldUnion = agg->UnionMask[r];
            uke_u32 newUnion;
            agg->ClientMask[r][clientId] = 0U;
            newUnion = ComputeUnion(agg, r);
            ApplyDelta(agg, r, oldUnion, newUnion);
        }
    }
    return UKE_STATUS_OK;
}

UKE_STATUS UkeClkAggReplay(UKE_CLK_AGG *agg)
{
    uke_u32 r;
    if (agg == NULL || agg->Ops.ReadReg == NULL || agg->Ops.WriteReg == NULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (r = 0U; r < UKE_CLK_VOTE_REGS; ++r) {
        if (agg->UnionMask[r] != 0U) {
            uke_u32 cur = agg->Ops.ReadReg(agg->Ops.Ctx, r);
            if ((agg->UnionMask[r] & (~cur)) != 0U) {
                agg->Ops.WriteReg(agg->Ops.Ctx, r, cur | agg->UnionMask[r]);
            }
        }
    }
    return UKE_STATUS_OK;
}
