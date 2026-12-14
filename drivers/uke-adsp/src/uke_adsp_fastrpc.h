// SPDX-License-Identifier: MIT
#pragma once

#include "uke_adsp_ioctl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_FASTRPC_INIT_HANDLE             1U
#define UKE_FASTRPC_STATIC_HANDLE_LISTENER  3U
#define UKE_FASTRPC_RMID_INIT_ATTACH        0U
#define UKE_FASTRPC_RMID_INIT_RELEASE       1U

#define UKE_FASTRPC_SESSION_SCALARS(method) UKE_FASTRPC_SCALARS((method), 1U, 0U)

#define UKE_FASTRPC_ALIGN                   128U
#define UKE_FASTRPC_PAGE_SIZE               4096U
#define UKE_FASTRPC_MAX_FDLIST              16U
#define UKE_FASTRPC_MAX_CRCLIST             64U
#define UKE_FASTRPC_PD_NOTIFY_CTX           0xABCDABCDULL

#define UKE_FASTRPC_SMQ_MSG_BYTES           40U
#define UKE_FASTRPC_SMQ_RSP_MIN_BYTES       12U

typedef struct _UKE_FASTRPC_SMQ_MSG {
    INT32  ClientId;
    INT32  Tid;
    UINT64 Ctx;
    UINT32 Handle;
    UINT32 Sc;
    UINT64 Addr;
    UINT64 Size;
} UKE_FASTRPC_SMQ_MSG;

typedef struct _UKE_FASTRPC_SMQ_RSP {
    UINT64 Ctx;
    INT32  Retval;
    UINT32 IsPdNotify;
    UINT32 Flags;
} UKE_FASTRPC_SMQ_RSP;

typedef struct _UKE_FASTRPC_PACK_PLAN {
    UINT32 InBufs;
    UINT32 OutBufs;
    UINT32 TotalBufs;
    UINT32 PktSize;
    UINT32 DmaOff[UKE_FASTRPC_MAX_BUFS];
    UINT32 DmaLen[UKE_FASTRPC_MAX_BUFS];
} UKE_FASTRPC_PACK_PLAN;

UINT64 UkeFastRpcMakeCtx(UINT32 Seq, UINT32 CtxIdx, UINT32 PdType);

#define UKE_FASTRPC_DMA_BYTES 0x40000U
#define UKE_FASTRPC_SLOT_COUNT 8U
#define UKE_FASTRPC_DEFAULT_CLIENT_MAX_SLOTS  6U
#define UKE_FASTRPC_DEFAULT_CLIENT_MAX_BYTES  (192U * 1024U)

typedef struct _UKE_FASTRPC_SLOT {
    UINT64 Ctx;
    UINT32 Offset;
    UINT32 Bytes;
    INT32  Retval;
    UINT32 Done;
    UINT32 Abandoned;
    UINT32 Epoch;
    UINT32 ClientHandleId;
    UINT64 AbandonedAtMs;
} UKE_FASTRPC_SLOT;

typedef struct _UKE_FASTRPC_ALLOC_STATS {
    UINT32 ActiveSlots;
    UINT32 PeakActiveSlots;
    UINT32 AbandonedSlots;
    UINT32 UsedDmaBytes;
    UINT32 AbandonedDmaBytes;
    UINT32 PeakDmaBytes;
    UINT32 QuotaRejects;
    UINT32 FragmentationRejects;
    UINT32 StaleEpochDrops;
    UINT32 DuplicateReplies;
} UKE_FASTRPC_ALLOC_STATS;

UINT32 UkeFastRpcPacketBytes(UINT32 Sc, const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS]);
int UkeFastRpcValidateOutbufs(
    UINT32 Sc,
    const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS],
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    UINT32 OutDataCap
);
int UkeFastRpcReserve(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                      UINT32 Bytes, UINT32 Seq, UINT32 PdType);
int UkeFastRpcReserveEx(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                        UINT32 Bytes, UINT32 Seq, UINT32 PdType,
                        UINT32 Epoch, UINT32 ClientHandleId,
                        UINT32 MaxClientSlots, UINT32 MaxClientBytes,
                        UKE_FASTRPC_ALLOC_STATS *Stats);
int UkeFastRpcDeliver(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT], const UKE_FASTRPC_SMQ_RSP *Rsp);
int UkeFastRpcDeliverEx(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                        const UKE_FASTRPC_SMQ_RSP *Rsp,
                        UINT32 CurrentEpoch,
                        UKE_FASTRPC_ALLOC_STATS *Stats,
                        int *OutWasAbandoned);
void UkeFastRpcRelease(UKE_FASTRPC_SLOT *Slot, int Submitted);
int UkeFastRpcRouteMatches(UINT32 Smr, UINT32 S2cr, UINT32 ExpectedSmr, UINT32 Bank);
/* Only after a successful RMID_INIT_RELEASE reply for this open and PD. */
void UkeFastRpcRetireClient(UKE_FASTRPC_SLOT Slots[UKE_FASTRPC_SLOT_COUNT],
                            UINT32 Client, UINT32 Pd, UINT32 Epoch);
void UkeFastRpcReleaseEx(UKE_FASTRPC_SLOT *Slot, int Submitted, UINT64 NowMs);

int UkeFastRpcPackInvoke(
    UINT8 *DmaVa,
    UINT64 DmaBaseIova,
    UINT32 DmaCapacity,
    INT32 WireClientId,
    INT32 Tid,
    UINT64 Ctx,
    UINT32 Handle,
    UINT32 Sc,
    const UINT32 BufLen[UKE_FASTRPC_MAX_BUFS],
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    const UINT8 *InData,
    UINT32 InDataLen,
    UINT8 OutMsgWire[UKE_FASTRPC_SMQ_MSG_BYTES],
    UKE_FASTRPC_PACK_PLAN *OutPlan
);

int UkeFastRpcUnpackOutbufs(
    const UINT8 *DmaVa,
    UINT32 DmaCapacity,
    const UKE_FASTRPC_PACK_PLAN *Plan,
    const UINT32 BufOff[UKE_FASTRPC_MAX_BUFS],
    UINT8 *OutData,
    UINT32 OutDataCap
);

int UkeFastRpcParseRsp(
    const UINT8 *Wire,
    UINT32 WireLen,
    UKE_FASTRPC_SMQ_RSP *OutRsp
);

#ifdef __cplusplus
}
#endif
