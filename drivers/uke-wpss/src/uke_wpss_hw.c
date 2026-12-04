// SPDX-License-Identifier: MIT
#include "uke_wpss_hw.h"

/*
 * Safe little-endian MMIO readers (100% read-only -- ZERO hardware register writes).
 * On ARM64 Windows, MmNonCached maps Device_nGnRnE where unaligned multi-byte
 * loads can fault; fall back to smaller aligned loads if an offset is unaligned.
 */
static UINT8 UkeReadMmioU8(const volatile UINT8 *base, UINT32 offset)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    return READ_REGISTER_UCHAR((volatile UCHAR *)(base + offset));
#else
    return base[offset];
#endif
}

static UINT16 UkeReadMmioU16(const volatile UINT8 *base, UINT32 offset)
{
    if ((offset & 1U) == 0U) {
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        return (UINT16)READ_REGISTER_USHORT((volatile USHORT *)(base + offset));
#else
        return *(const volatile UINT16 *)(base + offset);
#endif
    } else {
        UINT16 b0 = (UINT16)UkeReadMmioU8(base, offset + 0U);
        UINT16 b1 = (UINT16)UkeReadMmioU8(base, offset + 1U);
        return (UINT16)(b0 | (UINT16)(b1 << 8U));
    }
}

static UINT32 UkeReadMmioU32(const volatile UINT8 *base, UINT32 offset)
{
    if ((offset & 3U) == 0U) {
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
        return (UINT32)READ_REGISTER_ULONG((volatile ULONG *)(base + offset));
#else
        return *(const volatile UINT32 *)(base + offset);
#endif
    } else {
        UINT32 b0 = (UINT32)UkeReadMmioU8(base, offset + 0U);
        UINT32 b1 = (UINT32)UkeReadMmioU8(base, offset + 1U);
        UINT32 b2 = (UINT32)UkeReadMmioU8(base, offset + 2U);
        UINT32 b3 = (UINT32)UkeReadMmioU8(base, offset + 3U);
        return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
    }
}

static void UkeZeroBytes(void *ptr, UINT32 size)
{
    UINT8 *p = (UINT8 *)ptr;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        p[i] = 0U;
    }
}

static void UkeCopyCmdDbKey8(char dst[8], const char *src)
{
    UINT32 i;
    for (i = 0U; i < 8U; ++i) {
        dst[i] = '\0';
    }
    if (src == 0) {
        return;
    }
    for (i = 0U; i < 8U && src[i] != '\0'; ++i) {
        dst[i] = src[i];
    }
}

int UkeWpssRangesOverlap64(UINT64 baseA, UINT64 lenA, UINT64 baseB, UINT64 lenB)
{
    UINT64 endA;
    UINT64 endB;

    if (lenA == 0ULL || lenB == 0ULL) {
        return 0;
    }
    if (baseA > (~0ULL - lenA) || baseB > (~0ULL - lenB)) {
        return 1; /* reject address overflow fail-safely */
    }
    endA = baseA + lenA;
    endB = baseB + lenB;
    return (baseA < endB && baseB < endA) ? 1 : 0;
}

int UkeWpssIsForbiddenPhysRange(UINT64 physAddr, UINT32 length)
{
    if (length == 0U) {
        return 1;
    }
    if (physAddr > (~0ULL - (UINT64)length)) {
        return 1;
    }
    if (UkeWpssRangesOverlap64(physAddr, (UINT64)length, UKE_FORBIDDEN_WPSS_BASE, UKE_FORBIDDEN_WPSS_SPAN) != 0) {
        return 1;
    }
    if (UkeWpssRangesOverlap64(physAddr, (UINT64)length, UKE_FORBIDDEN_MSA_BASE, UKE_FORBIDDEN_MSA_SPAN) != 0) {
        return 1;
    }
    return 0;
}

int UkeWpssIsValidSmmuRoMapRange(UINT64 physAddr, UINT32 mapLength)
{
    if (physAddr != UKE_WPSS_SMMU_PHYS_BASE) {
        return 0;
    }
    if (mapLength == 0U || mapLength > UKE_WPSS_SMMU_RO_MAP_SPAN) {
        return 0;
    }
    return 1;
}

UINT64 UkeSmcMakeFnId64(UINT32 svcId, UINT32 cmdId)
{
    return UKE_SMC64_SIP_STD_BASE |
           (((UINT64)(svcId & 0xFFU)) << 8U) |
           ((UINT64)(cmdId & 0xFFU));
}

UINT64 UkeSmcMakeFnId32(UINT32 svcId, UINT32 cmdId)
{
    return UKE_SMC32_SIP_STD_BASE |
           (((UINT64)(svcId & 0xFFU)) << 8U) |
           ((UINT64)(cmdId & 0xFFU));
}

UINT64 UkeSmcMakeParamId(UINT32 argCount, UINT32 t0, UINT32 t1, UINT32 t2, UINT32 t3)
{
    return ((UINT64)(argCount & 0xFU)) |
           (((UINT64)(t0 & 0x3U)) << 4U) |
           (((UINT64)(t1 & 0x3U)) << 6U) |
           (((UINT64)(t2 & 0x3U)) << 8U) |
           (((UINT64)(t3 & 0x3U)) << 10U);
}

void UkeSmcGetProbeDescriptors(UKE_SMC_PROBE_DESC outDescs[UKE_WPSS_SMC_PROBE_COUNT])
{
    UINT64 param1Val = UkeSmcMakeParamId(1U, UKE_SCM_ARG_VAL, 0U, 0U, 0U);

    /* 1) IS_CALL_AVAIL(0x06, 0x01): param_id=0x1, arg0=0x02000207 (PAS_IS_SUPPORTED) */
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP].SvcId   = UKE_SCM_SVC_INFO;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP].CmdId   = UKE_SCM_INFO_IS_CALL_AVAIL;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP].ParamId = param1Val;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP].Arg0    =
        UkeSmcMakeFnId32(UKE_SCM_SVC_PIL, UKE_SCM_PIL_PAS_IS_SUPPORTED);

    /* 2) IS_CALL_AVAIL(0x06, 0x01): param_id=0x1, arg0=0x02000201 (PAS_INIT_IMAGE) */
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT].SvcId   = UKE_SCM_SVC_INFO;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT].CmdId   = UKE_SCM_INFO_IS_CALL_AVAIL;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT].ParamId = param1Val;
    outDescs[UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT].Arg0    =
        UkeSmcMakeFnId32(UKE_SCM_SVC_PIL, UKE_SCM_PIL_PAS_INIT_IMAGE);

    /* 3) PAS_IS_SUPPORTED(0x02, 0x07): param_id=0x1, arg0=6 (WPSS) */
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_WPSS].SvcId   = UKE_SCM_SVC_PIL;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_WPSS].CmdId   = UKE_SCM_PIL_PAS_IS_SUPPORTED;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_WPSS].ParamId = param1Val;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_WPSS].Arg0    = UKE_PAS_ID_WPSS;

    /* 4) PAS_IS_SUPPORTED(0x02, 0x07): param_id=0x1, arg0=1 (ADSP) */
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_ADSP].SvcId   = UKE_SCM_SVC_PIL;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_ADSP].CmdId   = UKE_SCM_PIL_PAS_IS_SUPPORTED;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_ADSP].ParamId = param1Val;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_ADSP].Arg0    = UKE_PAS_ID_ADSP;

    /* 5) PAS_IS_SUPPORTED(0x02, 0x07): param_id=0x1, arg0=18 (CDSP) */
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_CDSP].SvcId   = UKE_SCM_SVC_PIL;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_CDSP].CmdId   = UKE_SCM_PIL_PAS_IS_SUPPORTED;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_CDSP].ParamId = param1Val;
    outDescs[UKE_WPSS_SMC_IDX_PAS_SUP_CDSP].Arg0    = UKE_PAS_ID_CDSP;
}

