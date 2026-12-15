// SPDX-License-Identifier: MIT
#pragma once

#include "uke_wpss_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Gate F2b TCSR HW Spinlock 3, SMEM Uncached Allocator, SMP2P (0x268/0x269),
 * ELF32 wpss.mdt Loader/Relocator, and TZ PAS SMC64 Boot/Shutdown module.
 * Pure-C compilable in both x64 host-test (/std:c11 /W4 /WX) and ARM64 KMDF.
 *
 * Backed by Xiaomi Pad 7 (SM7675 / xiaomi-uke) Specs 01 & 02 + Gate F2a telemetry.
 */

/* WPSS PIL RAM geometry (Spec 01 Sec 2.3) */
#define UKE_WPSS_PIL_MEM_PHYS           0x9BB00000ULL
#define UKE_WPSS_PIL_MEM_SIZE           0x01900000U /* 25 MiB exact */
#define UKE_WPSS_PIL_MAX_SEGMENTS       32U

/* IPCC MPROC APPS constants for WPSS (Spec 02 Sec 1.3) */
#define UKE_IPCC_REG_SEND_ID_OFF        0x000CU
#define UKE_IPCC_CLIENT_WPSS            0x0018U
#define UKE_IPCC_SIG_WPSS_GLINK         0x0000U     /* doorbell 0x00180000 */
#define UKE_IPCC_SIG_WPSS_SMP2P         0x0002U     /* doorbell 0x00180002 */

/* TCSR HW Spinlock 3 (0x01F43000, owner = 1, Spec 02 Sec 2.1) */
#define UKE_TCSR_APPS_OWNER_ID          1U
#define UKE_TCSR_LOCK_TIMEOUT_MS        1000U

/* SMEM item IDs (Spec 01 Sec 4.2, Spec 02 Sec 2.3) */
#define UKE_SMEM_ITEM_GLINK_RX_FIFO     0x01E0U     /* 480: allocated by WPSS */
#define UKE_SMEM_ITEM_CRASH_REASON      0x0272U     /* 626: WPSS SFR crash string */

/* GLINK descriptor in retained SMEM. Only TX_HEAD and RX_TAIL belong to APSS. */
#define UKE_GLINK_DESC_SIZE             32U
#define UKE_GLINK_TX_TAIL               0x00U
#define UKE_GLINK_TX_HEAD               0x04U
#define UKE_GLINK_RX_TAIL               0x08U
#define UKE_GLINK_RX_HEAD               0x0CU

/* SMP2P constants (Spec 01 Sec 4.1 & 4.2, Spec 02 Sec 2.4) */
#define UKE_SMP2P_MAGIC                 0x504D5324U /* "$SMP" */
#define UKE_SMP2P_VERSION               1U
#define UKE_SMP2P_FEATURE_SSR_ACK       0x000001U
#define UKE_SMP2P_FLAGS_RESTART_DONE    (1U << 0)
#define UKE_SMP2P_FLAGS_RESTART_ACK     (1U << 1)
#define UKE_SMP2P_MAX_ENTRIES           16U
#define UKE_SMP2P_ENTRY_SIZE            20U         /* char name[16] + UINT32 value */
#define UKE_SMP2P_ITEM_SIZE             340U        /* 0x154 bytes exact */
#define UKE_SMP2P_OUT_ENTRY_COUNT       4U

/* Outbound 0x268 entry indices */
#define UKE_SMP2P_OUT_IDX_MASTER_KERNEL 0U          /* "master-kernel" (bit 0 = stop) */
#define UKE_SMP2P_OUT_IDX_WLAN          1U          /* "wlan" */
#define UKE_SMP2P_OUT_IDX_SOC_WAKE      2U          /* "wlan_soc_wake" */
#define UKE_SMP2P_OUT_IDX_EP_PWR_SAVE   3U          /* "wlan_ep_power_save" */

/* Outbound "master-kernel" bitmask */
#define UKE_SMP2P_OUT_BIT_STOP          (1U << 0)

/* Inbound 0x269 "slave-kernel" bitmasks (Spec 01 Sec 4.2) */
#define UKE_SMP2P_IN_BIT_FATAL          (1U << 0)
#define UKE_SMP2P_IN_BIT_READY          (1U << 1)
#define UKE_SMP2P_IN_BIT_HANDOVER       (1U << 2)
#define UKE_SMP2P_IN_BIT_STOP_ACK       (1U << 3)
#define UKE_SMP2P_IN_BIT_SHUTDOWN_ACK   (1U << 7)

