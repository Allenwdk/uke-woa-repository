// SPDX-License-Identifier: MIT
#include "uke_wpss_pil.h"
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include "../../common/tier3_km/uke_km_arb_client.h"
#endif

static void UkePilZeroMem(void *ptr, UINT32 size)
{
    UINT8 *p = (UINT8 *)ptr;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        p[i] = 0U;
    }
}

static void UkePilCopyMem(void *dst, const void *src, UINT32 size)
{
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        d[i] = s[i];
    }
}

static void UkePilBarrier(void)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    KeMemoryBarrier();
#elif defined(_MSC_VER)
    _ReadWriteBarrier();
#endif
}

static UINT8 UkePilReadU8(const volatile UINT8 *base, UINT32 offset)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    return READ_REGISTER_UCHAR((volatile UCHAR *)(base + offset));
#else
    return base[offset];
#endif
}

static void UkePilWriteU8(volatile UINT8 *base, UINT32 offset, UINT8 value)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    WRITE_REGISTER_UCHAR((volatile UCHAR *)(base + offset), (UCHAR)value);
#else
    base[offset] = value;
#endif
}

static UINT32 UkePilReadU32(const volatile UINT8 *base, UINT32 offset)
{
    if ((offset & 3U) == 0U) {
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        return (UINT32)READ_REGISTER_ULONG((volatile ULONG *)(base + offset));
#else
        return *(const volatile UINT32 *)(base + offset);
#endif
    } else {
        UINT32 b0 = (UINT32)UkePilReadU8(base, offset + 0U);
        UINT32 b1 = (UINT32)UkePilReadU8(base, offset + 1U);
        UINT32 b2 = (UINT32)UkePilReadU8(base, offset + 2U);
        UINT32 b3 = (UINT32)UkePilReadU8(base, offset + 3U);
        return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
    }
}

static void UkePilWriteU32(volatile UINT8 *base, UINT32 offset, UINT32 value)
{
    if ((offset & 3U) == 0U) {
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        WRITE_REGISTER_ULONG((volatile ULONG *)(base + offset), (ULONG)value);
#else
        *(volatile UINT32 *)(base + offset) = value;
#endif
    } else {
        UkePilWriteU8(base, offset + 0U, (UINT8)(value & 0xFFU));
        UkePilWriteU8(base, offset + 1U, (UINT8)((value >> 8U) & 0xFFU));
        UkePilWriteU8(base, offset + 2U, (UINT8)((value >> 16U) & 0xFFU));
        UkePilWriteU8(base, offset + 3U, (UINT8)((value >> 24U) & 0xFFU));
    }
}

static void UkePilZeroMmio(volatile UINT8 *base, UINT32 offset, UINT32 length)
{
    UINT32 pos = 0U;

    while (pos < length && (((offset + pos) & 3U) != 0U)) {
        UkePilWriteU8(base, offset + pos, 0U);
        pos++;
    }
    while ((length - pos) >= 4U) {
        UkePilWriteU32(base, offset + pos, 0U);
        pos += 4U;
    }
    while (pos < length) {
        UkePilWriteU8(base, offset + pos, 0U);
        pos++;
    }
}

static UINT16 UkeLe16(const UINT8 *p)
{
    return (UINT16)((UINT16)p[0] | ((UINT16)p[1] << 8U));
}

static UINT32 UkeLe32(const UINT8 *p)
{
    return ((UINT32)p[0]) |
           (((UINT32)p[1]) << 8U) |
           (((UINT32)p[2]) << 16U) |
           (((UINT32)p[3]) << 24U);
}

static UINT64 UkePilNowUs(const UKE_PIL_OPS *ops, UINT64 fallbackElapsedUs)
{
    if (ops != 0 && ops->GetTimeUs != 0) {
        return ops->GetTimeUs(ops->UserCtx);
    }
    return fallbackElapsedUs;
}

static void UkePilDelayStep(const UKE_PIL_OPS *ops, UINT32 stepUs, UINT64 *fallbackElapsedUs)
{
    if (ops != 0 && ops->DelayUs != 0) {
        ops->DelayUs(ops->UserCtx, stepUs);
    }
    if (fallbackElapsedUs != 0) {
        *fallbackElapsedUs += (UINT64)stepUs;
    }
}

static UINT32 UkePilKickIpcc(UKE_PIL_CTX *ctx, UINT16 clientId, UINT16 signalId)
{
    UINT32 doorbell = (((UINT32)clientId) << 16U) | (UINT32)signalId;

    UkePilBarrier();
    if (ctx->Ops.IpccKick != 0) {
        ctx->Ops.IpccKick(ctx->Ops.UserCtx, clientId, signalId);
        return UKE_PIL_OK;
    }
    if (ctx->IpccBase == 0 || ctx->IpccSize < (UKE_IPCC_REG_SEND_ID_OFF + 4U)) {
        return UKE_PIL_ERR_IPCC_NOT_MAPPED;
    }
    UkePilWriteU32(ctx->IpccBase, UKE_IPCC_REG_SEND_ID_OFF, doorbell);
    UkePilBarrier();
    return UKE_PIL_OK;
}

static UINT32 UkePilFail(UKE_PIL_CTX *ctx, UINT32 step, UINT32 err)
{
    if (ctx != 0) {
        ctx->Diag.LastStep  = step;
        ctx->Diag.LastError = err;
    }
    return err;
}

/* Match only names terminated inside the 16-byte SMP2P field. */
static int UkePilNameEq16(const char field[16], const char *expected)
{
    for (UINT32 i = 0U; i < 16U; ++i) {
        if (field[i] != expected[i]) {
            return 0;
        }
        if (field[i] == '\0') {
            return 1;
        }
    }
    return 0;
}

static void UkePilWriteSmp2pName16(volatile UINT8 *smemBase, UINT32 offset, const char *name)
{
    UINT8 buf[16];
    UINT32 i;

    UkePilZeroMem(buf, 16U);
    if (name != 0) {
        for (i = 0U; i < 15U && name[i] != '\0'; ++i) {
            buf[i] = (UINT8)name[i];
        }
    }
    for (i = 0U; i < 4U; ++i) {
        UkePilWriteU32(smemBase, offset + (i * 4U), UkeLe32(&buf[i * 4U]));
    }
}

static void UkePilReadSmp2pName16(const volatile UINT8 *smemBase, UINT32 offset, char outName[16])
{
    UINT32 i;
    for (i = 0U; i < 4U; ++i) {
        UINT32 w = UkePilReadU32(smemBase, offset + (i * 4U));
        outName[(i * 4U) + 0U] = (char)(w & 0xFFU);
        outName[(i * 4U) + 1U] = (char)((w >> 8U) & 0xFFU);
        outName[(i * 4U) + 2U] = (char)((w >> 16U) & 0xFFU);
        outName[(i * 4U) + 3U] = (char)((w >> 24U) & 0xFFU);
    }
}

void UkePilCtxInit(
    UKE_PIL_CTX *ctx,
    volatile UINT8 *smemBase,
    UINT32 smemSize,
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    volatile UINT8 *ipccBase,
    UINT32 ipccSize,
    const UKE_PIL_OPS *ops
)
{
    if (ctx == 0) {
        return;
    }
    UkePilZeroMem(ctx, (UINT32)sizeof(*ctx));
    ctx->SmemBase      = smemBase;
    ctx->SmemSize      = smemSize;
    ctx->TcsrLockBase  = tcsrLockBase;
    ctx->TcsrLockSize  = tcsrLockSize;
    ctx->IpccBase      = ipccBase;
    ctx->IpccSize      = ipccSize;
    ctx->BootTimeoutMs = UKE_PIL_BOOT_TIMEOUT_MS;
    ctx->StopTimeoutMs = UKE_PIL_STOP_TIMEOUT_MS;
    if (ops != 0) {
        ctx->Ops = *ops;
    }
}

/* =========================================================================
 * TCSR Hardware Spinlock 3 (0x01F43000, owner=1, Spec 02 Sec 2.1)
 * ========================================================================= */

UINT32 UkeTcsrLockAcquire(
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    UINT32 timeoutMs,
    const UKE_PIL_OPS *ops
)
{
    UINT64 fallbackUs = 0ULL;
    UINT64 deadlineUs;
    UINT32 effTimeoutMs;

    if (tcsrLockBase == 0 || tcsrLockSize < 4U) {
        return UKE_PIL_ERR_TCSR_NOT_MAPPED;
    }

    effTimeoutMs = (timeoutMs == 0U || timeoutMs > UKE_TCSR_LOCK_TIMEOUT_MS)
        ? UKE_TCSR_LOCK_TIMEOUT_MS
        : timeoutMs;
    deadlineUs = UkePilNowUs(ops, fallbackUs) + ((UINT64)effTimeoutMs * 1000ULL);

    for (;;) {
        UINT32 val;
        UkePilWriteU32(tcsrLockBase, UKE_TCSR_LOCK_REG_OFFSET, UKE_TCSR_APPS_OWNER_ID);
        val = UkePilReadU32(tcsrLockBase, UKE_TCSR_LOCK_REG_OFFSET);
        if (val == UKE_TCSR_APPS_OWNER_ID) {
            UkePilBarrier();
            return UKE_PIL_OK;
        }
        if (UkePilNowUs(ops, fallbackUs) >= deadlineUs) {
            return UKE_PIL_ERR_TCSR_TIMEOUT;
        }
        UkePilDelayStep(ops, 50U, &fallbackUs);
    }
}

void UkeTcsrLockRelease(volatile UINT8 *tcsrLockBase, UINT32 tcsrLockSize)
{
    if (tcsrLockBase == 0 || tcsrLockSize < 4U) {
        return;
    }
    UkePilBarrier();
    if (UkePilReadU32(tcsrLockBase, UKE_TCSR_LOCK_REG_OFFSET) == UKE_TCSR_APPS_OWNER_ID) {
        UkePilWriteU32(tcsrLockBase, UKE_TCSR_LOCK_REG_OFFSET, 0U);
        UkePilBarrier();
    }
}

