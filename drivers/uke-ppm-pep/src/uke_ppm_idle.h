// SPDX-License-Identifier: MIT
#pragma once

#include "uke_epss_hw.h"

#define UKE_PPM_WFI_STATE 0U
/* WFI can return autonomously. Neither dependency ABI may require a
 * processor to stay halted until PoFx explicitly requests its wake. */
#define UKE_PPM_WFI_WAKES_SPURIOUSLY UKE_TRUE
#define UKE_PPM_WFI_LOOSE_DEPENDENCY UKE_PPM_WFI_WAKES_SPURIOUSLY
#define UKE_PPM_UNKNOWN_CPU_STATE UKE_U32_MAX
#define UKE_PPM_PLATFORM_WFI 0U
#define UKE_PPM_NO_PLATFORM UKE_U32_MAX
#define UKE_PPM_CPU_MASK ((1U << UKE_EPSS_CPU_COUNT) - 1U)
#define UKE_PPM_INITIATOR 0U
#define UKE_PPM_VETO_TOPOLOGY 1U
#define UKE_PPM_VETO_DEVICE 2U
#define UKE_PPM_VETO_COUNT 2U

enum {
    UkePpmDeviceEmpty,
    UkePpmDeviceActive,
    UkePpmDeviceIdle
};

static inline uke_bool UkePpmValidIdle(uke_u32 cpuState, uke_u32 platformState)
{
    return cpuState == UKE_PPM_WFI_STATE &&
           (platformState == UKE_PPM_NO_PLATFORM || platformState == UKE_PPM_PLATFORM_WFI);
}

/* With a hypervisor, PRE_EXECUTE and COMPLETE report only the platform state. */
static inline uke_bool UkePpmValidPlatformNotification(uke_u32 cpuState, uke_u32 platformState)
{
    return UkePpmValidIdle(cpuState, platformState) ||
           (cpuState == UKE_PPM_UNKNOWN_CPU_STATE && platformState == UKE_PPM_PLATFORM_WFI);
}

typedef struct _UKE_PPM_WAKE {
    uke_bool Halted;
    uke_bool NeedInterruptForCompletion;
} UKE_PPM_WAKE;

static inline UKE_PPM_WAKE UkePpmWfiWake(uke_bool armed)
{
    UKE_PPM_WAKE wake;
    /* Arming a spurious WFI cannot certify a stable halt. An IPI pending
     * before the instruction also prevents a lost wake. */
    wake.Halted = UKE_FALSE;
    wake.NeedInterruptForCompletion = armed;
    return wake;
}

/* PoFx supplies ULONG indices. A V1 notification has no list. V2 can
 * describe state 0 in both fields, but this is still one transition. */
static inline uke_bool UkePpmResolvePlatform(uke_u32 platform, uke_u32 count,
    const unsigned long *states, uke_u32 *selected)
{
    if (platform != UKE_PPM_NO_PLATFORM && platform != UKE_PPM_PLATFORM_WFI) {
        return UKE_FALSE;
    }
    if (count == 0U) {
        *selected = platform;
        return UKE_TRUE;
    }
    if (count != 1U || states == NULL || states[0] != UKE_PPM_PLATFORM_WFI) {
        return UKE_FALSE;
    }
    *selected = UKE_PPM_PLATFORM_WFI;
    return UKE_TRUE;
}

static inline uke_u32 UkePpmWfiVeto(uke_u32 platformState, uke_u32 registered, uke_u32 deviceVetoes)
{
    if (platformState != UKE_PPM_PLATFORM_WFI) {
        return 0U;
    }
    if (registered != UKE_PPM_CPU_MASK) {
        return UKE_PPM_VETO_TOPOLOGY;
    }
    return deviceVetoes != 0U ? UKE_PPM_VETO_DEVICE : 0U;
}

static inline uke_bool UkePpmValidPlatformAttempt(uke_u32 cpu, uke_u32 platformState)
{
    return cpu < UKE_EPSS_CPU_COUNT && platformState == UKE_PPM_PLATFORM_WFI;
}