static UINT32 UkeSmcBoolResult(const UKE_WPSS_SMC_ENTRY *entry)
{
    return (entry->R0 == 0ULL && entry->R1 != 0ULL) ? 1U : 0U;
}

void UkeSmcExecuteProbeSet(
    UKE_SMC_INVOKER_FN invoker,
    UINT32 probeCount,
    UKE_WPSS_SMC_REPORT *outReport
)
{
    UKE_SMC_PROBE_DESC descs[UKE_WPSS_SMC_PROBE_COUNT];
    UINT32 i;

    if (outReport == 0) {
        return;
    }

    UkeZeroBytes(outReport, (UINT32)sizeof(*outReport));

    outReport->Version    = UKE_WPSS_IOCTL_VERSION;
    outReport->StructSize = (UINT32)sizeof(UKE_WPSS_SMC_REPORT);
    outReport->EntryCount = UKE_WPSS_SMC_PROBE_COUNT;
    outReport->ProbeCount = probeCount;

    if (invoker == 0) {
        return;
    }

    UkeSmcGetProbeDescriptors(descs);

    for (i = 0U; i < UKE_WPSS_SMC_PROBE_COUNT; ++i) {
        UKE_WPSS_SMC_ENTRY *ent = &outReport->Entries[i];
        UKE_SMC_RESULT res64;
        UKE_SMC_RESULT res32;
        UINT64 fn64 = UkeSmcMakeFnId64(descs[i].SvcId, descs[i].CmdId);

        res64.R0 = UKE_SMC_NOT_SUPPORTED;
        res64.R1 = 0ULL;
        res64.R2 = 0ULL;
        res64.R3 = 0ULL;
        res64.Retries = 0U;
        res64.Reserved = 0U;

        ent->SvcId   = descs[i].SvcId;
        ent->CmdId   = descs[i].CmdId;
        ent->ParamId = descs[i].ParamId;
        ent->Arg0    = descs[i].Arg0;

        invoker(fn64, descs[i].ParamId, descs[i].Arg0, 0ULL, 0ULL, 0ULL, &res64);

        ent->FnIdUsed     = fn64;
        ent->R0           = res64.R0;
        ent->R1           = res64.R1;
        ent->R2           = res64.R2;
        ent->R3           = res64.R3;
        ent->ModeUsed     = UKE_WPSS_SMC_MODE_SMC64;
        ent->FallbackUsed = 0U;
        ent->Retries      = res64.Retries;
        ent->Smc64Retries = res64.Retries;

        if (res64.R0 == UKE_SMC_NOT_SUPPORTED) {
            UINT64 fn32 = UkeSmcMakeFnId32(descs[i].SvcId, descs[i].CmdId);

            res32.R0 = UKE_SMC_NOT_SUPPORTED;
            res32.R1 = 0ULL;
            res32.R2 = 0ULL;
            res32.R3 = 0ULL;
            res32.Retries = 0U;
            res32.Reserved = 0U;

            invoker(fn32, descs[i].ParamId, descs[i].Arg0, 0ULL, 0ULL, 0ULL, &res32);

            ent->FnIdUsed     = fn32;
            ent->R0           = res32.R0;
            ent->R1           = res32.R1;
            ent->R2           = res32.R2;
            ent->R3           = res32.R3;
            ent->ModeUsed     = UKE_WPSS_SMC_MODE_SMC32;
            ent->FallbackUsed = 1U;
            ent->Retries      = res32.Retries;
        }
    }

    outReport->AvailPasSup   = UkeSmcBoolResult(&outReport->Entries[UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP]);
    outReport->AvailPasInit  = UkeSmcBoolResult(&outReport->Entries[UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT]);
    outReport->WpssSupported = UkeSmcBoolResult(&outReport->Entries[UKE_WPSS_SMC_IDX_PAS_SUP_WPSS]);
    outReport->AdspSupported = UkeSmcBoolResult(&outReport->Entries[UKE_WPSS_SMC_IDX_PAS_SUP_ADSP]);
    outReport->CdspSupported = UkeSmcBoolResult(&outReport->Entries[UKE_WPSS_SMC_IDX_PAS_SUP_CDSP]);
}

static void UkeRecordWpssItem(
    UKE_WPSS_INFO *info,
    UINT16 itemId,
    UINT32 cached,
    UINT32 smemOffset,
    UINT32 dataSize
)
{
    UKE_SMEM_ITEM_INFO *dst = 0;

    switch (itemId) {
    case UKE_SMEM_ITEM_GLINK_DESC:
        dst = &info->GlinkDesc;
        break;
    case UKE_SMEM_ITEM_GLINK_FIFO:
        dst = &info->GlinkFifo;
        break;
    case UKE_SMEM_ITEM_SMP2P_OUT: /* 0x268: outbound APPS->WPSS ("master-kernel") */
        dst = &info->Smp2pOut;
        break;
    case UKE_SMEM_ITEM_SMP2P_IN:  /* 0x269: inbound  WPSS->APPS ("slave-kernel") */
        dst = &info->Smp2pIn;
        break;
    default:
        return;
    }

    dst->Found      = 1U;
    dst->Cached     = cached;
    dst->SmemOffset = smemOffset;
    dst->DataSize   = dataSize;
}

static void UkeZeroItem(UKE_SMEM_ITEM_INFO *item)
{
    item->Found      = 0U;
    item->Cached     = 0U;
    item->SmemOffset = 0U;
    item->DataSize   = 0U;
}

