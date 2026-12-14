// SPDX-License-Identifier: MIT
#include "uke_adsp_fastrpc.h"

static void FrZero(void *dst, UINT32 n)
{
    UINT8 *p = (UINT8 *)dst;
    UINT32 i;
    for (i = 0U; i < n; ++i) {
        p[i] = 0U;
    }
}

static void FrCopy(UINT8 *dst, const UINT8 *src, UINT32 n)
{
    UINT32 i;
    for (i = 0U; i < n; ++i) {
        dst[i] = src[i];
    }
}

static void FrWr32(UINT8 *p, UINT32 v)
{
    p[0] = (UINT8)(v & 0xFFU);
    p[1] = (UINT8)((v >> 8U) & 0xFFU);
    p[2] = (UINT8)((v >> 16U) & 0xFFU);
    p[3] = (UINT8)((v >> 24U) & 0xFFU);
}

static void FrWr64(UINT8 *p, UINT64 v)
{
    FrWr32(p + 0U, (UINT32)(v & 0xFFFFFFFFULL));
    FrWr32(p + 4U, (UINT32)(v >> 32U));
}

static UINT32 FrRd32(const UINT8 *p)
{
    return (UINT32)p[0] |
           ((UINT32)p[1] << 8U) |
           ((UINT32)p[2] << 16U) |
           ((UINT32)p[3] << 24U);
}

static UINT64 FrRd64(const UINT8 *p)
{
    return (UINT64)FrRd32(p + 0U) | ((UINT64)FrRd32(p + 4U) << 32U);
}

static UINT32 FrAlignUp(UINT32 val, UINT32 align)
{
    return (val + (align - 1U)) & ~(align - 1U);
}

UINT64 UkeFastRpcMakeCtx(UINT32 Seq, UINT32 CtxIdx, UINT32 PdType)
{
    UINT64 s = (Seq == 0U) ? 1ULL : (UINT64)Seq;
    UINT64 c = (CtxIdx == 0U) ? 1ULL : ((UINT64)(CtxIdx & 0xFFU));
    return (s << 16U) | (c << 8U) | ((UINT64)(PdType & 0xFFU));
}

static UINT32 FrLayout(UINT32 Sc, const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS],
                       UKE_FASTRPC_PACK_PLAN *plan)
{
    UINT32 n = UKE_FASTRPC_SC_INBUFS(Sc) + UKE_FASTRPC_SC_OUTBUFS(Sc);
    UINT32 cursor, i;
    if (n > UKE_FASTRPC_MAX_BUFS || (Sc & 0xFFU) != 0U || (Sc >> 29U) != 0U) {
        return 0U;
    }
    if (plan != 0) {
        FrZero(plan, (UINT32)sizeof(*plan));
        plan->InBufs = UKE_FASTRPC_SC_INBUFS(Sc);
        plan->OutBufs = UKE_FASTRPC_SC_OUTBUFS(Sc);
        plan->TotalBufs = n;
    }
    cursor = FrAlignUp(n * 40U + UKE_FASTRPC_MAX_FDLIST * 8U + UKE_FASTRPC_MAX_CRCLIST * 4U + 4U,
                       UKE_FASTRPC_ALIGN);
    for (i = 0U; BufLen != 0 && i < n; ++i) {
        if (BufLen[i] != 0U) {
            cursor = FrAlignUp(cursor, UKE_FASTRPC_ALIGN);
            if (BufLen[i] > UKE_FASTRPC_DMA_BYTES - cursor) {
                return 0U;
            }
            if (plan != 0) {
                plan->DmaOff[i] = cursor;
                plan->DmaLen[i] = BufLen[i];
            }
            cursor += BufLen[i];
        }
    }
    cursor = FrAlignUp(cursor, UKE_FASTRPC_PAGE_SIZE);
    if (plan != 0) plan->PktSize = cursor;
    return cursor;
}

UINT32 UkeFastRpcPacketBytes(UINT32 Sc, const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS])
{
    return FrLayout(Sc, BufLen, 0);
}

int UkeFastRpcValidateOutbufs(
    UINT32 Sc,
    const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS],
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    UINT32 OutDataCap
)
{
    UINT32 inBufs  = UKE_FASTRPC_SC_INBUFS(Sc);
    UINT32 outBufs = UKE_FASTRPC_SC_OUTBUFS(Sc);
    UINT32 total   = inBufs + outBufs;
    UINT32 i;
    if (total > UKE_FASTRPC_MAX_BUFS || (Sc & 0xFFU) != 0U || (Sc >> 29U) != 0U) {
        return 0;
    }
    if (outBufs == 0U) {
        return 1;
    }
    if (BufLen == 0 || BufOff == 0) {
        return 0;
    }
    for (i = inBufs; i < total; ++i) {
        UINT32 len = BufLen[i];
        if (len != 0U && (BufOff[i] > OutDataCap || len > (OutDataCap - BufOff[i]))) {
            return 0;
        }
    }
    return 1;
}

