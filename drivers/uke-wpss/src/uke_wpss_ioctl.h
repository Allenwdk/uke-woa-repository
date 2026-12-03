// SPDX-License-Identifier: MIT
#pragma once

/*
 * Shared User/Kernel IOCTL ABI for Xiaomi Pad 7 (SM7675 / xiaomi-uke)
 * QCA6750 WPSS / SMEM / IPCC / SCM / Gate F2a Pre-Flight Driver (ACPI\UKEW6750).
 *
 * All structures use fixed-width UINT32/UINT64 fields with explicit 8-byte
 * alignment and zero implicit compiler padding for identical x64/ARM64 ABI.
 */

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include <ntddk.h>
#include <guiddef.h>
#elif defined(_WIN32)
#include <windows.h>
#include <winioctl.h>
#include <guiddef.h>
#include <stdint.h>
#else
#include <stdint.h>
typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int32_t  INT32;
typedef int64_t  INT64;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* {6750A001-554B-4557-9001-554B45575053} */
#ifdef DEFINE_GUID
DEFINE_GUID(
    GUID_DEVINTERFACE_UKE_WPSS,
    0x6750A001U, 0x554BU, 0x4557U,
    0x90U, 0x01U, 0x55U, 0x4BU, 0x45U, 0x57U, 0x50U, 0x53U
);
#endif

#define UKE_WPSS_DOS_DEVICE_NAME_W      L"\\DosDevices\\UkeWpss"
#define UKE_WPSS_USER_DEVICE_PATH_W     L"\\\\.\\UkeWpss"

#ifndef FILE_DEVICE_UNKNOWN
#define FILE_DEVICE_UNKNOWN             0x00000022U
#endif
#ifndef METHOD_BUFFERED
#define METHOD_BUFFERED                 0U
#endif
#ifndef FILE_READ_ACCESS
#define FILE_READ_ACCESS                0x0001U
#endif
#ifndef FILE_WRITE_ACCESS
#define FILE_WRITE_ACCESS               0x0002U
#endif
#ifndef CTL_CODE
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#endif

#define IOCTL_UKE_WPSS_GET_INFO \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801U, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_UKE_WPSS_PROBE_SMC \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802U, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_UKE_WPSS_PROBE_F2A \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803U, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_UKE_WPSS_PROBE_SMMU_RO \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804U, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_UKE_WPSS_F2B_POWER_ON \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F2B_PIL_BOOT \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F2B_SMMU_INIT \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F2B_QMI_MISSION \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x808U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F2B_SHUTDOWN \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x809U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F3_WMI_INIT \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80AU, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_WPSS_F3_WIFI_SCAN \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80BU, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define UKE_WPSS_IOCTL_VERSION          1U

/* Bitmask for UKE_WPSS_INFO.Flags */
#define UKE_WPSS_INFO_FLAG_IPCC_MAPPED      (1U << 0)
#define UKE_WPSS_INFO_FLAG_SMEM_MAPPED      (1U << 1)
#define UKE_WPSS_INFO_FLAG_IRQ_CONNECTED    (1U << 2)
#define UKE_WPSS_INFO_FLAG_TOC_VALID        (1U << 3)
#define UKE_WPSS_INFO_FLAG_WPSS_PART_FOUND  (1U << 4)
#define UKE_WPSS_INFO_FLAG_WPSS_HDR_VALID   (1U << 5)
#define UKE_WPSS_INFO_FLAG_CMDDB_RES_FOUND  (1U << 6)
#define UKE_WPSS_INFO_FLAG_RSC_RES_FOUND    (1U << 7)
#define UKE_WPSS_INFO_FLAG_QMP_RES_FOUND    (1U << 8)
#define UKE_WPSS_INFO_FLAG_TCSR_RES_FOUND   (1U << 9)
#define UKE_WPSS_INFO_FLAG_SMMU_RES_FOUND   (1U << 10)

/* UKE_WPSS_INFO.WpssScanError codes */
#define UKE_SMEM_ERR_NONE               0U
#define UKE_SMEM_ERR_BAD_SIZE           1U
#define UKE_SMEM_ERR_TOC_MAGIC          2U
#define UKE_SMEM_ERR_TOC_VERSION        3U
#define UKE_SMEM_ERR_TOC_ENTRIES        4U
#define UKE_SMEM_ERR_PART_NOT_FOUND     5U
#define UKE_SMEM_ERR_PART_BOUNDS        6U
#define UKE_SMEM_ERR_HDR_MAGIC          7U
#define UKE_SMEM_ERR_HDR_HOSTS          8U
#define UKE_SMEM_ERR_HDR_SIZE           9U
#define UKE_SMEM_ERR_HDR_FREE_OFFSETS   10U
#define UKE_SMEM_ERR_UNCACHED_TRUNC     11U
#define UKE_SMEM_ERR_UNCACHED_CANARY    12U
#define UKE_SMEM_ERR_UNCACHED_PAD       13U
#define UKE_SMEM_ERR_UNCACHED_BOUNDS    14U
#define UKE_SMEM_ERR_CACHELINE          15U
#define UKE_SMEM_ERR_CACHED_TRUNC       16U
#define UKE_SMEM_ERR_CACHED_CANARY      17U
#define UKE_SMEM_ERR_CACHED_PAD         18U
#define UKE_SMEM_ERR_CACHED_BOUNDS      19U

/* SMC mode values in UKE_WPSS_SMC_ENTRY.ModeUsed */
#define UKE_WPSS_SMC_MODE_NONE          0U
#define UKE_WPSS_SMC_MODE_SMC64         64U
#define UKE_WPSS_SMC_MODE_SMC32         32U

/* Fixed indices into UKE_WPSS_SMC_REPORT.Entries[] */
#define UKE_WPSS_SMC_PROBE_COUNT        5U
#define UKE_WPSS_SMC_IDX_AVAIL_PAS_SUP  0U  /* IS_CALL_AVAIL(0x06,0x01) arg0=0x02000207 */
#define UKE_WPSS_SMC_IDX_AVAIL_PAS_INIT 1U  /* IS_CALL_AVAIL(0x06,0x01) arg0=0x02000201 */
#define UKE_WPSS_SMC_IDX_PAS_SUP_WPSS   2U  /* PAS_IS_SUPPORTED(0x02,0x07) arg0=6 */
#define UKE_WPSS_SMC_IDX_PAS_SUP_ADSP   3U  /* PAS_IS_SUPPORTED(0x02,0x07) arg0=1 */
#define UKE_WPSS_SMC_IDX_PAS_SUP_CDSP   4U  /* PAS_IS_SUPPORTED(0x02,0x07) arg0=18 */

/* CmdDb fixed target indices & status codes (Spec 01 Sec.1.1) */
#define UKE_CMDDB_TARGET_COUNT          6U
#define UKE_CMDDB_IDX_CX_LVL            0U  /* "cx.lvl" (ARC) */
#define UKE_CMDDB_IDX_MX_LVL            1U  /* "mx.lvl" (ARC) */
#define UKE_CMDDB_IDX_XO_LVL            2U  /* "xo.lvl" (ARC) */
#define UKE_CMDDB_IDX_SMPB1             3U  /* "smpb1"  (VRM) */
#define UKE_CMDDB_IDX_SMPB2             4U  /* "smpb2"  (VRM) */
#define UKE_CMDDB_IDX_SMPB3             5U  /* "smpb3"  (VRM) */
#define UKE_CMDDB_AUX_MAX_BYTES         32U

#define UKE_CMDDB_SLV_ARC               3U
#define UKE_CMDDB_SLV_VRM               4U
#define UKE_CMDDB_SLV_BCM               5U

#define UKE_CMDDB_ERR_NONE              0U
#define UKE_CMDDB_ERR_BAD_SIZE          1U
#define UKE_CMDDB_ERR_BAD_MAGIC         2U
#define UKE_CMDDB_ERR_BAD_VERSION       3U
#define UKE_CMDDB_ERR_BOUNDS            4U

/* Bitmask for UKE_WPSS_F2A_REPORT.Flags */
#define UKE_F2A_FLAG_CMDDB_RES_FOUND    (1U << 0)
#define UKE_F2A_FLAG_CMDDB_MAPPED       (1U << 1)
#define UKE_F2A_FLAG_CMDDB_VALID        (1U << 2)
#define UKE_F2A_FLAG_CMDDB_ALL_TARGETS  (1U << 3)
#define UKE_F2A_FLAG_RSC_RES_FOUND      (1U << 4)
#define UKE_F2A_FLAG_RSC_MAPPED         (1U << 5)
#define UKE_F2A_FLAG_QMP_RES_FOUND      (1U << 6)
#define UKE_F2A_FLAG_QMP_MAPPED         (1U << 7)
#define UKE_F2A_FLAG_QMP_VALID          (1U << 8)
#define UKE_F2A_FLAG_TCSR_RES_FOUND     (1U << 9)
#define UKE_F2A_FLAG_TCSR_MAPPED        (1U << 10)
#define UKE_F2A_FLAG_PHYSMEM_CHECKED    (1U << 11)

/* SMMU RO probe limits & flags (Spec 03 Sec.1) */
#define UKE_SMMU_MAX_SMR                128U
#define UKE_SMMU_MAX_CB                 128U
#define UKE_SMMU_INVALID_IDX            0xFFFFFFFFU