/* =========================================================================
 * SMEM Partition Discovery, Uncached Allocator, and Lookup (Spec 02 Sec 2.2)
 * ========================================================================= */

UINT32 UkeSmemFindPartition(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UINT16 hostA,
    UINT16 hostB,
    UKE_SMEM_PART_INFO *outPart
)
{
    UINT32 tocOffset;
    UINT32 tocMagic;
    UINT32 tocVersion;
    UINT32 numEntries;
    UINT32 i;

    if (outPart == 0) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }
    UkePilZeroMem(outPart, (UINT32)sizeof(*outPart));

    if (smemBase == 0 || smemSize < (2U * UKE_SMEM_TOC_SIZE) || smemSize > UKE_WPSS_SMEM_SPAN) {
        return UKE_PIL_ERR_SMEM_INVALID;
    }

    tocOffset  = smemSize - UKE_SMEM_TOC_SIZE;
    tocMagic   = UkePilReadU32(smemBase, tocOffset + 0x00U);
    tocVersion = UkePilReadU32(smemBase, tocOffset + 0x04U);
    numEntries = UkePilReadU32(smemBase, tocOffset + 0x08U);

    if (tocMagic != UKE_SMEM_TOC_MAGIC ||
        tocVersion != UKE_SMEM_TOC_VERSION ||
        numEntries == 0U ||
        numEntries > UKE_SMEM_TOC_MAX_ENTRIES) {
        return UKE_PIL_ERR_SMEM_INVALID;
    }

    /* Live silicon verified TOC entry stride = 48 bytes (UKE_SMEM_TOC_ENTRY_SIZE) */
    for (i = 0U; i < numEntries; ++i) {
        UINT32 eOff     = tocOffset + UKE_SMEM_TOC_HDR_SIZE + (i * UKE_SMEM_TOC_ENTRY_SIZE);
        UINT32 partOff  = UkePilReadU32(smemBase, eOff + 0x00U);
        UINT32 partSize = UkePilReadU32(smemBase, eOff + 0x04U);
        UINT32 hosts    = UkePilReadU32(smemBase, eOff + 0x0CU);
        UINT32 cacheln  = UkePilReadU32(smemBase, eOff + 0x10U);
        UINT16 h0       = (UINT16)(hosts & 0xFFFFU);
        UINT16 h1       = (UINT16)((hosts >> 16U) & 0xFFFFU);

        if ((h0 == hostA && h1 == hostB) || (h0 == hostB && h1 == hostA)) {
            UINT32 hdrMagic;
            UINT32 hdrHosts;
            UINT32 hdrSize;
            UINT32 freeUncached;
            UINT32 freeCached;
            UINT16 hh0;
            UINT16 hh1;

            if (partSize < UKE_SMEM_PART_HDR_SIZE ||
                partOff >= tocOffset ||
                ((UINT64)partOff + (UINT64)partSize) > (UINT64)tocOffset) {
                return UKE_PIL_ERR_SMEM_CORRUPT;
            }

            hdrMagic     = UkePilReadU32(smemBase, partOff + 0x00U);
            hdrHosts     = UkePilReadU32(smemBase, partOff + 0x04U);
            hdrSize      = UkePilReadU32(smemBase, partOff + 0x08U);
            freeUncached = UkePilReadU32(smemBase, partOff + 0x0CU);
            freeCached   = UkePilReadU32(smemBase, partOff + 0x10U);
            hh0          = (UINT16)(hdrHosts & 0xFFFFU);
            hh1          = (UINT16)((hdrHosts >> 16U) & 0xFFFFU);

            if (hdrMagic != UKE_SMEM_PART_MAGIC ||
                hdrSize != partSize ||
                !((hh0 == h0 && hh1 == h1) || (hh0 == h1 && hh1 == h0)) ||
                freeUncached < UKE_SMEM_PART_HDR_SIZE ||
                freeUncached > partSize ||
                freeCached < UKE_SMEM_PART_HDR_SIZE ||
                freeCached > partSize ||
                freeUncached > freeCached) {
                return UKE_PIL_ERR_SMEM_CORRUPT;
            }

            outPart->PartOffset         = partOff;
            outPart->PartSize           = partSize;
            outPart->Cacheline          = cacheln;
            outPart->Host0              = h0;
            outPart->Host1              = h1;
            outPart->OffsetFreeUncached = freeUncached;
            outPart->OffsetFreeCached   = freeCached;
            return UKE_PIL_OK;
        }
    }

    return UKE_PIL_ERR_SMEM_NOT_FOUND;
}