/* Slot allocation, response delivery and release share the receive spin lock. */
static void FrRefreshStats(
    const UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UKE_FASTRPC_ALLOC_STATS *Stats
)
{
    UINT32 i, active = 0U, aban = 0U, used = 0U, abanBytes = 0U;
    if (Stats == 0) {
        return;
    }
    for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        if (Slots[i].Ctx != 0ULL) {
            active++;
            used += Slots[i].Bytes;
            if (Slots[i].Abandoned != 0U) {
                aban++;
                abanBytes += Slots[i].Bytes;
            }
        }
    }
    Stats->ActiveSlots = active;
    Stats->AbandonedSlots = aban;
    Stats->UsedDmaBytes = used;
    Stats->AbandonedDmaBytes = abanBytes;
    if (active > Stats->PeakActiveSlots) {
        Stats->PeakActiveSlots = active;
    }
    if (used > Stats->PeakDmaBytes) {
        Stats->PeakDmaBytes = used;
    }
}

int UkeFastRpcReserveEx(
    UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    UINT32 Bytes,
    UINT32 Seq,
    UINT32 PdType,
    UINT32 Epoch,
    UINT32 ClientHandleId,
    UINT32 MaxClientSlots,
    UINT32 MaxClientBytes,
    UKE_FASTRPC_ALLOC_STATS *Stats
)
{
    UINT32 i, offset = 0U, freeSlot;
    UINT32 clientSlots = 0U, clientBytes = 0U, totalUsed = 0U;

    if (Bytes == 0U || Bytes > UKE_FASTRPC_DMA_BYTES || Bytes % UKE_FASTRPC_PAGE_SIZE != 0U) {
        return -1;
    }

    for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        if (Slots[i].Ctx != 0ULL) {
            totalUsed += Slots[i].Bytes;
            if (ClientHandleId != 0U && Slots[i].ClientHandleId == ClientHandleId) {
                clientSlots++;
                clientBytes += Slots[i].Bytes;
            }
        }
    }
    if (ClientHandleId != 0U) {
        if ((MaxClientSlots != 0U && clientSlots >= MaxClientSlots) ||
            (MaxClientBytes != 0U && (clientBytes + Bytes) > MaxClientBytes)) {
            if (Stats != 0) {
                Stats->QuotaRejects++;
            }
            return -2;
        }
    }

    for (freeSlot = 0U; freeSlot < UKE_FASTRPC_SLOT_COUNT && Slots[freeSlot].Ctx != 0ULL; ++freeSlot) {}
    if (freeSlot == UKE_FASTRPC_SLOT_COUNT) {
        return -1;
    }
    while (offset <= UKE_FASTRPC_DMA_BYTES - Bytes) {
        for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
            const UKE_FASTRPC_SLOT *s = &Slots[i];
            if (s->Ctx != 0ULL && offset < s->Offset + s->Bytes && s->Offset < offset + Bytes) {
                offset = s->Offset + s->Bytes;
                break;
            }
        }
        if (i == UKE_FASTRPC_SLOT_COUNT) {
            UKE_FASTRPC_SLOT *s = &Slots[freeSlot];
            FrZero(s, (UINT32)sizeof(*s));
            s->Ctx = UkeFastRpcMakeCtx(Seq, freeSlot + 1U, PdType);
            s->Offset = offset;
            s->Bytes = Bytes;
            s->Epoch = Epoch;
            s->ClientHandleId = ClientHandleId;
            FrRefreshStats(Slots, Stats);
            return (int)freeSlot;
        }
    }
    if (Stats != 0 && (UKE_FASTRPC_DMA_BYTES - totalUsed) >= Bytes) {
        Stats->FragmentationRejects++;
    }
    return -1;
}

int UkeFastRpcReserve(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                      UINT32 Bytes, UINT32 Seq, UINT32 PdType)
{
    int rc = UkeFastRpcReserveEx(Slots, Bytes, Seq, PdType, 0U, 0U, 0U, 0U, 0);
    return (rc < 0) ? -1 : rc;
}