#define UKE_SMMU_RO_FLAG_RES_FOUND          (1U << 0)
#define UKE_SMMU_RO_FLAG_MAPPED             (1U << 1)
#define UKE_SMMU_RO_FLAG_VALID              (1U << 2)
#define UKE_SMMU_RO_FLAG_CBAR_READABLE      (1U << 3)
#define UKE_SMMU_RO_FLAG_DISPLAY_HANDOFF    (1U << 4)
#define UKE_SMMU_RO_FLAG_FREE_SMR_FOUND     (1U << 5)
#define UKE_SMMU_RO_FLAG_FREE_CB_FOUND      (1U << 6)

typedef struct _UKE_SMEM_ITEM_INFO {
    UINT32 Found;       /* +0x00: 1 if item discovered in WPSS partition */
    UINT32 Cached;      /* +0x04: 0 = uncached heap, 1 = cached heap */
    UINT32 SmemOffset;  /* +0x08: payload byte offset from SMEM base (0x81D00000) */
    UINT32 DataSize;    /* +0x0C: payload byte size (entry.Size - entry.PaddingData) */
} UKE_SMEM_ITEM_INFO;   /* 16 bytes */

typedef struct _UKE_WPSS_INFO {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof(UKE_WPSS_INFO) == 208 */
    UINT32 DiagStep;                /* +0x08: driver bring-up progress step */
    UINT32 Flags;                   /* +0x0C: UKE_WPSS_INFO_FLAG_* bitmask */

    UINT64 IpccPhysAddr;            /* +0x10: Res[0] IPCC MPROC APPS physical base (0x00406000) */
    UINT32 IpccLength;              /* +0x18: Res[0] mapped span (0x1000) */
    UINT32 IpccVersion;             /* +0x1C: read-only IPCC_REG_VERSION (+0x00) */

    UINT64 SmemPhysAddr;            /* +0x20: Res[1] SMEM physical base (0x81D00000) */
    UINT32 SmemLength;              /* +0x28: Res[1] mapped span (0x00200000) */
    UINT32 SmemTocOffset;           /* +0x2C: TOC byte offset (0x001FF000) */
    UINT32 SmemTocMagic;            /* +0x30: raw magic at TOC+0x00 (expect 0x434F5424 "$TOC") */
    UINT32 SmemTocVersion;          /* +0x34: raw version at TOC+0x04 (expect 1) */
    UINT32 SmemTocNumEntries;       /* +0x38: raw num_entries at TOC+0x08 */
    UINT32 SmemTocValid;            /* +0x3C: 1 if TOC header passed validation */

    UINT32 WpssPartFound;           /* +0x40: 1 if remote_pid==13 partition located */
    UINT32 WpssPartFlags;           /* +0x44: ptable_entry.flags */
    UINT32 WpssPartOffset;          /* +0x48: ptable_entry.offset from SMEM base */
    UINT32 WpssPartSize;            /* +0x4C: ptable_entry.size */
    UINT32 WpssPartCacheline;       /* +0x50: ptable_entry.cacheline */
    UINT32 WpssPartHost0;           /* +0x54: ptable_entry.host0 */
    UINT32 WpssPartHost1;           /* +0x58: ptable_entry.host1 */
    UINT32 WpssHdrMagic;            /* +0x5C: raw magic at part+0x00 (expect 0x54525024 "$PRT") */
    UINT32 WpssHdrValid;            /* +0x60: 1 if $PRT header passed validation */
    UINT32 WpssHdrSize;             /* +0x64: smem_partition_header.size */
    UINT32 WpssOffsetFreeUncached;  /* +0x68: smem_partition_header.offset_free_uncached */
    UINT32 WpssOffsetFreeCached;    /* +0x6C: smem_partition_header.offset_free_cached */
    UINT32 WpssUncachedItemsScanned;/* +0x70: count of uncached entries scanned */
    UINT32 WpssCachedItemsScanned;  /* +0x74: count of cached entries scanned */
    UINT32 WpssScanError;           /* +0x78: UKE_SMEM_ERR_* */
    UINT32 Reserved0;               /* +0x7C: explicit alignment pad */

    UKE_SMEM_ITEM_INFO GlinkDesc;   /* +0x80: SMEM item 0x1DE (478) GLINK FIFO descriptor */
    UKE_SMEM_ITEM_INFO GlinkFifo;   /* +0x90: SMEM item 0x1DF (479) GLINK FIFO data */
    UKE_SMEM_ITEM_INFO Smp2pIn;     /* +0xA0: SMEM item 0x269 (617) inbound  WPSS->APPS SMP2P ("slave-kernel") */
    UKE_SMEM_ITEM_INFO Smp2pOut;    /* +0xB0: SMEM item 0x268 (616) outbound APPS->WPSS SMP2P ("master-kernel") */

    UINT32 IrqConnected;            /* +0xC0: 1 if optional GSI 0x105 connected */
    UINT32 IrqVector;               /* +0xC4: translated interrupt vector */
    UINT32 IrqRawVector;            /* +0xC8: raw interrupt GSI (0x105) */
    UINT32 IrqCount;                /* +0xCC: ISR invocation counter */
} UKE_WPSS_INFO;                    /* 208 bytes (0xD0) */

typedef struct _UKE_SMC_RESULT {
    UINT64 R0;                      /* +0x00: ARM64 x0 return value */
    UINT64 R1;                      /* +0x08: ARM64 x1 return value */
    UINT64 R2;                      /* +0x10: ARM64 x2 return value */
    UINT64 R3;                      /* +0x18: ARM64 x3 return value */
    UINT32 Retries;                 /* +0x20: number of (INT32)w0 > 0 retries (0..64) */
    UINT32 Reserved;                /* +0x24: explicit 8-byte alignment pad */
} UKE_SMC_RESULT;                   /* 40 bytes (0x28) */

typedef struct _UKE_WPSS_SMC_ENTRY {
    UINT32 SvcId;                   /* +0x00: QCOM SCM service ID */
    UINT32 CmdId;                   /* +0x04: QCOM SCM command ID */
    UINT64 FnIdUsed;                /* +0x08: SMC function ID used (0x4200xxxx or 0x0200xxxx) */
    UINT64 ParamId;                 /* +0x10: SMCCC x1 parameter info (e.g. 0x1) */
    UINT64 Arg0;                    /* +0x18: SMCCC x2 arg0 */
    UINT64 R0;                      /* +0x20: return x0 */
    UINT64 R1;                      /* +0x28: return x1 */
    UINT64 R2;                      /* +0x30: return x2 */
    UINT64 R3;                      /* +0x38: return x3 */
    UINT32 ModeUsed;                /* +0x40: UKE_WPSS_SMC_MODE_SMC64 or _SMC32 */
    UINT32 FallbackUsed;            /* +0x44: 1 if SMC64 returned -1 and SMC32 fallback ran */
    UINT32 Retries;                 /* +0x48: retry count of the final SMC call */
    UINT32 Smc64Retries;            /* +0x4C: retry count of the initial SMC64 call */
} UKE_WPSS_SMC_ENTRY;               /* 80 bytes (0x50) */

typedef struct _UKE_WPSS_SMC_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof(UKE_WPSS_SMC_REPORT) == 440 */
    UINT32 EntryCount;              /* +0x08: UKE_WPSS_SMC_PROBE_COUNT == 5 */
    UINT32 ProbeCount;              /* +0x0C: total PROBE_SMC IOCTL invocations */
    UINT32 AvailPasSup;             /* +0x10: 1 if IS_CALL_AVAIL(0x02000207) -> r0==0 && r1!=0 */
    UINT32 AvailPasInit;            /* +0x14: 1 if IS_CALL_AVAIL(0x02000201) -> r0==0 && r1!=0 */
    UINT32 WpssSupported;           /* +0x18: 1 if PAS_IS_SUPPORTED(6) -> r0==0 && r1!=0 */
    UINT32 AdspSupported;           /* +0x1C: 1 if PAS_IS_SUPPORTED(1) -> r0==0 && r1!=0 */
    UINT32 CdspSupported;           /* +0x20: 1 if PAS_IS_SUPPORTED(18) -> r0==0 && r1!=0 */
    UINT32 Reserved0;               /* +0x24: explicit 8-byte alignment pad */
    UKE_WPSS_SMC_ENTRY Entries[UKE_WPSS_SMC_PROBE_COUNT]; /* +0x28 .. +0x1B8 */
} UKE_WPSS_SMC_REPORT;              /* 440 bytes (0x1B8) */

typedef struct _UKE_CMDDB_ENTRY {
    char   Key[8];                          /* +0x00: 8-byte zero-padded ASCII key */
    UINT32 Found;                           /* +0x08: 1 if found in CmdDb */
    UINT32 SlvId;                           /* +0x0C: 3=ARC, 4=VRM, 5=BCM */
    UINT32 Addr;                            /* +0x10: RPMh slave address (0x3xxxx ARC / 0x4xxxx VRM) */
    UINT32 AuxLen;                          /* +0x14: raw aux_data byte length from entry_hdr */
    UINT32 Priority0;                       /* +0x18: entry_hdr.priority[0] */
    UINT32 Priority1;                       /* +0x1C: entry_hdr.priority[1] */
    UINT8  AuxData[UKE_CMDDB_AUX_MAX_BYTES];/* +0x20..+0x3F: first min(AuxLen, 32) bytes (16x UINT16 vlvl[]) */
} UKE_CMDDB_ENTRY;                          /* 64 bytes (0x40) */

