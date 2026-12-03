// SPDX-License-Identifier: MIT
#pragma once

/*
 * uke_camera_abi.h - Shared ABI between uke_camera.sys (1.0.0.5+) and UkeCameraProbe.exe.
 *
 * Layout preserves all v1 (60 B) and v2 (124 B) fields at identical offsets so legacy probes
 * remain binary-compatible while v3 probes receive full Front OV08D10 (QUP1_SE0 GENI I2C +
 * apps_smmu SID 0x423 + GCC QUP1 vote) and Rear OV13B10 diagnostics.
 */

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
#else
#include <windows.h>
#include <winioctl.h>
#endif

#define UKE_CAM_ABI_VERSION_V1 1U
#define UKE_CAM_ABI_VERSION_V2 2U
#define UKE_CAM_ABI_VERSION    3U

#define UKE_CAM_DEVICE_REAR    L"\\\\.\\UkeCameraRear"
#define UKE_CAM_DEVICE_FRONT   L"\\\\.\\UkeCameraFront"

#define UKE_CAM_IOCTL_BASE     0x900
#define IOCTL_UKE_CAM_GET_STATUS \
    CTL_CODE(FILE_DEVICE_UNKNOWN, UKE_CAM_IOCTL_BASE + 1, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_CAM_READ_ID \
    CTL_CODE(FILE_DEVICE_UNKNOWN, UKE_CAM_IOCTL_BASE + 2, METHOD_BUFFERED, FILE_WRITE_DATA)
#define IOCTL_UKE_CAM_RESET \
    CTL_CODE(FILE_DEVICE_UNKNOWN, UKE_CAM_IOCTL_BASE + 3, METHOD_BUFFERED, FILE_WRITE_DATA)
#define IOCTL_UKE_CAM_GET_FRONT_STATUS \
    CTL_CODE(FILE_DEVICE_UNKNOWN, UKE_CAM_IOCTL_BASE + 4, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_CAM_READ_FRONT_ID \
    CTL_CODE(FILE_DEVICE_UNKNOWN, UKE_CAM_IOCTL_BASE + 5, METHOD_BUFFERED, FILE_WRITE_DATA)

typedef struct _UKE_CAM_STATUS_V1 {
    ULONG Size;
    ULONG Version;
    ULONG IsFront;
    ULONG PlatformPreInit;
    ULONG CciVersion;
    ULONG CciReady;
    ULONG SpbReady;
    ULONG IdReadAttempts;
    ULONG IdReadFailures;
    ULONG LastNtStatus;
    ULONG LastIdValue;
    ULONG IdExpected;
    ULONG IdMatch;
    ULONG BlockedPower;
    ULONG Reserved;
} UKE_CAM_STATUS_V1, *PUKE_CAM_STATUS_V1;

typedef struct _UKE_CAM_STATUS_V2 {
    /* ---- v1 prefix (60 bytes, exact offset compatibility) ---- */
    ULONG Size;
    ULONG Version;
    ULONG IsFront;
    ULONG PlatformPreInit;
    ULONG CciVersion;
    ULONG CciReady;
    ULONG SpbReady;
    ULONG IdReadAttempts;
    ULONG IdReadFailures;
    ULONG LastNtStatus;
    ULONG LastIdValue;
    ULONG IdExpected;
    ULONG IdMatch;
    ULONG BlockedPower;
    ULONG SelfPowerReady;

    /* ---- v2 diagnostics (64 bytes, total 124 bytes) ---- */
    ULONG LastHwError;
    ULONG LastHwStep;
    ULONG RawWord0;
    ULONG SidUsed;
    ULONG SidEcho;
    ULONG CciIrqStatus;
    ULONG CciReadLevel;
    ULONG RailEnMask;
    ULONG ClkEnMask;
    ULONG PinMask;
    ULONG MmCxHlvl;
    ULONG MxcHlvl;
    ULONG MmCxPinned;
    ULONG UnwindOk;
    ULONG RscId;
    ULONG GdscStatus;
} UKE_CAM_STATUS_V2, *PUKE_CAM_STATUS_V2;

typedef struct _UKE_CAM_STATUS {
    /* ---- v1 prefix (60 bytes, exact offset compatibility) ---- */
    ULONG Size;
    ULONG Version;
    ULONG IsFront;
    ULONG PlatformPreInit;
    ULONG CciVersion;
    ULONG CciReady;
    ULONG SpbReady;
    ULONG IdReadAttempts;
    ULONG IdReadFailures;
    ULONG LastNtStatus;
    ULONG LastIdValue;
    ULONG IdExpected;
    ULONG IdMatch;
    ULONG BlockedPower;
    ULONG SelfPowerReady;      /* v1 Reserved slot: 1 when CmdDb/RSC/GCC/CAMCC/TLMM mapped & resolved */

    /* ---- v2 diagnostics (rear OV13B10 + shared rail/clk/pin/unwind telemetry) ---- */
    ULONG LastHwError;         /* UKE_CAM_HW_* status code (0 = OK) */
    ULONG LastHwStep;          /* Stage where LastHwError occurred (0 = none/complete) */
    ULONG RawWord0;            /* Rear: CCI0 M1 READ_DATA word0; Front: full 4-byte ID4 */
    ULONG SidUsed;             /* 7-bit I2C SID that ACKed (0x10 primary or 0x36 / 0x20 alt) */
    ULONG SidEcho;             /* Rear: Byte 0 of RawWord0 (0x21 for SID 0x10); Front: 0 */
    ULONG CciIrqStatus;        /* Rear: CCI0 IRQ_STATUS_0; Front: GENI_M_IRQ_STATUS */
    ULONG CciReadLevel;        /* Rear: CCI0 M1_READ_BUF_LEVEL; Front: SE_DMA_IRQ_STAT */
    ULONG RailEnMask;          /* Bitmask of RPMh VRM rails voted ON */
    ULONG ClkEnMask;           /* Bitmask of clocks/GDSC/PLL enabled */
    ULONG PinMask;             /* Bitmask of TLMM pins configured */
    ULONG MmCxHlvl;            /* Resolved CmdDb ARC hlvl for mmcx.lvl @ NOM (0x100) */
    ULONG MxcHlvl;             /* Resolved CmdDb ARC hlvl for mxc.lvl  @ NOM (0x100) */
    ULONG MmCxPinned;          /* 1 once mmcx.lvl & mxc.lvl NOM floor is active (kept ON) */
    ULONG UnwindOk;            /* 1 if reverse unwind completed cleanly */
    ULONG RscId;               /* APPS RSC drv-2 DRV_ID register readback */
    ULONG GdscStatus;          /* cam_cc_titan_top_gdsc GDSCR snapshot after enable */

    /* ---- v3 diagnostics (Front OV08D10 QUP1_SE0 GENI I2C + apps_smmu + GCC QUP1) ---- */
    ULONG FrontId4;            /* Front OV08D10 4-byte ID readback from regs 0x00..0x03 */
    ULONG GeniFwRev;           /* QUP1_SE0 GENI_FW_REVISION_RO (0x0068, proto in [15:8]) */
    ULONG GeniDmaIf;           /* QUP1_SE0 GENI_DMA_IF_EN_RO (0x0064, bit 0 = SE_DMA req) */
    ULONG GeniIos;             /* QUP1_SE0 GENI_IOS (0x0908) SDA/SCL line state */
    ULONG GeniMStat;           /* QUP1_SE0 last GENI_M_IRQ_STATUS */
    ULONG GeniDmaStat;         /* QUP1_SE0 last SE_DMA_TX/RX_IRQ_STAT */
    ULONG FrontProbeStage;     /* 1=page_wr(0xFD=0), 2=reg_wr(0x00), 3=id_rd(4B) */
    ULONG SmmuSlot;            /* apps_smmu SMR slot for SID 0x423 (0xFFFFFFFF = unused) */
    ULONG SmmuBank;            /* apps_smmu CB bank for SID 0x423 (0xFFFFFFFF = unused) */
    ULONG SmmuOwned;           /* 1 if driver allocated & released SMR slot, 0 otherwise */
    ULONG QupVoteBefore;       /* GCC 0x00152010 APCS vote2 snapshot before enable */
    ULONG QupVoteAfterUnw;     /* GCC 0x00152010 APCS vote2 snapshot after unwind */
    ULONG FrontSelfPowerReady; /* 1 when Front QUP1_SE0/SMMU/GCC/ldoc3 path is ready */
} UKE_CAM_STATUS, *PUKE_CAM_STATUS;
