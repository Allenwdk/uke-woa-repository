// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#pragma warning(push)
#pragma warning(disable: 4068 4201 4214 4324)
#include <ntddk.h>
#pragma warning(pop)
typedef UINT8   uke_u8;
typedef UINT16  uke_u16;
typedef UINT32  uke_u32;
typedef UINT64  uke_u64;
typedef BOOLEAN uke_bool;
typedef SIZE_T  uke_size;
#define UKE_TRUE  TRUE
#define UKE_FALSE FALSE
#define UKE_U32_MAX ((uke_u32)0xFFFFFFFFU)
#define UKE_SIZE_MAX ((uke_size)(~(uke_size)0U))
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
typedef bool     uke_bool;
typedef size_t   uke_size;
#define UKE_TRUE  true
#define UKE_FALSE false
#define UKE_U32_MAX UINT32_MAX
#define UKE_SIZE_MAX SIZE_MAX
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_EPSS_DOMAIN_COUNT       3U
#define UKE_EPSS_CPU_COUNT          8U
#define UKE_EPSS_MAX_LUT_ENTRIES    40U
#define UKE_EPSS_LUT_TABLE_CAP      64U
#define UKE_EPSS_XO_KHZ             19200U

/* SM7675 EPSS MMIO base addresses (within UEFI APSS_HM 0x17000000..0x19000000) */
#define UKE_EPSS_BASE_DOMAIN0       0x17D91000ULL
#define UKE_EPSS_BASE_DOMAIN1       0x17D92000ULL
#define UKE_EPSS_BASE_DOMAIN2       0x17D93000ULL
#define UKE_EPSS_MMIO_SIZE          0x1000U

/* Qualcomm EPSS register offsets (qcom-cpufreq-hw.c epss_soc_data) */
#define UKE_EPSS_REG_ENABLE         0x000U
#define UKE_EPSS_REG_DOMAIN_STATE   0x020U
#define UKE_EPSS_REG_DCVS_CTRL      0x0B0U
#define UKE_EPSS_REG_FREQ_LUT       0x100U
#define UKE_EPSS_REG_VOLT_LUT       0x200U
#define UKE_EPSS_REG_INTR_CLR       0x308U
#define UKE_EPSS_REG_PERF_STATE     0x320U
#define UKE_EPSS_LUT_ROW_SIZE       4U

#define UKE_EPSS_LUT_SOURCE_NONE     0U
#define UKE_EPSS_LUT_SOURCE_HW       1U
#define UKE_EPSS_LUT_SOURCE_FALLBACK 2U

typedef struct _UKE_EPSS_PERF_STATE {
    uke_u32 FreqMhz;
    uke_u32 EpssIndex;
    uke_u32 RawLutEntry;
} UKE_EPSS_PERF_STATE;

typedef struct _UKE_EPSS_DOMAIN_TABLE {
    uke_u32 DomainId;
    uke_u32 MemberCount;
    uke_u32 Source;
    uke_u32 StateCount;
    uke_u32 MaxValidLutIndex;
    uke_u32 HighestFreqMhz;
    uke_u32 NominalFreqMhz;
    uke_u32 LowestNonlinearFreqMhz;
    uke_u32 LowestFreqMhz;
    UKE_EPSS_PERF_STATE States[UKE_EPSS_MAX_LUT_ENTRIES];
    uke_u32 LutIndexToFreqMhz[UKE_EPSS_LUT_TABLE_CAP];
} UKE_EPSS_DOMAIN_TABLE;

uke_u32 UkeEpssDomainForCpu(uke_u32 cpuIndex);
uke_u64 UkeEpssPhysBaseForDomain(uke_u32 domainId);
uke_u32 UkeEpssMemberCountForDomain(uke_u32 domainId);

uke_bool UkeEpssParseDeviceIdCpuIndex(
    const uke_u16 *chars,
    uke_size charCount,
    uke_u32 *outCpuIndex);

uke_u32 UkeEpssDecodeLutFreqMhz(uke_u32 rawEntry);

void UkeEpssInitDomainFromRawLut(
    uke_u32 domainId,
    const uke_u32 *rawLut,
    uke_u32 rawCount,
    UKE_EPSS_DOMAIN_TABLE *out);

uke_bool UkeEpssSelectDiscreteState(
    const UKE_EPSS_DOMAIN_TABLE *tbl,
    uke_u8 minState,
    uke_u8 maxState,
    uke_u8 desiredState,
    uke_u32 *outEpssIdx,
    uke_u32 *outFreqMhz);

uke_bool UkeEpssSelectPerformance(
    const UKE_EPSS_DOMAIN_TABLE *tbl,
    uke_u32 minPerf,
    uke_u32 maxPerf,
    uke_u32 desiredPerf,
    uke_u32 *outEpssIdx,
    uke_u32 *outFreqMhz);

uke_u32 UkeEpssFreqForRawPerfReg(
    const UKE_EPSS_DOMAIN_TABLE *tbl,
    uke_u32 rawReg320);

#ifdef __cplusplus
}
#endif