typedef struct _UKE_RSC_TCS_SNAPSHOT {
    UINT32 TcsIndex;                /* +0x00: TCS index (3 or 4) */
    UINT32 TcsBaseOffset;           /* +0x04: 0x0D00 + TcsIndex * 0x2A0 */
    UINT32 WaitForCmpl;             /* +0x08: RSC_DRV_CMD_WAIT_FOR_CMPL (v3.0: +0x20, v2.7: +0x10) */
    UINT32 Control;                 /* +0x0C: RSC_DRV_CONTROL           (v3.0: +0x24, v2.7: +0x14) */
    UINT32 Status;                  /* +0x10: RSC_DRV_STATUS            (v3.0: +0x28, v2.7: +0x18; bit0=IDLE) */
    UINT32 CmdEnable;               /* +0x14: RSC_DRV_CMD_ENABLE        (v3.0: +0x2C, v2.7: +0x1C) */
} UKE_RSC_TCS_SNAPSHOT;             /* 24 bytes (0x18) */

typedef struct _UKE_WPSS_F2A_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof(UKE_WPSS_F2A_REPORT) == 704 */
    UINT32 ProbeCount;              /* +0x08: total PROBE_F2A IOCTL invocations */
    UINT32 Flags;                   /* +0x0C: UKE_F2A_FLAG_* bitmask */
    UINT32 MemResourceCount;        /* +0x10: total CmResourceTypeMemory descriptors seen */
    UINT32 Reserved0;               /* +0x14: explicit 8-byte alignment pad */
    UINT64 TotalOsRamBytes;         /* +0x18: sum of OS physical memory range sizes */

    /* Section 1: CmdDb (Res[2]: 0x81C60000, 128 KiB) */
    UINT64 CmdDbPhysAddr;           /* +0x20 */
    UINT32 CmdDbResLength;          /* +0x28 */
    UINT32 CmdDbValid;              /* +0x2C: 1 if magic==0x0C0330DB && version==1 */
    UINT32 CmdDbVersion;            /* +0x30: header +0x00 */
    UINT32 CmdDbMagic;              /* +0x34: header +0x04 (expect 0x0C0330DB) */
    UINT32 CmdDbChecksum;           /* +0x38: header +0x88 */
    UINT32 CmdDbStandalone;         /* +0x3C: header +0x8C */
    UINT32 CmdDbSlaveCount;         /* +0x40: active non-zero slv_id resource headers */
    UINT32 CmdDbTotalEntries;       /* +0x44: total entries across active resource headers */
    UINT32 CmdDbAllTargetsFound;    /* +0x48: 1 if all 6 target keys found without bounds error */
    UINT32 CmdDbError;              /* +0x4C: UKE_CMDDB_ERR_* */
    UKE_CMDDB_ENTRY CmdDbEntries[UKE_CMDDB_TARGET_COUNT]; /* +0x50 .. +0x1CF (384 bytes) */

    /* Section 2: APPS RSC drv-2 (Res[3]: 0x17A20000, 64 KiB) */
    UINT64 RscPhysAddr;             /* +0x1D0 */
    UINT32 RscResLength;            /* +0x1D8 */
    UINT32 RscMapped;               /* +0x1DC: 1 if mapped & read RO */
    UINT32 RscId;                   /* +0x1E0: +0x0000 RSC_DRV_ID */
    UINT32 RscMajorVer;             /* +0x1E4: (RscId >> 16) & 0xFF */
    UINT32 RscMinorVer;             /* +0x1E8: (RscId >> 8) & 0xFF */
    UINT32 RscStepVer;              /* +0x1EC: RscId & 0xFF */
    UINT32 RscSolverConfig;         /* +0x1F0: +0x0004 RSC_DRV_SOLVER_CONFIG */
    UINT32 RscPrntChldConfig;       /* +0x1F4: +0x000C RSC_DRV_PRNT_CHLD_CONFIG */
    UINT32 RscIrqEnable;            /* +0x1F8: +0x0D00 RSC_DRV_IRQ_ENABLE */
    UINT32 RscIrqStatus;            /* +0x1FC: +0x0D04 RSC_DRV_IRQ_STATUS */
    UKE_RSC_TCS_SNAPSHOT RscTcs3;   /* +0x200 .. +0x217: ACTIVE TCS 3 (+0x14E0) */
    UKE_RSC_TCS_SNAPSHOT RscTcs4;   /* +0x218 .. +0x22F: ACTIVE TCS 4 (+0x1780) */

    /* Section 3: AOSS QMP (Res[4]: 0x0C300000, 4 KiB) */
    UINT64 QmpPhysAddr;             /* +0x230 */
    UINT32 QmpResLength;            /* +0x238 */
    UINT32 QmpMapped;               /* +0x23C: 1 if mapped & read RO */
    UINT32 QmpValid;                /* +0x240: 1 if Magic==0x4D41494C ("MAIL") && Version==1 */
    UINT32 QmpMagic;                /* +0x244: +0x00 QMP_DESC_MAGIC */
    UINT32 QmpVersion;              /* +0x248: +0x04 QMP_DESC_VERSION */
    UINT32 QmpFeatures;             /* +0x24C: +0x08 QMP_DESC_FEATURES */
    UINT32 QmpUcoreLinkState;       /* +0x250: +0x0C UCORE_LINK_STATE */
    UINT32 QmpMcoreLinkState;       /* +0x254: +0x10 MCORE_LINK_STATE */
    UINT32 QmpUcoreChState;         /* +0x258: +0x14 UCORE_CH_STATE */
    UINT32 QmpMcoreChState;         /* +0x25C: +0x18 MCORE_CH_STATE */
    UINT32 QmpMcoreLinkStateAck;    /* +0x260: +0x24 MCORE_LINK_STATE_ACK */
    UINT32 QmpUcoreLinkStateAck;    /* +0x264: +0x28 UCORE_LINK_STATE_ACK */
    UINT32 QmpMcoreChStateAck;      /* +0x268: +0x2C MCORE_CH_STATE_ACK */
    UINT32 QmpUcoreChStateAck;      /* +0x26C: +0x30 UCORE_CH_STATE_ACK */
    UINT32 QmpMcoreMboxSize;        /* +0x270: +0x34 MCORE_MBOX_SIZE */
    UINT32 QmpMcoreMboxOffset;      /* +0x274: +0x38 MCORE_MBOX_OFFSET */

    /* Section 4: TCSR HW Spinlock 3 (Res[5]: 0x01F43000, 4 KiB) */
    UINT64 TcsrLock3PhysAddr;       /* +0x278 */
    UINT32 TcsrLock3ResLength;      /* +0x280 */
    UINT32 TcsrLock3Mapped;         /* +0x284: 1 if mapped & read RO */
    UINT32 TcsrLock3Value;          /* +0x288: +0x00 RO lock register value */
    UINT32 Reserved1;               /* +0x28C: explicit 8-byte alignment pad */

    /* Section 5: OS Physical Memory Range Overlap Check */
    UINT32 PhysMemChecked;          /* +0x290: 1 if MmGetPhysicalMemoryRanges() succeeded */
    UINT32 PhysMemRangeCount;       /* +0x294: count of non-zero OS RAM ranges */
    UINT32 WpssRamOverlap;          /* +0x298: 1 if OS RAM overlaps [0x9BB00000..0x9D400000) */
    UINT32 MsaRamOverlap;           /* +0x29C: 1 if OS RAM overlaps [0xA6400000..0xA7000000) */
    UINT64 WpssOverlapBase;         /* +0x2A0: offending OS RAM base if WpssRamOverlap!=0 */
    UINT64 WpssOverlapSize;         /* +0x2A8: offending OS RAM size if WpssRamOverlap!=0 */
    UINT64 MsaOverlapBase;          /* +0x2B0: offending OS RAM base if MsaRamOverlap!=0 */
    UINT64 MsaOverlapSize;          /* +0x2B8: offending OS RAM size if MsaRamOverlap!=0 */
} UKE_WPSS_F2A_REPORT;              /* 704 bytes (0x2C0) */

