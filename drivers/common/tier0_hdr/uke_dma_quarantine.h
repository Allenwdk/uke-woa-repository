// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 freestanding DMA Quarantine Ledger (ADR-005).
 *
 * Mandatory Quarantine Rule:
 *   On any DMA stop timeout, request cancel, or abnormal unload where hardware
 *   quiesce / SMMU S2CR=FAULT isolation cannot be proven, DMA buffers MUST
 *   remain allocated & quarantined rather than freed (Zero DMA-UAF).
 *
 * Caller provides external synchronization (spinlock or mutex).
 * Zero OS / WDK / CRT dependencies -- 100% host-testable.
 */

#include "uke_types.h"
#include "uke_status.h"

#define UKE_DMA_QUARANTINE_MAX_ENTRIES   32U
#define UKE_DMA_QUARANTINE_DEFAULT_CAP   (16U * 1024U * 1024U) /* 16 MiB */

typedef enum _UKE_DMA_QUARANTINE_REASON {
    UKE_DMA_Q_REASON_NONE             = 0,
    UKE_DMA_Q_REASON_STOP_TIMEOUT     = 1,
    UKE_DMA_Q_REASON_CANCEL_INFLIGHT  = 2,
    UKE_DMA_Q_REASON_SURPRISE_REMOVE  = 3,
    UKE_DMA_Q_REASON_SMMU_FAULT       = 4,
    UKE_DMA_Q_REASON_ABNORMAL_UNLOAD  = 5
} UKE_DMA_QUARANTINE_REASON;

typedef struct _UKE_DMA_QUARANTINE_ENTRY {
    uke_u64  VirtAddr;
    uke_u64  PhysAddr;
    uke_u64  SizeBytes;
    uke_u64  QuarantinedAtMs;
    uke_u32  Reason;
    uke_u32  Tag;
    uke_bool InUse;
} UKE_DMA_QUARANTINE_ENTRY;

typedef struct _UKE_DMA_QUARANTINE_LEDGER {
    UKE_DMA_QUARANTINE_ENTRY Entries[UKE_DMA_QUARANTINE_MAX_ENTRIES];
    uke_u32                  QuarantinedRegions;
    uke_u32                  TotalEvents;
    uke_u32                  ReclaimedRegions;
    uke_u32                  OverflowDrops;
    uke_u64                  QuarantinedBytes;
    uke_u64                  CapBytes;
    uke_bool                 Degraded;
} UKE_DMA_QUARANTINE_LEDGER;

static inline void UkeDmaQuarantineInit(
    UKE_DMA_QUARANTINE_LEDGER *Ledger,
    uke_u64 CapBytes
)
{
    uke_u32 i;
    if (Ledger == (UKE_DMA_QUARANTINE_LEDGER *)0) {
        return;
    }
    for (i = 0U; i < UKE_DMA_QUARANTINE_MAX_ENTRIES; ++i) {
        Ledger->Entries[i].VirtAddr = 0ULL;
        Ledger->Entries[i].PhysAddr = 0ULL;
        Ledger->Entries[i].SizeBytes = 0ULL;
        Ledger->Entries[i].QuarantinedAtMs = 0ULL;
        Ledger->Entries[i].Reason = 0U;
        Ledger->Entries[i].Tag = 0U;
        Ledger->Entries[i].InUse = UKE_FALSE;
    }
    Ledger->QuarantinedRegions = 0U;
    Ledger->TotalEvents = 0U;
    Ledger->ReclaimedRegions = 0U;
    Ledger->OverflowDrops = 0U;
    Ledger->QuarantinedBytes = 0ULL;
    Ledger->CapBytes = (CapBytes != 0ULL) ? CapBytes : (uke_u64)UKE_DMA_QUARANTINE_DEFAULT_CAP;
    Ledger->Degraded = UKE_FALSE;
}

