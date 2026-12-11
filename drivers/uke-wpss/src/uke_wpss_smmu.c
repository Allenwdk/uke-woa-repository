// SPDX-License-Identifier: MIT
#include "uke_wpss_smmu.h"
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include "../../common/tier3_km/uke_km_arb_client.h"
#endif

#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
#include <intrin.h>
#endif

static UINT32 UkeSmmuRead32(const volatile UINT8 *base, UINT32 offset)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    return (UINT32)READ_REGISTER_ULONG((volatile ULONG *)(base + offset));
#else
    return *(const volatile UINT32 *)(base + offset);
#endif
}

static void UkeSmmuWrite32(volatile UINT8 *base, UINT32 offset, UINT32 val)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    WRITE_REGISTER_ULONG((volatile ULONG *)(base + offset), (ULONG)val);
#else
    *(volatile UINT32 *)(base + offset) = val;
#endif
}

static void UkeSmmuDsbSy(void)
{
#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
    __dsb(_ARM64_BARRIER_SY);
#elif defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    KeMemoryBarrier();
#endif
}

static void UkeSmmuZeroMem(void *ptr, UINT32 size)
{
    UINT8 *p = (UINT8 *)ptr;
    UINT32 i;
    for (i = 0U; i < size; ++i) {
        p[i] = 0U;
    }
}

static int UkeSmmuPollTlbSync(volatile UINT8 *cbVa)
{
    UINT32 i;

    UkeSmmuDsbSy();
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TLBSYNC, 0U);
    for (i = 0U; i < UKE_SMMU_TLBSYNC_MAX_POLLS; ++i) {
        if ((UkeSmmuRead32(cbVa, UKE_SMMU_CB_TLBSTATUS) & UKE_SMMU_TLBSTATUS_SACTIVE) == 0U) {
            UkeSmmuDsbSy();
            return 1;
        }
    }
    UkeSmmuDsbSy();
    return 0;
}

static UINT64 *UkeSmmuPtAllocPage(UKE_SMMU_PT_POOL *pool, UINT64 *outPa)
{
    UINT32 idx;
    UINT64 byteOff;
    UINT8 *va;

    if (pool == 0 || outPa == 0 || pool->UsedPages >= pool->TotalPages) {
        return 0;
    }

    idx = pool->UsedPages++;
    byteOff = (UINT64)idx * (UINT64)UKE_SMMU_PAGE_SIZE;
    va = pool->PoolVa + byteOff;
    UkeSmmuZeroMem(va, UKE_SMMU_PAGE_SIZE);
    *outPa = pool->PoolPa + byteOff;
    return (UINT64 *)(void *)va;
}