typedef struct _UKE_WPSS_SMMU_RO_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof(UKE_WPSS_SMMU_RO_REPORT) == 1712 */
    UINT32 ProbeCount;              /* +0x08: total PROBE_SMMU_RO IOCTL invocations */
    UINT32 Flags;                   /* +0x0C: UKE_SMMU_RO_FLAG_* bitmask */
    UINT64 SmmuPhysAddr;            /* +0x10: Res[6] PA (0x15000000) */
    UINT32 SmmuResLength;           /* +0x18: Res[6] ACPI length (0x80000) */
    UINT32 SmmuMappedLength;        /* +0x1C: exact RO map length (<= 0x2000, GR0+GR1 ONLY) */
    UINT32 SmmuValid;               /* +0x20: 1 if IDR0/IDR1 valid and NumSmrg>0 && NumCb>0 */
    UINT32 CbarReadable;            /* +0x24: 1 if PageSizeBytes==4096 && SmmuMappedLength>=0x2000 */

    /* Raw GR0 registers */
    UINT32 Cr0;                     /* +0x28: GR0 +0x00 sCR0 */
    UINT32 Idr0;                    /* +0x2C: GR0 +0x20 IDR0 */
    UINT32 Idr1;                    /* +0x30: GR0 +0x24 IDR1 */
    UINT32 Idr2;                    /* +0x34: GR0 +0x28 IDR2 */
    UINT32 Idr7;                    /* +0x38: GR0 +0x3C IDR7 */
    UINT32 Reserved0;               /* +0x3C: explicit 8-byte alignment pad */

    /* Decoded IDR fields */
    UINT32 NumSmrg;                 /* +0x40: IDR0[7:0] */
    UINT32 NumCb;                   /* +0x44: IDR1[7:0] */
    UINT32 NumS2Cb;                 /* +0x48: IDR1[23:16] */
    UINT32 PageSizeBytes;           /* +0x4C: IDR1[31] ? 65536 : 4096 */
    UINT32 NumPageNdxb;             /* +0x50: IDR1[30:28] */
    UINT32 S1ts;                    /* +0x54: IDR0[30] Stage-1 translation supported */
    UINT32 S2ts;                    /* +0x58: IDR0[29] Stage-2 translation supported */
    UINT32 Nts;                     /* +0x5C: IDR0[28] Nested translation supported */
    UINT32 Smsc;                    /* +0x60: IDR0[27] Stream Matching supported */
    UINT32 Exids;                   /* +0x64: IDR0[8] Extended StreamID supported */
    UINT32 ExidEnabled;             /* +0x68: 1 if Exids && ((Cr0 >> 3) & 1) */
    UINT32 Ias;                     /* +0x6C: IDR2[3:0] */
    UINT32 Oas;                     /* +0x70: IDR2[7:4] */
    UINT32 Ubs;                     /* +0x74: IDR2[11:8] */
    UINT32 Idr7Major;               /* +0x78: IDR7[7:4] */
    UINT32 Idr7Minor;               /* +0x7C: IDR7[3:0] */
    UINT64 CbBaseOffset;            /* +0x80: (2ULL << NumPageNdxb) * PageSizeBytes */

    /* Slot scan & free-slot selection */
    UINT32 SmrCount;                /* +0x88: min(NumSmrg, 128) */
    UINT32 CbCount;                 /* +0x8C: min(NumCb, 128) */
    UINT32 ValidSmrCount;           /* +0x90: count of active SMRs */
    UINT32 NonZeroCbarCount;        /* +0x94: count of non-zero CBARs (when CbarReadable) */
    UINT32 DisplayHandoffFound;     /* +0x98: 1 if valid SMR matches SID 0x1C00 */
    UINT32 DisplayHandoffSmrIdx;    /* +0x9C: SMR index of 0x1C00 handoff, or 0xFFFFFFFF */
    UINT32 DisplayHandoffCbIdx;     /* +0xA0: S2CR CBNDX of 0x1C00 handoff (if TYPE==0), or 0xFFFFFFFF */
    UINT32 FirstFreeSmr;            /* +0xA4: lowest invalid SMR index, or 0xFFFFFFFF */
    UINT32 FirstFreeCb;             /* +0xA8: lowest unused CB (no S2CR ref & CBAR==0), or 0xFFFFFFFF */
    UINT32 Reserved1;               /* +0xAC: explicit 8-byte alignment pad */

    /* Raw register snapshots */
    UINT32 Smr[UKE_SMMU_MAX_SMR];   /* +0x0B0 .. +0x2AF: GR0 +0x800 + 4*i */
    UINT32 S2cr[UKE_SMMU_MAX_SMR];  /* +0x2B0 .. +0x4AF: GR0 +0xC00 + 4*i */
    UINT32 Cbar[UKE_SMMU_MAX_CB];   /* +0x4B0 .. +0x6AF: GR1 +0x1000 + 4*cb */
} UKE_WPSS_SMMU_RO_REPORT;          /* 1712 bytes (0x6B0) */

/* =========================================================================
 * Gate F2b IOCTL Reports (0x805..0x809, fixed x64/ARM64 ABI, zero padding)
 * ========================================================================= */

#define UKE_WPSS_F2B_CE_IRQ_SLOTS       10U         /* CE0..CE9 MSI GSIs 800..809 */
#define UKE_WPSS_F2B_TOTAL_IRQS         12U         /* IPCC 0x105 + wdog 0xE8 + CE0..CE9 */

/* Bitmask for UKE_WPSS_F2B_POWER_REPORT.Flags */
#define UKE_F2B_PWR_FLAG_CMDDB_OK       (1U << 0)
#define UKE_F2B_PWR_FLAG_RSC_OK         (1U << 1)
#define UKE_F2B_PWR_FLAG_VRM_ON         (1U << 2)
#define UKE_F2B_PWR_FLAG_QMP_OPEN       (1U << 3)
#define UKE_F2B_PWR_FLAG_LOAD_STATE_ON  (1U << 4)
#define UKE_F2B_PWR_FLAG_PROXY_ARC_ON   (1U << 5)

/* Bitmask for UKE_WPSS_F2B_PIL_REPORT.Flags */
#define UKE_F2B_PIL_FLAG_MDT_LOADED     (1U << 0)
#define UKE_F2B_PIL_FLAG_SMP2P_OUT_OK   (1U << 1)
#define UKE_F2B_PIL_FLAG_BOOT_OK        (1U << 2)
#define UKE_F2B_PIL_FLAG_READY          (1U << 3)
#define UKE_F2B_PIL_FLAG_HANDOVER       (1U << 4)
#define UKE_F2B_PIL_FLAG_PROXY_DROPPED  (1U << 5)
#define UKE_F2B_PIL_FLAG_CRASH_READ     (1U << 6)
#define UKE_F2B_PIL_FLAG_POWER_OFF_ON_FAIL (1U << 7) /* auth/reset failed; QMP/VRM power-off used, no PAS_SHUTDOWN */

/* Bitmask for UKE_WPSS_F2B_SMMU_REPORT.Flags */
#define UKE_F2B_SMMU_FLAG_DISCOVERED    (1U << 0)
#define UKE_F2B_SMMU_FLAG_CB_MAPPED     (1U << 1)
#define UKE_F2B_SMMU_FLAG_PT_BUILT      (1U << 2)
#define UKE_F2B_SMMU_FLAG_PROGRAMMED    (1U << 3)
#define UKE_F2B_SMMU_FLAG_FSR_CLEAN     (1U << 4)

/* ARM SMMUv2 CBn_FSR actionable fault bits (Linux ARM_SMMU_CB_FSR_FAULT):
 * MULTI[31]|SS[30]|UUT[8]|ASF[7]|TLBLKF[6]|TLBMCF[5]|EF[4]|PF[3]|AFF[2]|TF[1].
 * Excludes read-only FORMAT[10:9] (0x00000400 = AArch64 long-descriptor format). */
#ifndef UKE_SMMU_CB_FSR_FAULT_MASK
#define UKE_SMMU_CB_FSR_FAULT_MASK      0xC00001FEU
#define UKE_SMMU_CB_FSR_FORMAT_MASK     0x00000600U
#endif

/* Bitmask for UKE_WPSS_F2B_MISSION_REPORT.Flags */
#define UKE_F2B_MIS_FLAG_GLINK_OPEN     (1U << 0)
#define UKE_F2B_MIS_FLAG_WLFW_FOUND     (1U << 1)
#define UKE_F2B_MIS_FLAG_CAP_OK         (1U << 2)
#define UKE_F2B_MIS_FLAG_CPR_APPLIED    (1U << 3)
#define UKE_F2B_MIS_FLAG_BAR_MAPPED     (1U << 4)
#define UKE_F2B_MIS_FLAG_BDF_DONE       (1U << 5)
#define UKE_F2B_MIS_FLAG_FW_READY       (1U << 6)
#define UKE_F2B_MIS_FLAG_MISSION_ACTIVE (1U << 7)
#define UKE_F2B_MIS_FLAG_CE_INIT        (1U << 8)
#define UKE_F2B_MIS_FLAG_HTC_READY      (1U << 9)
#define UKE_F2B_MIS_FLAG_CE2_MSI_FIRED  (1U << 10)
#define UKE_F2B_MIS_FLAG_SMMU_FSR_CLEAN (1U << 11)
#define UKE_F2B_MIS_FLAG_CAL_DONE       (1U << 12)

