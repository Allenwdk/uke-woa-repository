// SPDX-License-Identifier: MIT
#pragma once

/*
 * Runtime telemetry & diagnostic IOCTL interface for uke_ppm_pep.
 * Protected by the INF device SDDL (SYSTEM + Administrators only).
 */

/* {7A4E3C91-5B28-4D1E-913A-6C8F224E9018} */
DEFINE_GUID(GUID_DEVINTERFACE_UKE_PPM_PEP,
    0x7a4e3c91, 0x5b28, 0x4d1e, 0x91, 0x3a, 0x6c, 0x8f, 0x22, 0x4e, 0x90, 0x18);

#define IOCTL_UKE_PPM_SET_LIVE_PSCI \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x851, METHOD_BUFFERED, FILE_WRITE_DATA)

#define IOCTL_UKE_PPM_GET_PSCI_STATS \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x852, METHOD_BUFFERED, FILE_READ_DATA)

#define IOCTL_UKE_PPM_DUMP_GIC \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x853, METHOD_BUFFERED, FILE_READ_DATA)

#define UKE_PPM_LIVE_MAX_DURATION_MS 3600000U

typedef struct _UKE_PPM_LIVE_PSCI_IN {
    ULONG CpuMask;           /* bitmask of CPUs 0..7 permitted to enter PSCI; 0 = disarm */
    ULONG MaxCpuState;       /* 0 = WFI, 1 = pc (0x40000003), 2 = rail-pc (0x40000004) */
    ULONG MaxPlatformState;  /* 0 = WFI, 1 = L3-Off, 2 = CX-Ret, 3 = LLCC-Off */
    ULONG DurationMs;        /* 0 = indefinite until next IOCTL; else auto-disarm timer ms */
    ULONG ResetCounters;     /* non-zero = reset PSCI counters when arming */
    ULONG AllowClusterInS0;  /* 0 = cluster states only in resiliency; 1 = allow in S0 */
} UKE_PPM_LIVE_PSCI_IN, *PUKE_PPM_LIVE_PSCI_IN;

typedef struct _UKE_PPM_PSCI_STATS_OUT {
    ULONG RuntimeCpuMask;
    ULONG RuntimeMaxCpuState;
    ULONG RuntimeMaxPlatformState;
    ULONG AllowClusterInS0;
    ULONG EnablePsciIdle;
    ULONG PsciOsiEnabled;
    ULONG CpuIdleCount;
    ULONG PlatformIdleCount;
    ULONG PsciPcAttempts;
    ULONG PsciClusterAttempts;
    ULONG PsciPcSuccess;
    ULONG PsciRailPcSuccess;
    ULONG PsciL3OffSuccess;
    ULONG PsciCxRetSuccess;
    ULONG PsciLlccOffSuccess;
    ULONG PsciPcAborts;
    ULONG PsciPcErrors;
    LONG  PsciPcLastStatus;
    ULONG PsciLastStateId;
    ULONG PsciSuccessCpuMask;
    ULONG PsciAbortCpuMask;
    ULONG PsciTimerRestoreCount;
    ULONG DripsEntryCount;
    ULONG L3OffEntryCount;
    ULONG CxRetEntryCount;
    ULONG LlccOffEntryCount;
    ULONG ResiliencyActive;
    ULONG GicrWakerFixedMask;
} UKE_PPM_PSCI_STATS_OUT, *PUKE_PPM_PSCI_STATS_OUT;

typedef struct _UKE_PPM_GICR_CPU {
    ULONG TyperLo;
    ULONG TyperHi;
    ULONG Waker;
    ULONG IGroupR0;
    ULONG IsEnabler0;
    ULONG IsPendr0;
    ULONG IsActiver0;
    ULONG Pwrr;
} UKE_PPM_GICR_CPU, *PUKE_PPM_GICR_CPU;

typedef struct _UKE_PPM_GICD_SPI_INFO {
    ULONG     Irq;
    ULONG     Enabled;
    ULONG     Group1;
    ULONG     Priority;
    ULONGLONG Irouter;
} UKE_PPM_GICD_SPI_INFO, *PUKE_PPM_GICD_SPI_INFO;

#define UKE_PPM_MAX_PEND_SPIS 16U

typedef struct _UKE_PPM_GIC_DUMP_OUT {
    ULONG                 GicdValid;
    ULONG                 GicrValid;
    ULONG                 QtimerFrameValid;
    ULONG                 GicdCtlr;
    ULONG                 QtimerCntpCtl;
    ULONG                 QtimerCntvCtl;
    ULONG                 PendingSpiCount;
    ULONG                 Reserved;
    UKE_PPM_GICD_SPI_INFO PendingSpis[UKE_PPM_MAX_PEND_SPIS];
    UKE_PPM_GICR_CPU      Gicr[8];
} UKE_PPM_GIC_DUMP_OUT, *PUKE_PPM_GIC_DUMP_OUT;