static UINT32 UkeSmemScanPartitionForItem(
    const volatile UINT8 *smemBase,
    const UKE_SMEM_PART_INFO *part,
    UINT16 targetItemId,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outCached
)
{
    UINT32 maxIters = part->PartSize / UKE_SMEM_PRIV_ENTRY_SIZE;
    UINT32 pos;
    UINT32 iter;

    /* 1. Scan uncached region forward: [0x20 .. OffsetFreeUncached) */
    pos = UKE_SMEM_PART_HDR_SIZE;
    for (iter = 0U; iter < maxIters && pos < part->OffsetFreeUncached; ++iter) {
        UINT32 w0;
        UINT32 entrySize;
        UINT32 w2;
        UINT16 canary;
        UINT16 itemId;
        UINT16 padData;
        UINT16 padHdr;
        UINT64 step;

        if (((UINT64)pos + (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE) > (UINT64)part->OffsetFreeUncached) {
            return UKE_PIL_ERR_SMEM_CORRUPT;
        }

        w0        = UkePilReadU32(smemBase, part->PartOffset + pos + 0x00U);
        entrySize = UkePilReadU32(smemBase, part->PartOffset + pos + 0x04U);
        w2        = UkePilReadU32(smemBase, part->PartOffset + pos + 0x08U);

        canary  = (UINT16)(w0 & 0xFFFFU);
        itemId  = (UINT16)((w0 >> 16U) & 0xFFFFU);
        padData = (UINT16)(w2 & 0xFFFFU);
        padHdr  = (UINT16)((w2 >> 16U) & 0xFFFFU);

        if (canary != UKE_SMEM_ENTRY_CANARY || (UINT32)padData > entrySize) {
            return UKE_PIL_ERR_SMEM_CORRUPT;
        }

        step = (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE + (UINT64)padHdr + (UINT64)entrySize;
        if (step < (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE ||
            ((UINT64)pos + step) > (UINT64)part->OffsetFreeUncached ||
            ((UINT64)pos + step) > (UINT64)part->PartSize) {
            return UKE_PIL_ERR_SMEM_CORRUPT;
        }

        if (itemId == targetItemId) {
            if (outSmemOffset != 0) {
                *outSmemOffset = part->PartOffset + pos + UKE_SMEM_PRIV_ENTRY_SIZE + (UINT32)padHdr;
            }
            if (outDataSize != 0) {
                *outDataSize = entrySize - (UINT32)padData;
            }
            if (outCached != 0) {
                *outCached = 0U;
            }
            return UKE_PIL_OK;
        }

        pos += (UINT32)step;
    }

    /* 2. Scan cached region backward: [OffsetFreeCached .. PartSize) */
    if (part->OffsetFreeCached < part->PartSize) {
        UINT32 hdrSpan;
        if (part->Cacheline == 0U) {
            hdrSpan = UKE_SMEM_PRIV_ENTRY_SIZE;
        } else if (part->Cacheline > UKE_SMEM_MAX_CACHELINE) {
            return UKE_PIL_ERR_SMEM_CORRUPT;
        } else {
            hdrSpan = ((UKE_SMEM_PRIV_ENTRY_SIZE + part->Cacheline - 1U) / part->Cacheline) * part->Cacheline;
        }

        if (hdrSpan > part->PartSize || (part->PartSize - part->OffsetFreeCached) < hdrSpan) {
            return UKE_PIL_ERR_SMEM_CORRUPT;
        }

        pos = part->PartSize - hdrSpan;
        for (iter = 0U; iter < maxIters && pos >= part->OffsetFreeCached; ++iter) {
            UINT32 w0        = UkePilReadU32(smemBase, part->PartOffset + pos + 0x00U);
            UINT32 entrySize = UkePilReadU32(smemBase, part->PartOffset + pos + 0x04U);
            UINT32 w2        = UkePilReadU32(smemBase, part->PartOffset + pos + 0x08U);
            UINT16 canary    = (UINT16)(w0 & 0xFFFFU);
            UINT16 itemId    = (UINT16)((w0 >> 16U) & 0xFFFFU);
            UINT16 padData   = (UINT16)(w2 & 0xFFFFU);
            UINT16 padHdr    = (UINT16)((w2 >> 16U) & 0xFFFFU);
            UINT64 stepHdr;
            UINT64 step;

            if (canary != UKE_SMEM_ENTRY_CANARY ||
                (UINT32)padData > entrySize ||
                entrySize > pos ||
                (pos - entrySize) < part->OffsetFreeCached) {
                return UKE_PIL_ERR_SMEM_CORRUPT;
            }

            if (itemId == targetItemId) {
                if (outSmemOffset != 0) {
                    *outSmemOffset = part->PartOffset + (pos - entrySize);
                }
                if (outDataSize != 0) {
                    *outDataSize = entrySize - (UINT32)padData;
                }
                if (outCached != 0) {
                    *outCached = 1U;
                }
                return UKE_PIL_OK;
            }

            stepHdr = (part->Cacheline != 0U)
                ? (UINT64)hdrSpan
                : ((UINT64)UKE_SMEM_PRIV_ENTRY_SIZE + (UINT64)padHdr);
            step = (UINT64)entrySize + stepHdr;
            if (step == 0ULL || step > (UINT64)pos) {
                break;
            }
            pos -= (UINT32)step;
        }
    }

    return UKE_PIL_ERR_SMEM_NOT_FOUND;
}

static UINT32 UkeSmemAllocUncachedLocked(
    volatile UINT8 *smemBase,
    UINT32 smemSize,
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    UINT16 itemId,
    UINT32 reqSize,
    const UKE_PIL_OPS *ops,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outExisted
)
{
    UKE_SMEM_PART_INFO part;
    UINT32 err;
    UINT32 existingOff = 0U;
    UINT32 existingSz  = 0U;
    UINT32 existingCached = 0U;
    UINT32 alignedSz;
    UINT64 total;
    UINT32 entryOff;
    UINT32 payloadOff;

    if (smemBase == 0 || reqSize == 0U) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }
    if (outExisted != 0) {
        *outExisted = 0U;
    }

    /* Step 1: Acquire TCSR HW Spinlock 3 (Spec 02 Sec 2.2) -- arbiter owns TCSR3 in kernel mode */
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
    err = UkeTcsrLockAcquire(tcsrLockBase, tcsrLockSize, UKE_TCSR_LOCK_TIMEOUT_MS, ops);
    if (err != UKE_PIL_OK) {
        return err;
    }
#else
    (void)tcsrLockBase;
    (void)tcsrLockSize;
    (void)ops;
#endif

    /* Step 2: Re-read WPSS partition header under hardware spinlock */
    err = UkeSmemFindPartition(smemBase, smemSize, UKE_SMEM_HOST_APPS, UKE_SMEM_HOST_WPSS, &part);
    if (err != UKE_PIL_OK) {
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
        UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif
        return err;
    }

    /* Step 3: Check if item already exists (-EEXIST tolerance per Spec 02 Sec 2.3) */
    err = UkeSmemScanPartitionForItem(smemBase, &part, itemId, &existingOff, &existingSz, &existingCached);
    if (err == UKE_PIL_OK) {
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
        UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif
        if (outSmemOffset != 0) {
            *outSmemOffset = existingOff;
        }
        if (outDataSize != 0) {
            *outDataSize = existingSz;
        }
        if (outExisted != 0) {
            *outExisted = 1U;
        }
        return UKE_PIL_OK;
    }
    if (err != UKE_PIL_ERR_SMEM_NOT_FOUND) {
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
        UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif
        return err;
    }

    /* Step 4: Compute 8-byte aligned payload size and verify free space */
    alignedSz = (reqSize + 7U) & ~7U;
    if (alignedSz < reqSize) {
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
        UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif
        return UKE_PIL_ERR_SMEM_NO_SPACE;
    }
    total = (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE + (UINT64)alignedSz;
    if (((UINT64)part.OffsetFreeUncached + total) > (UINT64)part.OffsetFreeCached ||
        ((UINT64)part.OffsetFreeUncached + total) > (UINT64)part.PartSize) {
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
        UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif
        return UKE_PIL_ERR_SMEM_NO_SPACE;
    }

    entryOff   = part.PartOffset + part.OffsetFreeUncached;
    payloadOff = entryOff + UKE_SMEM_PRIV_ENTRY_SIZE;

    /* Step 5: Zero payload & populate 16-byte smem_private_entry */
    UkePilZeroMmio(smemBase, payloadOff, alignedSz);
    UkePilWriteU32(smemBase, entryOff + 0x00U, ((UINT32)UKE_SMEM_ENTRY_CANARY) | (((UINT32)itemId) << 16U));
    UkePilWriteU32(smemBase, entryOff + 0x04U, alignedSz);
    UkePilWriteU32(smemBase, entryOff + 0x08U, (alignedSz - reqSize) & 0xFFFFU); /* padding_hdr = 0 */
    UkePilWriteU32(smemBase, entryOff + 0x0CU, 0U);

    /* Step 6: dsb st BEFORE publishing hdr->offset_free_uncached (Spec 02 Sec 2.2) */
    UkePilBarrier();
    UkePilWriteU32(smemBase, part.PartOffset + 0x0CU, part.OffsetFreeUncached + (UINT32)total);
    UkePilBarrier();

    /* Step 7: Release TCSR HW Spinlock 3 */
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
    UkeTcsrLockRelease(tcsrLockBase, tcsrLockSize);
#endif

    if (outSmemOffset != 0) {
        *outSmemOffset = payloadOff;
    }
    if (outDataSize != 0) {
        *outDataSize = reqSize;
    }
    return UKE_PIL_OK;
}

UINT32 UkeSmemAllocUncached(
    volatile UINT8 *smemBase,
    UINT32 smemSize,
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    UINT16 itemId,
    UINT32 reqSize,
    const UKE_PIL_OPS *ops,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outExisted
)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    PUKE_ARB_CLIENT_SESSION arb;
    UINT8 savedIrql = 0U;
    UINT32 err;
    if (ops == 0 || ops->ArbSession == 0) {
        return UKE_PIL_ERR_TCSR_NOT_MAPPED;
    }
    arb = (PUKE_ARB_CLIENT_SESSION)ops->ArbSession;
    if (!NT_SUCCESS(UkeArbTcsr3Lock(arb, UKE_TCSR_LOCK_TIMEOUT_MS * 1000U, &savedIrql))) {
        return UKE_PIL_ERR_TCSR_TIMEOUT;
    }
    err = UkeSmemAllocUncachedLocked(
        smemBase, smemSize, tcsrLockBase, tcsrLockSize, itemId, reqSize, ops,
        outSmemOffset, outDataSize, outExisted
    );
    UkeArbTcsr3Unlock(arb, savedIrql);
    return err;
#else
    return UkeSmemAllocUncachedLocked(
        smemBase, smemSize, tcsrLockBase, tcsrLockSize, itemId, reqSize, ops,
        outSmemOffset, outDataSize, outExisted
    );
#endif
}

UINT32 UkeSmemGetItem(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UINT16 itemId,
    UINT32 searchGlobalFallback,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outCached
)
{
    UKE_SMEM_PART_INFO part;
    UINT32 err;

    err = UkeSmemFindPartition(smemBase, smemSize, UKE_SMEM_HOST_APPS, UKE_SMEM_HOST_WPSS, &part);
    if (err == UKE_PIL_OK) {
        err = UkeSmemScanPartitionForItem(smemBase, &part, itemId, outSmemOffset, outDataSize, outCached);
        if (err == UKE_PIL_OK || searchGlobalFallback == 0U) {
            return err;
        }
    } else if (searchGlobalFallback == 0U) {
        return err;
    }

    /* Optional fallback to global SMEM partition (0xFFFE / 0xFFFE) e.g. for 0x272 crash string */
    err = UkeSmemFindPartition(smemBase, smemSize, UKE_SMEM_HOST_GLOBAL, UKE_SMEM_HOST_GLOBAL, &part);
    if (err != UKE_PIL_OK) {
        return UKE_PIL_ERR_SMEM_NOT_FOUND;
    }
    return UkeSmemScanPartitionForItem(smemBase, &part, itemId, outSmemOffset, outDataSize, outCached);
}

UINT32 UkePilReadCrashReason(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    char *outBuf,
    UINT32 outBufCap,
    UINT32 *outLen
)
{
    UINT32 itemOff = 0U;
    UINT32 itemSz  = 0U;
    UINT32 cached  = 0U;
    UINT32 copyLen;
    UINT32 i;
    UINT32 err;

    if (outBuf == 0 || outBufCap == 0U) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }
    outBuf[0] = '\0';
    if (outLen != 0) {
        *outLen = 0U;
    }

    err = UkeSmemGetItem(
        smemBase,
        smemSize,
        UKE_SMEM_ITEM_CRASH_REASON,
        1U,
        &itemOff,
        &itemSz,
        &cached
    );
    if (err != UKE_PIL_OK) {
        return err;
    }

    copyLen = (itemSz >= outBufCap) ? (outBufCap - 1U) : itemSz;
    for (i = 0U; i < copyLen; ++i) {
        UINT8 ch = UkePilReadU8(smemBase, itemOff + i);
        outBuf[i] = (char)ch;
        if (ch == 0U) {
            copyLen = i;
            break;
        }
    }
    outBuf[copyLen] = '\0';
    if (outLen != 0) {
        *outLen = copyLen;
    }
    return UKE_PIL_OK;
}

/* =========================================================================
 * SMP2P Outbound (0x268) & Inbound (0x269) (Spec 01 Sec 4.1, Spec 02 Sec 2.4)
 * ========================================================================= */

UINT32 UkeSmp2pInitOutbound(UKE_PIL_CTX *ctx)
{
    static const char *const kOutNames[UKE_SMP2P_OUT_ENTRY_COUNT] = {
        "master-kernel",
        "wlan",
        "wlan_soc_wake",
        "wlan_ep_power_save"
    };
    UINT32 itemOff = 0U;
    UINT32 itemSz  = 0U;
    UINT32 existed = 0U;
    UINT32 err;
    UINT32 i;

    if (ctx == 0 || ctx->SmemBase == 0) {
        return UkePilFail(ctx, 1U, UKE_PIL_ERR_INVALID_PARAM);
    }

    err = UkeSmemAllocUncached(
        ctx->SmemBase,
        ctx->SmemSize,
        ctx->TcsrLockBase,
        ctx->TcsrLockSize,
        UKE_SMEM_ITEM_SMP2P_OUT,
        UKE_SMP2P_ITEM_SIZE,
        &ctx->Ops,
        &itemOff,
        &itemSz,
        &existed
    );
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 2U, err);
    }
    if (itemSz < UKE_SMP2P_ITEM_SIZE) {
        return UkePilFail(ctx, 3U, UKE_PIL_ERR_SMEM_CORRUPT);
    }

    ctx->Smp2pOutOffset      = itemOff;
    ctx->Diag.Smp2pOutOffset = itemOff;
    ctx->Diag.Smp2pOutExisted = existed;

    /*
     * Initialize 340-byte outbound item 0x268 if newly allocated or uninitialized:
     *   +0x00: magic = "$SMP" (0x504D5324)
     *   +0x04: version = 0 initially (written to 1 LAST after dsb st!), features = 0x000001
     *   +0x08: local_pid = 0 (APPS), remote_pid = 13 (WPSS)
     *   +0x0C: total_entries = 16, valid_entries = 4
     *   +0x10: flags = 0
     *   +0x14: entries[0..3] = "master-kernel", "wlan", "wlan_soc_wake", "wlan_ep_power_save"
     */
    if (existed == 0U || UkePilReadU32(ctx->SmemBase, itemOff + 0x00U) != UKE_SMP2P_MAGIC) {
        UkePilZeroMmio(ctx->SmemBase, itemOff, UKE_SMP2P_ITEM_SIZE);

        UkePilWriteU32(ctx->SmemBase, itemOff + 0x00U, UKE_SMP2P_MAGIC);
        /* Keep version == 0 until entries are fully populated */
        UkePilWriteU32(ctx->SmemBase, itemOff + 0x04U, (UKE_SMP2P_FEATURE_SSR_ACK << 8U));
        UkePilWriteU32(
            ctx->SmemBase,
            itemOff + 0x08U,
            ((UINT32)UKE_SMEM_HOST_APPS) | (((UINT32)UKE_SMEM_HOST_WPSS) << 16U)
        );
        UkePilWriteU32(ctx->SmemBase, itemOff + 0x0CU, (UINT32)UKE_SMP2P_MAX_ENTRIES);
        UkePilWriteU32(ctx->SmemBase, itemOff + 0x10U, 0U);

        for (i = 0U; i < UKE_SMP2P_OUT_ENTRY_COUNT; ++i) {
            UINT32 entOff = itemOff + 0x14U + (i * UKE_SMP2P_ENTRY_SIZE);
            UkePilWriteSmp2pName16(ctx->SmemBase, entOff, kOutNames[i]);
            UkePilWriteU32(ctx->SmemBase, entOff + 0x10U, 0U);
        }

        /* Publish valid_entries = 4 before dsb st + version = 1 */
        UkePilBarrier();
        UkePilWriteU32(
            ctx->SmemBase,
            itemOff + 0x0CU,
            ((UINT32)UKE_SMP2P_MAX_ENTRIES) | (((UINT32)UKE_SMP2P_OUT_ENTRY_COUNT) << 16U)
        );

        /* Spec 01 Sec 4.1 & Spec 02 Sec 2.4: dsb st, write version=1 LAST, dsb st */
        UkePilBarrier();
        UkePilWriteU32(
            ctx->SmemBase,
            itemOff + 0x04U,
            ((UINT32)UKE_SMP2P_VERSION) | (UKE_SMP2P_FEATURE_SSR_ACK << 8U)
        );
        UkePilBarrier();
    }

    /* Ring WPSS SMP2P IPCC doorbell: (0x18 << 16) | 2 = 0x00180002 */
    err = UkePilKickIpcc(ctx, UKE_IPCC_CLIENT_WPSS, UKE_IPCC_SIG_WPSS_SMP2P);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 4U, err);
    }

    return UKE_PIL_OK;
}