UINT32 UkeSmemParseAndScan(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UKE_WPSS_INFO *info
)
{
    UINT32 tocOffset;
    UINT32 tocMagic;
    UINT32 tocVersion;
    UINT32 numEntries;
    UINT32 i;
    UINT32 partOff = 0U;
    UINT32 partSize = 0U;
    UINT32 partFlags = 0U;
    UINT32 partCacheline = 0U;
    UINT16 partHost0 = 0U;
    UINT16 partHost1 = 0U;
    int partFound = 0;

    UINT32 hdrMagic;
    UINT32 hdrHosts;
    UINT16 hdrHost0;
    UINT16 hdrHost1;
    UINT32 hdrSize;
    UINT32 freeUncached;
    UINT32 freeCached;
    UINT32 pos;
    UINT32 iter;
    UINT32 maxIters;

    if (info == 0) {
        return UKE_SMEM_ERR_BAD_SIZE;
    }

    /* Reset SMEM-derived fields while preserving IPCC/IRQ/resource/DiagStep fields */
    info->Flags &= ~(UKE_WPSS_INFO_FLAG_TOC_VALID |
                     UKE_WPSS_INFO_FLAG_WPSS_PART_FOUND |
                     UKE_WPSS_INFO_FLAG_WPSS_HDR_VALID);
    info->SmemTocOffset            = 0U;
    info->SmemTocMagic             = 0U;
    info->SmemTocVersion           = 0U;
    info->SmemTocNumEntries        = 0U;
    info->SmemTocValid             = 0U;
    info->WpssPartFound            = 0U;
    info->WpssPartFlags            = 0U;
    info->WpssPartOffset           = 0U;
    info->WpssPartSize             = 0U;
    info->WpssPartCacheline        = 0U;
    info->WpssPartHost0            = 0U;
    info->WpssPartHost1            = 0U;
    info->WpssHdrMagic             = 0U;
    info->WpssHdrValid             = 0U;
    info->WpssHdrSize              = 0U;
    info->WpssOffsetFreeUncached   = 0U;
    info->WpssOffsetFreeCached     = 0U;
    info->WpssUncachedItemsScanned = 0U;
    info->WpssCachedItemsScanned   = 0U;
    info->WpssScanError            = UKE_SMEM_ERR_NONE;
    UkeZeroItem(&info->GlinkDesc);
    UkeZeroItem(&info->GlinkFifo);
    UkeZeroItem(&info->Smp2pIn);
    UkeZeroItem(&info->Smp2pOut);

    if (smemBase == 0 || smemSize < (2U * UKE_SMEM_TOC_SIZE) || smemSize > UKE_WPSS_SMEM_SPAN) {
        info->WpssScanError = UKE_SMEM_ERR_BAD_SIZE;
        return info->WpssScanError;
    }

    /* TOC resides in the final 4 KiB page (+0x1FF000 for 2 MiB SMEM) */
    tocOffset = smemSize - UKE_SMEM_TOC_SIZE;
    info->SmemTocOffset = tocOffset;

    tocMagic   = UkeReadMmioU32(smemBase, tocOffset + 0x00U);
    tocVersion = UkeReadMmioU32(smemBase, tocOffset + 0x04U);
    numEntries = UkeReadMmioU32(smemBase, tocOffset + 0x08U);

    info->SmemTocMagic      = tocMagic;
    info->SmemTocVersion    = tocVersion;
    info->SmemTocNumEntries = numEntries;

    if (tocMagic != UKE_SMEM_TOC_MAGIC) {
        info->WpssScanError = UKE_SMEM_ERR_TOC_MAGIC;
        return info->WpssScanError;
    }
    if (tocVersion != UKE_SMEM_TOC_VERSION) {
        info->WpssScanError = UKE_SMEM_ERR_TOC_VERSION;
        return info->WpssScanError;
    }
    if (numEntries == 0U || numEntries > UKE_SMEM_TOC_MAX_ENTRIES) {
        info->WpssScanError = UKE_SMEM_ERR_TOC_ENTRIES;
        return info->WpssScanError;
    }

    info->SmemTocValid = 1U;
    info->Flags |= UKE_WPSS_INFO_FLAG_TOC_VALID;

    /* Locate APPS (0) <-> WPSS (13 / 0x0D) partition entry */
    for (i = 0U; i < numEntries; ++i) {
        UINT32 eOff = tocOffset + UKE_SMEM_TOC_HDR_SIZE + (i * UKE_SMEM_TOC_ENTRY_SIZE);
        UINT32 offVal   = UkeReadMmioU32(smemBase, eOff + 0x00U);
        UINT32 sizeVal  = UkeReadMmioU32(smemBase, eOff + 0x04U);
        UINT32 flagsVal = UkeReadMmioU32(smemBase, eOff + 0x08U);
        UINT32 hostsVal = UkeReadMmioU32(smemBase, eOff + 0x0CU);
        UINT32 clVal    = UkeReadMmioU32(smemBase, eOff + 0x10U);
        UINT16 h0 = (UINT16)(hostsVal & 0xFFFFU);
        UINT16 h1 = (UINT16)((hostsVal >> 16U) & 0xFFFFU);

        if ((h0 == UKE_SMEM_HOST_APPS && h1 == UKE_SMEM_HOST_WPSS) ||
            (h0 == UKE_SMEM_HOST_WPSS && h1 == UKE_SMEM_HOST_APPS)) {
            partFound     = 1;
            partOff       = offVal;
            partSize      = sizeVal;
            partFlags     = flagsVal;
            partCacheline = clVal;
            partHost0     = h0;
            partHost1     = h1;
            break;
        }
    }

    if (!partFound) {
        info->WpssScanError = UKE_SMEM_ERR_PART_NOT_FOUND;
        return info->WpssScanError;
    }

    info->WpssPartFound     = 1U;
    info->WpssPartFlags     = partFlags;
    info->WpssPartOffset    = partOff;
    info->WpssPartSize      = partSize;
    info->WpssPartCacheline = partCacheline;
    info->WpssPartHost0     = partHost0;
    info->WpssPartHost1     = partHost1;
    info->Flags |= UKE_WPSS_INFO_FLAG_WPSS_PART_FOUND;

    /* Strict overflow/bounds validation: partition must fit strictly before TOC in [0, smemSize) */
    if (partSize < UKE_SMEM_PART_HDR_SIZE ||
        partOff >= tocOffset ||
        ((UINT64)partOff + (UINT64)partSize) > (UINT64)tocOffset) {
        info->WpssScanError = UKE_SMEM_ERR_PART_BOUNDS;
        return info->WpssScanError;
    }

    /* Parse 32-byte smem_partition_header ($PRT) */
    hdrMagic     = UkeReadMmioU32(smemBase, partOff + 0x00U);
    hdrHosts     = UkeReadMmioU32(smemBase, partOff + 0x04U);
    hdrSize      = UkeReadMmioU32(smemBase, partOff + 0x08U);
    freeUncached = UkeReadMmioU32(smemBase, partOff + 0x0CU);
    freeCached   = UkeReadMmioU32(smemBase, partOff + 0x10U);
    hdrHost0     = (UINT16)(hdrHosts & 0xFFFFU);
    hdrHost1     = (UINT16)((hdrHosts >> 16U) & 0xFFFFU);

    info->WpssHdrMagic           = hdrMagic;
    info->WpssHdrSize            = hdrSize;
    info->WpssOffsetFreeUncached = freeUncached;
    info->WpssOffsetFreeCached   = freeCached;

    if (hdrMagic != UKE_SMEM_PART_MAGIC) {
        info->WpssScanError = UKE_SMEM_ERR_HDR_MAGIC;
        return info->WpssScanError;
    }
    if (!((hdrHost0 == partHost0 && hdrHost1 == partHost1) ||
          (hdrHost0 == partHost1 && hdrHost1 == partHost0))) {
        info->WpssScanError = UKE_SMEM_ERR_HDR_HOSTS;
        return info->WpssScanError;
    }
    if (hdrSize != partSize) {
        info->WpssScanError = UKE_SMEM_ERR_HDR_SIZE;
        return info->WpssScanError;
    }
    if (freeUncached < UKE_SMEM_PART_HDR_SIZE ||
        freeUncached > partSize ||
        freeCached < UKE_SMEM_PART_HDR_SIZE ||
        freeCached > partSize ||
        freeUncached > freeCached) {
        info->WpssScanError = UKE_SMEM_ERR_HDR_FREE_OFFSETS;
        return info->WpssScanError;
    }

    info->WpssHdrValid = 1U;
    info->Flags |= UKE_WPSS_INFO_FLAG_WPSS_HDR_VALID;

    maxIters = partSize / UKE_SMEM_PRIV_ENTRY_SIZE;

    /* 1. Walk uncached heap forward: [0x20 .. offset_free_uncached) */
    pos = UKE_SMEM_PART_HDR_SIZE;
    for (iter = 0U; iter < maxIters && pos < freeUncached; ++iter) {
        UINT32 w0;
        UINT32 entrySize;
        UINT32 w2;
        UINT16 canary;
        UINT16 itemId;
        UINT16 padData;
        UINT16 padHdr;
        UINT64 step;

        if (((UINT64)pos + (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE) > (UINT64)freeUncached) {
            info->WpssScanError = UKE_SMEM_ERR_UNCACHED_TRUNC;
            break;
        }

        w0        = UkeReadMmioU32(smemBase, partOff + pos + 0x00U);
        entrySize = UkeReadMmioU32(smemBase, partOff + pos + 0x04U);
        w2        = UkeReadMmioU32(smemBase, partOff + pos + 0x08U);

        canary  = (UINT16)(w0 & 0xFFFFU);
        itemId  = (UINT16)((w0 >> 16U) & 0xFFFFU);
        padData = (UINT16)(w2 & 0xFFFFU);
        padHdr  = (UINT16)((w2 >> 16U) & 0xFFFFU);

        if (canary != UKE_SMEM_ENTRY_CANARY) {
            info->WpssScanError = UKE_SMEM_ERR_UNCACHED_CANARY;
            break;
        }
        if ((UINT32)padData > entrySize) {
            info->WpssScanError = UKE_SMEM_ERR_UNCACHED_PAD;
            break;
        }

        step = (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE + (UINT64)padHdr + (UINT64)entrySize;
        if (step < (UINT64)UKE_SMEM_PRIV_ENTRY_SIZE ||
            ((UINT64)pos + step) > (UINT64)freeUncached ||
            ((UINT64)pos + step) > (UINT64)partSize) {
            info->WpssScanError = UKE_SMEM_ERR_UNCACHED_BOUNDS;
            break;
        }

        UkeRecordWpssItem(
            info,
            itemId,
            0U,
            partOff + pos + UKE_SMEM_PRIV_ENTRY_SIZE + (UINT32)padHdr,
            entrySize - (UINT32)padData
        );

        info->WpssUncachedItemsScanned++;
        pos += (UINT32)step;
    }

    /*
     * 2. Walk cached heap downward from end of partition: [offset_free_cached .. partSize)
     * Matches SmemDxe.efi (0x2d6c..0x2fb0) and smem.ko:
     *   hdrSpan = ALIGN_UP(16, cacheline)
     *   first header at partSize - hdrSpan
     *   payload immediately precedes header at [hdrPos - entry.Size .. hdrPos)
     *   next header at hdrPos - entry.Size - hdrSpan
     */
    if (freeCached < partSize) {
        UINT32 hdrSpan;

        if (partCacheline == 0U) {
            hdrSpan = UKE_SMEM_PRIV_ENTRY_SIZE;
        } else if (partCacheline > UKE_SMEM_MAX_CACHELINE) {
            if (info->WpssScanError == UKE_SMEM_ERR_NONE) {
                info->WpssScanError = UKE_SMEM_ERR_CACHELINE;
            }
            return info->WpssScanError;
        } else {
            hdrSpan = ((UKE_SMEM_PRIV_ENTRY_SIZE + partCacheline - 1U) / partCacheline) * partCacheline;
        }

        if (hdrSpan > partSize || (partSize - freeCached) < hdrSpan) {
            if (info->WpssScanError == UKE_SMEM_ERR_NONE) {
                info->WpssScanError = UKE_SMEM_ERR_CACHED_TRUNC;
            }
            return info->WpssScanError;
        }

        pos = partSize - hdrSpan;
        for (iter = 0U; iter < maxIters && pos >= freeCached; ++iter) {
            UINT32 w0;
            UINT32 entrySize;
            UINT32 w2;
            UINT16 canary;
            UINT16 itemId;
            UINT16 padData;
            UINT16 padHdr;
            UINT32 dataOff;
            UINT64 stepHdr;
            UINT64 step;

            w0        = UkeReadMmioU32(smemBase, partOff + pos + 0x00U);
            entrySize = UkeReadMmioU32(smemBase, partOff + pos + 0x04U);
            w2        = UkeReadMmioU32(smemBase, partOff + pos + 0x08U);

            canary  = (UINT16)(w0 & 0xFFFFU);
            itemId  = (UINT16)((w0 >> 16U) & 0xFFFFU);
            padData = (UINT16)(w2 & 0xFFFFU);
            padHdr  = (UINT16)((w2 >> 16U) & 0xFFFFU);

            if (canary != UKE_SMEM_ENTRY_CANARY) {
                if (info->WpssScanError == UKE_SMEM_ERR_NONE) {
                    info->WpssScanError = UKE_SMEM_ERR_CACHED_CANARY;
                }
                break;
            }
            if ((UINT32)padData > entrySize) {
                if (info->WpssScanError == UKE_SMEM_ERR_NONE) {
                    info->WpssScanError = UKE_SMEM_ERR_CACHED_PAD;
                }
                break;
            }
            if (entrySize > pos || (pos - entrySize) < freeCached) {
                if (info->WpssScanError == UKE_SMEM_ERR_NONE) {
                    info->WpssScanError = UKE_SMEM_ERR_CACHED_BOUNDS;
                }
                break;
            }

            dataOff = pos - entrySize;
            UkeRecordWpssItem(
                info,
                itemId,
                1U,
                partOff + dataOff,
                entrySize - (UINT32)padData
            );

            info->WpssCachedItemsScanned++;

            stepHdr = (partCacheline != 0U)
                ? (UINT64)hdrSpan
                : ((UINT64)UKE_SMEM_PRIV_ENTRY_SIZE + (UINT64)padHdr);
            step = (UINT64)entrySize + stepHdr;
            if (step == 0ULL || step > (UINT64)pos) {
                break;
            }
            pos -= (UINT32)step;
        }
    }

    return info->WpssScanError;
}

/* =========================================================================
 * Gate F2a Pure-C Helpers: CmdDb, APPS RSC drv-2, AOSS QMP, SMMUv500 RO
 * ========================================================================= */

UINT32 UkeCmdDbLookup(
    const volatile UINT8 *cmdDbBase,
    UINT32 cmdDbSize,
    const char *key,
    UKE_CMDDB_ENTRY *outEntry
)
{
    UINT32 version;
    UINT32 magic;
    UINT32 s;

    if (outEntry == 0) {
        return UKE_CMDDB_ERR_BAD_SIZE;
    }

    UkeZeroBytes(outEntry, (UINT32)sizeof(*outEntry));
    UkeCopyCmdDbKey8(outEntry->Key, key);

    if (cmdDbBase == 0 || key == 0 || key[0] == '\0' || cmdDbSize < UKE_CMDDB_HDR_SIZE) {
        return UKE_CMDDB_ERR_BAD_SIZE;
    }

    version = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_VERSION);
    magic   = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_MAGIC);
    if (magic != UKE_CMDDB_MAGIC) {
        return UKE_CMDDB_ERR_BAD_MAGIC;
    }
    if (version != UKE_CMDDB_VERSION) {
        return UKE_CMDDB_ERR_BAD_VERSION;
    }

    for (s = 0U; s < UKE_CMDDB_MAX_SLAVES; ++s) {
        UINT32 rscOff = UKE_CMDDB_RSC_HDR_OFFSET + (s * UKE_CMDDB_RSC_HDR_SIZE);
        UINT16 slvId      = UkeReadMmioU16(cmdDbBase, rscOff + 0x00U);
        UINT16 hdrOffset  = UkeReadMmioU16(cmdDbBase, rscOff + 0x02U);
        UINT16 dataOffset = UkeReadMmioU16(cmdDbBase, rscOff + 0x04U);
        UINT16 cnt        = UkeReadMmioU16(cmdDbBase, rscOff + 0x06U);
        UINT64 tableStart;
        UINT64 tableEnd;
        UINT32 j;

        if (slvId == 0U) {
            break; /* Spec 01 Sec.1.1: slv_id == 0 terminates scan (cmd-db.ko:0xac) */
        }

        tableStart = (UINT64)UKE_CMDDB_HDR_SIZE + (UINT64)hdrOffset;
        tableEnd   = tableStart + ((UINT64)cnt * (UINT64)UKE_CMDDB_ENTRY_HDR_SIZE);
        if (tableEnd > (UINT64)cmdDbSize) {
            return UKE_CMDDB_ERR_BOUNDS;
        }

        for (j = 0U; j < (UINT32)cnt; ++j) {
            UINT32 entryOff = (UINT32)(tableStart + ((UINT64)j * (UINT64)UKE_CMDDB_ENTRY_HDR_SIZE));
            UINT32 k;
            int match = 1;

            for (k = 0U; k < 8U; ++k) {
                UINT8 ch = UkeReadMmioU8(cmdDbBase, entryOff + k);
                if (ch != (UINT8)outEntry->Key[k]) {
                    match = 0;
                    break;
                }
            }

            if (match) {
                UINT32 prio0  = UkeReadMmioU32(cmdDbBase, entryOff + 0x08U);
                UINT32 prio1  = UkeReadMmioU32(cmdDbBase, entryOff + 0x0CU);
                UINT32 addr   = UkeReadMmioU32(cmdDbBase, entryOff + 0x10U);
                UINT16 auxLen = UkeReadMmioU16(cmdDbBase, entryOff + 0x14U);
                UINT16 auxRel = UkeReadMmioU16(cmdDbBase, entryOff + 0x16U);

                if (auxLen > 0U) {
                    UINT64 auxStart = (UINT64)UKE_CMDDB_HDR_SIZE + (UINT64)dataOffset + (UINT64)auxRel;
                    UINT64 auxEnd   = auxStart + (UINT64)auxLen;
                    UINT32 copyLen;

                    if (auxEnd > (UINT64)cmdDbSize) {
                        return UKE_CMDDB_ERR_BOUNDS;
                    }
                    copyLen = ((UINT32)auxLen > UKE_CMDDB_AUX_MAX_BYTES)
                        ? UKE_CMDDB_AUX_MAX_BYTES
                        : (UINT32)auxLen;
                    for (k = 0U; k < copyLen; ++k) {
                        outEntry->AuxData[k] = UkeReadMmioU8(cmdDbBase, (UINT32)auxStart + k);
                    }
                }

                outEntry->Found     = 1U;
                outEntry->SlvId     = (UINT32)slvId;
                outEntry->Addr      = addr;
                outEntry->AuxLen    = (UINT32)auxLen;
                outEntry->Priority0 = prio0;
                outEntry->Priority1 = prio1;
                return UKE_CMDDB_ERR_NONE;
            }
        }
    }

    return UKE_CMDDB_ERR_NONE;
}