int UkeFastRpcDeliverEx(
    UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
    const UKE_FASTRPC_SMQ_RSP *Rsp,
    UINT32 CurrentEpoch,
    UKE_FASTRPC_ALLOC_STATS *Stats,
    int *OutWasAbandoned
)
{
    UINT32 i;
    if (OutWasAbandoned != 0) {
        *OutWasAbandoned = 0;
    }
    if (Rsp->IsPdNotify || Rsp->Ctx == 0ULL) {
        return -1;
    }
    for (i = 0U; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        UKE_FASTRPC_SLOT *s = &Slots[i];
        if (s->Ctx == Rsp->Ctx) {
            if (CurrentEpoch != 0U && s->Epoch != 0U && s->Epoch != CurrentEpoch) {
                if (Stats != 0) {
                    Stats->StaleEpochDrops++;
                }
                return -1;
            }
            if (Rsp->Flags != 0U && Rsp->Flags != 3U) {
                /* Early-response (e.g. Flags=1) matches slot without completing DSP ownership (Done stays 0). */
                return (int)i;
            }
            if (s->Done) {
                if (Stats != 0) {
                    Stats->DuplicateReplies++;
                }
                return -1;
            }
            s->Retval = Rsp->Retval;
            s->Done = 1U;
            if (s->Abandoned) {
                if (OutWasAbandoned != 0) {
                    *OutWasAbandoned = 1;
                }
                s->Ctx = 0ULL;
                s->Abandoned = 0U;
                FrRefreshStats(Slots, Stats);
            }
            return (int)i;
        }
    }
    return -1;
}

int UkeFastRpcDeliver(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT], const UKE_FASTRPC_SMQ_RSP *Rsp)
{
    return UkeFastRpcDeliverEx(Slots, Rsp, 0U, 0, 0);
}

int UkeFastRpcRouteMatches(UINT32 Smr, UINT32 S2cr, UINT32 ExpectedSmr, UINT32 Bank)
{
    const UINT32 typeMask = 3U << 16;
    const UINT32 bankMask = 0xFFU;
    return Smr == ExpectedSmr && (S2cr & typeMask) == 0U && (S2cr & bankMask) == Bank;
}

void UkeFastRpcRetireClient(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                            UINT32 Client, UINT32 Pd, UINT32 Epoch)
{
    for (UINT32 i = 0; i < UKE_FASTRPC_SLOT_COUNT; ++i) {
        UKE_FASTRPC_SLOT *slot = &Slots[i];
        if (slot->Abandoned && slot->ClientHandleId == Client && slot->Epoch == Epoch &&
            (slot->Ctx & 0xFFU) == Pd && Client != 0U) {
            FrZero(slot, sizeof(*slot));
        }
    }
}

void UkeFastRpcReleaseEx(UKE_FASTRPC_SLOT *Slot, int Submitted, UINT64 NowMs)
{
    /* A timeout doesn't revoke DSP access to an already submitted DMA range. */
    if (!Submitted || Slot->Done) {
        Slot->Ctx = 0ULL;
        Slot->Abandoned = 0U;
        Slot->AbandonedAtMs = 0ULL;
    } else {
        Slot->Abandoned = 1U;
        Slot->AbandonedAtMs = NowMs;
    }
}

void UkeFastRpcRelease(UKE_FASTRPC_SLOT *Slot, int Submitted)
{
    UkeFastRpcReleaseEx(Slot, Submitted, 0ULL);
}

/*
 * Pack a Qualcomm FastRPC SMQ invocation into a 4 KiB-aligned DMA buffer.
 * Exact wire layout verified against Linux drivers/misc/fastrpc.c and Pad 7 frpc-adsprpc.ko:
 *   [0 .. 16*N)            : struct fastrpc_remote_buf { u64 pv; u64 len; } [N]
 *   [16*N .. 24*N)         : struct fastrpc_invoke_buf { u32 num; u32 pgidx; } [N]
 *   [24*N .. 40*N)         : struct fastrpc_phy_page   { u64 addr; u64 size; } [N]
 *   [40*N .. +128)         : fdlist  (16 x u64)
 *   [+128 .. +256)         : crclist (64 x u32)
 *   [+384 .. +388)         : poll_addr (u32)
 *   [ALIGN(metalen, 128)..]: 128-byte aligned inline argument buffers [0..N-1]
 */