UINT32 UkeSmp2pUpdateOutboundBits(
    UKE_PIL_CTX *ctx,
    UINT32 entryIdx,
    UINT32 mask,
    UINT32 value
)
{
    UINT32 valOff;
    UINT32 oldVal;
    UINT32 newVal;

    if (ctx == 0 || ctx->SmemBase == 0 || entryIdx >= UKE_SMP2P_OUT_ENTRY_COUNT) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }
    if (ctx->Smp2pOutOffset == 0U) {
        return UKE_PIL_ERR_SMP2P_NOT_INIT;
    }

    valOff = ctx->Smp2pOutOffset + 0x14U + (entryIdx * UKE_SMP2P_ENTRY_SIZE) + 0x10U;
    oldVal = UkePilReadU32(ctx->SmemBase, valOff);
    newVal = (oldVal & ~mask) | (value & mask);

    UkePilWriteU32(ctx->SmemBase, valOff, newVal);
    UkePilBarrier();

    if (newVal != oldVal) {
        return UkePilKickIpcc(ctx, UKE_IPCC_CLIENT_WPSS, UKE_IPCC_SIG_WPSS_SMP2P);
    }
    return UKE_PIL_OK;
}

/* SSR is a toggle handshake independent of the slave-kernel STOP_ACK.
 * Both flag words outlive the WDF device. Compare against the published
 * APSS bit so a new context neither loses nor repeats an acknowledgement. */
static UINT32 UkeSmp2pAckRestart(UKE_PIL_CTX *ctx)
{
    UINT32 inFlags = UkePilReadU32(ctx->SmemBase, ctx->Smp2pInOffset + 0x10U);
    UINT32 outFlags = UkePilReadU32(ctx->SmemBase, ctx->Smp2pOutOffset + 0x10U);
    UINT32 ack = (inFlags & UKE_SMP2P_FLAGS_RESTART_DONE) != 0U ? UKE_SMP2P_FLAGS_RESTART_ACK : 0U;

    if ((outFlags & UKE_SMP2P_FLAGS_RESTART_ACK) == ack) {
        return UKE_PIL_OK;
    }
    outFlags = (outFlags & ~UKE_SMP2P_FLAGS_RESTART_ACK) | ack;
    UkePilWriteU32(ctx->SmemBase, ctx->Smp2pOutOffset + 0x10U, outFlags);
    ctx->Diag.RestartAcks++;
    return UkePilKickIpcc(ctx, UKE_IPCC_CLIENT_WPSS, UKE_IPCC_SIG_WPSS_SMP2P);
}

UINT32 UkeSmp2pPollInbound(
    UKE_PIL_CTX *ctx,
    UKE_SMP2P_IN_STATE *outState
)
{
    UINT32 itemSz = 0U;
    UINT32 cached = 0U;
    UINT32 magic;
    UINT32 verFeat;
    UINT32 entriesWord;
    UINT32 validEntries;
    UINT32 i;

    if (ctx == 0 || ctx->SmemBase == 0 || outState == 0) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }

    UkePilZeroMem(outState, (UINT32)sizeof(*outState));
    outState->SlaveKernelPrevVal = ctx->PrevSlaveKernelVal;

    /* Lazily resolve inbound SMEM item 0x269 (allocated by WPSS on boot) */
    if (ctx->Smp2pInOffset == 0U) {
        UINT32 err = UkeSmemGetItem(
            ctx->SmemBase,
            ctx->SmemSize,
            UKE_SMEM_ITEM_SMP2P_IN,
            0U,
            &ctx->Smp2pInOffset,
            &itemSz,
            &cached
        );
        if (err != UKE_PIL_OK) {
            return UKE_PIL_OK; /* not yet created by WPSS */
        }
        if (itemSz < UKE_SMP2P_ITEM_SIZE) {
            ctx->Smp2pInOffset = 0U;
            return UKE_PIL_ERR_SMEM_CORRUPT;
        }
        ctx->Diag.Smp2pInOffset = ctx->Smp2pInOffset;
    }

    UkePilBarrier();
    magic = UkePilReadU32(ctx->SmemBase, ctx->Smp2pInOffset + 0x00U);
    if (magic != UKE_SMP2P_MAGIC) {
        return UKE_PIL_OK; /* WPSS still initializing 0x269 */
    }

    verFeat = UkePilReadU32(ctx->SmemBase, ctx->Smp2pInOffset + 0x04U);
    outState->ItemFound  = 1U;
    outState->InVersion  = verFeat & 0xFFU;
    outState->InFeatures = (verFeat >> 8U) & 0xFFFFFFU;

    if (outState->InVersion != UKE_SMP2P_VERSION) {
        return UKE_PIL_OK; /* wait for WPSS to publish version == 1 */
    }

    /* Negotiate features on first version match (smp2p.ko::qcom_smp2p_intr) */
    if (ctx->Smp2pNegotiated == 0U && ctx->Smp2pOutOffset != 0U) {
        UINT32 outWord    = UkePilReadU32(ctx->SmemBase, ctx->Smp2pOutOffset + 0x04U);
        UINT32 outFeat    = (outWord >> 8U) & 0xFFFFFFU;
        UINT32 negotiated = outFeat & outState->InFeatures;
        UkePilWriteU32(
            ctx->SmemBase,
            ctx->Smp2pOutOffset + 0x04U,
            ((UINT32)UKE_SMP2P_VERSION) | (negotiated << 8U)
        );
        UkePilBarrier();
        ctx->Smp2pFeatures = negotiated;
        ctx->Smp2pNegotiated = 1U;
    }
    outState->Negotiated = ctx->Smp2pNegotiated;

    entriesWord  = UkePilReadU32(ctx->SmemBase, ctx->Smp2pInOffset + 0x0CU);
    validEntries = (entriesWord >> 16U) & 0xFFFFU;
    if (validEntries > UKE_SMP2P_MAX_ENTRIES) {
        validEntries = UKE_SMP2P_MAX_ENTRIES;
    }
    outState->ValidEntries = validEntries;

    for (i = 0U; i < validEntries; ++i) {
        UINT32 entOff = ctx->Smp2pInOffset + 0x14U + (i * UKE_SMP2P_ENTRY_SIZE);
        char name[16];
        UINT32 val;

        UkePilReadSmp2pName16(ctx->SmemBase, entOff, name);
        val = UkePilReadU32(ctx->SmemBase, entOff + 0x10U);

        if (UkePilNameEq16(name, "slave-kernel") != 0) {
            outState->SlaveKernelFound = 1U;
            outState->SlaveKernelVal   = val;
            outState->Fatal            = (val & UKE_SMP2P_IN_BIT_FATAL) ? 1U : 0U;
            outState->Ready            = (val & UKE_SMP2P_IN_BIT_READY) ? 1U : 0U;
            outState->Handover         = (val & UKE_SMP2P_IN_BIT_HANDOVER) ? 1U : 0U;
            outState->StopAck          = (val & UKE_SMP2P_IN_BIT_STOP_ACK) ? 1U : 0U;
            outState->ShutdownAck      = (val & UKE_SMP2P_IN_BIT_SHUTDOWN_ACK) ? 1U : 0U;
            ctx->PrevSlaveKernelVal    = val;
        } else if (UkePilNameEq16(name, "wlan") != 0) {
            outState->WlanVal = val;
        } else if (UkePilNameEq16(name, "wlan_soc_wake") != 0) {
            outState->SocWakeAckVal = val;
        }
    }

    if ((ctx->Smp2pFeatures & UKE_SMP2P_FEATURE_SSR_ACK) != 0U) {
        return UkeSmp2pAckRestart(ctx);
    }
    return UKE_PIL_OK;
}