typedef struct _UKE_WPSS_F2B_POWER_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 144 */
    UINT32 ErrorCode;               /* +0x08: UKE_PWR_OK (0) on success */
    UINT32 LastStep;                /* +0x0C: internal step for diagnostics */
    UINT32 Flags;                   /* +0x10: UKE_F2B_PWR_FLAG_* */
    UINT32 RscId;                   /* +0x14: RSC_DRV_ID readback */
    UINT32 RscTcsUsed;              /* +0x18: TCS index used (3 or 4) */
    UINT32 RscCmdCount;             /* +0x1C: last AMC batch cmd count */
    UINT32 RscIrqStatusRead;        /* +0x20: last RSC_DRV_IRQ_STATUS */
    UINT32 RscTcsStatusRead;        /* +0x24: last RSC_DRV_STATUS(tcs) */
    UINT32 RscCmdStatus[4];         /* +0x28..+0x37: per-cmd status readbacks */
    UINT32 CxAddr;                  /* +0x38: CmdDb cx.lvl addr */
    UINT32 MxAddr;                  /* +0x3C: CmdDb mx.lvl addr */
    UINT32 XoAddr;                  /* +0x40: CmdDb xo.lvl addr */
    UINT32 CxTurboHlvl;             /* +0x44: resolved cx.lvl hlvl (7) */
    UINT32 MxTurboHlvl;             /* +0x48: resolved mx.lvl hlvl (8) */
    UINT32 XoOnHlvl;                /* +0x4C: resolved xo.lvl hlvl (3) */
    UINT32 Smpb1Addr;               /* +0x50: CmdDb smpb1 addr */
    UINT32 Smpb2Addr;               /* +0x54: CmdDb smpb2 addr */
    UINT32 Smpb3Addr;               /* +0x58: CmdDb smpb3 addr */
    UINT32 VrmVotedMask;            /* +0x5C: bit0=smpb3, bit1=smpb1, bit2=smpb2 */
    UINT32 ProxyVotedMask;          /* +0x60: bit0=xo, bit1=cx, bit2=mx */
    UINT32 QmpOpened;               /* +0x64: 1 if AOSS QMP channel open */
    UINT32 QmpLoadStateOn;          /* +0x68: 1 if load_state=on acked */
    UINT32 QmpMboxOffset;           /* +0x6C: QMP MCORE_MBOX_OFFSET */
    UINT32 QmpMboxSize;             /* +0x70: QMP MCORE_MBOX_SIZE */
    UINT32 QmpUcoreLink;            /* +0x74: QMP UCORE_LINK_STATE */
    UINT32 QmpUcoreLinkAck;         /* +0x78: QMP UCORE_LINK_STATE_ACK */
    UINT32 QmpUcoreCh;              /* +0x7C: QMP UCORE_CH_STATE */
    UINT32 QmpUcoreChAck;           /* +0x80: QMP UCORE_CH_STATE_ACK */
    UINT32 IpccIrqCount;            /* +0x84: total IPCC GSI 0x105 count */
    UINT32 IpccAopIrqCount;         /* +0x88: AOP (client=0) IPCC RX count */
    UINT32 Reserved0;               /* +0x8C: explicit 8-byte alignment pad */
} UKE_WPSS_F2B_POWER_REPORT;        /* 144 bytes (0x90) */

typedef struct _UKE_WPSS_F2B_PIL_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 256 */
    UINT32 ErrorCode;               /* +0x08: UKE_PIL_OK (0) on success */
    UINT32 LastStep;                /* +0x0C: internal PIL step */
    UINT32 Flags;                   /* +0x10: UKE_F2B_PIL_FLAG_* */
    UINT32 NtFileStatus;            /* +0x14: NTSTATUS of failed firmware read (0 if OK) */
    UINT32 FailedSegIndex;          /* +0x18: failed seg index (0xFFFFFFFF=none, 0xFFFFFFFE=mdt) */
    UINT32 MdtFileSize;             /* +0x1C: wpss.mdt byte length (4844) */
    UINT32 SegmentsLoaded;          /* +0x20: number of PT_LOAD segments loaded */
    UINT32 TotalBytesCopied;        /* +0x24: total firmware payload bytes copied */
    UINT32 TotalBytesZeroed;        /* +0x28: total BSS/gap bytes zero-filled */
    UINT32 Smp2pOutOffset;          /* +0x2C: SMEM offset of outbound 0x268 */
    UINT32 Smp2pOutExisted;         /* +0x30: 1 if 0x268 already existed */
    UINT32 Smp2pInOffset;           /* +0x34: SMEM offset of inbound 0x269 */
    UINT32 ReadyReceived;           /* +0x38: 1 if SMP2P slave-kernel bit 1 (ready) */
    UINT32 HandoverReceived;        /* +0x3C: 1 if SMP2P slave-kernel bit 2 (handover) */
    UINT32 HandoverProxyDropped;    /* +0x40: 1 if proxy ARC votes dropped on handover */
    UINT32 WdogIrqCount;            /* +0x44: WPSS wdog GSI 0xE8 ISR count */
    UINT32 IpccWpssIrqCount;        /* +0x48: WPSS (client=0x18) IPCC RX count */
    UINT32 SmcEbusyRetries;         /* +0x4C: -12 EBUSY retry count */
    UKE_SMC_RESULT LastSmcResult;   /* +0x50..+0x77: last PAS SMC64 result (40 B) */
    UINT32 CrashReasonLen;          /* +0x78: SMEM 0x272 SFR string length */
    UINT32 PowerOffError;           /* +0x7C: QMP/VRM power-off status after auth/reset failure (0 if none) */
    char   CrashReason[128];        /* +0x80..+0xFF: SMEM 0x272 crash reason string */
} UKE_WPSS_F2B_PIL_REPORT;          /* 256 bytes (0x100) */

typedef struct _UKE_WPSS_F2B_SMMU_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 184 */
    UINT32 ErrorCode;               /* +0x08: UKE_SMMU_OK (0) on success */
    UINT32 Flags;                   /* +0x0C: UKE_F2B_SMMU_FLAG_* */
    UINT32 NumSmrg;                 /* +0x10: live IDR0 NUMSMRG (110) */
    UINT32 NumCb;                   /* +0x14: live IDR1 NUMCB (71) */
    UINT32 PageSizeBytes;           /* +0x18: live IDR1 PAGESIZE (4096) */
    UINT32 NumPageNdxb;             /* +0x1C: live IDR1 NUMPAGENDXB (6) */
    UINT64 CbBaseOffset;            /* +0x20: (2ULL << NumPageNdxb) * PageSizeBytes (0x80000) */
    UINT32 SmrIdx;                  /* +0x28: dynamically allocated SMR index (e.g. 4) */
    UINT32 CbIdx;                   /* +0x2C: dynamically allocated CB index (e.g. 5) */
    UINT64 CbPhysAddr;              /* +0x30: physical CB address (e.g. 0x15085000) */
    UINT32 ProgrammedSmr;           /* +0x38: 0x80011400 */
    UINT32 ProgrammedS2cr;          /* +0x3C: cbIdx (TYPE=0, NEVER TYPE=1) */
    UINT32 ProgrammedCbar;          /* +0x40: 0x00010000 */
    UINT32 ProgrammedCba2r;         /* +0x44: 0x00000001 */
    UINT32 ReadbackSmr;             /* +0x48: live SMR[n] readback */
    UINT32 ReadbackS2cr;            /* +0x4C: live S2CR[n] readback */
    UINT32 ReadbackCbar;            /* +0x50: live CBAR[cb] readback */
    UINT32 ReadbackCba2r;           /* +0x54: live CBA2R[cb] readback */
    UINT32 ProgrammedTcr;           /* +0x58: 0x0080351C */
    UINT32 ProgrammedTcr2;          /* +0x5C: PASize | SEP=7 */
    UINT32 ProgrammedMair0;         /* +0x60: 0x0000FF00 */
    UINT32 ProgrammedSctlr;         /* +0x64: 0x00000161 */
    UINT32 ReadbackSctlr;           /* +0x68: live CBn_SCTLR readback */
    UINT32 TlbSyncTimedOut;         /* +0x6C: 1 if TLBSYNC poll timed out */
    UINT64 ProgrammedTtbr0;         /* +0x70: L1 page-table PA */
    UINT64 MsiDoorbellPa;           /* +0x78: 0x17110040 */
    UINT64 MsiDoorbellIova;         /* +0x80: 0xC0000040 (page 0xC0000000 + 0x40) */
    UINT64 DmaPoolPa;               /* +0x88: contiguous CE DMA pool PA */
    UINT64 DmaPoolIova;             /* +0x90: 0xB0000000 */
    UINT32 DmaPoolSize;             /* +0x98: contiguous CE DMA pool size (1 MiB) */
    UINT32 PtUsedPages;             /* +0x9C: LPAE page-table pages allocated */
    UINT32 PtMappedPages;           /* +0xA0: total 4 KiB L3 pages mapped */
    UINT32 Fsr;                     /* +0xA4: CBn_FSR readback (expect 0) */
    UINT64 Far;                     /* +0xA8: CBn_FAR readback */
    UINT32 Fsynr0;                  /* +0xB0: CBn_FSYNR0 readback */
    UINT32 Fsynr1;                  /* +0xB4: CBn_FSYNR1 readback */
} UKE_WPSS_F2B_SMMU_REPORT;         /* 184 bytes (0xB8) */

