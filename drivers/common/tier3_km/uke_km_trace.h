// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 3 Kernel-Mode Unified TraceLogging ETW Provider Helper (Phase 3).
 *
 * Uses Windows TraceLoggingProvider.h (backed directly by ntoskrnl EtwRegister /
 * EtwWriteTransfer / EtwUnregister -- zero extra .lib dependencies).
 *
 * Excluded from uke-ufs (storport.sys-only per ADR-003).
 * Safe at <= DISPATCH_LEVEL once registered at PASSIVE_LEVEL in DriverEntry.
 */

#include <ntddk.h>
#include <evntrace.h>
#include <TraceLoggingProvider.h>

#define UKE_TRACE_LVL_CRITICAL       1U
#define UKE_TRACE_LVL_ERROR          2U
#define UKE_TRACE_LVL_WARNING        3U
#define UKE_TRACE_LVL_INFO           4U
#define UKE_TRACE_LVL_VERBOSE        5U

#define UKE_TRACE_KW_LIFECYCLE       0x0000000000000001ULL
#define UKE_TRACE_KW_POWER           0x0000000000000002ULL
#define UKE_TRACE_KW_DMA_QUARANTINE  0x0000000000000004ULL
#define UKE_TRACE_KW_IPC             0x0000000000000008ULL
#define UKE_TRACE_KW_ERROR           0x0000000000000010ULL
#define UKE_TRACE_KW_RECOVERY        0x0000000000000020ULL

#define UKE_TRACE_DECLARE_PROVIDER(ProviderSym) \
    TRACELOGGING_DECLARE_PROVIDER(ProviderSym)

#define UKE_TRACE_EXPAND_(x) x
#define UKE_TRACE_DEFINE_PROVIDER_IMPL_(ProviderSym, ProviderName, GuidTuple) \
    TRACELOGGING_DEFINE_PROVIDER(ProviderSym, ProviderName, GuidTuple)
#define UKE_TRACE_DEFINE_PROVIDER(ProviderSym, ProviderName, GuidTuple) \
    UKE_TRACE_DEFINE_PROVIDER_IMPL_(ProviderSym, ProviderName, GuidTuple)

#define UKE_TRACE_REGISTER(ProviderSym) \
    (void)TraceLoggingRegister(ProviderSym)

#define UKE_TRACE_UNREGISTER(ProviderSym) \
    TraceLoggingUnregister(ProviderSym)

#define UKE_TRACE_LIFECYCLE(ProviderSym, OpName, NtSt, DetailU32) \
    TraceLoggingWrite( \
        ProviderSym, \
        "Lifecycle", \
        TraceLoggingLevel(UKE_TRACE_LVL_INFO), \
        TraceLoggingKeyword(UKE_TRACE_KW_LIFECYCLE), \
        TraceLoggingString((OpName), "Op"), \
        TraceLoggingHexInt32((ULONG)(NtSt), "NtStatus"), \
        TraceLoggingUInt32((ULONG)(DetailU32), "Detail") \
    )

#define UKE_TRACE_POWER(ProviderSym, TransitionName, TargetState, NtSt) \
    TraceLoggingWrite( \
        ProviderSym, \
        "Power", \
        TraceLoggingLevel(UKE_TRACE_LVL_INFO), \
        TraceLoggingKeyword(UKE_TRACE_KW_POWER), \
        TraceLoggingString((TransitionName), "Transition"), \
        TraceLoggingUInt32((ULONG)(TargetState), "TargetState"), \
        TraceLoggingHexInt32((ULONG)(NtSt), "NtStatus") \
    )

#define UKE_TRACE_DMA_QUARANTINE(ProviderSym, ReasonU32, RegionsU32, BytesU64, OldestAgeMsU64, DegradedBool) \
    do { \
        if (DegradedBool) { \
            TraceLoggingWrite( \
                ProviderSym, \
                "DmaQuarantine", \
                TraceLoggingLevel(UKE_TRACE_LVL_CRITICAL), \
                TraceLoggingKeyword(UKE_TRACE_KW_DMA_QUARANTINE), \
                TraceLoggingUInt32((ULONG)(ReasonU32), "Reason"), \
                TraceLoggingUInt32((ULONG)(RegionsU32), "QuarantinedRegions"), \
                TraceLoggingUInt64((ULONGLONG)(BytesU64), "QuarantinedBytes"), \
                TraceLoggingUInt64((ULONGLONG)(OldestAgeMsU64), "OldestAgeMs"), \
                TraceLoggingBoolean(TRUE, "Degraded") \
            ); \
        } else { \
            TraceLoggingWrite( \
                ProviderSym, \
                "DmaQuarantine", \
                TraceLoggingLevel(UKE_TRACE_LVL_WARNING), \
                TraceLoggingKeyword(UKE_TRACE_KW_DMA_QUARANTINE), \
                TraceLoggingUInt32((ULONG)(ReasonU32), "Reason"), \
                TraceLoggingUInt32((ULONG)(RegionsU32), "QuarantinedRegions"), \
                TraceLoggingUInt64((ULONGLONG)(BytesU64), "QuarantinedBytes"), \
                TraceLoggingUInt64((ULONGLONG)(OldestAgeMsU64), "OldestAgeMs"), \
                TraceLoggingBoolean(FALSE, "Degraded") \
            ); \
        } \
    } while (0)

#define UKE_TRACE_ERROR(ProviderSym, OpName, NtSt, UkeSt, AuxU32) \
    TraceLoggingWrite( \
        ProviderSym, \
        "Error", \
        TraceLoggingLevel(UKE_TRACE_LVL_ERROR), \
        TraceLoggingKeyword(UKE_TRACE_KW_ERROR), \
        TraceLoggingString((OpName), "Op"), \
        TraceLoggingHexInt32((ULONG)(NtSt), "NtStatus"), \
        TraceLoggingUInt32((ULONG)(UkeSt), "UkeStatus"), \
        TraceLoggingUInt32((ULONG)(AuxU32), "Aux") \
    )

/* Deterministic per-driver TraceLogging provider GUIDs (matching tools/uke-boot.wprp). */
#define UKE_ETW_GUID_SOC_ARB  (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x01)
#define UKE_ETW_GUID_WPSS     (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x02)
#define UKE_ETW_GUID_ADSP     (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x03)
#define UKE_ETW_GUID_AUDIO    (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x04)
#define UKE_ETW_GUID_CAMERA   (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x05)
#define UKE_ETW_GUID_QUP_SPI  (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x06)
#define UKE_ETW_GUID_QUP_I2C  (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x07)
#define UKE_ETW_GUID_KBD      (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x08)
#define UKE_ETW_GUID_SPMI     (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x09)
#define UKE_ETW_GUID_BATTERY  (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x0A)
#define UKE_ETW_GUID_PEN      (0x554B4503, 0x4554, 0x5701, 0x55, 0x4B, 0x45, 0x00, 0x00, 0x00, 0x00, 0x0B)