UINT32 UkeCmdDbParse(
    const volatile UINT8 *cmdDbBase,
    UINT32 cmdDbSize,
    UKE_WPSS_F2A_REPORT *outReport
)
{
    static const char *const kTargetKeys[UKE_CMDDB_TARGET_COUNT] = {
        "cx.lvl",
        "mx.lvl",
        "xo.lvl",
        "smpb1",
        "smpb2",
        "smpb3"
    };
    UINT32 i;
    UINT32 foundCount = 0U;

    if (outReport == 0) {
        return UKE_CMDDB_ERR_BAD_SIZE;
    }

    outReport->Flags &= ~(UKE_F2A_FLAG_CMDDB_VALID | UKE_F2A_FLAG_CMDDB_ALL_TARGETS);
    outReport->CmdDbValid           = 0U;
    outReport->CmdDbVersion         = 0U;
    outReport->CmdDbMagic           = 0U;
    outReport->CmdDbChecksum        = 0U;
    outReport->CmdDbStandalone      = 0U;
    outReport->CmdDbSlaveCount      = 0U;
    outReport->CmdDbTotalEntries    = 0U;
    outReport->CmdDbAllTargetsFound = 0U;
    outReport->CmdDbError           = UKE_CMDDB_ERR_NONE;

    for (i = 0U; i < UKE_CMDDB_TARGET_COUNT; ++i) {
        UkeZeroBytes(&outReport->CmdDbEntries[i], (UINT32)sizeof(outReport->CmdDbEntries[i]));
        UkeCopyCmdDbKey8(outReport->CmdDbEntries[i].Key, kTargetKeys[i]);
    }

    if (cmdDbBase == 0 || cmdDbSize < UKE_CMDDB_HDR_SIZE) {
        outReport->CmdDbError = UKE_CMDDB_ERR_BAD_SIZE;
        return outReport->CmdDbError;
    }

    outReport->CmdDbVersion    = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_VERSION);
    outReport->CmdDbMagic      = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_MAGIC);
    outReport->CmdDbChecksum   = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_CHECKSUM);
    outReport->CmdDbStandalone = UkeReadMmioU32(cmdDbBase, UKE_CMDDB_OFF_STANDALONE);

    if (outReport->CmdDbMagic != UKE_CMDDB_MAGIC) {
        outReport->CmdDbError = UKE_CMDDB_ERR_BAD_MAGIC;
        return outReport->CmdDbError;
    }
    if (outReport->CmdDbVersion != UKE_CMDDB_VERSION) {
        outReport->CmdDbError = UKE_CMDDB_ERR_BAD_VERSION;
        return outReport->CmdDbError;
    }

    /* Validate slave headers and count total entries */
    for (i = 0U; i < UKE_CMDDB_MAX_SLAVES; ++i) {
        UINT32 rscOff    = UKE_CMDDB_RSC_HDR_OFFSET + (i * UKE_CMDDB_RSC_HDR_SIZE);
        UINT16 slvId     = UkeReadMmioU16(cmdDbBase, rscOff + 0x00U);
        UINT16 hdrOffset = UkeReadMmioU16(cmdDbBase, rscOff + 0x02U);
        UINT16 cnt       = UkeReadMmioU16(cmdDbBase, rscOff + 0x06U);
        UINT64 tableEnd;

        if (slvId == 0U) {
            break;
        }

        tableEnd = (UINT64)UKE_CMDDB_HDR_SIZE +
                   (UINT64)hdrOffset +
                   ((UINT64)cnt * (UINT64)UKE_CMDDB_ENTRY_HDR_SIZE);
        if (tableEnd > (UINT64)cmdDbSize) {
            outReport->CmdDbError = UKE_CMDDB_ERR_BOUNDS;
            return outReport->CmdDbError;
        }

        outReport->CmdDbSlaveCount++;
        outReport->CmdDbTotalEntries += (UINT32)cnt;
    }

    outReport->CmdDbValid = 1U;
    outReport->Flags |= UKE_F2A_FLAG_CMDDB_VALID;

    for (i = 0U; i < UKE_CMDDB_TARGET_COUNT; ++i) {
        UINT32 err = UkeCmdDbLookup(
            cmdDbBase,
            cmdDbSize,
            kTargetKeys[i],
            &outReport->CmdDbEntries[i]
        );
        if (err != UKE_CMDDB_ERR_NONE) {
            outReport->CmdDbError = err;
            return outReport->CmdDbError;
        }
        if (outReport->CmdDbEntries[i].Found != 0U) {
            foundCount++;
        }
    }

    if (foundCount == UKE_CMDDB_TARGET_COUNT) {
        outReport->CmdDbAllTargetsFound = 1U;
        outReport->Flags |= UKE_F2A_FLAG_CMDDB_ALL_TARGETS;
    }

    return UKE_CMDDB_ERR_NONE;
}