typedef struct _UKE_WPSS_F2B_MISSION_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 328 */
    UINT32 ErrorCode;               /* +0x08: UKE_QMI_OK (0) on success */
    UINT32 CeErrorCode;             /* +0x0C: UKE_CE_OK (0) on CE/HTC_READY success */
    UINT32 LastStep;                /* +0x10: internal QMI/CE step */
    UINT32 Flags;                   /* +0x14: UKE_F2B_MIS_FLAG_* */
    UINT32 NtFileStatus;            /* +0x18: NTSTATUS if regdb/bdf file load failed */
    UINT32 GlinkOpen;               /* +0x1C: 1 if GLINK "IPCRTR" open */
    UINT32 QrtrRemoteNode;          /* +0x20: WPSS QRTR node ID */
    UINT32 WlfwNode;                /* +0x24: QMI WLFW server QRTR node */
    UINT32 WlfwPort;                /* +0x28: QMI WLFW server QRTR port */
    UINT32 LastQmiMsgId;            /* +0x2C: last QMI msg_id transacted */
    UINT32 LastQmiResult;           /* +0x30: last QMI TLV 0x02 result */
    UINT32 LastQmiError;            /* +0x34: last QMI TLV 0x02 error */
    UINT32 ChipId;                  /* +0x38: WLFW_CAP chip_id */
    UINT32 ChipFamily;              /* +0x3C: WLFW_CAP chip_family */
    UINT32 BoardId;                 /* +0x40: WLFW_CAP board_id */
    UINT32 SocId;                   /* +0x44: WLFW_CAP soc_id */
    UINT32 FwVersion;               /* +0x48: WLFW_CAP fw_version */
    UINT32 CprVoltageMv;            /* +0x4C: WLFW_CAP raw cpr_info.voltage (mV) */
    UINT32 CprEffectiveMv;          /* +0x50: AOSS QMP s3b.v upval sent (>= 950 mV) */
    UINT32 Smpb3Unvoted;            /* +0x54: 1 if smpb3 unvoted post-CPR */
    UINT64 BarAddr;                 /* +0x58: WLFW_DEVICE_INFO bar_addr PA */
    UINT32 BarSize;                 /* +0x60: WLFW_DEVICE_INFO bar_size (>= 2 MiB) */
    UINT32 BarMapped;               /* +0x64: 1 if BAR mapped MmNonCached */
    UINT64 MhiStateInfoAddr;        /* +0x68: WLFW_DEVICE_INFO mhi_state_info_addr */
    UINT32 MhiStateInfoSize;        /* +0x70: WLFW_DEVICE_INFO mhi_state_info_size */
    UINT32 RegdbSize;               /* +0x74: regdb_xiaomi.bin byte size */
    UINT32 RegdbChunksSent;         /* +0x78: REGDB BDF chunks sent */
    UINT32 BdfSize;                 /* +0x7C: bd_o82.elf byte size */
    UINT32 BdfChunksSent;           /* +0x80: ELF BDF chunks sent */
    UINT32 FwInitDoneReceived;      /* +0x84: 1 if WLFW_FW_INIT_DONE_IND (0x38) */
    UINT32 FwReadyReceived;         /* +0x88: 1 if WLFW_FW_READY_IND (0x21) */
    UINT32 MissionModeActive;       /* +0x8C: 1 if WLFW_WLAN_MODE(MISSION=0) OK */
    UINT32 CeInitialized;           /* +0x90: 1 if CE0..CE3 SRNGs initialized */
    UINT32 HtcReadyReceived;        /* +0x94: 1 if CE2 decoded HTC_MSG_READY(_EXT) */
    UINT32 HtcReadyIsExtended;      /* +0x98: 1 if extended HTC_READY_EX */
    UINT32 HtcMessageId;            /* +0x9C: 0x0001 or 0x0006 */
    UINT32 HtcCreditCount;          /* +0xA0: HTC TargetCreditCount */
    UINT32 HtcCreditSize;           /* +0xA4: HTC TargetCreditSize */
    UINT32 HtcMaxEndpoints;         /* +0xA8: HTC MaxEndpoints */
    UINT32 HtcVersion;              /* +0xAC: HTC_READY_EX Version */
    UINT32 HtcMaxMsgsPerBundle;     /* +0xB0: HTC_READY_EX MaxMsgsPerHTCBundle */
    UINT32 Ce2RxPackets;            /* +0xB4: total CE2 RX completions dequeued */
    UINT32 Ce2RawBytes;             /* +0xB8: byte length of HTC_READY packet */
    UINT32 TotalCeIrqCount;         /* +0xBC: sum of CE0..CE9 MSI interrupts */
    UINT32 CeIrqCount[UKE_WPSS_F2B_CE_IRQ_SLOTS]; /* +0xC0..+0xE7: GSI 800..809 */
    UINT32 WdogIrqCount;            /* +0xE8: WPSS wdog GSI 0xE8 ISR count */
    UINT32 SmmuFsr;                 /* +0xEC: CBn_FSR post-mission (expect 0!) */
    UINT64 SmmuFar;                 /* +0xF0: CBn_FAR post-mission */
    UINT32 SmmuFsynr0;              /* +0xF8: CBn_FSYNR0 post-mission */
    UINT32 SmmuFsynr1;              /* +0xFC: CBn_FSYNR1 post-mission */
    UINT32 IrqConnectedCount;       /* +0x100: total WCN0 GSIs connected (expect 12) */
    UINT32 Reserved0;               /* +0x104: explicit 8-byte alignment pad */
    char   FwBuildId[64];           /* +0x108..+0x147: NUL-terminated FW build string */
} UKE_WPSS_F2B_MISSION_REPORT;      /* 328 bytes (0x148) */

/* Bitmask for UKE_WPSS_F2B_SHUTDOWN_REPORT.Flags */
#define UKE_F2B_SD_FLAG_LOCK_TIMEOUT    (1U << 0) /* ctx->Lock not acquired within budget */
#define UKE_F2B_SD_FLAG_DEADLINE        (1U << 1) /* overall F2B shutdown budget expired */
#define UKE_F2B_SD_FLAG_STOP_TIMEOUT    (1U << 2) /* SMP2P stop-ack missing; PAS_SHUTDOWN skipped */
#define UKE_F2B_SD_FLAG_STALE_ACK       (1U << 3) /* stop-ack was latched 1 before the request; PAS_SHUTDOWN skipped */
#define UKE_F2B_SD_FLAG_ACK_UNKNOWN     (1U << 4) /* 0x269 was not visible before the request; no visible 0->1 edge provable; PAS_SHUTDOWN skipped */

typedef struct _UKE_WPSS_F2B_SHUTDOWN_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 48 */
    UINT32 ErrorCode;               /* +0x08: 0 if clean shutdown */
    UINT32 Flags;                   /* +0x0C: shutdown diagnostic bitmask */
    UINT32 CeTornDown;              /* +0x10: 1 if CE rings disabled */
    UINT32 QmiOffError;             /* +0x14: WLFW_WLAN_MODE(OFF=4) status */
    UINT32 SmmuTornDown;            /* +0x18: 1 if SMMU SMR/S2CR/CB cleared */
    UINT32 SmmuFinalFsr;            /* +0x1C: CBn_FSR prior to teardown */
    UINT32 PilShutdownError;        /* +0x20: UkePilShutdown status */
    UINT32 StopAckReceived;         /* +0x24: 1 if SMP2P stop-ack bit 3 received */
    UINT32 PowerOffError;           /* +0x28: UkePowerWpssOff status */
    UINT32 Reserved0;               /* +0x2C: explicit 8-byte alignment pad */
} UKE_WPSS_F2B_SHUTDOWN_REPORT;     /* 48 bytes (0x30) */

/* =========================================================================
 * Gate F3 IOCTL Reports (0x80A..0x80B: HTC + WMI TLV Boot + Active/Passive Scan)
 * Fixed 8-byte aligned structs with zero implicit compiler padding.
 * ========================================================================= */

#define UKE_WPSS_MAX_SCAN_APS           64U

/* Security classification in UKE_WPSS_WIFI_AP_INFO.Security */
#define UKE_WIFI_SEC_OPEN               0U
#define UKE_WIFI_SEC_WEP                1U
#define UKE_WIFI_SEC_WPA2_PSK           2U
#define UKE_WIFI_SEC_WPA3_SAE           3U
#define UKE_WIFI_SEC_WPA2_WPA3          4U
#define UKE_WIFI_SEC_OTHER              5U

/* FrameFlags bits in UKE_WPSS_WIFI_AP_INFO.FrameFlags */
#define UKE_WIFI_AP_FLAG_BEACON         (1U << 0)
#define UKE_WIFI_AP_FLAG_PROBE_RESP     (1U << 1)
#define UKE_WIFI_AP_FLAG_HAS_RSN        (1U << 2)
#define UKE_WIFI_AP_FLAG_HAS_WPA1       (1U << 3)

/* Bitmask for UKE_WPSS_F3_WMI_INIT_REPORT.Flags */
#define UKE_F3_INIT_FLAG_HTC_READY      (1U << 0)
#define UKE_F3_INIT_FLAG_WMI_CONNECTED  (1U << 1)
#define UKE_F3_INIT_FLAG_HTT_CONNECTED  (1U << 2)
#define UKE_F3_INIT_FLAG_WMAC_CONNECTED (1U << 3)
#define UKE_F3_INIT_FLAG_SETUP_COMPLETE (1U << 4)
#define UKE_F3_INIT_FLAG_SVC_READY_RX   (1U << 5)
#define UKE_F3_INIT_FLAG_SVC_EXT_RX     (1U << 6)
#define UKE_F3_INIT_FLAG_SVC_EXT2_RX    (1U << 7)
#define UKE_F3_INIT_FLAG_HOST_MEM_OK    (1U << 8)
#define UKE_F3_INIT_FLAG_WMI_INIT_SENT  (1U << 9)
#define UKE_F3_INIT_FLAG_WMI_READY_RX   (1U << 10)
#define UKE_F3_INIT_FLAG_REGDOMAIN_OK   (1U << 11)
#define UKE_F3_INIT_FLAG_VDEV_CREATED   (1U << 12)
#define UKE_F3_INIT_FLAG_SMMU_FSR_CLEAN (1U << 13)