/* TZ PAS SMC64 commands (Spec 01 Sec 3.1) */
#define UKE_SCM_PIL_PAS_MEM_SETUP       0x02U
#define UKE_SCM_PIL_PAS_AUTH_AND_RESET  0x05U
#define UKE_SCM_PIL_PAS_SHUTDOWN        0x06U
#define UKE_SCM_SVC_WAITQ              0x24U
#define UKE_SCM_WAITQ_ACK              0x01U
#define UKE_SCM_WAITQ_RESUME           0x02U
#define UKE_SCM_WAITQ_GET_CONTEXT      0xC2002403ULL
#define UKE_SCM_WAKE_ONE               1U
#define UKE_SCM_WAKE_ALL               2U
#define UKE_SCM_INTERRUPTED            1ULL
#define UKE_SCM_WAITQ_SLEEP            2ULL
#define UKE_SCM_WAITQ_WAKE             3ULL
#define UKE_SCM_MAX_CONTINUATIONS          16U
#define UKE_SCM_V2_EBUSY                (-12LL)
#define UKE_SCM_EBUSY_MAX_RETRIES       21U
#define UKE_SCM_EBUSY_DELAY_MS          30U

/* PIL / SMP2P verified timeouts (Spec 01 Sec 4.3) */
#define UKE_PIL_BOOT_TIMEOUT_MS         5000U
#define UKE_PIL_STOP_TIMEOUT_MS         5000U
#define UKE_PIL_HANDOVER_GRACE_MS       500U
#define UKE_PIL_POLL_STEP_US            1000U       /* 1 ms poll step */

/* ELF32 constants (Spec 01 Sec 2.2) */
#define UKE_ELF_PT_LOAD                 1U
#define UKE_ELF_QCOM_TYPE_MASK          0x07000000U
#define UKE_ELF_QCOM_TYPE_HASH          0x02000000U
#define UKE_ELF_QCOM_RELOC_BIT          0x08000000U

/* Status codes returned by UkePil* / UkeSmem* / UkeSmp2p* APIs (0 = success) */
#define UKE_PIL_OK                      0U
#define UKE_PIL_ERR_INVALID_PARAM       1U
#define UKE_PIL_ERR_TCSR_NOT_MAPPED     2U
#define UKE_PIL_ERR_TCSR_TIMEOUT        3U
#define UKE_PIL_ERR_SMEM_INVALID        4U
#define UKE_PIL_ERR_SMEM_NOT_FOUND      5U
#define UKE_PIL_ERR_SMEM_NO_SPACE       6U
#define UKE_PIL_ERR_SMEM_CORRUPT        7U
#define UKE_PIL_ERR_ELF_INVALID         8U
#define UKE_PIL_ERR_ELF_BOUNDS          9U
#define UKE_PIL_ERR_SEG_READ_FAILED     10U
#define UKE_PIL_ERR_META_ALLOC_FAILED   11U
#define UKE_PIL_ERR_RAM_MAP_FAILED      12U
#define UKE_PIL_ERR_SMC_INIT_IMAGE      13U
#define UKE_PIL_ERR_SMC_MEM_SETUP       14U
#define UKE_PIL_ERR_SMC_AUTH_RESET      15U
#define UKE_PIL_ERR_SMC_SHUTDOWN        16U
#define UKE_PIL_ERR_SMP2P_NOT_INIT      17U
#define UKE_PIL_ERR_BOOT_TIMEOUT        18U
#define UKE_PIL_ERR_WPSS_FATAL          19U
#define UKE_PIL_ERR_WDOG_FIRED          20U
#define UKE_PIL_ERR_IPCC_NOT_MAPPED     21U
#define UKE_PIL_ERR_STOP_TIMEOUT        22U
#define UKE_PIL_ERR_STOP_ACK_STALE      23U /* stop-ack was already 1 before the request; no 0->1 edge */
#define UKE_PIL_ERR_PAS_GATE           26U
#define UKE_PIL_ERR_HANDOVER           27U
#define UKE_PIL_PAS_WAIT_MS            2000U
#define UKE_PIL_ERR_CANCELLED           25U
#define UKE_PIL_ERR_STOP_ACK_UNKNOWN    24U /* inbound 0x269 not visible before the request; pre-state unknown */