static void UkeRscReadTcsRo(
    const volatile UINT8 *rscBase,
    UINT32 rscSpan,
    UINT32 majorVer,
    UINT32 tcsIdx,
    UKE_RSC_TCS_SNAPSHOT *outTcs
)
{
    UINT32 tcsBase = UKE_RSC_TCS_BASE_OFFSET + (tcsIdx * UKE_RSC_TCS_STRIDE);
    UINT32 waitOff = (majorVer >= 3U) ? UKE_RSC_V3_TCS_WAIT_FOR_CMPL : UKE_RSC_V2_TCS_WAIT_FOR_CMPL;
    UINT32 ctrlOff = (majorVer >= 3U) ? UKE_RSC_V3_TCS_CONTROL       : UKE_RSC_V2_TCS_CONTROL;
    UINT32 statOff = (majorVer >= 3U) ? UKE_RSC_V3_TCS_STATUS        : UKE_RSC_V2_TCS_STATUS;
    UINT32 enOff   = (majorVer >= 3U) ? UKE_RSC_V3_TCS_CMD_ENABLE    : UKE_RSC_V2_TCS_CMD_ENABLE;

    UkeZeroBytes(outTcs, (UINT32)sizeof(*outTcs));
    outTcs->TcsIndex      = tcsIdx;
    outTcs->TcsBaseOffset = tcsBase;

    if (rscBase == 0 || ((UINT64)tcsBase + (UINT64)enOff + 4ULL) > (UINT64)rscSpan) {
        return;
    }

    outTcs->WaitForCmpl = UkeReadMmioU32(rscBase, tcsBase + waitOff);
    outTcs->Control     = UkeReadMmioU32(rscBase, tcsBase + ctrlOff);
    outTcs->Status      = UkeReadMmioU32(rscBase, tcsBase + statOff);
    outTcs->CmdEnable   = UkeReadMmioU32(rscBase, tcsBase + enOff);
}