/* Bitmask for UKE_WPSS_F3_SCAN_REPORT.Flags */
#define UKE_F3_SCAN_FLAG_VDEV_READY     (1U << 0)
#define UKE_F3_SCAN_FLAG_SCAN_SENT      (1U << 1)
#define UKE_F3_SCAN_FLAG_SCAN_STARTED   (1U << 2)
#define UKE_F3_SCAN_FLAG_SCAN_COMPLETED (1U << 3)
#define UKE_F3_SCAN_FLAG_SCAN_TIMED_OUT (1U << 4)
#define UKE_F3_SCAN_FLAG_SCAN_STOPPED   (1U << 5)
#define UKE_F3_SCAN_FLAG_APS_FOUND      (1U << 6)
#define UKE_F3_SCAN_FLAG_XIAOMI_F29F    (1U << 7)
#define UKE_F3_SCAN_FLAG_SMMU_FSR_CLEAN (1U << 8)

typedef struct _UKE_WPSS_F3_WMI_INIT_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 272 */
    UINT32 ErrorCode;               /* +0x08: UKE_WMI_OK (0) on success */
    UINT32 LastStep;                /* +0x0C: internal WMI boot step */
    UINT32 Flags;                   /* +0x10: UKE_F3_INIT_FLAG_* */
    UINT32 WmiEpId;                 /* +0x14: assigned WMI_CONTROL_SVC endpoint (1..8) */
    UINT32 WmiMaxMsgSize;           /* +0x18: WMI endpoint MaxMsgSize (e.g. 2048) */
    UINT32 HttEpId;                 /* +0x1C: optional HTT_DATA_MSG_SVC endpoint */
    UINT32 WmacEpId;                /* +0x20: optional WMI_CONTROL_SVC_WMAC endpoint */
    UINT32 HtcCreditSize;           /* +0x24: HTC credit size (2176) */
    UINT32 HtcInitialCredits;       /* +0x28: initial WMI TX credits (2) */
    UINT32 HtcCurrentCredits;       /* +0x2C: remaining WMI TX credits post-init */
    UINT32 HtcCreditReqCount;       /* +0x30: TX frames sent with NEED_CREDIT_UPDATE */
    UINT32 HtcCreditsReturned;      /* +0x34: total credits replenished via RX trailer */
    UINT32 HtcCreditOnlyRxCount;    /* +0x38: 0-upper-len credit-only frames dropped */
    UINT32 SvcExtRequired;          /* +0x3C: 1 if wire svc 77 set */
    UINT32 SvcExt2Required;         /* +0x40: 1 if wire svc 220 set */
    UINT32 SvcPtrHiEnabled;         /* +0x44: 1 if wire svc 179 set */
    UINT32 SvcRegdbOffload;         /* +0x48: 1 if wire svc 117 (host 131) set */
    UINT32 RegdomainSent;           /* +0x4C: 1 if WMI_PDEV_SET_REGDOMAIN (0x4001) sent */
    UINT32 RegChanListEvents;       /* +0x50: async 0x3A000 reg chan list events rx */
    UINT32 FwSwVersion;             /* +0x54: sw_version from SERVICE_READY / READY */
    UINT32 FwSwVersion1;            /* +0x58: sw_version_1 from WMI_READY */
    UINT32 FwReadyStatus;           /* +0x5C: WMI_READY status (expect 0) */
    UINT32 FwAbiVersion[6];         /* +0x60..+0x77: 24 B firmware abi_version */
    UINT32 NumHwModes;              /* +0x78: hw modes from SERVICE_READY_EXT */
    UINT32 SelectedHwModeId;        /* +0x7C: hw_mode_id sent in WMI_INIT_CMDID */
    UINT32 HostMemReqCount;         /* +0x80: num_mem_reqs from SERVICE_READY */
    UINT32 HostMemChunkCount;       /* +0x84: chunks allocated & SMMU-mapped */
    UINT64 HostMemTotalBytes;       /* +0x88: total host chunk bytes allocated */
    UINT64 HostMemNextIova;         /* +0x90: SMMU dynamic bump allocator cursor */
    UINT32 SmmuPtUsedPages;         /* +0x98: SMMU LPAE page-table pages used */
    UINT32 SmmuPtMappedPages;       /* +0x9C: SMMU LPAE 4 KiB L3 pages mapped */
    UINT32 WmiTxCmdCount;           /* +0xA0: total WMI commands sent on CE3 */
    UINT32 WmiRxEvtCount;           /* +0xA4: total WMI events received on CE2 */
    UINT32 LastWmiEventId;          /* +0xA8: last WMI event ID seen */
    UINT32 Ce2RxPackets;            /* +0xAC: total CE2 RX packets */
    UINT32 Ce1RxPackets;            /* +0xB0: total CE1 RX packets */
    UINT32 Ce7RxPackets;            /* +0xB4: total CE7 RX packets */
    UINT32 TotalCeIrqCount;         /* +0xB8: sum of CE0..CE9 MSI interrupts */
    UINT32 WdogIrqCount;            /* +0xBC: WPSS wdog GSI 0xE8 ISR count */
    UINT32 CeIrqCount[UKE_WPSS_F2B_CE_IRQ_SLOTS]; /* +0xC0..+0xE7: GSI 800..809 */
    UINT32 SmmuFsr;                 /* +0xE8: CBn_FSR (expect & FAULT_MASK == 0) */
    UINT32 SmmuFsynr0;              /* +0xEC: CBn_FSYNR0 */
    UINT64 SmmuFar;                 /* +0xF0: CBn_FAR */
    UINT32 SmmuFsynr1;              /* +0xF8: CBn_FSYNR1 */
    UINT8  MacAddr[6];              /* +0xFC..+0x101: hardware MAC from WMI_READY */
    UINT8  Reserved0[2];            /* +0x102..+0x103: alignment pad */
    UINT32 Low2GhzChan;             /* +0x104: HAL_REG_CAPABILITIES low_2ghz_chan */
    UINT32 High5GhzChan;            /* +0x108: HAL_REG_CAPABILITIES high_5ghz_chan */
    UINT32 VdevCreated;             /* +0x10C: 1 if STA VDEV 0 created */
    UINT32 CrashReasonLen;          /* +0x110: SMEM 0x272 SFR length if WdogIrqCount > 0 */
    UINT32 ReservedCrash;           /* +0x114: alignment pad */
    char   CrashReason[128];        /* +0x118..+0x197: SMEM 0x272 crash string */
    UINT32 ScanChanListSent;        /* +0x198: 1 if WMI_SCAN_CHAN_LIST_CMDID (0x3003) sent */
    UINT32 RecentEventCount;        /* +0x19C: count of captured recent WMI events (<= 8) */
    UINT32 RecentEventIds[8];       /* +0x1A0..+0x1BF: recent WMI event IDs received */
} UKE_WPSS_F3_WMI_INIT_REPORT;      /* 448 bytes (0x1C0) */

typedef struct _UKE_WPSS_WIFI_AP_INFO {
    UINT8  Bssid[6];                /* +0x00..+0x05: 802.11 BSSID (addr3) */
    UINT8  SsidLen;                 /* +0x06: SSID byte length (0..32) */
    UINT8  Security;                /* +0x07: UKE_WIFI_SEC_* */
    UINT32 ChannelFreqMhz;          /* +0x08: primary channel frequency in MHz */
    INT32  RssiDbm;                 /* +0x0C: strongest observed RSSI in dBm */
    UINT32 BeaconCount;             /* +0x10: total Beacon + ProbeResp frames seen */
    UINT16 Capability;              /* +0x14: 802.11 Capability Information field */
    UINT16 FrameFlags;              /* +0x16: UKE_WIFI_AP_FLAG_* */
    char   Ssid[36];                /* +0x18..+0x3B: NUL-terminated SSID (<= 32 B + NUL) */
    UINT32 Reserved0;               /* +0x3C: explicit 8-byte alignment pad */
} UKE_WPSS_WIFI_AP_INFO;            /* 64 bytes (0x40) */