static UINT64 *UkeSmmuPtPaToVa(const UKE_SMMU_PT_POOL *pool, UINT64 pa)
{
    UINT64 poolEnd;
    UINT64 delta;

    if (pool == 0 || pool->PoolVa == 0 || (pa & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return 0;
    }
    poolEnd = pool->PoolPa + ((UINT64)pool->TotalPages * (UINT64)UKE_SMMU_PAGE_SIZE);
    if (pa < pool->PoolPa || pa >= poolEnd) {
        return 0;
    }
    delta = pa - pool->PoolPa;
    return (UINT64 *)(void *)(pool->PoolVa + delta);
}

UINT32 UkeSmmuPtInit(
    UKE_SMMU_PT_POOL *pool,
    UINT8 *poolVa,
    UINT64 poolPa,
    UINT32 poolBytes
)
{
    UINT32 totalPages;

    if (pool == 0 || poolVa == 0 || poolBytes < (3U * UKE_SMMU_PAGE_SIZE)) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if ((poolPa & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return UKE_SMMU_ERR_UNALIGNED;
    }

    totalPages = poolBytes / UKE_SMMU_PAGE_SIZE;
    UkeSmmuZeroMem(pool, (UINT32)sizeof(*pool));
    pool->PoolVa     = poolVa;
    pool->PoolPa     = poolPa;
    pool->TotalPages = totalPages;

    pool->L1Va = UkeSmmuPtAllocPage(pool, &pool->L1Pa);
    if (pool->L1Va == 0) {
        return UKE_SMMU_ERR_PT_OOM;
    }
    return UKE_SMMU_OK;
}

UINT64 UkeSmmuMakeL3PageDesc(UINT64 pagePa, UINT32 attrType)
{
    UINT64 attrBits;
    UINT64 shBits;

    if (attrType == UKE_SMMU_PTE_ATTR_DEVICE) {
        attrBits = ((UINT64)UKE_SMMU_PTE_ATTR_DEVICE) << UKE_SMMU_PTE_ATTRIDX_SHIFT;
        shBits   = UKE_SMMU_PTE_SH_OSH;
    } else {
        attrBits = ((UINT64)UKE_SMMU_PTE_ATTR_NORMAL_WBWA) << UKE_SMMU_PTE_ATTRIDX_SHIFT;
        shBits   = UKE_SMMU_PTE_SH_ISH;
    }

    return (pagePa & UKE_SMMU_PA_MASK) |
           UKE_SMMU_PTE_TYPE_PAGE |
           attrBits |
           UKE_SMMU_PTE_AP_RW_ALL |
           shBits |
           UKE_SMMU_PTE_AF |
           UKE_SMMU_PTE_PXN |
           UKE_SMMU_PTE_UXN;
}

UINT32 UkeSmmuPtMapPage(
    UKE_SMMU_PT_POOL *pool,
    UINT64 iova,
    UINT64 pa,
    UINT32 attrType
)
{
    UINT32 l1Idx;
    UINT32 l2Idx;
    UINT32 l3Idx;
    UINT64 l1Desc;
    UINT64 l2Desc;
    UINT64 l2Pa;
    UINT64 l3Pa;
    UINT64 *l2Va;
    UINT64 *l3Va;

    if (pool == 0 || pool->L1Va == 0) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if ((iova & UKE_SMMU_PAGE_MASK) != 0ULL || (pa & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return UKE_SMMU_ERR_UNALIGNED;
    }
    if (iova >= UKE_SMMU_VA_LIMIT) {
        return UKE_SMMU_ERR_IOVA_RANGE;
    }
    if ((pa & ~UKE_SMMU_PA_MASK) != 0ULL) {
        return UKE_SMMU_ERR_BAD_PA;
    }

    l1Idx = (UINT32)((iova >> 30U) & 0x3FULL);
    l2Idx = (UINT32)((iova >> 21U) & 0x1FFULL);
    l3Idx = (UINT32)((iova >> 12U) & 0x1FFULL);

    /* Level 1 -> Level 2 */
    l1Desc = pool->L1Va[l1Idx];
    if ((l1Desc & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_TABLE) {
        l2Va = UkeSmmuPtAllocPage(pool, &l2Pa);
        if (l2Va == 0) {
            return UKE_SMMU_ERR_PT_OOM;
        }
        pool->L1Va[l1Idx] = (l2Pa & UKE_SMMU_PA_MASK) | UKE_SMMU_PTE_TYPE_TABLE;
    } else {
        l2Pa = l1Desc & UKE_SMMU_PA_MASK;
        l2Va = UkeSmmuPtPaToVa(pool, l2Pa);
        if (l2Va == 0) {
            return UKE_SMMU_ERR_BAD_PA;
        }
    }

    /* Level 2 -> Level 3 */
    l2Desc = l2Va[l2Idx];
    if ((l2Desc & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_TABLE) {
        l3Va = UkeSmmuPtAllocPage(pool, &l3Pa);
        if (l3Va == 0) {
            return UKE_SMMU_ERR_PT_OOM;
        }
        l2Va[l2Idx] = (l3Pa & UKE_SMMU_PA_MASK) | UKE_SMMU_PTE_TYPE_TABLE;
    } else {
        l3Pa = l2Desc & UKE_SMMU_PA_MASK;
        l3Va = UkeSmmuPtPaToVa(pool, l3Pa);
        if (l3Va == 0) {
            return UKE_SMMU_ERR_BAD_PA;
        }
    }

    if ((l3Va[l3Idx] & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_PAGE) {
        pool->MappedPages++;
    }
    l3Va[l3Idx] = UkeSmmuMakeL3PageDesc(pa, attrType);
    return UKE_SMMU_OK;
}

UINT32 UkeSmmuPtMapRange(
    UKE_SMMU_PT_POOL *pool,
    UINT64 iovaBase,
    UINT64 paBase,
    UINT32 sizeBytes,
    UINT32 attrType
)
{
    UINT32 pageCount;
    UINT32 p;

    if (pool == 0 || sizeBytes == 0U || (sizeBytes & (UKE_SMMU_PAGE_SIZE - 1U)) != 0U) {
        return UKE_SMMU_ERR_UNALIGNED;
    }
    if ((iovaBase & UKE_SMMU_PAGE_MASK) != 0ULL || (paBase & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return UKE_SMMU_ERR_UNALIGNED;
    }
    if (iovaBase >= UKE_SMMU_VA_LIMIT || ((UINT64)sizeBytes > (UKE_SMMU_VA_LIMIT - iovaBase))) {
        return UKE_SMMU_ERR_IOVA_RANGE;
    }

    pageCount = sizeBytes / UKE_SMMU_PAGE_SIZE;
    for (p = 0U; p < pageCount; ++p) {
        UINT64 off = (UINT64)p * (UINT64)UKE_SMMU_PAGE_SIZE;
        UINT32 rc = UkeSmmuPtMapPage(pool, iovaBase + off, paBase + off, attrType);
        if (rc != UKE_SMMU_OK) {
            return rc;
        }
    }
    return UKE_SMMU_OK;
}

UINT32 UkeSmmuPtWalk(
    const UKE_SMMU_PT_POOL *pool,
    UINT64 iova,
    UINT64 *outPa,
    UINT64 *outL3Desc
)
{
    UINT32 l1Idx;
    UINT32 l2Idx;
    UINT32 l3Idx;
    UINT64 l1Desc;
    UINT64 l2Desc;
    UINT64 l3Desc;
    UINT64 *l2Va;
    UINT64 *l3Va;

    if (outPa != 0) {
        *outPa = 0ULL;
    }
    if (outL3Desc != 0) {
        *outL3Desc = 0ULL;
    }
    if (pool == 0 || pool->L1Va == 0) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if (iova >= UKE_SMMU_VA_LIMIT) {
        return UKE_SMMU_ERR_IOVA_RANGE;
    }

    l1Idx = (UINT32)((iova >> 30U) & 0x3FULL);
    l2Idx = (UINT32)((iova >> 21U) & 0x1FFULL);
    l3Idx = (UINT32)((iova >> 12U) & 0x1FFULL);

    l1Desc = pool->L1Va[l1Idx];
    if ((l1Desc & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_TABLE) {
        return UKE_SMMU_ERR_NOT_MAPPED;
    }
    l2Va = UkeSmmuPtPaToVa(pool, l1Desc & UKE_SMMU_PA_MASK);
    if (l2Va == 0) {
        return UKE_SMMU_ERR_BAD_PA;
    }

    l2Desc = l2Va[l2Idx];
    if ((l2Desc & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_TABLE) {
        return UKE_SMMU_ERR_NOT_MAPPED;
    }
    l3Va = UkeSmmuPtPaToVa(pool, l2Desc & UKE_SMMU_PA_MASK);
    if (l3Va == 0) {
        return UKE_SMMU_ERR_BAD_PA;
    }

    l3Desc = l3Va[l3Idx];
    if ((l3Desc & UKE_SMMU_PTE_TYPE_MASK) != UKE_SMMU_PTE_TYPE_PAGE) {
        return UKE_SMMU_ERR_NOT_MAPPED;
    }

    if (outPa != 0) {
        *outPa = (l3Desc & UKE_SMMU_PA_MASK) | (iova & UKE_SMMU_PAGE_MASK);
    }
    if (outL3Desc != 0) {
        *outL3Desc = l3Desc;
    }
    return UKE_SMMU_OK;
}

UINT32 UkeSmmuDiscover(
    volatile UINT8 *grVa,
    UINT32 grSpan,
    UINT64 smmuPhysBase,
    UINT32 smmuWindowLength,
    UKE_SMMU_STATE *state
)
{
    UKE_WPSS_SMMU_RO_REPORT ro;
    UINT64 cbRelOffset;

    if (grVa == 0 || state == 0 || grSpan < UKE_WPSS_SMMU_RO_MAP_SPAN) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }

    UkeSmmuZeroMem(state, (UINT32)sizeof(*state));
    UkeSmmuZeroMem(&ro, (UINT32)sizeof(ro));

    UkeSmmuReadRo((const volatile UINT8 *)grVa, grSpan, &ro);

    state->GrVa                 = grVa;
    state->GrSpan               = grSpan;
    state->SmmuPhysBase         = smmuPhysBase;
    state->SmmuWindowLength     = smmuWindowLength;
    state->Cr0                  = ro.Cr0;
    state->Idr0                 = ro.Idr0;
    state->Idr1                 = ro.Idr1;
    state->Idr2                 = ro.Idr2;
    state->Idr7                 = ro.Idr7;
    state->NumSmrg              = ro.NumSmrg;
    state->NumCb                = ro.NumCb;
    state->PageSizeBytes        = ro.PageSizeBytes;
    state->NumPageNdxb          = ro.NumPageNdxb;
    state->Oas                  = ro.Oas;
    state->ValidSmrCount        = ro.ValidSmrCount;
    state->NonZeroCbarCount     = ro.NonZeroCbarCount;
    state->DisplayHandoffFound  = ro.DisplayHandoffFound;
    state->DisplayHandoffSmrIdx = ro.DisplayHandoffSmrIdx;
    state->CbBaseOffset         = ro.CbBaseOffset;
    state->SmrIdx               = ro.FirstFreeSmr;
    state->CbIdx                = ro.FirstFreeCb;

    if (ro.SmmuValid == 0U || ro.S1ts == 0U || ro.Smsc == 0U) {
        return UKE_SMMU_ERR_INVALID_IDR;
    }
    if (ro.PageSizeBytes != UKE_SMMU_PAGE_SIZE || ro.CbarReadable == 0U) {
        return UKE_SMMU_ERR_UNSUPPORTED_PGSZ;
    }
    if (ro.FirstFreeSmr == UKE_SMMU_INVALID_IDX || ro.FirstFreeSmr >= ro.NumSmrg) {
        return UKE_SMMU_ERR_NO_FREE_SMR;
    }
    if (ro.FirstFreeCb == UKE_SMMU_INVALID_IDX || ro.FirstFreeCb >= ro.NumCb) {
        return UKE_SMMU_ERR_NO_FREE_CB;
    }

    cbRelOffset = ro.CbBaseOffset + ((UINT64)ro.FirstFreeCb * (UINT64)ro.PageSizeBytes);
    if (cbRelOffset >= (UINT64)smmuWindowLength ||
        (cbRelOffset + (UINT64)ro.PageSizeBytes) > (UINT64)smmuWindowLength) {
        return UKE_SMMU_ERR_CB_OUT_OF_WINDOW;
    }

    state->CbPhysAddr = smmuPhysBase + cbRelOffset;
    return UKE_SMMU_OK;
}

UINT32 UkeSmmuProgram(
    UKE_SMMU_STATE *state,
    volatile UINT8 *cbVa,
    UINT32 cbSpan,
    UINT8 *ptPoolVa,
    UINT64 ptPoolPa,
    UINT32 ptPoolBytes,
    UINT64 dmaPoolPa,
    UINT32 dmaPoolSize,
    UINT64 msiDoorbellPa
)
{
    UINT32 rc;
    UINT32 smrIdx;
    UINT32 cbIdx;
    UINT32 s2crVal;
    UINT32 tcr2Val;
    UINT64 msiPagePa;
    UINT64 msiPageOff;

    if (state == 0 || state->GrVa == 0 || cbVa == 0 || cbSpan < UKE_SMMU_PAGE_SIZE) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if (state->SmrIdx == UKE_SMMU_INVALID_IDX || state->SmrIdx >= state->NumSmrg ||
        state->CbIdx == UKE_SMMU_INVALID_IDX || state->CbIdx >= state->NumCb) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if (dmaPoolSize == 0U ||
        (dmaPoolSize & (UKE_SMMU_PAGE_SIZE - 1U)) != 0U ||
        (dmaPoolPa & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return UKE_SMMU_ERR_UNALIGNED;
    }
    if ((UKE_SMMU_IOVA_DMA_BASE + (UINT64)dmaPoolSize) > UKE_SMMU_IOVA_DMA_END) {
        return UKE_SMMU_ERR_IOVA_RANGE;
    }

    /* 1. Build 3-level 4 KiB AArch64 LPAE Stage-1 page tables */
    rc = UkeSmmuPtInit(&state->PtPool, ptPoolVa, ptPoolPa, ptPoolBytes);
    if (rc != UKE_SMMU_OK) {
        return rc;
    }

    /* Map MSI doorbell 4 KiB page PA 0x17110000 -> IOVA 0xC0000000 (Device-nGnRnE) */
    msiPagePa  = msiDoorbellPa & ~UKE_SMMU_PAGE_MASK;
    msiPageOff = msiDoorbellPa & UKE_SMMU_PAGE_MASK;
    rc = UkeSmmuPtMapPage(
        &state->PtPool,
        UKE_SMMU_IOVA_MSI_PAGE,
        msiPagePa,
        UKE_SMMU_PTE_ATTR_DEVICE
    );
    if (rc != UKE_SMMU_OK) {
        return rc;
    }

    /* Map contiguous DMA pool PA -> IOVA 0xB0000000+ (Normal WBWA ISH) */
    rc = UkeSmmuPtMapRange(
        &state->PtPool,
        UKE_SMMU_IOVA_DMA_BASE,
        dmaPoolPa,
        dmaPoolSize,
        UKE_SMMU_PTE_ATTR_NORMAL_WBWA
    );
    if (rc != UKE_SMMU_OK) {
        return rc;
    }

    UkeSmmuDsbSy();

    smrIdx  = state->SmrIdx;
    cbIdx   = state->CbIdx;
    /* S2CR.TYPE MUST be 0 (Translation) -- STRICTLY NEVER TYPE=1 (Bypass)! */
    s2crVal = UKE_SMMU_S2CR_TYPE_TRANS | (cbIdx & 0xFFU);
    tcr2Val = (state->Oas & 0x7U) | UKE_SMMU_TCR2_SEP_UPSTREAM;

    state->CbVa            = cbVa;
    state->CbSpan          = cbSpan;
    state->MsiDoorbellPa   = msiDoorbellPa;
    state->MsiDoorbellIova = UKE_SMMU_IOVA_MSI_PAGE | msiPageOff;
    state->DmaPoolPa       = dmaPoolPa;
    state->DmaPoolIova     = UKE_SMMU_IOVA_DMA_BASE;
    state->DmaPoolSize     = dmaPoolSize;

    state->ProgrammedCba2r = UKE_SMMU_CBA2R_VA64;
    state->ProgrammedCbar  = UKE_SMMU_CBAR_TYPE_S1;
    state->ProgrammedSmr   = UKE_SMMU_WCN6750_SMR_VAL;
    state->ProgrammedS2cr  = s2crVal;
    state->ProgrammedTtbr0 = state->PtPool.L1Pa;
    state->ProgrammedTcr   = UKE_SMMU_TCR_36BIT_4K;
    state->ProgrammedTcr2  = tcr2Val;
    state->ProgrammedMair0 = UKE_SMMU_MAIR0_DEFAULT;
    state->ProgrammedSctlr = UKE_SMMU_SCTLR_ENABLE;
    state->TlbSyncTimedOut = 0U;

    /*
     * 2. In kernel builds, uke-soc-arb.sys already programmed GR1/GR0 atomically
     *    (CBA2R -> CBAR -> S2CR -> SMR) under SmmuLock. Host tests write mock GR1/GR0 directly.
     */
#if !defined(_KERNEL_MODE) && !defined(UKE_KERNEL_BUILD)
    UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR1_CBA2R_BASE + (cbIdx * 4U), state->ProgrammedCba2r);
    UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR1_CBAR_BASE  + (cbIdx * 4U), state->ProgrammedCbar);
    UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR0_S2CR_BASE  + (smrIdx * 4U), state->ProgrammedS2cr);
    UkeSmmuDsbSy();
    UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR0_SMR_BASE   + (smrIdx * 4U), state->ProgrammedSmr);
    UkeSmmuDsbSy();
#endif

    /* 3. Program directly-mapped Context Bank CB[cb] */
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_SCTLR, 0U);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_FSR, UKE_SMMU_CB_FSR_FAULT_MASK);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TTBR0_LO, (UINT32)(state->ProgrammedTtbr0 & 0xFFFFFFFFULL));
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TTBR0_HI, (UINT32)(state->ProgrammedTtbr0 >> 32U));
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TTBR1_LO, 0U);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TTBR1_HI, 0U);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TCR2,  state->ProgrammedTcr2);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TCR,   state->ProgrammedTcr);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_MAIR0, state->ProgrammedMair0);
    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_MAIR1, 0U);
    UkeSmmuDsbSy();

    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TLBIALL, 0U);
    if (!UkeSmmuPollTlbSync(cbVa)) {
        state->TlbSyncTimedOut = 1U;
    }

    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_SCTLR, state->ProgrammedSctlr);
    UkeSmmuDsbSy();

    UkeSmmuWrite32(cbVa, UKE_SMMU_CB_TLBIALL, 0U);
    if (!UkeSmmuPollTlbSync(cbVa)) {
        state->TlbSyncTimedOut = 1U;
    }

    /* Read back GR0/GR1/CB registers for telemetry */
    state->ReadbackCba2r = UkeSmmuRead32(state->GrVa, UKE_SMMU_GR1_CBA2R_BASE + (cbIdx * 4U));
    state->ReadbackCbar  = UkeSmmuRead32(state->GrVa, UKE_SMMU_GR1_CBAR_BASE  + (cbIdx * 4U));
    state->ReadbackSmr   = UkeSmmuRead32(state->GrVa, UKE_SMMU_GR0_SMR_BASE   + (smrIdx * 4U));
    state->ReadbackS2cr  = UkeSmmuRead32(state->GrVa, UKE_SMMU_GR0_S2CR_BASE  + (smrIdx * 4U));
    state->ReadbackSctlr = UkeSmmuRead32(cbVa, UKE_SMMU_CB_SCTLR);
    state->Initialized   = 1U;

    return (state->TlbSyncTimedOut != 0U) ? UKE_SMMU_ERR_TLB_TIMEOUT : UKE_SMMU_OK;
}