void UkeRscReadRo(
    const volatile UINT8 *rscBase,
    UINT32 rscSpan,
    UKE_WPSS_F2A_REPORT *outReport
)
{
    if (outReport == 0 || rscBase == 0 || rscSpan < 0x10U) {
        return;
    }

    outReport->RscId             = UkeReadMmioU32(rscBase, UKE_RSC_REG_DRV_ID);
    outReport->RscMajorVer       = (outReport->RscId >> 16U) & 0xFFU;
    outReport->RscMinorVer       = (outReport->RscId >> 8U) & 0xFFU;
    outReport->RscStepVer        = outReport->RscId & 0xFFU;
    outReport->RscSolverConfig   = UkeReadMmioU32(rscBase, UKE_RSC_REG_SOLVER_CONFIG);
    outReport->RscPrntChldConfig = UkeReadMmioU32(rscBase, UKE_RSC_REG_PRNT_CHLD_CONFIG);

    if (rscSpan >= (UKE_RSC_REG_IRQ_STATUS + 4U)) {
        outReport->RscIrqEnable = UkeReadMmioU32(rscBase, UKE_RSC_REG_IRQ_ENABLE);
        outReport->RscIrqStatus = UkeReadMmioU32(rscBase, UKE_RSC_REG_IRQ_STATUS);
    }

    UkeRscReadTcsRo(rscBase, rscSpan, outReport->RscMajorVer, 3U, &outReport->RscTcs3);
    UkeRscReadTcsRo(rscBase, rscSpan, outReport->RscMajorVer, 4U, &outReport->RscTcs4);
}

