// SPDX-License-Identifier: MIT
#pragma once

#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <miniport.h>
#include <storport.h>
#pragma warning(pop)
#include <srbhelper.h>
#ifdef _M_ARM64
#include <intrin.h>
#endif

#ifndef REG_BINARY
#define REG_BINARY 3u
#endif
#ifndef REG_DWORD
#define REG_DWORD  4u
#endif

FORCEINLINE VOID UkeUfsMemZero(_Out_writes_bytes_all_(Len) PVOID Dst, _In_ SIZE_T Len) {
    volatile UCHAR* p = (volatile UCHAR*)Dst;
    SIZE_T i;
    for (i = 0u; i < Len; ++i) {
        p[i] = 0u;
    }
}

FORCEINLINE VOID UkeUfsMemBarrier(VOID) {
#ifdef _M_ARM64
    __dmb(_ARM64_BARRIER_SY);
#else
    _ReadWriteBarrier();
#endif
}

#include "uke_ufs_hw.h"
#include "uke_ufs_codec.h"
#include "../../common/tier0_hdr/uke_ufs_rpmb_if.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _UKE_UFS_CONFIG {
    ULONG HighSpeedGearMode; /* 3 or 4 (default 3) */
    ULONG HSSeries;          /* 1=Rate-A, 2=Rate-B (default 2) */
    ULONG NumLanes;          /* 1 or 2 (default 2) */
    ULONG ReadOnlyMode;      /* 1=reject write commands with DATA_PROTECT, 0=normal/windowed R/W */
    ULONG SkipHsInit;        /* 1=stay in pre-negotiated PWM mode for debugging */
    ULONG TimeoutMs;         /* Command/UIC polling timeout during init */
    ULONG WriteAllowLun;     /* LUN allowed when WriteAllowEndLba > WriteAllowStartLba */
    ULONG WriteAllowStartLba;/* Inclusive start LBA for diagnostic write window (4 KiB blocks) */
    ULONG WriteAllowEndLba;  /* Inclusive end LBA for diagnostic write window (0=unwindowed when ReadOnlyMode=0) */
} UKE_UFS_CONFIG;

typedef struct _UKE_UFS_TELEMETRY {
    ULONG Magic;
    ULONG Version;
    ULONG Size;
    ULONG Cap;
    ULONG Ver;
    ULONG Cfg1Before;
    ULONG Cfg1After;
    ULONG Sys1ClkAfter;
    ULONG CoreClkBefore;
    ULONG CoreClkAfter;
    ULONG Vendor9007Result;
    ULONG LinkStartupTries;
    ULONG LinkHcs;
    ULONG NopResult;
    ULONG DeviceInitResult;
    ULONG LocalMaxHsGear;
    ULONG PeerMaxHsGear;
    ULONG PeerAdapt009F;
    ULONG HsInitStatus; /* 0=not run, 1=HS ok, 2=skipped, >=10 error step */
    ULONG HsUpmsHcs;
    ULONG NegotiatedPwrMode;
    ULONG NegotiatedTxGear;
    ULONG NegotiatedRxGear;
    ULONG NegotiatedSeries;
    ULONG ActiveTxLanes;
    ULONG ActiveRxLanes;
    ULONG Uecpa;
    ULONG Reserved;
    ULONG G4AttemptStatus; /* 0=not attempted, 1=G4 ok, >=10 G4 fail before G3 fallback */
    ULONG G4UpmsHcs;
    ULONG G4Uecpa;
    ULONG ConfigFlags;     /* Bit0=ReadOnlyMode, Bit1=WriteWindowActive */
} UKE_UFS_TELEMETRY;

#define UKE_UFS_TELEMETRY_MAGIC   0x5346554Bu /* 'KUFS' */
#define UKE_UFS_TELEMETRY_VERSION 2u

typedef struct _UKE_UFS_SRB_EXT {
    UCHAR   Slot;
    BOOLEAN Active;
    BOOLEAN UsedBounce;
    UCHAR   CdbOpcode;
    UCHAR   Lun;
    UCHAR   ReservedPad[3];
    ULONG   BounceBytes;
} UKE_UFS_SRB_EXT, *PUKE_UFS_SRB_EXT;

#define UKE_UFS_DUMP_DATA_MAGIC   0x44534655u /* 'UFSD' */
#define UKE_UFS_DUMP_DATA_VERSION 1u