UINT32 UkeSmmuMapDynamicRegion(
    UKE_SMMU_STATE *state,
    UINT64 iovaBase,
    UINT64 paBase,
    UINT32 sizeBytes,
    UINT32 attrType
)
{
    UINT64 minDynBase;
    UINT32 rc;

    if (state == 0 || state->Initialized == 0U || state->CbVa == 0 || state->CbSpan < UKE_SMMU_PAGE_SIZE) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if (sizeBytes == 0U ||
        (sizeBytes & (UKE_SMMU_PAGE_SIZE - 1U)) != 0U ||
        (iovaBase & UKE_SMMU_PAGE_MASK) != 0ULL ||
        (paBase & UKE_SMMU_PAGE_MASK) != 0ULL) {
        return UKE_SMMU_ERR_UNALIGNED;
    }

    minDynBase = UKE_SMMU_IOVA_DYNAMIC_BASE;
    if (state->DmaPoolSize > 0U &&
        (state->DmaPoolIova + (UINT64)state->DmaPoolSize) > minDynBase) {
        minDynBase = state->DmaPoolIova + (UINT64)state->DmaPoolSize;
    }

    /* Enforce strictly above CE pool [0xB0000000..0xB01FFFFF] and below MSI page 0xC0000000 */
    if (iovaBase < minDynBase ||
        iovaBase >= UKE_SMMU_IOVA_DMA_END ||
        (UINT64)sizeBytes > (UKE_SMMU_IOVA_DMA_END - iovaBase)) {
        return UKE_SMMU_ERR_IOVA_RANGE;
    }

    if ((paBase & ~UKE_SMMU_PA_MASK) != 0ULL ||
        (UINT64)sizeBytes > ((UKE_SMMU_PA_MASK | UKE_SMMU_PAGE_MASK) - paBase + 1ULL)) {
        return UKE_SMMU_ERR_BAD_PA;
    }

    rc = UkeSmmuPtMapRange(&state->PtPool, iovaBase, paBase, sizeBytes, attrType);
    if (rc != UKE_SMMU_OK) {
        return rc;
    }

    UkeSmmuDsbSy();
    UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TLBIALL, 0U);
    if (!UkeSmmuPollTlbSync(state->CbVa)) {
        state->TlbSyncTimedOut = 1U;
        return UKE_SMMU_ERR_TLB_TIMEOUT;
    }

    return UKE_SMMU_OK;
}