void UkeQmpReadRo(
    const volatile UINT8 *qmpBase,
    UINT32 qmpSpan,
    UKE_WPSS_F2A_REPORT *outReport
)
{
    if (outReport == 0 || qmpBase == 0 || qmpSpan < UKE_QMP_MIN_RO_SPAN) {
        return;
    }

    outReport->QmpMagic            = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MAGIC);
    outReport->QmpVersion          = UkeReadMmioU32(qmpBase, UKE_QMP_REG_VERSION);
    outReport->QmpFeatures         = UkeReadMmioU32(qmpBase, UKE_QMP_REG_FEATURES);
    outReport->QmpUcoreLinkState   = UkeReadMmioU32(qmpBase, UKE_QMP_REG_UCORE_LINK_STATE);
    outReport->QmpMcoreLinkState   = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_LINK_STATE);
    outReport->QmpUcoreChState     = UkeReadMmioU32(qmpBase, UKE_QMP_REG_UCORE_CH_STATE);
    outReport->QmpMcoreChState     = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_CH_STATE);
    outReport->QmpMcoreLinkStateAck = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_LINK_ACK);
    outReport->QmpUcoreLinkStateAck = UkeReadMmioU32(qmpBase, UKE_QMP_REG_UCORE_LINK_ACK);
    outReport->QmpMcoreChStateAck  = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_CH_ACK);
    outReport->QmpUcoreChStateAck  = UkeReadMmioU32(qmpBase, UKE_QMP_REG_UCORE_CH_ACK);
    outReport->QmpMcoreMboxSize    = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_MBOX_SIZE);
    outReport->QmpMcoreMboxOffset  = UkeReadMmioU32(qmpBase, UKE_QMP_REG_MCORE_MBOX_OFFSET);

    if (outReport->QmpMagic == UKE_QMP_DESC_MAGIC &&
        outReport->QmpVersion == UKE_QMP_DESC_VERSION) {
        outReport->QmpValid = 1U;
        outReport->Flags |= UKE_F2A_FLAG_QMP_VALID;
    } else {
        outReport->QmpValid = 0U;
        outReport->Flags &= ~UKE_F2A_FLAG_QMP_VALID;
    }
}

void UkeSmmuDecodeIdr(
    UINT32 cr0,
    UINT32 idr0,
    UINT32 idr1,
    UINT32 idr2,
    UINT32 idr7,
    UKE_WPSS_SMMU_RO_REPORT *outReport
)
{
    UINT32 numSmrg;
    UINT32 numCb;
    UINT32 pageSize;
    UINT32 numPageNdxb;

    if (outReport == 0) {
        return;
    }

    outReport->Cr0  = cr0;
    outReport->Idr0 = idr0;
    outReport->Idr1 = idr1;
    outReport->Idr2 = idr2;
    outReport->Idr7 = idr7;

    /* ARM SMMUv2 IDR0 (+0x20) bitfields */
    numSmrg = idr0 & 0xFFU;
    outReport->NumSmrg = numSmrg;
    outReport->Exids   = (idr0 >> 8U) & 1U;
    outReport->Smsc    = (idr0 >> 27U) & 1U;  /* ARM_SMMU_ID0_SMS */
    outReport->Nts     = (idr0 >> 28U) & 1U;  /* ARM_SMMU_ID0_NTS */
    outReport->S2ts    = (idr0 >> 29U) & 1U;  /* ARM_SMMU_ID0_S2TS */
    outReport->S1ts    = (idr0 >> 30U) & 1U;  /* ARM_SMMU_ID0_S1TS */
    outReport->ExidEnabled = (outReport->Exids != 0U && ((cr0 >> 3U) & 1U) != 0U) ? 1U : 0U;

    /* ARM SMMUv2 IDR1 (+0x24) bitfields */
    numCb       = idr1 & 0xFFU;
    numPageNdxb = (idr1 >> 28U) & 0x7U;
    pageSize    = (((idr1 >> 31U) & 1U) != 0U) ? 65536U : 4096U;
    outReport->NumCb         = numCb;
    outReport->NumS2Cb       = (idr1 >> 16U) & 0xFFU;
    outReport->NumPageNdxb   = numPageNdxb;
    outReport->PageSizeBytes = pageSize;
    outReport->CbBaseOffset  = (2ULL << numPageNdxb) * (UINT64)pageSize;

    /* ARM SMMUv2 IDR2 (+0x28) & IDR7 (+0x3C) bitfields */
    outReport->Ias       = idr2 & 0xFU;
    outReport->Oas       = (idr2 >> 4U) & 0xFU;
    outReport->Ubs       = (idr2 >> 8U) & 0xFU;
    outReport->Idr7Minor = idr7 & 0xFU;
    outReport->Idr7Major = (idr7 >> 4U) & 0xFU;

    outReport->SmrCount = (numSmrg > UKE_SMMU_MAX_SMR) ? UKE_SMMU_MAX_SMR : numSmrg;
    outReport->CbCount  = (numCb > UKE_SMMU_MAX_CB) ? UKE_SMMU_MAX_CB : numCb;

    if (idr0 != 0U && idr0 != 0xFFFFFFFFU &&
        idr1 != 0U && idr1 != 0xFFFFFFFFU &&
        numSmrg > 0U && numSmrg <= UKE_SMMU_MAX_SMR &&
        numCb > 0U && numCb <= UKE_SMMU_MAX_CB) {
        outReport->SmmuValid = 1U;
        outReport->Flags |= UKE_SMMU_RO_FLAG_VALID;
    } else {
        outReport->SmmuValid = 0U;
        outReport->Flags &= ~UKE_SMMU_RO_FLAG_VALID;
    }
}