int UkeFastRpcPackInvoke(
    UINT8 *DmaVa,
    UINT64 DmaBaseIova,
    UINT32 DmaCapacity,
    INT32 WireClientId,
    INT32 Tid,
    UINT64 Ctx,
    UINT32 Handle,
    UINT32 Sc,
    const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS],
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    const UINT8 *InData,
    UINT32 InDataLen,
    UINT8 OutMsgWire[UKE_FASTRPC_SMQ_MSG_BYTES],
    UKE_FASTRPC_PACK_PLAN *OutPlan
)
{
    UINT32 inBufs  = UKE_FASTRPC_SC_INBUFS(Sc);
    UINT32 outBufs = UKE_FASTRPC_SC_OUTBUFS(Sc);
    UINT32 total   = inBufs + outBufs;
    UINT32 pktSize;
    UINT32 rpraOff;
    UINT32 listOff;
    UINT32 pageOff;
    UINT32 i;

    if (DmaVa == 0 || OutMsgWire == 0 || OutPlan == 0 ||
        (DmaBaseIova & (UKE_FASTRPC_PAGE_SIZE - 1ULL)) != 0ULL) {
        return 0;
    }
    pktSize = FrLayout(Sc, BufLen, OutPlan);
    if (pktSize == 0U || pktSize > DmaCapacity) {
        return 0;
    }
    for (i = 0U; i < inBufs; ++i) {
        UINT32 len = OutPlan->DmaLen[i];
        if (len && (InData == 0 || BufOff == 0 || BufOff[i] > InDataLen || len > InDataLen - BufOff[i])) {
            return 0;
        }
    }

    FrZero(DmaVa, pktSize);

    rpraOff = 0U;
    listOff = total * 16U;
    pageOff = listOff + (total * 8U);

    for (i = 0U; i < total; ++i) {
        UINT32 len = OutPlan->DmaLen[i];
        UINT32 off = OutPlan->DmaOff[i];
        UINT8 *rpraEnt = DmaVa + rpraOff + (i * 16U);
        UINT8 *listEnt = DmaVa + listOff + (i * 8U);
        UINT8 *pageEnt = DmaVa + pageOff + (i * 16U);

        FrWr64(rpraEnt + 8U, (UINT64)len);
        FrWr32(listEnt + 0U, (len > 0U) ? 1U : 0U);
        FrWr32(listEnt + 4U, i);

        if (len > 0U) {
            UINT64 bufIova  = DmaBaseIova + (UINT64)off;
            UINT64 pageAddr = bufIova & ~((UINT64)UKE_FASTRPC_PAGE_SIZE - 1ULL);
            UINT32 pageSpan = FrAlignUp((off & (UKE_FASTRPC_PAGE_SIZE - 1U)) + len, UKE_FASTRPC_PAGE_SIZE);

            /* Low 12 bits of rpra[i].pv give offset within pages[i].addr */
            FrWr64(rpraEnt + 0U, bufIova);
            FrWr64(pageEnt + 0U, pageAddr);
            FrWr64(pageEnt + 8U, (UINT64)pageSpan);

            if (i < inBufs) {
                FrCopy(DmaVa + off, InData + BufOff[i], len);
            }
        }
    }

    /* Serialize 40-byte struct fastrpc_msg */
    FrWr32(OutMsgWire + 0U,  (UINT32)WireClientId);
    FrWr32(OutMsgWire + 4U,  (UINT32)Tid);
    FrWr64(OutMsgWire + 8U,  Ctx);
    FrWr32(OutMsgWire + 16U, Handle);
    FrWr32(OutMsgWire + 20U, Sc);
    FrWr64(OutMsgWire + 24U, DmaBaseIova);
    FrWr64(OutMsgWire + 32U, (UINT64)pktSize);
    return 1;
}

int UkeFastRpcUnpackOutbufs(
    const UINT8 *DmaVa,
    UINT32 DmaCapacity,
    const UKE_FASTRPC_PACK_PLAN *Plan,
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    UINT8 *OutData,
    UINT32 OutDataCap
)
{
    UINT32 i;
    if (DmaVa == 0 || Plan == 0 || Plan->TotalBufs > UKE_FASTRPC_MAX_BUFS) {
        return 0;
    }
    for (i = Plan->InBufs; i < Plan->TotalBufs; ++i) {
        UINT32 len = Plan->DmaLen[i];
        UINT32 off = Plan->DmaOff[i];
        if (len == 0U) {
            continue;
        }
        if (OutData == 0 || BufOff == 0 ||
            off > DmaCapacity || len > (DmaCapacity - off) ||
            BufOff[i] > OutDataCap || len > (OutDataCap - BufOff[i])) {
            return 0;
        }
        FrCopy(OutData + BufOff[i], DmaVa + off, len);
    }
    return 1;
}

int UkeFastRpcParseRsp(
    const UINT8 *Wire,
    UINT32 WireLen,
    UKE_FASTRPC_SMQ_RSP *OutRsp
)
{
    if (Wire == 0 || OutRsp == 0 || WireLen < UKE_FASTRPC_SMQ_RSP_MIN_BYTES) {
        return 0;
    }
    OutRsp->Ctx        = FrRd64(Wire + 0U);
    OutRsp->Retval     = (INT32)FrRd32(Wire + 8U);
    OutRsp->IsPdNotify = (OutRsp->Ctx == UKE_FASTRPC_PD_NOTIFY_CTX) ? 1U : 0U;
    OutRsp->Flags = 0U;
    if (!OutRsp->IsPdNotify && WireLen != 12U && WireLen != 16U) {
        if (WireLen != 24U || FrRd32(Wire + 20U) != 2U) return 0;
        OutRsp->Flags = FrRd32(Wire + 12U);
    }
    return 1;
}