typedef struct _UKE_WPSS_F3_SCAN_REPORT {
    UINT32 Version;                 /* +0x00: UKE_WPSS_IOCTL_VERSION */
    UINT32 StructSize;              /* +0x04: sizeof == 4288 */
    UINT32 ErrorCode;               /* +0x08: UKE_WMI_OK (0) on success */
    UINT32 LastStep;                /* +0x0C: internal WMI scan step */
    UINT32 Flags;                   /* +0x10: UKE_F3_SCAN_FLAG_* */
    UINT32 ScanId;                  /* +0x14: WMI scan_id sent */
    UINT32 ChannelsRequested;       /* +0x18: count of 2.4G + 5G channels scanned */
    UINT32 ScanDurationMs;          /* +0x1C: elapsed scan time in ms */
    UINT32 ScanEventsCount;         /* +0x20: total WMI_SCAN_EVENTID received */
    UINT32 ScanEventMask;           /* +0x24: OR of all WMI_SCAN_EVENT event_type bits */
    UINT32 ScanCompletedReason;     /* +0x28: reason from COMPLETED event (0=COMPLETED) */
    UINT32 LastScanChannelFreq;     /* +0x2C: last channel_freq reported by SCAN_EVENT */
    UINT32 MgmtRxCount;             /* +0x30: total WMI_MGMT_RX_EVENTID received */
    UINT32 BeaconRxCount;           /* +0x34: Beacon frames parsed */
    UINT32 ProbeRespRxCount;        /* +0x38: Probe Response frames parsed */
    UINT32 ApCount;                 /* +0x3C: unique APs stored in Aps[0..ApCount-1] (<= 64) */
    UINT32 XiaomiF29fFound;         /* +0x40: 1 if SSID "Xiaomi_F29F" discovered */
    UINT32 XiaomiF29fIndex;         /* +0x44: index into Aps[] if found, else 0xFFFFFFFF */
    UINT32 HtcCurrentCredits;       /* +0x48: remaining WMI TX credits */
    UINT32 HtcCreditReqCount;       /* +0x4C: TX NEED_CREDIT_UPDATE count */
    UINT32 HtcCreditsReturned;      /* +0x50: total RX trailer credits returned */
    UINT32 HtcCreditOnlyRxCount;    /* +0x54: 0-upper-len credit-only frames */
    UINT32 WmiTxCmdCount;           /* +0x58: total WMI TX commands */
    UINT32 WmiRxEvtCount;           /* +0x5C: total WMI RX events */
    UINT32 LastWmiEventId;          /* +0x60: last WMI event ID seen */
    UINT32 HostMemChunkCount;       /* +0x64: host chunks mapped */
    UINT64 HostMemTotalBytes;       /* +0x68: total host chunk bytes mapped */
    UINT32 Ce2RxPackets;            /* +0x70: total CE2 RX packets */
    UINT32 Ce1RxPackets;            /* +0x74: total CE1 RX packets */
    UINT32 Ce7RxPackets;            /* +0x78: total CE7 RX packets */
    UINT32 TotalCeIrqCount;         /* +0x7C: sum of CE0..CE9 MSI interrupts */
    UINT32 CeIrqCount[UKE_WPSS_F2B_CE_IRQ_SLOTS]; /* +0x80..+0xA7: GSI 800..809 */
    UINT32 WdogIrqCount;            /* +0xA8: WPSS wdog GSI 0xE8 ISR count */
    UINT32 SmmuFsr;                 /* +0xAC: CBn_FSR */
    UINT64 SmmuFar;                 /* +0xB0: CBn_FAR */
    UINT32 SmmuFsynr0;              /* +0xB8: CBn_FSYNR0 */
    UINT32 SmmuFsynr1;              /* +0xBC: CBn_FSYNR1 */
    UKE_WPSS_WIFI_AP_INFO Aps[UKE_WPSS_MAX_SCAN_APS]; /* +0xC0 .. +0x10BF (4096 B) */
    UINT32 CrashReasonLen;          /* +0x10C0: SMEM 0x272 SFR length if WdogIrqCount > 0 */
    UINT32 ReservedCrash;           /* +0x10C4: alignment pad */
    char   CrashReason[128];        /* +0x10C8..+0x1147: SMEM 0x272 crash string */
    UINT32 ScanChanListSent;        /* +0x1148: 1 if WMI_SCAN_CHAN_LIST_CMDID (0x3003) sent */
    UINT32 MgmtRxDropCount;         /* +0x114C: WMI_MGMT_RX frames dropped before parse */
    UINT32 RecentEventCount;        /* +0x1150: count of captured recent WMI events (<= 8) */
    UINT32 ReservedDiag;            /* +0x1154: explicit 8-byte alignment pad */
    UINT32 RecentEventIds[8];       /* +0x1158..+0x1177: recent WMI event IDs received */
} UKE_WPSS_F3_SCAN_REPORT;          /* 4472 bytes (0x1178) */

#if defined(__cplusplus)
static_assert(sizeof(UKE_SMEM_ITEM_INFO) == 16U, "UKE_SMEM_ITEM_INFO ABI mismatch");
static_assert(sizeof(UKE_WPSS_INFO) == 208U, "UKE_WPSS_INFO ABI mismatch");
static_assert(sizeof(UKE_SMC_RESULT) == 40U, "UKE_SMC_RESULT ABI mismatch");
static_assert(sizeof(UKE_WPSS_SMC_ENTRY) == 80U, "UKE_WPSS_SMC_ENTRY ABI mismatch");
static_assert(sizeof(UKE_WPSS_SMC_REPORT) == 440U, "UKE_WPSS_SMC_REPORT ABI mismatch");
static_assert(sizeof(UKE_CMDDB_ENTRY) == 64U, "UKE_CMDDB_ENTRY ABI mismatch");
static_assert(sizeof(UKE_RSC_TCS_SNAPSHOT) == 24U, "UKE_RSC_TCS_SNAPSHOT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2A_REPORT) == 704U, "UKE_WPSS_F2A_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_SMMU_RO_REPORT) == 1712U, "UKE_WPSS_SMMU_RO_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2B_POWER_REPORT) == 144U, "UKE_WPSS_F2B_POWER_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2B_PIL_REPORT) == 256U, "UKE_WPSS_F2B_PIL_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2B_SMMU_REPORT) == 184U, "UKE_WPSS_F2B_SMMU_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2B_MISSION_REPORT) == 328U, "UKE_WPSS_F2B_MISSION_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F2B_SHUTDOWN_REPORT) == 48U, "UKE_WPSS_F2B_SHUTDOWN_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_F3_WMI_INIT_REPORT) == 448U, "UKE_WPSS_F3_WMI_INIT_REPORT ABI mismatch");
static_assert(sizeof(UKE_WPSS_WIFI_AP_INFO) == 64U, "UKE_WPSS_WIFI_AP_INFO ABI mismatch");
static_assert(sizeof(UKE_WPSS_F3_SCAN_REPORT) == 4472U, "UKE_WPSS_F3_SCAN_REPORT ABI mismatch");
#elif defined(_MSC_VER) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
typedef char uke_wpss_assert_item_size[(sizeof(UKE_SMEM_ITEM_INFO) == 16U) ? 1 : -1];
typedef char uke_wpss_assert_info_size[(sizeof(UKE_WPSS_INFO) == 208U) ? 1 : -1];
typedef char uke_wpss_assert_smc_res_size[(sizeof(UKE_SMC_RESULT) == 40U) ? 1 : -1];
typedef char uke_wpss_assert_smc_ent_size[(sizeof(UKE_WPSS_SMC_ENTRY) == 80U) ? 1 : -1];
typedef char uke_wpss_assert_smc_rep_size[(sizeof(UKE_WPSS_SMC_REPORT) == 440U) ? 1 : -1];
typedef char uke_wpss_assert_cmddb_ent_size[(sizeof(UKE_CMDDB_ENTRY) == 64U) ? 1 : -1];
typedef char uke_wpss_assert_rsc_tcs_size[(sizeof(UKE_RSC_TCS_SNAPSHOT) == 24U) ? 1 : -1];
typedef char uke_wpss_assert_f2a_rep_size[(sizeof(UKE_WPSS_F2A_REPORT) == 704U) ? 1 : -1];
typedef char uke_wpss_assert_smmu_rep_size[(sizeof(UKE_WPSS_SMMU_RO_REPORT) == 1712U) ? 1 : -1];
typedef char uke_wpss_assert_f2b_pwr_size[(sizeof(UKE_WPSS_F2B_POWER_REPORT) == 144U) ? 1 : -1];
typedef char uke_wpss_assert_f2b_pil_size[(sizeof(UKE_WPSS_F2B_PIL_REPORT) == 256U) ? 1 : -1];
typedef char uke_wpss_assert_f2b_smmu_size[(sizeof(UKE_WPSS_F2B_SMMU_REPORT) == 184U) ? 1 : -1];
typedef char uke_wpss_assert_f2b_mis_size[(sizeof(UKE_WPSS_F2B_MISSION_REPORT) == 328U) ? 1 : -1];
typedef char uke_wpss_assert_f2b_sd_size[(sizeof(UKE_WPSS_F2B_SHUTDOWN_REPORT) == 48U) ? 1 : -1];
typedef char uke_wpss_assert_f3_init_size[(sizeof(UKE_WPSS_F3_WMI_INIT_REPORT) == 448U) ? 1 : -1];
typedef char uke_wpss_assert_f3_ap_size[(sizeof(UKE_WPSS_WIFI_AP_INFO) == 64U) ? 1 : -1];
typedef char uke_wpss_assert_f3_scan_size[(sizeof(UKE_WPSS_F3_SCAN_REPORT) == 4472U) ? 1 : -1];
#endif

#ifdef __cplusplus
}
#endif
