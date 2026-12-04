// SPDX-License-Identifier: MIT
#pragma once

/*
 * Pure-C 4-Tier ADSP Recovery State Machine (uke_adsp_architecture_spec.md Sec 4).
 *
 * Enforces the mandatory Zero DMA-UAF Rule:
 *   - Timeout, cancel, or handle close NEVER frees in-flight DMA.
 *   - Quarantined slots/DMA can ONLY be reclaimed after:
 *       (a) Late DSP reply matches (Ctx + Epoch),
 *       (b) DSP confirms RMID_INIT_RELEASE for a client session, or
 *       (c) Tier 4 SSR isolates SMMU (S2CR=FAULT + TLBIALL + TLBSYNC) or halts DSP.
 *
 * 100% freestanding & host-testable.
 */

#include "uke_adsp_fastrpc.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum _UKE_ADSP_RECOVERY_STATE {
    UKE_ADSP_REC_HEALTHY            = 0,
    UKE_ADSP_REC_TIER1_REQ_RECOVER  = 1,
    UKE_ADSP_REC_TIER2_SESS_RECOVER = 2,
    UKE_ADSP_REC_TIER3_GLINK_RECOVER = 3,
    UKE_ADSP_REC_TIER4_SSR          = 4,
    UKE_ADSP_REC_DEGRADED_SAFE      = 5
} UKE_ADSP_RECOVERY_STATE;

typedef struct _UKE_ADSP_RECOVERY_CTX {
    UKE_ADSP_RECOVERY_STATE State;
    UINT32                  DspEpoch;
    UINT32                  TransitionCount;
    UINT32                  AbandonedTotal;
    UINT32                  LateReplyReclaims;
    UINT32                  SessionReleases;
    UINT32                  GlinkRecoveries;
    UINT32                  SsrCount;
    UINT32                  StaleEpochDrops;
    UINT32                  DuplicateReplies;
    UINT32                  UnmatchedReplies;
    UINT32                  PdCrashCount;
    UINT32                  ActiveAbandoned;
    UINT64                  OldestAbandonedMs;
    UINT32                  DmaIsolated;
} UKE_ADSP_RECOVERY_CTX;

void UkeAdspRecoveryInit(UKE_ADSP_RECOVERY_CTX *Rec);

void UkeAdspRecoveryRefreshAbandoned(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
);

/* Tier 1: Invoke timed out or cancelled while submitted; DMA stays quarantined. */
void UkeAdspRecoveryOnInvokeAbandoned(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
);

/* Late DSP reply arrived matching Ctx + Epoch -> safely reclaims abandoned slot. */
void UkeAdspRecoveryOnLateReplyReclaimed(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
);

/* Tier 2: Client handle closed; session release requested / confirmed. */
void UkeAdspRecoveryOnSessionClosing(UKE_ADSP_RECOVERY_CTX *Rec);
void UkeAdspRecoveryOnSessionDrained(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
);

/* Tier 3: GLINK channel disconnect or PD crash (0xABCDABCD). */
void UkeAdspRecoveryOnGlinkDisconnect(UKE_ADSP_RECOVERY_CTX *Rec, UINT32 IsPdCrash);
void UkeAdspRecoveryOnGlinkRestored(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
);

/* Tier 4: Coordinated SSR (ONLY reclaims quarantined slots once DmaIsolated != 0). */
void UkeAdspRecoveryBeginSsr(UKE_ADSP_RECOVERY_CTX *Rec);
int UkeAdspRecoveryCompleteSsr(
    UKE_ADSP_RECOVERY_CTX *Rec,
    UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT32 DmaIsolated
);

int UkeAdspRecoveryAllowsNewIoctl(const UKE_ADSP_RECOVERY_CTX *Rec);

#ifdef __cplusplus
}
#endif