static inline UKE_STATUS UkeDmaQuarantineAdd(
    UKE_DMA_QUARANTINE_LEDGER *Ledger,
    uke_u64 VirtAddr,
    uke_u64 PhysAddr,
    uke_u64 SizeBytes,
    uke_u64 NowMs,
    UKE_DMA_QUARANTINE_REASON Reason,
    uke_u32 Tag
)
{
    uke_u32 i;
    if (Ledger == (UKE_DMA_QUARANTINE_LEDGER *)0 || SizeBytes == 0ULL) {
        return UKE_STATUS_INVALID_PARAM;
    }
    for (i = 0U; i < UKE_DMA_QUARANTINE_MAX_ENTRIES; ++i) {
        if (!Ledger->Entries[i].InUse) {
            Ledger->Entries[i].VirtAddr = VirtAddr;
            Ledger->Entries[i].PhysAddr = PhysAddr;
            Ledger->Entries[i].SizeBytes = SizeBytes;
            Ledger->Entries[i].QuarantinedAtMs = NowMs;
            Ledger->Entries[i].Reason = (uke_u32)Reason;
            Ledger->Entries[i].Tag = Tag;
            Ledger->Entries[i].InUse = UKE_TRUE;
            Ledger->QuarantinedRegions++;
            Ledger->TotalEvents++;
            Ledger->QuarantinedBytes += SizeBytes;
            if (Ledger->QuarantinedBytes >= Ledger->CapBytes ||
                Ledger->QuarantinedRegions >= UKE_DMA_QUARANTINE_MAX_ENTRIES) {
                Ledger->Degraded = UKE_TRUE;
            }
            return UKE_STATUS_QUARANTINED;
        }
    }
    Ledger->OverflowDrops++;
    Ledger->Degraded = UKE_TRUE;
    return UKE_STATUS_NO_RESOURCES;
}

static inline uke_u64 UkeDmaQuarantineOldestAgeMs(
    const UKE_DMA_QUARANTINE_LEDGER *Ledger,
    uke_u64 NowMs
)
{
    uke_u32 i;
    uke_u64 oldest = 0ULL;
    uke_bool found = UKE_FALSE;

    if (Ledger == (const UKE_DMA_QUARANTINE_LEDGER *)0 || Ledger->QuarantinedRegions == 0U) {
        return 0ULL;
    }
    for (i = 0U; i < UKE_DMA_QUARANTINE_MAX_ENTRIES; ++i) {
        if (Ledger->Entries[i].InUse) {
            if (!found || Ledger->Entries[i].QuarantinedAtMs < oldest) {
                oldest = Ledger->Entries[i].QuarantinedAtMs;
                found = UKE_TRUE;
            }
        }
    }
    if (!found || NowMs < oldest) {
        return 0ULL;
    }
    return NowMs - oldest;
}

typedef void (*PFN_UKE_DMA_QUARANTINE_RELEASE)(
    uke_u64 VirtAddr,
    uke_u64 PhysAddr,
    uke_u64 SizeBytes,
    uke_u32 Tag,
    void *Context
);

/*
 * Reclaim all quarantined regions ONLY AFTER hardware reset, SMMU S2CR=FAULT +
 * TLBIALL + TLBSYNC, or remote subsystem stop confirmation has completed.
 */
static inline uke_u32 UkeDmaQuarantineReclaimAll(
    UKE_DMA_QUARANTINE_LEDGER *Ledger,
    PFN_UKE_DMA_QUARANTINE_RELEASE ReleaseCb,
    void *Context
)
{
    uke_u32 i;
    uke_u32 reclaimed = 0U;

    if (Ledger == (UKE_DMA_QUARANTINE_LEDGER *)0) {
        return 0U;
    }
    for (i = 0U; i < UKE_DMA_QUARANTINE_MAX_ENTRIES; ++i) {
        if (Ledger->Entries[i].InUse) {
            uke_u64 va = Ledger->Entries[i].VirtAddr;
            uke_u64 pa = Ledger->Entries[i].PhysAddr;
            uke_u64 sz = Ledger->Entries[i].SizeBytes;
            uke_u32 tag = Ledger->Entries[i].Tag;
            Ledger->Entries[i].InUse = UKE_FALSE;
            Ledger->Entries[i].VirtAddr = 0ULL;
            Ledger->Entries[i].PhysAddr = 0ULL;
            Ledger->Entries[i].SizeBytes = 0ULL;
            if (Ledger->QuarantinedRegions > 0U) {
                Ledger->QuarantinedRegions--;
            }
            if (Ledger->QuarantinedBytes >= sz) {
                Ledger->QuarantinedBytes -= sz;
            } else {
                Ledger->QuarantinedBytes = 0ULL;
            }
            Ledger->ReclaimedRegions++;
            reclaimed++;
            if (ReleaseCb != (PFN_UKE_DMA_QUARANTINE_RELEASE)0) {
                ReleaseCb(va, pa, sz, tag, Context);
            }
        }
    }
    if (Ledger->QuarantinedRegions == 0U && Ledger->OverflowDrops == 0U) {
        Ledger->Degraded = UKE_FALSE;
    }
    return reclaimed;
}
