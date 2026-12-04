/* SPDX-License-Identifier: MIT */
/*
 * uke_camera_hw_internal.h - Internal hardware helpers shared across camera HW TUs.
 */
#ifndef UKE_CAMERA_HW_INTERNAL_H
#define UKE_CAMERA_HW_INTERNAL_H

#include "uke_camera_hw.h"
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include "../../common/tier3_km/uke_km_arb_client.h"
#endif

#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
#include <intrin.h>
#endif

typedef struct _UKE_CAM_RSC_CMD {
    uke_u32 Addr;
    uke_u32 Data;
} UKE_CAM_RSC_CMD;

typedef struct _UKE_CAM_SMMU_BYPASS {
    uke_u32 Configured;
    uke_u32 OwnedSlot;
    uke_u32 Slot;
    uke_u32 Bank;
    uke_u32 PageSize;
    uke_u32 GlobalSize;
    uke_u32 ArbHandle;
} UKE_CAM_SMMU_BYPASS;

typedef struct _UKE_CAM_QUP1_CLK_STATE {
    uke_u32 VoteBefore;
    uke_u32 WeVotedBits;
    uke_u32 Voted;
} UKE_CAM_QUP1_CLK_STATE;

static __inline void UkeCamZeroMem(void *ptr, uke_u32 size)
{
    uke_u8 *p = (uke_u8 *)ptr;
    uke_u32 i;
    for (i = 0U; i < size; ++i) {
        p[i] = 0U;
    }
}

static __inline void UkeCamBarrier(void)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    KeMemoryBarrier();
#elif defined(_MSC_VER)
    _ReadWriteBarrier();
#endif
}

static __inline void UkeCamDsbSy(void)
{
#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
    __dsb(_ARM64_BARRIER_SY);
#elif defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    KeMemoryBarrier();
#elif defined(_MSC_VER)
    _ReadWriteBarrier();
#endif
}

static __inline uke_u32 UkeCamRd32(const volatile uke_u8 *base, uke_u32 offset)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    return (uke_u32)READ_REGISTER_ULONG((volatile ULONG *)(base + offset));
#else
    return *(const volatile uke_u32 *)(base + offset);
#endif
}

static __inline uke_u16 UkeCamRd16(const volatile uke_u8 *base, uke_u32 offset)
{
    uke_u32 lo = (uke_u32)base[offset];
    uke_u32 hi = (uke_u32)base[offset + 1U];
    return (uke_u16)(lo | (hi << 8U));
}

static __inline void UkeCamWr32(volatile uke_u8 *base, uke_u32 offset, uke_u32 value)
{
#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
    WRITE_REGISTER_ULONG((volatile ULONG *)(base + offset), (ULONG)value);
#else
    *(volatile uke_u32 *)(base + offset) = value;
#endif
}

static __inline uke_u64 UkeCamNowUs(const UKE_CAM_HW_CTX *ctx, uke_u64 fallbackUs)
{
    if (ctx != 0 && ctx->Ops.GetTimeUs != 0) {
        return ctx->Ops.GetTimeUs(ctx->Ops.UserCtx);
    }
    return fallbackUs;
}

static __inline void UkeCamDelay(const UKE_CAM_HW_CTX *ctx, uke_u32 us, uke_u64 *fallbackUs)
{
    if (ctx != 0 && ctx->Ops.DelayUs != 0 && us > 0U) {
        ctx->Ops.DelayUs(ctx->Ops.UserCtx, us);
    }
    if (fallbackUs != 0) {
        *fallbackUs += (uke_u64)us;
    }
}

/* Power, clock, RSC, GDSC, PLL0, and SMMU helpers (uke_camera_hw_pwr.c) */
uke_u32 UkeCamRscSendAmcBatch(
    UKE_CAM_HW_CTX *ctx,
    const UKE_CAM_RSC_CMD *cmds,
    uke_u32 cmdCount);

uke_u32 UkeCamCbcrEnable(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *base,
    uke_u32 offset,
    int haltDelayOnly,
    uke_u32 *outWasOn);

void UkeCamCbcrDisable(volatile uke_u8 *base, uke_u32 offset);

uke_u32 UkeCamRcgConfigure(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 cmdRcgrOff,
    uke_u32 cfgVal,
    int hasMnd);

int UkeCamTitanGdscIsOn(uke_u32 gdscr, uke_u32 cfgGdscr);
int UkeCamTitanGdscDisable(UKE_CAM_HW_CTX *ctx);
uke_u32 UkeCamTitanGdscEnable(UKE_CAM_HW_CTX *ctx, uke_u32 *outGdscVal);
uke_u32 UkeCamPll0Enable(UKE_CAM_HW_CTX *ctx, uke_u32 *outWeEnabled);
void UkeCamPll0Disable(UKE_CAM_HW_CTX *ctx);

uke_u32 UkeCamSmmuConfigureBypassEx(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 sid,
    uke_u32 sidMask,
    UKE_CAM_SMMU_BYPASS *outCtx);

uke_u32 UkeCamSmmuConfigureBypass(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 sid,
    UKE_CAM_SMMU_BYPASS *outCtx);

void UkeCamSmmuReleaseBypass(UKE_CAM_HW_CTX *ctx, UKE_CAM_SMMU_BYPASS *smmuCtx);

/* Rear CCI helpers (uke_camera_hw_rear.c) */
void UkeCamCciClearIrqs(volatile uke_u8 *cciBase);
uke_u32 UkeCamCciWaitIrq0(
    UKE_CAM_HW_CTX *ctx,
    uke_u32 waitMask,
    uke_u32 *outIrq0);

/* Front QUP1 + GENI I2C helpers (uke_camera_hw_front.c) */
uke_u32 UkeCamQup1ClocksEnable(
    UKE_CAM_HW_CTX *ctx,
    UKE_CAM_QUP1_CLK_STATE *st,
    uke_u32 *ioClkEnMask);

void UkeCamQup1ClocksUnwind(
    UKE_CAM_HW_CTX *ctx,
    const UKE_CAM_QUP1_CLK_STATE *st,
    uke_u32 *outVoteAfter);

void UkeCamGeniSeInit(volatile uke_u8 *seBase, uke_u32 useDma);

uke_u32 UkeCamGeniI2cSegment(
    UKE_CAM_HW_CTX *ctx,
    volatile uke_u8 *seBase,
    uke_u32 useDma,
    volatile uke_u8 *dmaVa,
    uke_u64 dmaPa,
    uke_u8 sid7,
    int isRead,
    int stretch,
    uke_u8 *buf,
    uke_u32 len,
    uke_u32 *outMStat,
    uke_u32 *outDmaStat,
    int *outGotNack);

#endif /* UKE_CAMERA_HW_INTERNAL_H */