/* =========================================================================
 * ELF32 wpss.mdt Segment Parser & Relocator (Spec 01 Sec 2.1..2.3)
 * ========================================================================= */

UINT32 UkePilParseMdt(
    const UINT8 *mdtData,
    UINT32 mdtSize,
    UKE_PIL_ELF_PLAN *outPlan
)
{
    UINT32 eEntry;
    UINT32 ePhoff;
    UINT16 ePhentsize;
    UINT16 ePhnum;
    UINT64 phTableEnd;
    UINT32 minPa = 0xFFFFFFFFU;
    UINT32 maxPa = 0U;
    UINT32 i;

    if (mdtData == 0 || outPlan == 0 || mdtSize < 52U) {
        return UKE_PIL_ERR_ELF_INVALID;
    }

    UkePilZeroMem(outPlan, (UINT32)sizeof(*outPlan));

    /* Verify ELF32 little-endian magic & class */
    if (mdtData[0] != 0x7FU || mdtData[1] != 'E' || mdtData[2] != 'L' || mdtData[3] != 'F') {
        return UKE_PIL_ERR_ELF_INVALID;
    }
    if (mdtData[4] != 1U || mdtData[5] != 1U) { /* ELFCLASS32, ELFDATA2LSB */
        return UKE_PIL_ERR_ELF_INVALID;
    }

    eEntry     = UkeLe32(mdtData + 24U);
    ePhoff     = UkeLe32(mdtData + 28U);
    ePhentsize = UkeLe16(mdtData + 42U);
    ePhnum     = UkeLe16(mdtData + 44U);

    if (ePhentsize != 32U || ePhnum == 0U || ePhnum > 64U) {
        return UKE_PIL_ERR_ELF_INVALID;
    }
    phTableEnd = (UINT64)ePhoff + ((UINT64)ePhnum * 32ULL);
    if (phTableEnd > (UINT64)mdtSize) {
        return UKE_PIL_ERR_ELF_INVALID;
    }

    outPlan->EntryPoint = eEntry;
    outPlan->PhNum      = (UINT32)ePhnum;

    for (i = 0U; i < (UINT32)ePhnum; ++i) {
        const UINT8 *ph = mdtData + ePhoff + (i * 32U);
        UINT32 pType   = UkeLe32(ph + 0U);
        UINT32 pVaddr  = UkeLe32(ph + 8U);
        UINT32 pPaddr  = UkeLe32(ph + 12U);
        UINT32 pFilesz = UkeLe32(ph + 16U);
        UINT32 pMemsz  = UkeLe32(ph + 20U);
        UINT32 pFlags  = UkeLe32(ph + 24U);
        UINT64 segEnd;
        UINT32 alignedEnd;
        UKE_PIL_ELF_SEGMENT *seg;

        /* Filter matching mdt_loader.ko::__qcom_mdt_load */
        if (pType != UKE_ELF_PT_LOAD) {
            continue;
        }
        if ((pFlags & UKE_ELF_QCOM_TYPE_MASK) == UKE_ELF_QCOM_TYPE_HASH) {
            continue;
        }
        if (pMemsz == 0U) {
            continue;
        }
        if (pFilesz > pMemsz) {
            return UKE_PIL_ERR_ELF_INVALID;
        }
        if (outPlan->LoadableCount >= UKE_WPSS_PIL_MAX_SEGMENTS) {
            return UKE_PIL_ERR_ELF_BOUNDS;
        }

        segEnd = (UINT64)pPaddr + (UINT64)pMemsz;
        if (segEnd > 0xFFFFF000ULL) {
            return UKE_PIL_ERR_ELF_BOUNDS;
        }
        alignedEnd = (UINT32)((segEnd + 0xFFFULL) & ~0xFFFULL);

        if ((pFlags & UKE_ELF_QCOM_RELOC_BIT) != 0U) {
            outPlan->Relocatable = 1U;
        }
        if (pPaddr < minPa) {
            minPa = pPaddr;
        }
        if (alignedEnd > maxPa) {
            maxPa = alignedEnd;
        }

        seg = &outPlan->Segments[outPlan->LoadableCount++];
        seg->Index     = i;
        seg->Type      = pType;
        seg->Paddr     = pPaddr;
        seg->Vaddr     = pVaddr;
        seg->Filesz    = pFilesz;
        seg->Memsz     = pMemsz;
        seg->Flags     = pFlags;
        seg->LoadOffset = 0U;
        seg->NeedsFile = (pFilesz > 0U) ? 1U : 0U; /* seg 11: pFilesz==0 -> skip open! */
    }

    if (outPlan->LoadableCount == 0U || maxPa <= minPa) {
        return UKE_PIL_ERR_ELF_INVALID;
    }

    outPlan->MinPa     = minPa;
    outPlan->MaxPa     = maxPa;
    outPlan->RelocSize = maxPa - minPa;

    if (outPlan->RelocSize > UKE_WPSS_PIL_MEM_SIZE) {
        return UKE_PIL_ERR_ELF_BOUNDS;
    }

    for (i = 0U; i < outPlan->LoadableCount; ++i) {
        UKE_PIL_ELF_SEGMENT *seg = &outPlan->Segments[i];
        seg->LoadOffset = seg->Paddr - minPa;
        if (((UINT64)seg->LoadOffset + (UINT64)seg->Memsz) > (UINT64)UKE_WPSS_PIL_MEM_SIZE) {
            return UKE_PIL_ERR_ELF_BOUNDS;
        }
    }

    return UKE_PIL_OK;
}

UINT32 UkePilLoadSegments(
    const UKE_PIL_ELF_PLAN *plan,
    volatile UINT8 *pilRamVa,
    UINT32 pilRamSize,
    UINT32 (*readSegmentFn)(void *UserCtx, UINT32 SegIndex, UINT8 *DstBuf, UINT32 ExpectedBytes),
    void *userCtx,
    UINT32 *outSegsLoaded,
    UINT32 *outBytesCopied,
    UINT32 *outBytesZeroed
)
{
    UINT32 i;
    UINT32 segsLoaded  = 0U;
    UINT32 bytesCopied = 0U;
    UINT32 bytesZeroed = 0U;

    if (plan == 0 || pilRamVa == 0 || pilRamSize < plan->RelocSize || plan->LoadableCount == 0U) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }

    /* Zero full 25 MiB PIL region first so gaps & BSS tails (incl. seg 11) are guaranteed 0 */
    UkePilZeroMmio(pilRamVa, 0U, pilRamSize);

    for (i = 0U; i < plan->LoadableCount; ++i) {
        const UKE_PIL_ELF_SEGMENT *seg = &plan->Segments[i];

        if (((UINT64)seg->LoadOffset + (UINT64)seg->Memsz) > (UINT64)pilRamSize ||
            seg->Filesz > seg->Memsz) {
            return UKE_PIL_ERR_ELF_BOUNDS;
        }

        if (seg->NeedsFile != 0U && seg->Filesz > 0U) {
            UINT32 err;
            if (readSegmentFn == 0) {
                return UKE_PIL_ERR_SEG_READ_FAILED;
            }
            err = readSegmentFn(
                userCtx,
                seg->Index,
                (UINT8 *)(pilRamVa + seg->LoadOffset),
                seg->Filesz
            );
            if (err != 0U) {
                return UKE_PIL_ERR_SEG_READ_FAILED;
            }
            bytesCopied += seg->Filesz;
            segsLoaded++;
        }

        if (seg->Memsz > seg->Filesz) {
            UINT32 tailSz = seg->Memsz - seg->Filesz;
            UkePilZeroMmio(pilRamVa, seg->LoadOffset + seg->Filesz, tailSz);
            bytesZeroed += tailSz;
        }
    }

    UkePilBarrier();

    if (outSegsLoaded != 0) {
        *outSegsLoaded = segsLoaded;
    }
    if (outBytesCopied != 0) {
        *outBytesCopied = bytesCopied;
    }
    if (outBytesZeroed != 0) {
        *outBytesZeroed = bytesZeroed;
    }
    return UKE_PIL_OK;
}

/* =========================================================================
 * TZ PAS SMC64 Sequence & Full WPSS Boot / Shutdown (Spec 01 Sec 3 & 4.4)
 * ========================================================================= */

/* No SCM interrupt resource is assigned to WPSS. Consume an already
 * pending wake only for the queue named by this sleeping transaction.
 * A missing or foreign wake cannot authorize WAITQ_RESUME. */