void UkeSmmuAnalyzeSlots(UKE_WPSS_SMMU_RO_REPORT *report)
{
    UINT8 cbUsed[UKE_SMMU_MAX_CB];
    UINT32 smrCount;
    UINT32 cbCount;
    UINT32 i;
    UINT32 cb;

    if (report == 0) {
        return;
    }

    UkeZeroBytes(cbUsed, (UINT32)sizeof(cbUsed));
    report->ValidSmrCount        = 0U;
    report->NonZeroCbarCount     = 0U;
    report->DisplayHandoffFound  = 0U;
    report->DisplayHandoffSmrIdx = UKE_SMMU_INVALID_IDX;
    report->DisplayHandoffCbIdx  = UKE_SMMU_INVALID_IDX;
    report->FirstFreeSmr         = UKE_SMMU_INVALID_IDX;
    report->FirstFreeCb          = UKE_SMMU_INVALID_IDX;
    report->Flags &= ~(UKE_SMMU_RO_FLAG_DISPLAY_HANDOFF |
                       UKE_SMMU_RO_FLAG_FREE_SMR_FOUND |
                       UKE_SMMU_RO_FLAG_FREE_CB_FOUND);

    smrCount = (report->SmrCount > UKE_SMMU_MAX_SMR) ? UKE_SMMU_MAX_SMR : report->SmrCount;
    cbCount  = (report->CbCount > UKE_SMMU_MAX_CB) ? UKE_SMMU_MAX_CB : report->CbCount;

    for (i = 0U; i < smrCount; ++i) {
        UINT32 smr  = report->Smr[i];
        UINT32 s2cr = report->S2cr[i];
        UINT32 valid;
        UINT32 sid;
        UINT32 mask;

        if (report->ExidEnabled != 0U) {
            valid = (s2cr >> 10U) & 1U; /* S2CR.EXIDVALID */
            sid   = smr & 0xFFFFU;
            mask  = (smr >> 16U) & 0xFFFFU;
        } else {
            valid = (smr >> 31U) & 1U;  /* SMR.VALID */
            sid   = smr & 0x7FFFU;
            mask  = (smr >> 16U) & 0x7FFFU;
        }

        if (valid == 0U) {
            if (report->FirstFreeSmr == UKE_SMMU_INVALID_IDX) {
                report->FirstFreeSmr = i;
            }
            continue;
        }

        report->ValidSmrCount++;

        {
            UINT32 s2crType = (s2cr >> 16U) & 0x3U; /* 0=TRANS, 1=BYPASS, 2=FAULT */
            UINT32 cbNdx    = s2cr & 0xFFU;

            if (s2crType == 0U && cbNdx < cbCount) {
                cbUsed[cbNdx] = 1U;
            }

            if (report->DisplayHandoffFound == 0U) {
                int matchesDisplay = (sid == UKE_SMMU_DISPLAY_HANDOFF_SID) ||
                    (((UKE_SMMU_DISPLAY_HANDOFF_SID & ~mask) == (sid & ~mask)) && (mask < 0x0100U));
                if (matchesDisplay) {
                    report->DisplayHandoffFound  = 1U;
                    report->DisplayHandoffSmrIdx = i;
                    report->DisplayHandoffCbIdx  = (s2crType == 0U) ? cbNdx : UKE_SMMU_INVALID_IDX;
                    report->Flags |= UKE_SMMU_RO_FLAG_DISPLAY_HANDOFF;
                }
            }
        }
    }

    if (report->CbarReadable != 0U) {
        for (cb = 0U; cb < cbCount; ++cb) {
            if (report->Cbar[cb] != 0U) {
                report->NonZeroCbarCount++;
            }
        }
    }

    /* Pass 1: prefer untouched CB (no valid S2CR AND CBAR == 0) */
    for (cb = 0U; cb < cbCount; ++cb) {
        if (cbUsed[cb] == 0U && (report->CbarReadable == 0U || report->Cbar[cb] == 0U)) {
            report->FirstFreeCb = cb;
            break;
        }
    }
    /* Pass 2 (H3 EL2 reclamation): if all CBARs are sticky non-zero, reclaim unused non-display CB > 0 */
    if (report->FirstFreeCb == UKE_SMMU_INVALID_IDX) {
        for (cb = 1U; cb < cbCount; ++cb) {
            if (cbUsed[cb] == 0U && cb != report->DisplayHandoffCbIdx) {
                report->FirstFreeCb = cb;
                break;
            }
        }
    }

    if (report->FirstFreeSmr != UKE_SMMU_INVALID_IDX) {
        report->Flags |= UKE_SMMU_RO_FLAG_FREE_SMR_FOUND;
    }
    if (report->FirstFreeCb != UKE_SMMU_INVALID_IDX) {
        report->Flags |= UKE_SMMU_RO_FLAG_FREE_CB_FOUND;
    }
}

void UkeSmmuReadRo(
    const volatile UINT8 *smmuBase,
    UINT32 smmuMapSpan,
    UKE_WPSS_SMMU_RO_REPORT *outReport
)
{
    UINT32 cr0;
    UINT32 idr0;
    UINT32 idr1;
    UINT32 idr2;
    UINT32 idr7;
    UINT32 i;

    if (outReport == 0 || smmuBase == 0 || smmuMapSpan < 0x1000U) {
        return;
    }

    outReport->CbarReadable = 0U;
    outReport->Flags &= ~UKE_SMMU_RO_FLAG_CBAR_READABLE;

    /* Strictly 32-bit aligned reads for EL2 Stage-2 MMIO trap compatibility */
    cr0  = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_CR0);
    idr0 = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_IDR0);
    idr1 = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_IDR1);
    idr2 = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_IDR2);
    idr7 = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_IDR7);

    UkeSmmuDecodeIdr(cr0, idr0, idr1, idr2, idr7, outReport);

    if (outReport->SmmuValid == 0U) {
        outReport->DisplayHandoffSmrIdx = UKE_SMMU_INVALID_IDX;
        outReport->DisplayHandoffCbIdx  = UKE_SMMU_INVALID_IDX;
        outReport->FirstFreeSmr         = UKE_SMMU_INVALID_IDX;
        outReport->FirstFreeCb          = UKE_SMMU_INVALID_IDX;
        return;
    }

    for (i = 0U; i < outReport->SmrCount; ++i) {
        outReport->Smr[i]  = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_SMR_BASE + (i * 4U));
        outReport->S2cr[i] = UkeReadMmioU32(smmuBase, UKE_SMMU_GR0_S2CR_BASE + (i * 4U));
    }

    /* GR1 CBAR[cb] sits at +0x1000..+0x11FC ONLY when PAGESIZE == 4 KiB and mapSpan >= 0x2000 */
    if (outReport->PageSizeBytes == 4096U && smmuMapSpan >= UKE_WPSS_SMMU_RO_MAP_SPAN) {
        outReport->CbarReadable = 1U;
        outReport->Flags |= UKE_SMMU_RO_FLAG_CBAR_READABLE;
        for (i = 0U; i < outReport->CbCount; ++i) {
            outReport->Cbar[i] = UkeReadMmioU32(smmuBase, UKE_SMMU_GR1_CBAR_BASE + (i * 4U));
        }
    }

    UkeSmmuAnalyzeSlots(outReport);
}