typedef struct _UKE_UFS_DUMP_PRIVATE_DATA {
    ULONG          Magic;
    ULONG          Version;
    ULONG          Size;
    UKE_UFS_CONFIG Config;
} UKE_UFS_DUMP_PRIVATE_DATA, *PUKE_UFS_DUMP_PRIVATE_DATA;

typedef struct _UKE_UFS_EXTENSION {
    PVOID               MmioBase;
    ULONG               MmioLength;
    BOOLEAN             AdapterReady;
    BOOLEAN             InReset;
    UCHAR               DumpMode;        /* 0=normal, non-zero=crash/hiber/mark/resume */
    UCHAR               Reserved;

    ULONG               MaxScsiSlots;    /* 31 in normal mode, 1 in dump mode */
    ULONG               InternalSlot;    /* 31 in normal mode, 0 in dump mode */
    ULONG               PoolBytes;       /* 136 KiB in normal mode, 12 KiB (<=32 KiB) in dump mode */
    ULONG               MaxTransferLength;

    UKE_UFS_CONFIG      Config;
    UKE_UFS_TELEMETRY   Telemetry;
    UKE_UFS_DUMP_PRIVATE_DATA DumpData;

    /* Uncached DMA buffers aligned to 4 KiB */
    PVOID               RawUncachedBase;
    PUCHAR              PoolVirt;
    STOR_PHYSICAL_ADDRESS PoolPhys;
    UKE_UFSHCI_UTRD*    Utrl;
    UKE_UFSHCI_UTMRD*   Utmrl;
    UKE_UFS_UCD_SLOT*   Ucds;
    UINT64              UcdsPhysBase;
    PUCHAR              RpmbBounceVirt;  /* 16 KiB normal-mode-only RPMB bounce (NULL in dump mode) */
    UINT64              RpmbBouncePhys;

    /* Active SCSI slots (0..MaxScsiSlots - 1) synchronized by StorPort StartIo/ISR */
    ULONG               ActiveSlotMask;
    UCHAR               NextTaskTag;
    UCHAR               Reserved2[3];
    PVOID               SlotSrbs[UFS_MAX_TRD_SLOTS];
} UKE_UFS_EXTENSION, *PUKE_UFS_EXTENSION;

FORCEINLINE ULONG UkeUfsRegRead(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset) {
    return StorPortReadRegisterUlong(Ext, (PULONG)((PUCHAR)Ext->MmioBase + Offset));
}

FORCEINLINE VOID UkeUfsRegWrite(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset, _In_ ULONG Value) {
    StorPortWriteRegisterUlong(Ext, (PULONG)((PUCHAR)Ext->MmioBase + Offset), Value);
}

VOID UkeUfsInitDefaultConfig(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN IsDumpMode);
VOID UkeUfsSanitizeConfig(_In_ PUKE_UFS_EXTENSION Ext);
VOID UkeUfsReadConfig(_In_ PUKE_UFS_EXTENSION Ext);
VOID UkeUfsSaveTelemetry(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsSyncCacheLun(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun);
BOOLEAN UkeUfsSendTaskMgmt(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun, _In_ UCHAR TmFunc, _In_ UCHAR TargetTaskTag);
ULONG UkeUfsRpmbGetInfo(_In_ PUKE_UFS_EXTENSION Ext, _Out_ UKE_UFS_RPMB_INFO_DATA* OutInfo);
ULONG UkeUfsRpmbReadFrames(
    _In_ PUKE_UFS_EXTENSION Ext,
    _Inout_ UKE_UFS_RPMB_READ_HDR* Hdr,
    _Out_writes_bytes_(RspBufCap) PUCHAR RspBuf,
    _In_ ULONG RspBufCap
);
ULONG UkeUfsGptWriteLbas(
    _In_ PUKE_UFS_EXTENSION Ext,
    _Inout_ UKE_UFS_GPT_WRITE_HDR* Hdr,
    _In_reads_bytes_(DataLen) const UCHAR* Data,
    _In_ ULONG DataLen
);
ULONG UkeUfsSetBootLunEn(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG BootLunEn);

BOOLEAN UkeUfsSendUic(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Cmd,
    _In_ ULONG Arg1,
    _In_ ULONG Arg2,
    _In_ ULONG Arg3,
    _Out_opt_ PULONG OutResult,
    _Out_opt_ PULONG OutValue,
    _In_ BOOLEAN AtPassive
);

BOOLEAN UkeUfsDmeGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsDmeSet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _In_ ULONG Val, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsDmePeerGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive);

BOOLEAN UkeUfsInitController(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);

#ifdef __cplusplus
}
#endif