static int UkePilWakePending(UKE_PIL_CTX *ctx, UINT32 queue)
{
    UKE_SMC_RESULT wake;
    UkePilZeroMem(&wake, (UINT32)sizeof(wake));
    wake.R0 = UKE_SMC_NOT_SUPPORTED;
    ctx->Ops.SmcInvoke(UKE_SCM_WAITQ_GET_CONTEXT, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, &wake);
    ctx->Diag.WakeQueryStatus = (UINT32)wake.R0;
    if (wake.R0 || wake.R1 != queue ||
        (wake.R2 != UKE_SCM_WAKE_ONE && wake.R2 != UKE_SCM_WAKE_ALL)) {
        return 0;
    }
    ctx->Diag.LastWakeFlags = (UINT32)wake.R2;
    return 1;
}

UINT32 UkePilSmcCall(
    UKE_PIL_CTX *ctx,
    UINT32 cmdId,
    UINT64 paramId,
    UINT64 arg0,
    UINT64 arg1,
    UINT64 arg2,
    UKE_SMC_RESULT *outRes
)
{
    UINT64 fn64 = UkeSmcMakeFnId64(UKE_SCM_SVC_PIL, cmdId);
    UINT32 continuations = 0U;
    UKE_SMC_RESULT res;
    UINT32 attempt;

    if (ctx == 0 || ctx->Ops.SmcInvoke == 0) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }

    attempt = 0U;
    for (;;) {
        UkePilZeroMem(&res, (UINT32)sizeof(res));
        res.R0 = UKE_SMC_NOT_SUPPORTED;

        ctx->Ops.SmcInvoke(fn64, paramId, arg0, arg1, arg2, 0ULL, &res);
        ctx->Diag.LastSmcResult = res;
        ctx->Diag.SmcPending = res.R0 == UKE_SCM_INTERRUPTED ||
            res.R0 == UKE_SCM_WAITQ_SLEEP || res.R0 == UKE_SCM_WAITQ_WAKE ||
            (continuations && (INT64)res.R0 == UKE_SCM_V2_EBUSY);
        if (outRes != 0) {
            *outRes = res;
        }

        /* X1 identifies the queue, X2 identifies the suspended call.
         * Continue that call under the same gate with metadata still pinned.
         * Only a terminal return carries a PAS result in X1. */
        if (res.R0 == UKE_SCM_WAITQ_WAKE || res.R0 == UKE_SCM_WAITQ_SLEEP) {
            UINT32 command;
            ctx->Diag.LastWakeQueue = (UINT32)res.R1;
            if (continuations == UKE_SCM_MAX_CONTINUATIONS) {
                break;
            }
            ++continuations;
            if (res.R0 == UKE_SCM_WAITQ_SLEEP) {
                ++ctx->Diag.SmcSleeps;
                if (!UkePilWakePending(ctx, (UINT32)res.R1)) {
                    break;
                }
                ++ctx->Diag.SmcResumes;
                command = UKE_SCM_WAITQ_RESUME;
            } else {
                ctx->Diag.LastWakeFlags = (UINT32)res.R3;
                ++ctx->Diag.SmcWakeAcks;
                command = UKE_SCM_WAITQ_ACK;
            }
            fn64 = UkeSmcMakeFnId64(UKE_SCM_SVC_WAITQ, command);
            paramId = UkeSmcMakeParamId(1U, UKE_SCM_ARG_VAL, 0U, 0U, 0U);
            arg0 = (UINT32)res.R2;
            arg1 = 0ULL;
            arg2 = 0ULL;
            continue;
        }
        if ((INT64)res.R0 != UKE_SCM_V2_EBUSY) {
            /* SCM transport and the PAS operation have independent status. */
            return (res.R0 == 0ULL && res.R1 == 0ULL) ? UKE_PIL_OK : UKE_PIL_ERR_SMC_AUTH_RESET;
        }

        if (attempt == UKE_SCM_EBUSY_MAX_RETRIES) {
            break;
        }
        ++attempt;
        {
            UINT64 dummyUs = 0ULL;
            ctx->Diag.SmcEbusyRetries++;
            UkePilDelayStep(&ctx->Ops, UKE_SCM_EBUSY_DELAY_MS * 1000U, &dummyUs);
        }
    }

    return UKE_PIL_ERR_SMC_AUTH_RESET;
}

/* PAS stops the processor, but its SMEM partition survives a PnP restart.
 * Withdraw old TX data before WPSS can read it. The peer resets the other
 * two cursors itself. A first boot has no descriptor until GLINK init. */
static UINT32 UkePilPrepareGlink(UKE_PIL_CTX *ctx, UINT32 *descOffset)
{
    UINT32 size;
    UINT32 cached;
    UINT32 err = UkeSmemGetItem(ctx->SmemBase, ctx->SmemSize, UKE_SMEM_ITEM_GLINK_DESC,
                                0U, descOffset, &size, &cached);
    if (err == UKE_PIL_ERR_SMEM_NOT_FOUND) {
        *descOffset = 0U;
        return UKE_PIL_OK;
    }
    if (err != UKE_PIL_OK) {
        return err;
    }
    if (size < UKE_GLINK_DESC_SIZE || cached != 0U) {
        return UKE_PIL_ERR_SMEM_CORRUPT;
    }
    ctx->Diag.PreviousTxTail = UkePilReadU32(ctx->SmemBase, *descOffset + UKE_GLINK_TX_TAIL);
    ctx->Diag.PreviousRxHead = UkePilReadU32(ctx->SmemBase, *descOffset + UKE_GLINK_RX_HEAD);
    UkePilWriteU32(ctx->SmemBase, *descOffset + UKE_GLINK_TX_HEAD, 0U);
    UkePilWriteU32(ctx->SmemBase, *descOffset + UKE_GLINK_RX_TAIL, 0U);
    UkePilBarrier();
    return UKE_PIL_OK;
}

static UINT32 UkePilStartImage(
    UKE_PIL_CTX *ctx,
    const UINT8 *mdtData,
    UINT32 mdtSize
)
{
    UKE_PIL_ELF_PLAN plan;
    void *metaVa = 0;
    UINT64 metaPa = 0ULL;
    volatile UINT8 *pilRamVa = 0;
    UKE_SMC_RESULT smcRes;
    UINT32 err;
    UINT32 glinkDesc = 0U;

    if (ctx == 0 || ctx->FirmwareRunning != 0U || mdtData == 0 || mdtSize < 52U ||
        ctx->Ops.SmcInvoke == 0 ||
        ctx->Ops.AllocMetaBuf == 0 ||
        ctx->Ops.FreeMetaBuf == 0 ||
        ctx->Ops.MapPilRam == 0 ||
        ctx->Ops.UnmapPilRam == 0 ||
        ctx->Ops.ReadSegment == 0) {
        return UkePilFail(ctx, 10U, UKE_PIL_ERR_INVALID_PARAM);
    }

    UkePilZeroMem(&ctx->Diag, (UINT32)sizeof(ctx->Diag));
    ctx->Smp2pInOffset      = 0U;
    ctx->Smp2pNegotiated    = 0U;
    ctx->Smp2pFeatures      = 0U;
    ctx->PrevSlaveKernelVal = 0U;
    ctx->HandoverDelivered  = 0U;

    /* Step 1: Parse ELF32 wpss.mdt and verify fit in 0x9BB00000 (+0x01900000) */
    err = UkePilParseMdt(mdtData, mdtSize, &plan);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 11U, err);
    }

    err = UkePilPrepareGlink(ctx, &glinkDesc);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 22U, err);
    }

    ctx->PreparedDesc = glinkDesc;
    /* Step 2: Allocate & initialize outbound SMP2P 0x268 BEFORE WPSS boots */
    err = UkeSmp2pInitOutbound(ctx);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 12U, err);
    }

    /* Step 3: Allocate page-aligned contiguous metadata buffer & copy wpss.mdt */
    err = ctx->Ops.AllocMetaBuf(ctx->Ops.UserCtx, mdtSize, &metaVa, &metaPa);
    if (err != 0U || metaVa == 0 || metaPa == 0ULL) {
        return UkePilFail(ctx, 13U, UKE_PIL_ERR_META_ALLOC_FAILED);
    }
    UkePilCopyMem(metaVa, mdtData, mdtSize);
    if (ctx->Ops.DcCivacRange != 0) {
        ctx->Ops.DcCivacRange(ctx->Ops.UserCtx, metaVa, (UINT64)mdtSize);
    }
    UkePilBarrier();

    /* Step 4: PAS_INIT_IMAGE(6, meta_pa) -- KEEP meta_pa PINNED until AFTER PAS_AUTH_AND_RESET! */
    err = UkePilSmcCall(
        ctx,
        UKE_SCM_PIL_PAS_INIT_IMAGE,
        UkeSmcMakeParamId(2U, UKE_SCM_ARG_VAL, UKE_SCM_ARG_RW, 0U, 0U), /* 0x82 */
        (UINT64)UKE_PAS_ID_WPSS,
        metaPa,
        0ULL,
        &smcRes
    );
    if (err != UKE_PIL_OK) {
        ctx->Ops.FreeMetaBuf(ctx->Ops.UserCtx, metaVa, metaPa, mdtSize);
        return UkePilFail(ctx, 14U, UKE_PIL_ERR_SMC_INIT_IMAGE);
    }

    /* Step 5: PAS_MEM_SETUP(6, 0x9BB00000, 0x01900000) */
    err = UkePilSmcCall(
        ctx,
        UKE_SCM_PIL_PAS_MEM_SETUP,
        UkeSmcMakeParamId(3U, UKE_SCM_ARG_VAL, UKE_SCM_ARG_VAL, UKE_SCM_ARG_VAL, 0U), /* 0x03 */
        (UINT64)UKE_PAS_ID_WPSS,
        UKE_WPSS_PIL_MEM_PHYS,
        (UINT64)UKE_WPSS_PIL_MEM_SIZE,
        &smcRes
    );
    if (err != UKE_PIL_OK) {
        ctx->Ops.FreeMetaBuf(ctx->Ops.UserCtx, metaVa, metaPa, mdtSize);
        return UkePilFail(ctx, 15U, UKE_PIL_ERR_SMC_MEM_SETUP);
    }

    /* Step 6: Map 0x9BB00000 (25 MiB), zero-fill, load b01..b10 (skip seg 11) */
    err = ctx->Ops.MapPilRam(ctx->Ops.UserCtx, UKE_WPSS_PIL_MEM_PHYS, UKE_WPSS_PIL_MEM_SIZE, &pilRamVa);
    if (err != 0U || pilRamVa == 0) {
        ctx->Ops.FreeMetaBuf(ctx->Ops.UserCtx, metaVa, metaPa, mdtSize);
        return UkePilFail(ctx, 16U, UKE_PIL_ERR_RAM_MAP_FAILED);
    }

    err = UkePilLoadSegments(
        &plan,
        pilRamVa,
        UKE_WPSS_PIL_MEM_SIZE,
        ctx->Ops.ReadSegment,
        ctx->Ops.UserCtx,
        &ctx->Diag.SegmentsLoaded,
        &ctx->Diag.TotalBytesCopied,
        &ctx->Diag.TotalBytesZeroed
    );

    /*
     * Step 7 (CRITICAL Spec 01 Sec 3.3):
     * Flush D-cache to PoC (dc civac) AND UNMAP 0x9BB00000 BEFORE PAS_AUTH_AND_RESET
     * so no dirty/speculative HLOS cache lines remain when TZ XPU locks WPSS RAM!
     */
    if (ctx->Ops.DcCivacRange != 0) {
        ctx->Ops.DcCivacRange(ctx->Ops.UserCtx, (void *)pilRamVa, (UINT64)UKE_WPSS_PIL_MEM_SIZE);
    }
    UkePilBarrier();
    ctx->Ops.UnmapPilRam(ctx->Ops.UserCtx, pilRamVa, UKE_WPSS_PIL_MEM_SIZE);
    pilRamVa = 0;

    if (err != UKE_PIL_OK) {
        ctx->Ops.FreeMetaBuf(ctx->Ops.UserCtx, metaVa, metaPa, mdtSize);
        return UkePilFail(ctx, 17U, err);
    }

    /* Step 8: PAS_AUTH_AND_RESET(6) with -12 EBUSY retry 21 x 30 ms */
    err = UkePilSmcCall(
        ctx,
        UKE_SCM_PIL_PAS_AUTH_AND_RESET,
        UkeSmcMakeParamId(1U, UKE_SCM_ARG_VAL, 0U, 0U, 0U), /* 0x01 */
        (UINT64)UKE_PAS_ID_WPSS,
        0ULL,
        0ULL,
        &smcRes
    );

    /* Step 9: Free metadata buffer ONLY AFTER PAS_AUTH_AND_RESET returns! */
    ctx->Ops.FreeMetaBuf(ctx->Ops.UserCtx, metaVa, metaPa, mdtSize);
    metaVa = 0;

    if (err != UKE_PIL_OK) {
        /*
         * Auth/reset failed. Do NOT issue PAS_SHUTDOWN here: UkePilBoot() runs
         * under the caller's device lock, and a second synchronous SMC on the
         * failure path can stall inside EL3 with that lock held. The caller
         * marks the PIL state not-booted and uses the QMP/VRM power-off path.
         */
        return UkePilFail(ctx, 18U, UKE_PIL_ERR_SMC_AUTH_RESET);
    }

    ctx->FirmwareRunning = 1U;

    return UKE_PIL_OK;
}