typedef struct _UKE_SMEM_PART_INFO {
    UINT32 PartOffset;
    UINT32 PartSize;
    UINT32 Cacheline;
    UINT16 Host0;
    UINT16 Host1;
    UINT32 OffsetFreeUncached;
    UINT32 OffsetFreeCached;
} UKE_SMEM_PART_INFO;

typedef struct _UKE_PIL_ELF_SEGMENT {
    UINT32 Index;       /* original ELF program header index (wpss.b%02u) */
    UINT32 Type;        /* p_type */
    UINT32 Paddr;       /* p_paddr */
    UINT32 Vaddr;       /* p_vaddr */
    UINT32 Filesz;      /* p_filesz (0 for BSS segment 11!) */
    UINT32 Memsz;       /* p_memsz */
    UINT32 Flags;       /* p_flags */
    UINT32 LoadOffset;  /* p_paddr - MinPa */
    UINT32 NeedsFile;   /* 1 if Filesz > 0, 0 if zero-fill BSS only */
} UKE_PIL_ELF_SEGMENT;

typedef struct _UKE_PIL_ELF_PLAN {
    UINT32 EntryPoint;
    UINT32 PhNum;
    UINT32 LoadableCount;
    UINT32 Relocatable;
    UINT32 MinPa;
    UINT32 MaxPa;
    UINT32 RelocSize;
    UKE_PIL_ELF_SEGMENT Segments[UKE_WPSS_PIL_MAX_SEGMENTS];
} UKE_PIL_ELF_PLAN;

typedef struct _UKE_SMP2P_IN_STATE {
    UINT32 ItemFound;
    UINT32 Negotiated;
    UINT32 InVersion;
    UINT32 InFeatures;
    UINT32 ValidEntries;
    UINT32 SlaveKernelFound;
    UINT32 SlaveKernelVal;
    UINT32 SlaveKernelPrevVal;
    UINT32 WlanVal;
    UINT32 SocWakeAckVal;
    UINT32 Fatal;
    UINT32 Ready;
    UINT32 Handover;
    UINT32 StopAck;
    UINT32 ShutdownAck;
} UKE_SMP2P_IN_STATE;

/*
 * Platform callbacks for testable pure-C PIL/SMEM/SMP2P execution.
 * Every hardware/OS interaction is cleanly injectable for x64 host unit tests.
 */
typedef struct _UKE_PIL_OPS {
    void   (*DelayUs)(void *UserCtx, UINT32 Microseconds);
    UINT64 (*GetTimeUs)(void *UserCtx);
    void   (*IpccKick)(void *UserCtx, UINT16 ClientId, UINT16 SignalId);

    /* SMC64 invoker (UkeArmSmcccSmc on ARM64 kernel; mock in host test) */
    UKE_SMC_INVOKER_FN SmcInvoke;
    UINT32 (*AcquirePas)(void *UserCtx, UINT32 TimeoutMs);
    void   (*ReleasePas)(void *UserCtx);

    /* D-cache clean+invalidate to PoC (UkeArmDcCivacRange on ARM64 kernel) */
    void   (*DcCivacRange)(void *UserCtx, void *Va, UINT64 Length);

    /* Allocate/free 4 KiB-aligned contiguous non-cached metadata buffer (<4 GiB) */
    UINT32 (*AllocMetaBuf)(void *UserCtx, UINT32 Size, void **OutVa, UINT64 *OutPa);
    void   (*FreeMetaBuf)(void *UserCtx, void *Va, UINT64 Pa, UINT32 Size);

    /* Map/unmap WPSS PIL RAM [0x9BB00000, +0x01900000) */
    UINT32 (*MapPilRam)(void *UserCtx, UINT64 PhysAddr, UINT32 Size, volatile UINT8 **OutVa);
    void   (*UnmapPilRam)(void *UserCtx, volatile UINT8 *Va, UINT32 Size);

    /* Read split segment file wpss.b%02u (exact ExpectedBytes into DstBuf) */
    UINT32 (*ReadSegment)(void *UserCtx, UINT32 SegIndex, UINT8 *DstBuf, UINT32 ExpectedBytes);

    /* Optional callbacks during boot wait */
    UINT32 (*OnHandover)(void *UserCtx);          /* 0 after all proxies are released */
    UINT32 (*Cancelled)(void *UserCtx);
    UINT32 (*CheckWdogFired)(void *UserCtx);      /* returns non-zero if GSI 0xE8 fired */

    void   *UserCtx;
    void   *ArbSession; /* Kernel-mode PUKE_ARB_CLIENT_SESSION */
} UKE_PIL_OPS;

