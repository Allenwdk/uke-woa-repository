// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 1 freestanding SM7675 GCC APCS Vote Aggregator (H8 / CLK-1).
 * Manages refcounted per-client vote bitmasks for:
 *   - Reg 0: GCC_APCS_CLOCK_BRANCH_ENA_VOTE_1 (0x00152008)
 *   - Reg 1: GCC_APCS_CLOCK_BRANCH_ENA_VOTE_2 (0x00152010)
 *   - Reg 2: GCC_APCS_GPLL_ENA_VOTE           (0x00152020)
 *
 * Preserves pre-existing UEFI/boot bits outside client-managed masks and never
 * clears a bit while any other registered client still votes for it.
 */

#include "../tier0_hdr/uke_types.h"
#include "../tier0_hdr/uke_status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_CLK_VOTE_REGS    3U
#define UKE_CLK_MAX_CLIENTS 16U

typedef struct _UKE_CLK_HW_OPS {
    void *Ctx;
    uke_u32 (*ReadReg)(void *ctx, uke_u32 regIdx);
    void    (*WriteReg)(void *ctx, uke_u32 regIdx, uke_u32 val);
} UKE_CLK_HW_OPS;

typedef struct _UKE_CLK_AGG {
    UKE_CLK_HW_OPS Ops;
    uke_u32        BootMask[UKE_CLK_VOTE_REGS];
    uke_u32        ClientMask[UKE_CLK_VOTE_REGS][UKE_CLK_MAX_CLIENTS];
    uke_u32        UnionMask[UKE_CLK_VOTE_REGS];
    uke_u32        VoteOps;
} UKE_CLK_AGG;

UKE_STATUS UkeClkAggInit(UKE_CLK_AGG *agg, const UKE_CLK_HW_OPS *ops);

UKE_STATUS UkeClkAggVote(
    UKE_CLK_AGG *agg,
    uke_u32 clientId,
    uke_u32 regIdx,
    uke_u32 bitMask,
    uke_bool enable
);

UKE_STATUS UkeClkAggUnregisterClient(UKE_CLK_AGG *agg, uke_u32 clientId);

/* Replay all active UnionMask votes to hardware (e.g., after S4 D3cold -> D0). */
UKE_STATUS UkeClkAggReplay(UKE_CLK_AGG *agg);

#ifdef __cplusplus
}
#endif