UINT32 UkeSmmuReadFsr(
    const UKE_SMMU_STATE *state,
    UKE_SMMU_FAULT_INFO *outFault
)
{
    UINT32 farLo;
    UINT32 farHi;

    if (outFault != 0) {
        UkeSmmuZeroMem(outFault, (UINT32)sizeof(*outFault));
    }
    if (state == 0 || state->CbVa == 0 || state->CbSpan < UKE_SMMU_PAGE_SIZE) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }

    if (outFault != 0) {
        outFault->Fsr    = UkeSmmuRead32(state->CbVa, UKE_SMMU_CB_FSR);
        farLo            = UkeSmmuRead32(state->CbVa, UKE_SMMU_CB_FAR_LO);
        farHi            = UkeSmmuRead32(state->CbVa, UKE_SMMU_CB_FAR_HI);
        outFault->Far    = ((UINT64)farHi << 32U) | (UINT64)farLo;
        outFault->Fsynr0 = UkeSmmuRead32(state->CbVa, UKE_SMMU_CB_FSYNR0);
        outFault->Fsynr1 = UkeSmmuRead32(state->CbVa, UKE_SMMU_CB_FSYNR1);
    }
    return UKE_SMMU_OK;
}

void UkeSmmuClearFsr(
    const UKE_SMMU_STATE *state,
    UINT32 fsrMask
)
{
    if (state == 0 || state->CbVa == 0 || state->CbSpan < UKE_SMMU_PAGE_SIZE) {
        return;
    }
    UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_FSR, fsrMask);
    UkeSmmuDsbSy();
}