typedef struct _UKE_PIL_DIAG {
    UINT32         LastError;
    UINT32         LastStep;
    UINT32         Smp2pOutOffset;
    UINT32         Smp2pOutExisted;
    UINT32         Smp2pInOffset;
    UINT32         PreviousTxTail;
    UINT32         PreviousRxHead;
    UINT32         RestartWaitPolls;
    UINT32         RestartAcks;
    UINT32         SegmentsLoaded;
    UINT32         TotalBytesCopied;
    UINT32         TotalBytesZeroed;
    UINT32         SmcEbusyRetries;
    UINT32         SmcWakeAcks;
    UINT32         SmcSleeps;
    UINT32         SmcResumes;
    UINT32         WakeQueryStatus;
    UINT32         SmcPending;
    UINT32         LastWakeQueue;
    UINT32         LastWakeFlags;
    UKE_SMC_RESULT LastSmcResult;
    UINT32         ReadyReceived;
    UINT32         HandoverReceived;
    UINT32         HandoverCallbackRan;
    UINT32         StopAckReceived;   /* 1 only for a validated 0->1 rising edge */
    UINT32         StopAckStale;      /* 1 if the ack bit was already set before the stop request */
    UINT32         CrashReasonLen;
    char           CrashReason[128];
} UKE_PIL_DIAG;

typedef struct _UKE_PIL_CTX {
    volatile UINT8    *SmemBase;
    UINT32             SmemSize;
    volatile UINT8    *TcsrLockBase;
    UINT32             TcsrLockSize;
    volatile UINT8    *IpccBase;
    UINT32             IpccSize;

    UKE_PIL_OPS        Ops;
    UINT32             PasStopBudgetMs;
    UINT32             BootTimeoutMs;   /* default 5000 ms */
    /* PAS accepted AUTH_AND_RESET and has not confirmed SHUTDOWN. */
    UINT32 FirmwareRunning;
    UINT32             StopTimeoutMs;   /* default 5000 ms */

    /* Cached SMP2P SMEM offsets & state */
    UINT32             Smp2pOutOffset;
    UINT32             Smp2pInOffset;
    UINT32             Smp2pNegotiated;
    UINT32             PreparedDesc;
    UINT32             Smp2pFeatures;
    UINT32             PrevSlaveKernelVal;
    UINT32             HandoverDelivered;

    UKE_PIL_DIAG       Diag;
} UKE_PIL_CTX;

/* Initialize PIL context with MMIO windows and platform callbacks */
void UkePilCtxInit(
    UKE_PIL_CTX *ctx,
    volatile UINT8 *smemBase,
    UINT32 smemSize,
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    volatile UINT8 *ipccBase,
    UINT32 ipccSize,
    const UKE_PIL_OPS *ops
);

/* TCSR HW Spinlock 3 (0x01F43000, owner=1, bounded timeout) */
UINT32 UkeTcsrLockAcquire(
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    UINT32 timeoutMs,
    const UKE_PIL_OPS *ops
);
void UkeTcsrLockRelease(volatile UINT8 *tcsrLockBase, UINT32 tcsrLockSize);

/* SMEM partition discovery, uncached allocator (with TCSR lock 3), and item lookup */
UINT32 UkeSmemFindPartition(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UINT16 hostA,
    UINT16 hostB,
    UKE_SMEM_PART_INFO *outPart
);

UINT32 UkeSmemAllocUncached(
    volatile UINT8 *smemBase,
    UINT32 smemSize,
    volatile UINT8 *tcsrLockBase,
    UINT32 tcsrLockSize,
    UINT16 itemId,
    UINT32 reqSize,
    const UKE_PIL_OPS *ops,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outExisted
);

UINT32 UkeSmemGetItem(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    UINT16 itemId,
    UINT32 searchGlobalFallback,
    UINT32 *outSmemOffset,
    UINT32 *outDataSize,
    UINT32 *outCached
);

/* Read WPSS SFR crash string from SMEM item 0x272 (626) */
UINT32 UkePilReadCrashReason(
    const volatile UINT8 *smemBase,
    UINT32 smemSize,
    char *outBuf,
    UINT32 outBufCap,
    UINT32 *outLen
);

/* SMP2P outbound 0x268 init/update and inbound 0x269 poll */
UINT32 UkeSmp2pInitOutbound(UKE_PIL_CTX *ctx);
UINT32 UkeSmp2pUpdateOutboundBits(
    UKE_PIL_CTX *ctx,
    UINT32 entryIdx,
    UINT32 mask,
    UINT32 value
);
UINT32 UkeSmp2pPollInbound(
    UKE_PIL_CTX *ctx,
    UKE_SMP2P_IN_STATE *outState
);

