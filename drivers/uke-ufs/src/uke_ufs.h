// SPDX-License-Identifier: MIT
#pragma once

#include <ntddk.h>
#pragma warning(push)
#pragma warning(disable: 4324)
#include <storport.h>
#pragma warning(pop)
#include <srbhelper.h>

#include "uke_ufs_hw.h"
#include "uke_ufs_codec.h"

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

typedef struct _UKE_UFS_EXTENSION {
    PVOID               MmioBase;
    ULONG               MmioLength;
    BOOLEAN             AdapterReady;
    BOOLEAN             InReset;
    UCHAR               Reserved[2];

    UKE_UFS_CONFIG      Config;
    UKE_UFS_TELEMETRY   Telemetry;

    /* Uncached DMA buffers aligned to 4 KiB */
    PVOID               RawUncachedBase;
    PUCHAR              PoolVirt;
    STOR_PHYSICAL_ADDRESS PoolPhys;
    UKE_UFSHCI_UTRD*    Utrl;
    UKE_UFSHCI_UTMRD*   Utmrl;
    UKE_UFS_UCD_SLOT*   Ucds;
    UINT64              UcdsPhysBase;

    /* Active SCSI slots (0..UFS_MAX_SCSI_SLOTS - 1) synchronized by StorPort StartIo/ISR */
    ULONG               ActiveSlotMask;
    UCHAR               NextTaskTag;
    UCHAR               Reserved2[3];
    PVOID               SlotSrbs[UFS_MAX_TRD_SLOTS];
} UKE_UFS_EXTENSION, *PUKE_UFS_EXTENSION;

FORCEINLINE ULONG UkeUfsRegRead(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset) {
    return READ_REGISTER_ULONG((PULONG)((PUCHAR)Ext->MmioBase + Offset));
}

FORCEINLINE VOID UkeUfsRegWrite(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset, _In_ ULONG Value) {
    WRITE_REGISTER_ULONG((PULONG)((PUCHAR)Ext->MmioBase + Offset), Value);
}

VOID UkeUfsReadConfig(_In_ PUKE_UFS_EXTENSION Ext);
VOID UkeUfsSaveTelemetry(_In_ PUKE_UFS_EXTENSION Ext);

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