/* Called under the device wait lock, outside the PAS gate. Separate the
 * firmware signal from successful release so a retry can finish a partial
 * withdrawal without replaying the boot sequence. */
static UINT32 UkePilDeliverHandover(UKE_PIL_CTX *ctx)
{
    ctx->Diag.HandoverReceived = 1U;
    if (ctx->Ops.OnHandover != 0) {
        ctx->Diag.HandoverCallbackRan = 1U;
        if (ctx->Ops.OnHandover(ctx->Ops.UserCtx) != 0U) {
            return UkePilFail(ctx, 25U, UKE_PIL_ERR_HANDOVER);
        }
    }
    ctx->HandoverDelivered = 1U;
    ctx->Diag.LastError = UKE_PIL_OK;
    return UKE_PIL_OK;
}

UINT32 UkePilPollHandover(UKE_PIL_CTX *ctx)
{
    UKE_SMP2P_IN_STATE state;
    UINT32 err;
    if (!ctx || !ctx->FirmwareRunning || !ctx->Diag.ReadyReceived) {
        return UKE_PIL_ERR_INVALID_PARAM;
    }
    if (ctx->HandoverDelivered) {
        return UKE_PIL_OK;
    }
    err = UkeSmp2pPollInbound(ctx, &state);
    if (err != UKE_PIL_OK) {
        return err;
    }
    if (!state.SlaveKernelFound || state.Fatal || state.StopAck || state.ShutdownAck ||
        (!state.Handover && !ctx->Diag.HandoverReceived)) {
        return UKE_PIL_OK;
    }
    return UkePilDeliverHandover(ctx);
}

UINT32 UkePilBoot(UKE_PIL_CTX *ctx, const UINT8 *mdtData, UINT32 mdtSize)
{
    UINT32 err;
    UINT32 bootTimeoutMs;
    UINT32 glinkDesc = 0U;
    UINT64 fallbackUs = 0ULL;
    UINT64 startUs;
    UINT64 deadlineUs;
    UINT64 readyTimeUs = 0ULL;

    if (!ctx || !ctx->Ops.AcquirePas || !ctx->Ops.ReleasePas || ctx->FirmwareRunning) {
        return UkePilFail(ctx, 10U, UKE_PIL_ERR_INVALID_PARAM);
    }
    err = ctx->Ops.AcquirePas(ctx->Ops.UserCtx, UKE_PIL_PAS_WAIT_MS);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 24U, err);
    }
    if (ctx->Ops.Cancelled && ctx->Ops.Cancelled(ctx->Ops.UserCtx)) {
        ctx->Ops.ReleasePas(ctx->Ops.UserCtx);
        return UkePilFail(ctx, 24U, UKE_PIL_ERR_CANCELLED);
    }
    err = UkePilStartImage(ctx, mdtData, mdtSize);
    ctx->Ops.ReleasePas(ctx->Ops.UserCtx);
    if (err != UKE_PIL_OK) {
        return err;
    }
    glinkDesc = ctx->PreparedDesc;

    /* Step 10: Wait up to 5000 ms for inbound SMP2P 0x269 "slave-kernel" ready & handover */
    bootTimeoutMs = (ctx->BootTimeoutMs == 0U || ctx->BootTimeoutMs > UKE_PIL_BOOT_TIMEOUT_MS)
        ? UKE_PIL_BOOT_TIMEOUT_MS
        : ctx->BootTimeoutMs;
    startUs    = UkePilNowUs(&ctx->Ops, fallbackUs);
    deadlineUs = startUs + ((UINT64)bootTimeoutMs * 1000ULL);

    for (;;) {
        UKE_SMP2P_IN_STATE inSt;
        UINT64 nowUs;

        if (ctx->Ops.CheckWdogFired != 0 && ctx->Ops.CheckWdogFired(ctx->Ops.UserCtx) != 0U) {
            (void)UkePilReadCrashReason(
                ctx->SmemBase,
                ctx->SmemSize,
                ctx->Diag.CrashReason,
                (UINT32)sizeof(ctx->Diag.CrashReason),
                &ctx->Diag.CrashReasonLen
            );
            return UkePilFail(ctx, 19U, UKE_PIL_ERR_WDOG_FIRED);
        }

        if (ctx->Ops.Cancelled && ctx->Ops.Cancelled(ctx->Ops.UserCtx)) {
            return UkePilFail(ctx, 24U, UKE_PIL_ERR_CANCELLED);
        }
        err = UkeSmp2pPollInbound(ctx, &inSt);
        if (err != UKE_PIL_OK) {
            return UkePilFail(ctx, 23U, err);
        }

        if (inSt.Fatal != 0U) {
            (void)UkePilReadCrashReason(
                ctx->SmemBase,
                ctx->SmemSize,
                ctx->Diag.CrashReason,
                (UINT32)sizeof(ctx->Diag.CrashReason),
                &ctx->Diag.CrashReasonLen
            );
            return UkePilFail(ctx, 20U, UKE_PIL_ERR_WPSS_FATAL);
        }

        /* A retained READY + HANDOVER can coexist with the old STOP_ACK.
         * No TX is pending before VERSION, so a nonzero peer tail still
         * belongs to the previous boot. Do not replay that FIFO as WLFW. */
        if (inSt.StopAck != 0U || inSt.ShutdownAck != 0U ||
            (glinkDesc != 0U && UkePilReadU32(ctx->SmemBase, glinkDesc + UKE_GLINK_TX_TAIL) != 0U)) {
            ctx->Diag.RestartWaitPolls++;
        } else {
            if (inSt.Handover != 0U) {
                ctx->Diag.HandoverReceived = 1U;
            }

            if (inSt.Ready != 0U && ctx->Diag.ReadyReceived == 0U) {
                ctx->Diag.ReadyReceived = 1U;
                readyTimeUs = UkePilNowUs(&ctx->Ops, fallbackUs);
            }

            if (ctx->Diag.ReadyReceived != 0U && ctx->Diag.HandoverReceived != 0U) {
                return UkePilDeliverHandover(ctx);
            }
        }

        nowUs = UkePilNowUs(&ctx->Ops, fallbackUs);
        /* If ready already arrived, allow grace window for handover then succeed */
        if (ctx->Diag.ReadyReceived != 0U &&
            (nowUs >= deadlineUs || (nowUs - readyTimeUs) >= ((UINT64)UKE_PIL_HANDOVER_GRACE_MS * 1000ULL))) {
            break;
        }

        if (nowUs >= deadlineUs) {
            (void)UkePilReadCrashReason(
                ctx->SmemBase,
                ctx->SmemSize,
                ctx->Diag.CrashReason,
                (UINT32)sizeof(ctx->Diag.CrashReason),
                &ctx->Diag.CrashReasonLen
            );
            return UkePilFail(ctx, 21U, UKE_PIL_ERR_BOOT_TIMEOUT);
        }

        UkePilDelayStep(&ctx->Ops, UKE_PIL_POLL_STEP_US, &fallbackUs);
    }

    ctx->Diag.LastError = UKE_PIL_OK;
    return UKE_PIL_OK;
}

