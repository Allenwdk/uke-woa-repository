// SPDX-License-Identifier: MIT
#include "uke_adsp_recovery.h"

static void SetState(UKE_ADSP_RECOVERY_CTX *Rec, UKE_ADSP_RECOVERY_STATE Next)
{
    if (Rec->State != Next) {
        Rec->State = Next;
        Rec->TransitionCount++;
    }
}

void UkeAdspRecoveryInit(UKE_ADSP_RECOVERY_CTX *Rec)
{
    UINT8 *p;
    UINT32 i;
    if (Rec == 0) {
        return;
    }
    p = (UINT8 *)Rec;
    for (i = 0U; i < (UINT32)sizeof(*Rec); ++i) {
        p[i] = 0U;
    }
    Rec->State = UKE_ADSP_REC_HEALTHY;
    Rec->DspEpoch = 1U;
}

void UkeAdspRecoveryRefreshAbandoned(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
)
{
    UINT32 i, count = 0U;
    UINT64 oldest = 0ULL;
    UINT32 hasOldest = 0U;

    if (Rec == 0 || Slots == 0) {
        return;
    }
    for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        if (Slots[i].Ctx != 0ULL && Slots[i].Abandoned != 0U) {
            count++;
            if (!hasOldest || Slots[i].AbandonedAtMs < oldest) {
                oldest = Slots[i].AbandonedAtMs;
                hasOldest = 1U;
            }
        }
    }
    Rec->ActiveAbandoned = count;
    Rec->OldestAbandonedMs = (hasOldest && NowMs >= oldest) ? (NowMs - oldest) : 0ULL;
}

void UkeAdspRecoveryOnInvokeAbandoned(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
)
{
    if (Rec == 0) {
        return;
    }
    Rec->AbandonedTotal++;
    UkeAdspRecoveryRefreshAbandoned(Rec, Slots, NowMs);
    if (Rec->ActiveAbandoned >= UKE_FASTRPC_SLOT_COUNT) {
        SetState(Rec, UKE_ADSP_REC_TIER3_GLINK_RECOVER);
    } else if (Rec->State == UKE_ADSP_REC_HEALTHY) {
        SetState(Rec, UKE_ADSP_REC_TIER1_REQ_RECOVER);
    }
}

void UkeAdspRecoveryOnLateReplyReclaimed(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
)
{
    if (Rec == 0) {
        return;
    }
    Rec->LateReplyReclaims++;
    UkeAdspRecoveryRefreshAbandoned(Rec, Slots, NowMs);
    if (Rec->ActiveAbandoned == 0U && Rec->State == UKE_ADSP_REC_TIER1_REQ_RECOVER) {
        SetState(Rec, UKE_ADSP_REC_HEALTHY);
    }
}

void UkeAdspRecoveryOnSessionClosing(UKE_ADSP_RECOVERY_CTX *Rec)
{
    if (Rec == 0) {
        return;
    }
    Rec->SessionReleases++;
    if (Rec->State == UKE_ADSP_REC_HEALTHY || Rec->State == UKE_ADSP_REC_TIER1_REQ_RECOVER) {
        SetState(Rec, UKE_ADSP_REC_TIER2_SESS_RECOVER);
    }
}

void UkeAdspRecoveryOnSessionDrained(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
)
{
    if (Rec == 0) {
        return;
    }
    UkeAdspRecoveryRefreshAbandoned(Rec, Slots, NowMs);
    if (Rec->State == UKE_ADSP_REC_TIER2_SESS_RECOVER) {
        SetState(Rec, (Rec->ActiveAbandoned == 0U) ? UKE_ADSP_REC_HEALTHY : UKE_ADSP_REC_TIER1_REQ_RECOVER);
    }
}

void UkeAdspRecoveryOnGlinkDisconnect(UKE_ADSP_RECOVERY_CTX *Rec, UINT32 IsPdCrash)
{
    if (Rec == 0) {
        return;
    }
    if (IsPdCrash != 0U) {
        Rec->PdCrashCount++;
    }
    if (Rec->State != UKE_ADSP_REC_TIER4_SSR && Rec->State != UKE_ADSP_REC_DEGRADED_SAFE) {
        SetState(Rec, UKE_ADSP_REC_TIER3_GLINK_RECOVER);
    }
}

void UkeAdspRecoveryOnGlinkRestored(
    UKE_ADSP_RECOVERY_CTX *Rec,
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT64 NowMs
)
{
    if (Rec == 0) {
        return;
    }
    Rec->GlinkRecoveries++;
    UkeAdspRecoveryRefreshAbandoned(Rec, Slots, NowMs);
    if (Rec->State == UKE_ADSP_REC_TIER3_GLINK_RECOVER) {
        SetState(Rec, (Rec->ActiveAbandoned == 0U) ? UKE_ADSP_REC_HEALTHY : UKE_ADSP_REC_TIER1_REQ_RECOVER);
    }
}

void UkeAdspRecoveryBeginSsr(UKE_ADSP_RECOVERY_CTX *Rec)
{
    if (Rec == 0) {
        return;
    }
    Rec->SsrCount++;
    Rec->DmaIsolated = 0U;
    SetState(Rec, UKE_ADSP_REC_TIER4_SSR);
}

int UkeAdspRecoveryCompleteSsr(
    UKE_ADSP_RECOVERY_CTX *Rec,
    UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT32 DmaIsolated
)
{
    UINT32 i;
    if (Rec == 0 || Slots == 0) {
        return 0;
    }
    Rec->DmaIsolated = (DmaIsolated != 0U) ? 1U : 0U;
    if (DmaIsolated == 0U) {
        /* Zero DMA-UAF: cannot reclaim slots if DSP halt or SMMU S2CR=FAULT was NOT proven! */
        SetState(Rec, UKE_ADSP_REC_DEGRADED_SAFE);
        return 0;
    }
    for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        Slots[i].Ctx = 0ULL;
        Slots[i].Offset = 0U;
        Slots[i].Bytes = 0U;
        Slots[i].Retval = 0;
        Slots[i].Done = 0U;
        Slots[i].Abandoned = 0U;
        Slots[i].Epoch = 0U;
        Slots[i].ClientHandleId = 0U;
        Slots[i].AbandonedAtMs = 0ULL;
    }
    Rec->ActiveAbandoned = 0U;
    Rec->OldestAbandonedMs = 0ULL;
    Rec->DspEpoch++;
    if (Rec->DspEpoch == 0U) {
        Rec->DspEpoch = 1U;
    }
    SetState(Rec, UKE_ADSP_REC_HEALTHY);
    return 1;
}

int UkeAdspRecoveryAllowsNewIoctl(const UKE_ADSP_RECOVERY_CTX *Rec)
{
    if (Rec == 0) {
        return 0;
    }
    return (Rec->State == UKE_ADSP_REC_HEALTHY ||
            Rec->State == UKE_ADSP_REC_TIER1_REQ_RECOVER ||
            Rec->State == UKE_ADSP_REC_TIER2_SESS_RECOVER) ? 1 : 0;
}