static inline uke_u32 UkePpmDeviceVetoMask(uke_bool requireD3, uke_u32 deviceState, uke_u32 bit)
{
    return requireD3 && deviceState == UkePpmDeviceActive ? bit : 0U;
}

static inline uke_u64 UkePpmElapsed100ns(uke_u64 started, uke_u64 ended)
{
    return ended >= started ? ended - started : 0U;
}

/* PRE_EXECUTE replaces EXECUTE for a hypervisor-owned platform entry. */
static inline uke_bool UkePpmStartsResidency(uke_bool prepare, uke_u32 cpuState,
    uke_u32 platform)
{
    return platform == UKE_PPM_PLATFORM_WFI &&
           (prepare ? cpuState == UKE_PPM_UNKNOWN_CPU_STATE : cpuState == UKE_PPM_WFI_STATE);
}

static inline uke_u64 UkePpmResidency100ns(uke_u64 startTicks, uke_u64 endTicks)
{
    /* SM7675 CNTVCT runs at 19.2 MHz. Divide first for long intervals. */
    uke_u64 ticks = UkePpmElapsed100ns(startTicks, endTicks);
    return (ticks / 48U) * 25U + ((ticks % 48U) * 25U) / 48U;
}

typedef struct _UKE_PPM_BLOCKING {
    uke_u64 Updated100ns;
    uke_u64 Total100ns;
    uke_u32 Veto;
} UKE_PPM_BLOCKING;

/* Track the union of topology and RTC veto intervals. A query is a
 * snapshot, so repeated queries never consume or double-count time. */
static inline uke_u64 UkePpmBlockingTime(const UKE_PPM_BLOCKING *account, uke_u64 now)
{
    return account->Total100ns + (account->Veto != 0U ?
        UkePpmElapsed100ns(account->Updated100ns, now) : 0U);
}

static inline void UkePpmUpdateBlocking(UKE_PPM_BLOCKING *account, uke_u64 now,
    uke_u32 veto, uke_bool reset)
{
    account->Total100ns = reset ? 0U : UkePpmBlockingTime(account, now);
    account->Updated100ns = now;
    account->Veto = veto;
}

#define UKE_PPM_DEVICE_COUNT 20U
#define UKE_PPM_DEVICE_BITS ((1U << UKE_PPM_DEVICE_COUNT) - 1U)
#define UKE_PPM_RTC_BIT (1U << 2)

static inline uke_u32 UkePpmD3Policy(uke_u32 mask, uke_bool rtc)
{
    return (mask & UKE_PPM_DEVICE_BITS) | (rtc ? UKE_PPM_RTC_BIT : 0U);
}

static inline uke_u32 UkePpmEpochEdge(uke_bool armed, uke_u32 value)
{
    return value > 1U || value == armed ? 0U : (value ? 1U : 2U);
}

static inline uke_bool UkePpmSocSupported(uke_u32 platform, uke_u32 subsystem)
{
    return platform == UKE_PPM_PLATFORM_WFI && subsystem <= UKE_PPM_DEVICE_COUNT;
}

static inline uke_u32 UkePpmCsEdge(uke_bool isS0, uke_bool wasActive, uke_bool entering)
{
    return (!isS0 || wasActive == entering) ? 0U : (entering ? 1U : 2U);
}

/* A dimmed display, AC, UPS and incomplete initial notifications all
 * leave the ordinary OS policy in effect. This is not a DRIPS signal. */
#define UKE_PPM_DISPLAY_OFF 1U
#define UKE_PPM_ON_BATTERY  2U

static inline uke_bool UkePpmBudgetActive(uke_u32 flags)
{
    return flags == (UKE_PPM_DISPLAY_OFF | UKE_PPM_ON_BATTERY);
}

static inline uke_u32 UkePpmBudgetLimit(const UKE_EPSS_DOMAIN_TABLE *hw,
    uke_u32 flags)
{
    return UkePpmBudgetActive(flags) && hw->Source == UKE_EPSS_LUT_SOURCE_HW ?
        hw->LowestNonlinearFreqMhz : hw->HighestFreqMhz;
}