/* ELF32 wpss.mdt parser and segment loader (skips seg 11 file open, zero-fills BSS) */
UINT32 UkePilParseMdt(
    const UINT8 *mdtData,
    UINT32 mdtSize,
    UKE_PIL_ELF_PLAN *outPlan
);

UINT32 UkePilLoadSegments(
    const UKE_PIL_ELF_PLAN *plan,
    volatile UINT8 *pilRamVa,
    UINT32 pilRamSize,
    UINT32 (*readSegmentFn)(void *UserCtx, UINT32 SegIndex, UINT8 *DstBuf, UINT32 ExpectedBytes),
    void *userCtx,
    UINT32 *outSegsLoaded,
    UINT32 *outBytesCopied,
    UINT32 *outBytesZeroed
);

/* TZ PAS SMC64 helper with -12 (QCOM_SCM_V2_EBUSY) retry 21 x 30 ms */
UINT32 UkePilSmcCall(
    UKE_PIL_CTX *ctx,
    UINT32 cmdId,
    UINT64 paramId,
    UINT64 arg0,
    UINT64 arg1,
    UINT64 arg2,
    UKE_SMC_RESULT *outRes
);

/*
 * Full WPSS PIL Boot sequence (Spec 01 Sec 4.4 Steps 5..10):
 *   SMP2P 0x268 init -> alloc meta -> PAS_INIT_IMAGE -> PAS_MEM_SETUP ->
 *   map 0x9BB00000 -> zero & load b01..b10 (skip b11) -> DcCivacRange ->
 *   UNMAP 0x9BB00000 -> PAS_AUTH_AND_RESET -> free meta -> wait SMP2P ready/handover.
 *
 * On auth/reset failure UkePilBoot() issues NO further SMC (no PAS_SHUTDOWN
 * cleanup): it runs under the caller's device lock, and the caller is
 * responsible for marking the PIL state not-booted and using the QMP/VRM
 * power-off path instead.
 */
UINT32 UkePilBoot(
    UKE_PIL_CTX *ctx,
    const UINT8 *mdtData,
    UINT32 mdtSize
);

/* Check for HANDOVER delayed beyond the READY grace interval. */
UINT32 UkePilPollHandover(UKE_PIL_CTX *ctx);

/*
 * Graceful WPSS PIL Shutdown sequence (Spec 01 Sec 4.4 Clean Shutdown):
 *   sample inbound stop-ack -> assert SMP2P stop bit 0 -> require a visible
 *   0->1 rising edge on inbound stop-ack bit 3 (<=5000 ms) -> clear stop bit 0
 *   -> PAS_SHUTDOWN(6).
 *
 * UkePilStop() and UkePilPasShutdown() expose the two phases separately so
 * the KMDF caller can release its device lock around the PAS_SHUTDOWN SMC.
 * UkePilPasShutdown() refuses to run unless a validated rising-edge stop-ack
 * was received. Keep the running firmware's supplies and mappings until
 * PAS confirms stop.
 *
 * Visibility rules (a pre-state of 0 is only assumed when it was OBSERVED):
 *  - the inbound 0x269 item must be present (magic/version/slave-kernel entry)
 *    for the pre-sample to count; if it is not visible UkePilStop() fails with
 *    UKE_PIL_ERR_STOP_ACK_UNKNOWN and the caller must not issue PAS_SHUTDOWN;
 *  - a visible stop-ack bit already 1 before the request is stale (latched by
 *    a previous shutdown or published late) and is NOT an ack. Only a visible
 *    0 before the request followed by a visible 1 after it is an edge; a stale
 *    pre-state fails with UKE_PIL_ERR_STOP_ACK_STALE without waiting;
 *  - samples taken while 0x269 is not visible after the request are ignored;
 *    they are never mistaken for a low.
 */
UINT32 UkePilStop(UKE_PIL_CTX *ctx);
UINT32 UkePilPasShutdown(UKE_PIL_CTX *ctx);
UINT32 UkePilShutdown(UKE_PIL_CTX *ctx);

#if defined(_M_ARM64) && (defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD))
/* Implemented in src\uke_wpss_smc.asm */
extern void UkeArmDcCivacRange(PVOID Va, SIZE_T Len);
#endif

#ifdef __cplusplus
}
#endif