/*
 * TRUE only when inbound SMP2P 0x269 was observed with the "slave-kernel"
 * entry present. A poll that returned UKE_PIL_OK while the item is still being
 * created (no magic/version) has ItemFound == 0 and MUST NOT be read as a 0
 * stop-ack value.
 */
static int UkeSmp2pInStateVisible(const UKE_SMP2P_IN_STATE *State)
{
    return (State != 0 && State->ItemFound != 0U && State->SlaveKernelFound != 0U);
}

/*
 * Phase 1 of WPSS shutdown: assert SMP2P outbound "master-kernel" stop and
 * require a VISIBLE stop-ack 0->1 edge on WPSS "slave-kernel" bit 3 within
 * StopTimeoutMs, then clear the outbound stop bit. Returns UKE_PIL_OK only
 * when that edge was observed.
 *
 * Visibility contract (see uke_wpss_pil.h):
 *  - If the inbound 0x269 item is not visible before the request, its
 *    pre-state is UNKNOWN, not 0. UkePilStop() fails with
 *    UKE_PIL_ERR_STOP_ACK_UNKNOWN and does not assert the stop request.
 *  - A visible stop-ack bit already 1 before the request is STALE: it cannot
 *    acknowledge this request. The stop request is still asserted and then
 *    cleared, and the call fails with UKE_PIL_ERR_STOP_ACK_STALE without
 *    waiting for a fall/rise transition (a pre-state of 0 is required).
 *  - After the request, only a visible 1 counts; invisible samples are
 *    ignored instead of being read as a low. No visible 1 within the timeout
 *    yields UKE_PIL_ERR_STOP_TIMEOUT.
 *
 * Any failure here means the firmware/GLINK path is unresponsive or not
 * trustworthy. Do not issue PAS_SHUTDOWN or release runtime supplies and
 * mappings until a cooperative stop can be confirmed.
 */
UINT32 UkePilStop(UKE_PIL_CTX *ctx)
{
    UKE_SMP2P_IN_STATE preState;
    UINT32 stopTimeoutMs;
    UINT32 preErr;
    UINT32 staleAck;
    UINT64 fallbackUs = 0ULL;
    UINT64 deadlineUs;

    if (ctx == 0 || ctx->Ops.SmcInvoke == 0) {
        return UkePilFail(ctx, 30U, UKE_PIL_ERR_INVALID_PARAM);
    }

    ctx->Diag.StopAckReceived = 0U;
    ctx->Diag.StopAckStale    = 0U;

    if (ctx->Smp2pOutOffset == 0U) {
        /* No outbound SMP2P item means there is no way to request a stop. */
        return UkePilFail(ctx, 32U, UKE_PIL_ERR_SMP2P_NOT_INIT);
    }

    /* Capture the pre-request stop-ack value BEFORE asserting the outbound
     * stop. The item must be visible: "not found / still initializing" is an
     * unknown pre-state, NOT an observed 0, and must never be converted into
     * a 0->1 edge by the first 1 the firmware happens to publish later. */
    UkePilZeroMem(&preState, (UINT32)sizeof(preState));
    preErr = UkeSmp2pPollInbound(ctx, &preState);
    if (preErr != UKE_PIL_OK || UkeSmp2pInStateVisible(&preState) == 0) {
        /* Do not assert a stop we cannot observe the acknowledgement for. */
        return UkePilFail(ctx, 35U, UKE_PIL_ERR_STOP_ACK_UNKNOWN);
    }
    staleAck = (preState.StopAck != 0U) ? 1U : 0U;
    ctx->Diag.StopAckStale = staleAck;

    /* Step 1: Assert outbound SMP2P 0x268 "master-kernel" bit 0 (stop) + kick IPCC (0x18, 2) */
    (void)UkeSmp2pUpdateOutboundBits(
        ctx,
        UKE_SMP2P_OUT_IDX_MASTER_KERNEL,
        UKE_SMP2P_OUT_BIT_STOP,
        UKE_SMP2P_OUT_BIT_STOP
    );

    if (staleAck != 0U) {
        /* A visible 1 before the request can never acknowledge this request:
         * only a visible 0 before it can. Ask the firmware to stop anyway,
         * then clear the request and fail without waiting for an edge. */
        (void)UkeSmp2pUpdateOutboundBits(
            ctx,
            UKE_SMP2P_OUT_IDX_MASTER_KERNEL,
            UKE_SMP2P_OUT_BIT_STOP,
            0U
        );
        return UkePilFail(ctx, 34U, UKE_PIL_ERR_STOP_ACK_STALE);
    }

    /* Step 2: Require a visible 0->1 rising edge on inbound "slave-kernel"
     * bit 3. The pre-request 0 was observed above, so any visible 1 now is
     * the acknowledgement. Invisible samples are ignored: they are not lows. */
    stopTimeoutMs = (ctx->StopTimeoutMs == 0U || ctx->StopTimeoutMs > UKE_PIL_STOP_TIMEOUT_MS)
        ? UKE_PIL_STOP_TIMEOUT_MS
        : ctx->StopTimeoutMs;
    deadlineUs = UkePilNowUs(&ctx->Ops, fallbackUs) + ((UINT64)stopTimeoutMs * 1000ULL);

    for (;;) {
        UKE_SMP2P_IN_STATE inSt;
        UINT32 pollErr;

        UkePilZeroMem(&inSt, (UINT32)sizeof(inSt));
        pollErr = UkeSmp2pPollInbound(ctx, &inSt);
        if (pollErr == UKE_PIL_OK &&
            UkeSmp2pInStateVisible(&inSt) != 0 &&
            inSt.StopAck != 0U) {
            ctx->Diag.StopAckReceived = 1U;
            break;
        }
        if (UkePilNowUs(&ctx->Ops, fallbackUs) >= deadlineUs) {
            break;
        }
        UkePilDelayStep(&ctx->Ops, UKE_PIL_POLL_STEP_US, &fallbackUs);
    }

    /* Step 3: Clear outbound "master-kernel" bit 0 + kick IPCC (0x18, 2) */
    (void)UkeSmp2pUpdateOutboundBits(
        ctx,
        UKE_SMP2P_OUT_IDX_MASTER_KERNEL,
        UKE_SMP2P_OUT_BIT_STOP,
        0U
    );

    if (ctx->Diag.StopAckReceived == 0U) {
        return UkePilFail(ctx, 32U, UKE_PIL_ERR_STOP_TIMEOUT);
    }

    return UKE_PIL_OK;
}

/*
 * Phase 2 of WPSS shutdown: SMC64 PAS_SHUTDOWN(6). Only valid after
 * UkePilStop() observed the stop-ack. Callers must invoke this WITHOUT
 * holding the KMDF device lock so an EL3 stall cannot wedge PnP/WDI threads.
 */
UINT32 UkePilPasShutdown(UKE_PIL_CTX *ctx)
{
    UKE_SMC_RESULT smcRes;
    UINT32 err;

    if (ctx == 0 || ctx->Ops.SmcInvoke == 0) {
        return UkePilFail(ctx, 30U, UKE_PIL_ERR_INVALID_PARAM);
    }

    if (ctx->Diag.StopAckReceived == 0U) {
        /* Refuse PAS_SHUTDOWN without a cooperative stop-ack (see UkePilStop). */
        return UkePilFail(ctx, 33U, UKE_PIL_ERR_STOP_TIMEOUT);
    }

    if (!ctx->Ops.AcquirePas || !ctx->Ops.ReleasePas) {
        return UkePilFail(ctx, 30U, UKE_PIL_ERR_INVALID_PARAM);
    }
    err = ctx->Ops.AcquirePas(ctx->Ops.UserCtx,
        ctx->PasStopBudgetMs && ctx->PasStopBudgetMs < UKE_PIL_PAS_WAIT_MS
            ? ctx->PasStopBudgetMs : UKE_PIL_PAS_WAIT_MS);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 34U, err);
    }
    err = UkePilSmcCall(
        ctx,
        UKE_SCM_PIL_PAS_SHUTDOWN,
        UkeSmcMakeParamId(1U, UKE_SCM_ARG_VAL, 0U, 0U, 0U),
        (UINT64)UKE_PAS_ID_WPSS,
        0ULL,
        0ULL,
        &smcRes
    );
    ctx->Ops.ReleasePas(ctx->Ops.UserCtx);
    if (err != UKE_PIL_OK) {
        return UkePilFail(ctx, 31U, UKE_PIL_ERR_SMC_SHUTDOWN);
    }

    ctx->Diag.LastError = UKE_PIL_OK;
    ctx->FirmwareRunning = 0U;
    return UKE_PIL_OK;
}

UINT32 UkePilShutdown(UKE_PIL_CTX *ctx)
{
    UINT32 err = UkePilStop(ctx);
    if (err != UKE_PIL_OK) {
        return err;
    }
    return UkePilPasShutdown(ctx);
}