UINT32 UkeSmmuTeardown(UKE_SMMU_STATE *state)
{
    UINT32 smrIdx;
    UINT32 cbIdx;

    if (state == 0) {
        return UKE_SMMU_ERR_INVALID_ARG;
    }
    if (!state->Initialized && !state->ArbHandle) {
        return UKE_SMMU_OK;
    }

    smrIdx = state->SmrIdx;
    cbIdx  = state->CbIdx;

    /* 1. Disable our Context Bank and invalidate its TLB entries */
    if (state->Initialized && state->CbVa != 0 && state->CbSpan >= UKE_SMMU_PAGE_SIZE) {
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_SCTLR, 0U);
        UkeSmmuDsbSy();
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TLBIALL, 0U);
        if (!UkeSmmuPollTlbSync(state->CbVa)) {
            state->TlbSyncTimedOut = 1U;
            return UKE_SMMU_ERR_TLB_TIMEOUT;
        }
        state->TlbSyncTimedOut = 0U;
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TTBR0_LO, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TTBR0_HI, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TTBR1_LO, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TTBR1_HI, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TCR2, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_TCR, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_MAIR0, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_MAIR1, 0U);
        UkeSmmuWrite32(state->CbVa, UKE_SMMU_CB_FSR, UKE_SMMU_CB_FSR_FAULT_MASK);
        UkeSmmuDsbSy();
    }

    /*
     * 2. Detach ONLY our allocated SMR/S2CR and clear CBA2R[cb].
     *    - S2CR[smrIdx] = TYPE=2 (FAULT) cleanly detaches from CB in hyp.img EL2.
     *    - SMR[smrIdx] = 0 clears VALID=0 and frees our SMR slot.
     *    - CBAR[cbIdx] is NOT written with 0 because hyp.img EL2 rejects any
     *      CBAR write with TYPE != 1.
     */
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    (void)smrIdx;
    (void)cbIdx;
    if (state->ArbHandle != 0U) {
        NTSTATUS status = UkeArbSmmuRelease(
            (PUKE_ARB_CLIENT_SESSION)state->ArbSession,
            state->ArbHandle,
            TRUE,
            0ULL
        );
        if (status != STATUS_SUCCESS) {
            return UKE_SMMU_ERR_RELEASE;
        }
        state->ArbHandle = 0U;
    }
#else
    if (state->GrVa != 0 && state->GrSpan >= UKE_WPSS_SMMU_RO_MAP_SPAN) {
        if (smrIdx < state->NumSmrg) {
            UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR0_S2CR_BASE + (smrIdx * 4U), UKE_SMMU_S2CR_TYPE_FAULT);
            UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR0_SMR_BASE  + (smrIdx * 4U), 0U);
        }
        if (cbIdx < state->NumCb) {
            UkeSmmuWrite32(state->GrVa, UKE_SMMU_GR1_CBA2R_BASE + (cbIdx * 4U), 0U);
        }
        UkeSmmuDsbSy();
    }
#endif

    state->Initialized = 0U;
    return UKE_SMMU_OK;
}
