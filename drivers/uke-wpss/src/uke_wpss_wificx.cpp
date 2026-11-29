// SPDX-License-Identifier: MIT
/*
 * Xiaomi Pad 7 (SM7675 / xiaomi-uke) QCA6750 Native Windows 11 Wi-Fi Driver
 * WiFiCx 1.2 + NetAdapterCx 2.5 Adapter & WDI Control/Data-Path Implementation
 *
 * Bridges Windows 11 WLAN AutoConfig / WiFiCx / NetAdapterCx directly to the
 * verified uke_wpss PIL + SMMU + QMI + CE + DP (TCL/REO/WBM/HTT) + WMI stack.
 */

#pragma warning(push)
#pragma warning(disable: 4201 4214 4324 4100 4127 4200 4505 4996)
#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>
#include <wificx.h>
#include <net/virtualaddress.h>
#include <net/wifi/exemptionaction.h>
#include <TlvGeneratorParser.hpp>
#pragma warning(pop)

#include "uke_wpss_internal.h"
#include "uke_wpss_wifi_util.h"

#define UKE_WIFI_POOL_TAG               'iWkU'
#define UKE_WIFI_TLV_TAG                'tWkU'
#define UKE_WIFI_MAX_CMD_BUF            65536U
#define UKE_WIFI_TX_MAX_FRAME_BYTES     2048U
#define UKE_WIFI_DEF_LINK_SPEED_KBPS    150000U
#define UKE_WIFI_DEF_LINK_SPEED_BPS     150000000ULL
#define UKE_WIFI_INTERNAL_AP_DEAUTH     0xFFFFU
#define UKE_WIFI_INTERNAL_BOOT          0xFFFEU

/* =========================================================================
 * C++ Kernel Pool Allocators Required by WificxTLVGenParse.lib
 * ========================================================================= */

void * __cdecl operator new(size_t Size, ULONG_PTR AllocationContext) throw()
{
    UNREFERENCED_PARAMETER(AllocationContext);
    SIZE_T allocSize = (Size == 0U) ? 1U : Size;
    return ExAllocatePool2(POOL_FLAG_NON_PAGED, allocSize, UKE_WIFI_TLV_TAG);
}

void * __cdecl operator new[](size_t Size, ULONG_PTR AllocationContext) throw()
{
    UNREFERENCED_PARAMETER(AllocationContext);
    SIZE_T allocSize = (Size == 0U) ? 1U : Size;
    return ExAllocatePool2(POOL_FLAG_NON_PAGED, allocSize, UKE_WIFI_TLV_TAG);
}

void __cdecl operator delete(void *Ptr) throw()
{
    if (Ptr != NULL) {
        ExFreePoolWithTag(Ptr, UKE_WIFI_TLV_TAG);
    }
}

void __cdecl operator delete[](void *Ptr) throw()
{
    if (Ptr != NULL) {
        ExFreePoolWithTag(Ptr, UKE_WIFI_TLV_TAG);
    }
}

/* =========================================================================
 * Driver Context Structures
 * ========================================================================= */

typedef struct _UKE_WIFI_CMD_NODE {
    LIST_ENTRY         Link;
    UINT16             MessageId;
    BOOLEAN            IsTask;
    BOOLEAN            Reserved0;
    WIFIREQUEST        PendingRequest; /* non-NULL only for synchronous properties (SET/GET/ABORT) */
    WDI_MESSAGE_HEADER Header;
    UINT32             PayloadLen;
    UINT8              Payload[1];     /* variable length */
} UKE_WIFI_CMD_NODE;

typedef struct _UKE_WIFI_TX_QUEUE_CTX {
    WDFDEVICE                   Device;
    NETADAPTER                  Adapter;
    const NET_RING_COLLECTION  *Rings;
    NET_EXTENSION               VirtualAddrExt;
    NET_EXTENSION               ExemptionExt;
    BOOLEAN                     HasExemptionExt;
    UINT8                       TxScratch[UKE_WIFI_TX_MAX_FRAME_BYTES];
    UINT8                       EthScratch[UKE_WIFI_TX_MAX_FRAME_BYTES];
} UKE_WIFI_TX_QUEUE_CTX, *PUKE_WIFI_TX_QUEUE_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_WIFI_TX_QUEUE_CTX, UkeWifiGetTxQueueCtx);

typedef struct _UKE_WIFI_RX_QUEUE_CTX {
    WDFDEVICE                   Device;
    NETADAPTER                  Adapter;
    const NET_RING_COLLECTION  *Rings;
    NET_EXTENSION               VirtualAddrExt;
    volatile LONG               NotificationEnabled;
    UINT16                      RxSeqNum;
    UINT8                       RxScratch[UKE_WIFI_RX_MAX_FRAME_BYTES];
} UKE_WIFI_RX_QUEUE_CTX, *PUKE_WIFI_RX_QUEUE_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_WIFI_RX_QUEUE_CTX, UkeWifiGetRxQueueCtx);

typedef struct _UKE_WIFI_ADAPTER_CTX {
    WDFDEVICE      Device;
    NETADAPTER     Adapter;
    NETPACKETQUEUE TxQueue;
    NETPACKETQUEUE RxQueue;
} UKE_WIFI_ADAPTER_CTX, *PUKE_WIFI_ADAPTER_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_WIFI_ADAPTER_CTX, UkeWifiGetAdapterCtx);

typedef struct _UKE_WIFI_DEV_CTX {
    WDFDEVICE           Device;
    NETADAPTER          StaAdapter;
    ULONG               OsWdiVersion;

    /* Command queue serialized onto PASSIVE_LEVEL workitem */
    KSPIN_LOCK          CmdListLock;
    LIST_ENTRY          CmdListHead;
    WDFWORKITEM         CmdWorkItem;

    /* Background DP/WMI poll thread (active between WDI_TASK_OPEN and WDI_TASK_CLOSE/Release) */
    PKTHREAD            PollThreadObj;
    KEVENT              PollStopEvent;
    KEVENT              PollWakeEvent;
    volatile LONG       PollRunning;
    volatile LONG       ControlOpBusy;

    /* Radio / Port / STA connection state */
    BOOLEAN             StackOpened;
    BOOLEAN             PortCreated;
    WDI_PORT_ID         StaPortId;
    BOOLEAN             SoftwareRadioOn;
    BOOLEAN             HardwareRadioOn;
    UINT8               PermanentMac[6];

    /* Connection & crypto state (read by TX queue at DISPATCH_LEVEL via interlocked/spinlock) */
    KSPIN_LOCK          StateLock;
    BOOLEAN             Connected;
    UINT8               ConnectedBssid[6];
    UINT32              ConnectedFreqMhz;
    UINT32              ConnectedChannel;
    UINT32              ConnectedBandId;
    INT32               ConnectedRssi;
    WDI_AUTH_ALGORITHM  ConnectedAuthAlgo;
    WDI_CIPHER_ALGORITHM ConnectedUnicastCipher;
    WDI_CIPHER_ALGORITHM ConnectedMulticastCipher;
    UINT8               PtkInstalled;
    UINT8               GtkInstalled;
    UINT8               InstalledHwEncType;

    /* BSS cache (NonPagedPool, protected by BssLock) */
    KSPIN_LOCK          BssLock;
    UKE_WIFI_BSS_CACHE *BssCache;

    /* RX Ethernet II staging ring (NonPagedPool, protected by RxRingLock) */
    KSPIN_LOCK          RxRingLock;
    UKE_WIFI_RX_RING   *RxRing;

    /* Telemetry counters */
    volatile LONG       TxFramesOk;
    volatile LONG       TxFramesDrop;
    volatile LONG       RxFramesQueued;
    volatile LONG       RxFramesDelivered;
    volatile LONG       CmdCount;
    volatile LONG       ScanCount;
    volatile LONG       ConnCount;
    volatile LONG       KeyCount;
    volatile LONG       QueueFlags;
    volatile LONG       WdogDumped;
    volatile LONG       DisconnectCount;
    UINT16              CmdHist[16];
    ULONG               CmdHistCount;
} UKE_WIFI_DEV_CTX, *PUKE_WIFI_DEV_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_WIFI_DEV_CTX, UkeWifiGetDevCtx);

/* =========================================================================
 * Forward Declarations
 * ========================================================================= */

static EVT_WIFI_DEVICE_SEND_COMMAND UkeWifiEvtSendCommand;
static EVT_WIFI_DEVICE_CREATE_ADAPTER UkeWifiEvtCreateAdapter;
static EVT_WDF_WORKITEM UkeWifiEvtCmdWorkItem;
static EVT_NET_ADAPTER_CREATE_TXQUEUE UkeWifiEvtCreateTxQueue;
static EVT_NET_ADAPTER_CREATE_RXQUEUE UkeWifiEvtCreateRxQueue;
static EVT_PACKET_QUEUE_ADVANCE UkeWifiEvtTxQueueAdvance;
static EVT_PACKET_QUEUE_CANCEL UkeWifiEvtTxQueueCancel;
static EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED UkeWifiEvtTxQueueSetNotificationEnabled;
static EVT_PACKET_QUEUE_ADVANCE UkeWifiEvtRxQueueAdvance;
static EVT_PACKET_QUEUE_CANCEL UkeWifiEvtRxQueueCancel;
static EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED UkeWifiEvtRxQueueSetNotificationEnabled;
static KSTART_ROUTINE UkeWifiPollThreadMain;

/* =========================================================================
 * Indication Helpers (TLV Generation + WifiDeviceReceiveIndication)
 * ========================================================================= */

static VOID UkeWifiInitTlvCtx(_In_ const UKE_WIFI_DEV_CTX *DevCtx, _Out_ TLV_CONTEXT *OutCtx)
{
    OutCtx->AllocationContext = (ULONG_PTR)UKE_WIFI_TLV_TAG;
    OutCtx->PeerVersion = (DevCtx != NULL && DevCtx->OsWdiVersion != 0U)
        ? DevCtx->OsWdiVersion
        : WDI_VERSION_LATEST;
}

static VOID UkeWifiSendRawIndication(
    _In_ WDFDEVICE Device,
    _In_ UINT16 IndicationId,
    _In_ WDI_PORT_ID PortId,
    _In_ UINT32 TransactionId,
    _In_ NDIS_STATUS WdiStatus,
    _In_reads_bytes_(TotalBufLen) UINT8 *GeneratedBufWithReservedHdr,
    _In_ ULONG TotalBufLen
)
{
    WDFMEMORY mem = NULL;
    PVOID memBuf = NULL;
    WDI_MESSAGE_HEADER *hdr;
    NTSTATUS ntStatus;

    if (GeneratedBufWithReservedHdr == NULL || TotalBufLen < sizeof(WDI_MESSAGE_HEADER)) {
        return;
    }

    hdr = (WDI_MESSAGE_HEADER *)GeneratedBufWithReservedHdr;
    RtlZeroMemory(hdr, sizeof(*hdr));
    hdr->PortId        = PortId;
    hdr->Reserved      = 0U;
    hdr->Status        = WdiStatus;
    hdr->TransactionId = TransactionId;
    hdr->IhvSpecificId = 0U;

    ntStatus = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPoolNx, UKE_WIFI_POOL_TAG, TotalBufLen, &mem, &memBuf);
    if (!NT_SUCCESS(ntStatus) || mem == NULL || memBuf == NULL) {
        return;
    }

    RtlCopyMemory(memBuf, GeneratedBufWithReservedHdr, TotalBufLen);
    WifiDeviceReceiveIndication(Device, IndicationId, mem);
    WdfObjectDelete(mem);
}

static VOID UkeWifiSendEmptyTaskComplete(
    _In_ WDFDEVICE Device,
    _In_ UINT16 IndicationId,
    _In_ WDI_PORT_ID PortId,
    _In_ UINT32 TransactionId,
    _In_ NDIS_STATUS WdiStatus
)
{
    UINT8 buf[sizeof(WDI_MESSAGE_HEADER)];
    RtlZeroMemory(buf, sizeof(buf));
    UkeWifiSendRawIndication(
        Device,
        IndicationId,
        PortId,
        TransactionId,
        WdiStatus,
        buf,
        (ULONG)sizeof(buf)
    );
}

static VOID UkeWifiIndicateRadioStatus(_In_ PUKE_WIFI_DEV_CTX DevCtx)
{
    TLV_CONTEXT tlvCtx;
    WDI_INDICATION_RADIO_STATUS_PARAMETERS params;
    ULONG bufLen = 0U;
    UINT8 *buf = NULL;
    NDIS_STATUS ndisStatus;

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    params.RadioState.HardwareState = DevCtx->HardwareRadioOn;
    params.RadioState.SoftwareState = DevCtx->SoftwareRadioOn;

    ndisStatus = GenerateWdiIndicationRadioStatusFromIhv(
        &params,
        (ULONG)sizeof(WDI_MESSAGE_HEADER),
        &tlvCtx,
        &bufLen,
        &buf
    );
    if (ndisStatus == NDIS_STATUS_SUCCESS && buf != NULL) {
        UkeWifiSendRawIndication(
            DevCtx->Device,
            WDI_INDICATION_RADIO_STATUS,
            WDI_PORT_ID_ADAPTER,
            0U,
            NDIS_STATUS_SUCCESS,
            buf,
            bufLen
        );
        FreeGenerated(buf);
    }
}

static VOID UkeWifiUpdateAdapterLinkState(
    _In_ PUKE_WIFI_DEV_CTX DevCtx,
    _In_ BOOLEAN Connected,
    _In_ ULONG64 LinkSpeedBps
)
{
    NET_ADAPTER_LINK_STATE linkState;

    if (DevCtx->StaAdapter == NULL) {
        return;
    }
    if (Connected) {
        NET_ADAPTER_LINK_STATE_INIT(
            &linkState,
            LinkSpeedBps,
            MediaConnectStateConnected,
            MediaDuplexStateFull,
            NetAdapterPauseFunctionTypeUnsupported,
            NetAdapterAutoNegotiationFlagNone
        );
    } else {
        NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&linkState);
    }
    NetAdapterSetLinkState(DevCtx->StaAdapter, &linkState);
}

static VOID UkeWifiIndicateBssCache(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ WDI_PORT_ID PortId)
{
    UKE_WIFI_BSS_ENTRY *snap = NULL;
    UINT32 count = 0U;
    KIRQL oldIrql;
    TLV_CONTEXT tlvCtx;
    UINT32 i;

    if (DevCtx->BssCache == NULL) {
        return;
    }

    snap = (UKE_WIFI_BSS_ENTRY *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(UKE_WIFI_BSS_ENTRY) * UKE_WIFI_BSS_MAX_ENTRIES,
        UKE_WIFI_POOL_TAG
    );
    if (snap == NULL) {
        return;
    }

    KeAcquireSpinLock(&DevCtx->BssLock, &oldIrql);
    for (i = 0U; i < DevCtx->BssCache->Count && i < UKE_WIFI_BSS_MAX_ENTRIES; ++i) {
        if (DevCtx->BssCache->Entries[i].Valid != 0U &&
            (DevCtx->BssCache->Entries[i].BeaconBodyLen > 0U || DevCtx->BssCache->Entries[i].ProbeRespBodyLen > 0U)) {
            snap[count++] = DevCtx->BssCache->Entries[i];
        }
    }
    KeReleaseSpinLock(&DevCtx->BssLock, oldIrql);

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);

    LARGE_INTEGER hostSysTime;
    KeQuerySystemTimePrecise(&hostSysTime);
    ULONG indicatedTotal = 0U;
    ULONG indicatedBatches = 0U;
    NDIS_STATUS lastGenStatus = NDIS_STATUS_SUCCESS;

    /* Indicate in batches of up to 8 BSS entries to stay well under TLV size limits */
    for (i = 0U; i < count; ) {
        UINT32 batch = count - i;
        UINT32 j;
        WDI_INDICATION_BSS_ENTRY_LIST_PARAMETERS params;
        ULONG bufLen = 0U;
        UINT8 *buf = NULL;
        NDIS_STATUS ndisStatus;

        if (batch > 8U) {
            batch = 8U;
        }

        ndisStatus = params.DeviceDescriptor.AllocateElements(batch, tlvCtx.AllocationContext);
        if (ndisStatus != NDIS_STATUS_SUCCESS) {
            lastGenStatus = ndisStatus;
            break;
        }
        params.Optional.DeviceDescriptor_IsPresent = TRUE;

        for (j = 0U; j < batch; ++j) {
            const UKE_WIFI_BSS_ENTRY *e = &snap[i + j];
            WDI_BSS_ENTRY_CONTAINER *dst = &params.DeviceDescriptor.pElements[j];

            RtlCopyMemory(dst->BSSID.Address, e->Bssid, 6U);
            dst->SignalInfo.RSSI        = e->RssiDbm;
            dst->SignalInfo.LinkQuality = e->LinkQuality;
            dst->ChannelInfo.ChannelNumber = e->Channel;
            dst->ChannelInfo.BandId        = (WDI_BAND_ID)e->BandId;
            dst->EntryAgeInfo.HostTimeStamp = (UINT64)hostSysTime.QuadPart;
            dst->Optional.EntryAgeInfo_IsPresent = TRUE;

            if (e->BeaconBodyLen > 0U) {
                if (dst->BeaconFrame.AllocateElements(e->BeaconBodyLen, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                    RtlCopyMemory(dst->BeaconFrame.pElements, e->BeaconBody, e->BeaconBodyLen);
                    dst->Optional.BeaconFrame_IsPresent = TRUE;
                }
            }
            if (e->ProbeRespBodyLen > 0U) {
                if (dst->ProbeResponseFrame.AllocateElements(e->ProbeRespBodyLen, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                    RtlCopyMemory(dst->ProbeResponseFrame.pElements, e->ProbeRespBody, e->ProbeRespBodyLen);
                    dst->Optional.ProbeResponseFrame_IsPresent = TRUE;
                }
            }
        }

        ndisStatus = GenerateWdiIndicationBssEntryListFromIhv(
            &params,
            (ULONG)sizeof(WDI_MESSAGE_HEADER),
            &tlvCtx,
            &bufLen,
            &buf
        );
        lastGenStatus = ndisStatus;
        if (ndisStatus == NDIS_STATUS_SUCCESS && buf != NULL) {
            UkeWifiSendRawIndication(
                DevCtx->Device,
                WDI_INDICATION_BSS_ENTRY_LIST,
                PortId,
                0U,
                NDIS_STATUS_SUCCESS,
                buf,
                bufLen
            );
            FreeGenerated(buf);
            indicatedTotal += batch;
            indicatedBatches++;
        }

        i += batch;
    }

    UkeWpssWifiWriteDiag(L"WifiLastBssIndicated", indicatedTotal);
    UkeWpssWifiWriteDiag(L"WifiBssBatches", indicatedBatches);
    UkeWpssWifiWriteDiag(L"WifiBssGenStatus", (ULONG)lastGenStatus);
    UkeWpssWifiWriteDiag(L"WifiBssPortId", (ULONG)PortId);
    ExFreePoolWithTag(snap, UKE_WIFI_POOL_TAG);
}

/* =========================================================================
 * Callbacks From uke_wpss.c (WMI Mgmt RX & DP REO RX / WBM TX Comp)
 * ========================================================================= */

static void UkeWifiOnMgmtRxFromHw(
    void *CbCtx,
    UINT16 FrameCtrl,
    UINT32 FreqMhz,
    INT32 RssiDbm,
    const UINT8 *FrameBuf,
    UINT32 FrameLen
)
{
    PUKE_WIFI_DEV_CTX devCtx = (PUKE_WIFI_DEV_CTX)CbCtx;
    UINT8 ftype;
    UINT8 subtype;

    if (devCtx == NULL || FrameBuf == NULL || FrameLen < UKE_WIFI_MGMT_HDR_LEN) {
        return;
    }

    ftype   = (UINT8)((FrameCtrl >> 2U) & 0x03U);
    subtype = (UINT8)((FrameCtrl >> 4U) & 0x0FU);
    if (ftype != 0U) {
        return;
    }

    /* Beacon (8) or Probe Response (5) -> update BSS cache */
    if ((subtype == 8U || subtype == 5U) && devCtx->BssCache != NULL) {
        KIRQL oldIrql;
        UINT64 nowUs = UkeWpssWifiGetTimeUs(devCtx->Device);
        KeAcquireSpinLock(&devCtx->BssLock, &oldIrql);
        (VOID)UkeWifiBssCacheUpsertFromMgmtRx(
            devCtx->BssCache,
            FrameBuf,
            FrameLen,
            FreqMhz,
            RssiDbm,
            nowUs
        );
        KeReleaseSpinLock(&devCtx->BssLock, oldIrql);
        return;
    }

    /* Unsolicited AP Deauth (12) or Disassoc (10) addressed to OUR STA (or broadcast) -> notify OS */
    if ((subtype == 12U || subtype == 10U) &&
        FrameLen >= 26U &&
        InterlockedCompareExchange(&devCtx->ControlOpBusy, 0L, 0L) == 0L) {
        static const UINT8 kBcastMac[6] = { 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU };
        BOOLEAN match = FALSE;
        KIRQL oldIrql;

        KeAcquireSpinLock(&devCtx->StateLock, &oldIrql);
        if (devCtx->Connected &&
            RtlEqualMemory(FrameBuf + 16U, devCtx->ConnectedBssid, 6U) &&
            (RtlEqualMemory(FrameBuf + 4U, devCtx->PermanentMac, 6U) ||
             RtlEqualMemory(FrameBuf + 4U, kBcastMac, 6U))) {
            match = TRUE;
        }
        KeReleaseSpinLock(&devCtx->StateLock, oldIrql);

        if (match && devCtx->CmdWorkItem != NULL) {
            SIZE_T nodeBytes = FIELD_OFFSET(UKE_WIFI_CMD_NODE, Payload) + 2U;
            UKE_WIFI_CMD_NODE *node = (UKE_WIFI_CMD_NODE *)ExAllocatePool2(
                POOL_FLAG_NON_PAGED,
                nodeBytes,
                UKE_WIFI_POOL_TAG
            );
            if (node != NULL) {
                RtlZeroMemory(node, nodeBytes);
                node->MessageId     = UKE_WIFI_INTERNAL_AP_DEAUTH;
                node->IsTask        = TRUE;
                node->Header.PortId = devCtx->StaPortId;
                node->PayloadLen    = 2U;
                node->Payload[0]    = FrameBuf[24];
                node->Payload[1]    = FrameBuf[25];

                KeAcquireSpinLock(&devCtx->CmdListLock, &oldIrql);
                InsertTailList(&devCtx->CmdListHead, &node->Link);
                KeReleaseSpinLock(&devCtx->CmdListLock, oldIrql);
                WdfWorkItemEnqueue(devCtx->CmdWorkItem);
            }
        }
    }
}

static void UkeWifiOnRxEthFromHw(
    void *CbCtx,
    const UINT8 *EthFrame,
    UINT32 FrameLen,
    const UKE_DP_RX_META *Meta
)
{
    PUKE_WIFI_DEV_CTX devCtx = (PUKE_WIFI_DEV_CTX)CbCtx;
    KIRQL oldIrql;
    int pushed;
    NETPACKETQUEUE rxQueue = NULL;

    UNREFERENCED_PARAMETER(Meta);

    if (devCtx == NULL || devCtx->RxRing == NULL || EthFrame == NULL || FrameLen < 14U) {
        return;
    }

    KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
    pushed = UkeWifiRxRingPush(devCtx->RxRing, EthFrame, FrameLen);
    if (pushed != 0 && devCtx->StaAdapter != NULL) {
        PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx(devCtx->StaAdapter);
        if (adapCtx != NULL && adapCtx->RxQueue != NULL) {
            PUKE_WIFI_RX_QUEUE_CTX rqCtx = UkeWifiGetRxQueueCtx(adapCtx->RxQueue);
            if (rqCtx != NULL && InterlockedCompareExchange(&rqCtx->NotificationEnabled, 0L, 0L) != 0L) {
                rxQueue = adapCtx->RxQueue;
                WdfObjectReferenceWithTag(rxQueue, (PVOID)UKE_WIFI_POOL_TAG);
            }
        }
    }
    KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);

    if (pushed != 0) {
        InterlockedIncrement(&devCtx->RxFramesQueued);
        if (rxQueue != NULL) {
            NetRxQueueNotifyMoreReceivedPacketsAvailable(rxQueue);
            WdfObjectDereferenceWithTag(rxQueue, (PVOID)UKE_WIFI_POOL_TAG);
        }
    }
}

static void UkeWifiOnTxCompFromHw(
    void *CbCtx,
    UINT32 SwCookie,
    UINT32 ReleaseStatus
)
{
    UNREFERENCED_PARAMETER(CbCtx);
    UNREFERENCED_PARAMETER(SwCookie);
    UNREFERENCED_PARAMETER(ReleaseStatus);
}

/* =========================================================================
 * Background DP/WMI Poll Thread (Active When Opened)
 * ========================================================================= */

static VOID UkeWifiDumpDiag(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ PCSTR Tag, _In_ ULONG P1, _In_ ULONG P2)
{
    UINT16 histCopy[16];
    ULONG histCnt = 0U;
    KIRQL oldIrql;

    if (DevCtx == NULL || DevCtx->Device == NULL) {
        return;
    }
    KeAcquireSpinLock(&DevCtx->CmdListLock, &oldIrql);
    histCnt = DevCtx->CmdHistCount;
    if (histCnt > 16U) {
        histCnt = 16U;
    }
    if (histCnt > 0U) {
        RtlCopyMemory(histCopy, DevCtx->CmdHist, histCnt * sizeof(UINT16));
    }
    KeReleaseSpinLock(&DevCtx->CmdListLock, oldIrql);

    UkeWpssWifiDumpDiagLog(
        DevCtx->Device,
        Tag,
        P1,
        P2,
        (ULONG)InterlockedCompareExchange(&DevCtx->TxFramesOk, 0L, 0L),
        (ULONG)InterlockedCompareExchange(&DevCtx->TxFramesDrop, 0L, 0L),
        (ULONG)InterlockedCompareExchange(&DevCtx->RxFramesQueued, 0L, 0L),
        (ULONG)InterlockedCompareExchange(&DevCtx->RxFramesDelivered, 0L, 0L),
        (ULONG)InterlockedCompareExchange(&DevCtx->QueueFlags, 0L, 0L),
        histCopy,
        histCnt
    );
}

static VOID UkeWifiPollThreadMain(_In_ PVOID StartContext)
{
    PUKE_WIFI_DEV_CTX devCtx = (PUKE_WIFI_DEV_CTX)StartContext;
    PVOID waitObjs[3];
    PEX_TIMER activeTimer = ExAllocateTimer(NULL, NULL, EX_TIMER_HIGH_RESOLUTION);

    waitObjs[0] = &devCtx->PollStopEvent;
    waitObjs[1] = &devCtx->PollWakeEvent;
    waitObjs[2] = activeTimer;

    while (InterlockedCompareExchange(&devCtx->PollRunning, 0L, 0L) != 0L) {
        BOOLEAN isConnected;
        KIRQL oldIrql;
        UINT32 work = 0U;

        KeAcquireSpinLock(&devCtx->StateLock, &oldIrql);
        isConnected = devCtx->Connected;
        KeReleaseSpinLock(&devCtx->StateLock, oldIrql);

        if (InterlockedCompareExchange(&devCtx->ControlOpBusy, 0L, 0L) == 0L &&
            UkeWpssWifiIsStackReady(devCtx->Device)) {
            if (UkeWpssWifiIsWdogFired(devCtx->Device)) {
                if (InterlockedCompareExchange(&devCtx->WdogDumped, 1L, 0L) == 0L) {
                    UkeWifiDumpDiag(devCtx, "WDOG_POLL", isConnected ? 1U : 0U, (ULONG)InterlockedCompareExchange(&devCtx->ConnCount, 0L, 0L));
                }
            } else {
                work = UkeWpssWifiPollOnce(devCtx->Device);
            }
        }

        /* A dispatcher timeout can round to a full system tick and throttle
         * a bounded RX drain. Use a high-resolution one-shot after work only. */
        LARGE_INTEGER timeout;
        timeout.QuadPart = work > 0U ? -2000LL : (isConnected ? -15000LL : -100000LL);
        ULONG waitCount = 2U;
        PLARGE_INTEGER waitTimeout = &timeout;
        if (work > 0U && activeTimer != NULL) {
            (VOID)ExSetTimer(activeTimer, timeout.QuadPart, 0LL, NULL);
            waitCount = 3U;
            waitTimeout = NULL;
        }

        NTSTATUS waitStatus = KeWaitForMultipleObjects(
            waitCount,
            waitObjs,
            WaitAny,
            Executive,
            KernelMode,
            FALSE,
            waitTimeout,
            NULL
        );
        if (waitStatus == STATUS_WAIT_0) {
            break;
        }
    }

    if (activeTimer != NULL) {
        (VOID)ExDeleteTimer(activeTimer, TRUE, TRUE, NULL);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID UkeWifiStartPollThread(_In_ PUKE_WIFI_DEV_CTX DevCtx)
{
    HANDLE threadHandle = NULL;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS status;

    if (InterlockedCompareExchange(&DevCtx->PollRunning, 1L, 0L) != 0L) {
        return;
    }

    KeClearEvent(&DevCtx->PollStopEvent);
    KeClearEvent(&DevCtx->PollWakeEvent);
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);

    status = PsCreateSystemThread(
        &threadHandle,
        THREAD_ALL_ACCESS,
        &oa,
        NULL,
        NULL,
        UkeWifiPollThreadMain,
        DevCtx
    );
    if (!NT_SUCCESS(status)) {
        InterlockedExchange(&DevCtx->PollRunning, 0L);
        return;
    }

    status = ObReferenceObjectByHandle(
        threadHandle,
        THREAD_ALL_ACCESS,
        *PsThreadType,
        KernelMode,
        (PVOID *)&DevCtx->PollThreadObj,
        NULL
    );
    ZwClose(threadHandle);
    if (!NT_SUCCESS(status)) {
        DevCtx->PollThreadObj = NULL;
    }
}

static VOID UkeWifiStopPollThread(_In_ PUKE_WIFI_DEV_CTX DevCtx)
{
    PKTHREAD threadObj;

    InterlockedExchange(&DevCtx->PollRunning, 0L);
    KeSetEvent(&DevCtx->PollStopEvent, IO_NO_INCREMENT, FALSE);

    threadObj = DevCtx->PollThreadObj;
    DevCtx->PollThreadObj = NULL;
    if (threadObj != NULL) {
        (VOID)KeWaitForSingleObject(threadObj, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(threadObj);
    }
}

/* =========================================================================
 * WDI Task & Property Execution (PASSIVE_LEVEL WorkItem)
 * ========================================================================= */

static BOOLEAN UkeWifiEnsureStackBooted(_In_ PUKE_WIFI_DEV_CTX DevCtx)
{
    NTSTATUS status;

    if (UkeWpssWifiIsStackReady(DevCtx->Device)) {
        DevCtx->StackOpened = TRUE;
        return TRUE;
    }

    InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
    status = UkeWpssWifiBootStack(DevCtx->Device);
    InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

    if (NT_SUCCESS(status)) {
        ULONG macLo;
        ULONG macHi;
        DevCtx->StackOpened = TRUE;
        UkeWpssWifiGetPermanentMac(DevCtx->Device, DevCtx->PermanentMac);
        macLo = ((ULONG)DevCtx->PermanentMac[0]) |
                ((ULONG)DevCtx->PermanentMac[1] << 8U) |
                ((ULONG)DevCtx->PermanentMac[2] << 16U) |
                ((ULONG)DevCtx->PermanentMac[3] << 24U);
        macHi = ((ULONG)DevCtx->PermanentMac[4]) |
                ((ULONG)DevCtx->PermanentMac[5] << 8U);
        UkeWpssWifiWriteDiag(L"WifiWmiMacLo", macLo);
        UkeWpssWifiWriteDiag(L"WifiWmiMacHi", macHi);
        if (DevCtx->StaAdapter != NULL) {
            NET_ADAPTER_LINK_LAYER_ADDRESS macAddr;
            NET_ADAPTER_LINK_LAYER_ADDRESS_INIT(&macAddr, 6U, DevCtx->PermanentMac);
            NetAdapterSetCurrentLinkLayerAddress(DevCtx->StaAdapter, &macAddr);
        }
        UkeWifiStartPollThread(DevCtx);
        UkeWifiIndicateRadioStatus(DevCtx);
        UkeWifiDumpDiag(DevCtx, "BOOT_OK", macLo, macHi);
        return TRUE;
    }

    DevCtx->StackOpened = FALSE;
    return FALSE;
}

static VOID UkeWifiHandleTaskOpen(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    NDIS_STATUS wdiStatus = UkeWifiEnsureStackBooted(DevCtx) ? NDIS_STATUS_SUCCESS : NDIS_STATUS_FAILURE;

    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_OPEN_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        wdiStatus
    );
}

static VOID UkeWifiHandleTaskClose(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    KIRQL oldIrql;

    UkeWifiStopPollThread(DevCtx);

    KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
    DevCtx->Connected = FALSE;
    DevCtx->PtkInstalled = 0U;
    DevCtx->GtkInstalled = 0U;
    DevCtx->InstalledHwEncType = UKE_DP_TX_ENC_NO_CIPHER;
    KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);

    UkeWifiUpdateAdapterLinkState(DevCtx, FALSE, 0ULL);

    InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
    UkeWpssWifiShutdownStack(DevCtx->Device);
    InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

    DevCtx->StackOpened = FALSE;
    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_CLOSE_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        NDIS_STATUS_SUCCESS
    );
}

static VOID UkeWifiHandleTaskCreatePort(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    TLV_CONTEXT tlvCtx;
    WDI_TASK_CREATE_PORT_PARAMETERS reqParams;
    WDI_INDICATION_CREATE_PORT_COMPLETE_PARAMETERS respParams;
    ULONG bufLen = 0U;
    UINT8 *buf = NULL;
    NDIS_STATUS ndisStatus;

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    if (Node->PayloadLen > 0U) {
        (VOID)ParseWdiTaskCreatePortToIhv(Node->PayloadLen, Node->Payload, &tlvCtx, &reqParams);
    }

    (VOID)UkeWifiEnsureStackBooted(DevCtx);
    UkeWpssWifiGetPermanentMac(DevCtx->Device, DevCtx->PermanentMac);
    DevCtx->PortCreated = TRUE;
    DevCtx->StaPortId   = 0U;

    RtlCopyMemory(respParams.PortAttributes.MacAddress.Address, DevCtx->PermanentMac, 6U);
    respParams.PortAttributes.PortNumber = DevCtx->StaPortId;

    ndisStatus = GenerateWdiIndicationCreatePortCompleteFromIhv(
        &respParams,
        (ULONG)sizeof(WDI_MESSAGE_HEADER),
        &tlvCtx,
        &bufLen,
        &buf
    );
    if (ndisStatus == NDIS_STATUS_SUCCESS && buf != NULL) {
        UkeWifiSendRawIndication(
            DevCtx->Device,
            WDI_INDICATION_CREATE_PORT_COMPLETE,
            Node->Header.PortId,
            Node->Header.TransactionId,
            NDIS_STATUS_SUCCESS,
            buf,
            bufLen
        );
        FreeGenerated(buf);
    } else {
        UkeWifiSendEmptyTaskComplete(
            DevCtx->Device,
            WDI_INDICATION_CREATE_PORT_COMPLETE,
            Node->Header.PortId,
            Node->Header.TransactionId,
            NDIS_STATUS_FAILURE
        );
    }
}

static VOID UkeWifiHandleTaskDeletePort(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    DevCtx->PortCreated = FALSE;
    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_DELETE_PORT_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        NDIS_STATUS_SUCCESS
    );
}

static VOID UkeWifiDisconnectIfConnected(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ UINT16 ReasonCode)
{
    BOOLEAN wasConnected;
    UINT8 bssid[6];
    KIRQL oldIrql;

    KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
    wasConnected = DevCtx->Connected;
    RtlCopyMemory(bssid, DevCtx->ConnectedBssid, 6U);
    DevCtx->Connected = FALSE;
    DevCtx->PtkInstalled = 0U;
    DevCtx->GtkInstalled = 0U;
    DevCtx->InstalledHwEncType = UKE_DP_TX_ENC_NO_CIPHER;
    KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);

    if (wasConnected) {
        ULONG discNum = (ULONG)InterlockedIncrement(&DevCtx->DisconnectCount);
        UINT32 discRc = UKE_WMI_OK;
        UkeWifiDumpDiag(DevCtx, "DISC_PRE", discNum, (ULONG)ReasonCode);
        UkeWifiUpdateAdapterLinkState(DevCtx, FALSE, 0ULL);
        InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
        UkeWpssWifiLock(DevCtx->Device);
        {
            UKE_WMI_CTX *wmi = UkeWpssWifiGetWmiCtx(DevCtx->Device);
            if (wmi != NULL && wmi->WmiReadyReceived != 0U) {
                discRc = UkeWmiDisconnectSta(wmi, 0U, bssid, ReasonCode);
            }
        }
        UkeWpssWifiUnlock(DevCtx->Device);
        InterlockedExchange(&DevCtx->ControlOpBusy, 0L);
        UkeWifiDumpDiag(DevCtx, "DISC_POST", discNum, discRc);
    }
}

static VOID UkeWifiHandleTaskDot11Reset(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    KIRQL oldIrql;

    UkeWifiDisconnectIfConnected(DevCtx, 3U); /* DEAUTH_LEAVING */

    if (DevCtx->RxRing != NULL) {
        KeAcquireSpinLock(&DevCtx->RxRingLock, &oldIrql);
        UkeWifiRxRingReset(DevCtx->RxRing);
        KeReleaseSpinLock(&DevCtx->RxRingLock, oldIrql);
    }

    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_DOT11_RESET_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        NDIS_STATUS_SUCCESS
    );
}

static VOID UkeWifiHandleTaskSetRadioState(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    TLV_CONTEXT tlvCtx;
    WDI_SET_RADIO_STATE_PARAMETERS reqParams;

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    if (Node->PayloadLen > 0U &&
        ParseWdiTaskSetRadioStateToIhv(Node->PayloadLen, Node->Payload, &tlvCtx, &reqParams) == NDIS_STATUS_SUCCESS) {
        DevCtx->SoftwareRadioOn = (reqParams.SoftwareRadioState != 0U) ? TRUE : FALSE;
        if (!DevCtx->SoftwareRadioOn) {
            UkeWifiDisconnectIfConnected(DevCtx, 3U);
        }
    }

    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_SET_RADIO_STATE_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        NDIS_STATUS_SUCCESS
    );
    UkeWifiIndicateRadioStatus(DevCtx);
}

static VOID UkeWifiHandleTaskScan(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    NDIS_STATUS wdiStatus = NDIS_STATUS_SUCCESS;
    UINT32 wmiErr = UKE_WMI_OK;
    LONG scanNum = InterlockedIncrement(&DevCtx->ScanCount);

    UkeWpssWifiWriteDiag(L"WifiScanCount", (ULONG)scanNum);

    if (!DevCtx->SoftwareRadioOn || !UkeWifiEnsureStackBooted(DevCtx)) {
        UkeWpssWifiWriteDiag(L"WifiLastScanErr", 0xE002U);
        wdiStatus = NDIS_STATUS_MEDIA_DISCONNECTED;
        goto complete;
    }

    InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
    UkeWpssWifiLock(DevCtx->Device);
    {
        UKE_WMI_CTX *wmi = UkeWpssWifiGetWmiCtx(DevCtx->Device);
        if (wmi != NULL && wmi->WmiReadyReceived != 0U) {
            wmiErr = UkeWmiRunScan(wmi, NULL, 0U, 0U, UKE_WMI_DEFAULT_SCAN_TIMEOUT_MS);
        } else {
            wmiErr = UKE_WMI_ERR_NOT_READY;
        }
    }
    UkeWpssWifiUnlock(DevCtx->Device);
    InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

    UkeWpssWifiWriteDiag(L"WifiLastScanErr", wmiErr);
    if (wmiErr == UKE_WMI_OK || wmiErr == UKE_WMI_ERR_SCAN_TIMEOUT) {
        /* Even if scan hit timeout with partial APs discovered, report all cached BSS entries */
        UkeWifiIndicateBssCache(DevCtx, Node->Header.PortId);
        wdiStatus = NDIS_STATUS_SUCCESS;
    } else {
        wdiStatus = NDIS_STATUS_FAILURE;
    }

complete:
    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_SCAN_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        wdiStatus
    );
}

static VOID UkeWifiHandleTaskConnect(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    TLV_CONTEXT tlvCtx;
    WDI_TASK_CONNECT_PARAMETERS reqParams;
    NDIS_STATUS parseStatus;
    const UINT8 *targetSsid = NULL;
    UINT32 targetSsidLen = 0U;
    UINT8 allowedBssids[8][6];
    UINT32 allowedCount = 0U;
    UKE_WIFI_BSS_ENTRY *targetBss = (UKE_WIFI_BSS_ENTRY *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(UKE_WIFI_BSS_ENTRY),
        UKE_WIFI_POOL_TAG
    );
    BOOLEAN foundBss = FALSE;
    KIRQL oldIrql;
    WDI_AUTH_ALGORITHM selAuth = WDI_AUTH_ALGO_80211_OPEN;
    WDI_CIPHER_ALGORITHM selUnicast = WDI_CIPHER_ALGO_NONE;
    WDI_CIPHER_ALGORITHM selMulticast = WDI_CIPHER_ALGO_NONE;
    BOOLEAN isRsn = FALSE;
    BOOLEAN mfpEnabled = FALSE;
    UKE_WMI_STA_CONNECT_PARAMS *connParams = NULL;
    UKE_WMI_STA_CONNECT_RESULT *connRes = NULL;
    UINT32 wmiErr = UKE_WMI_ERR_NOT_READY;
    WDI_ASSOC_STATUS assocStatus = WDI_ASSOC_STATUS_FAILURE;
    NDIS_STATUS connectCompleteStatus = NDIS_STATUS_FAILURE;
    UINT32 i;

    if (targetBss == NULL) {
        connectCompleteStatus = NDIS_STATUS_RESOURCES;
        goto indicate_complete;
    }

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    parseStatus = ParseWdiTaskConnectToIhv(Node->PayloadLen, Node->Payload, &tlvCtx, &reqParams);
    if (parseStatus != NDIS_STATUS_SUCCESS) {
        goto cleanup;
    }

    if (reqParams.ConnectParameters.SSIDList.ElementCount > 0U &&
        reqParams.ConnectParameters.SSIDList.pElements != NULL) {
        targetSsid    = reqParams.ConnectParameters.SSIDList.pElements[0].pElements;
        targetSsidLen = reqParams.ConnectParameters.SSIDList.pElements[0].ElementCount;
        if (targetSsidLen > 32U) {
            targetSsidLen = 32U;
        }
    }

    if (reqParams.ConnectParameters.Optional.AllowedBSSIDs_IsPresent &&
        reqParams.ConnectParameters.AllowedBSSIDs.ElementCount > 0U &&
        reqParams.ConnectParameters.AllowedBSSIDs.pElements != NULL) {
        allowedCount = reqParams.ConnectParameters.AllowedBSSIDs.ElementCount;
        if (allowedCount > 8U) {
            allowedCount = 8U;
        }
        for (i = 0U; i < allowedCount; ++i) {
            RtlCopyMemory(allowedBssids[i], reqParams.ConnectParameters.AllowedBSSIDs.pElements[i].Address, 6U);
        }
    }

    /* Determine requested auth & cipher */
    for (i = 0U; i < reqParams.ConnectParameters.AuthenticationAlgorithms.ElementCount; ++i) {
        WDI_AUTH_ALGORITHM a = reqParams.ConnectParameters.AuthenticationAlgorithms.pElements[i];
        if (a == WDI_AUTH_ALGO_RSNA_PSK || a == WDI_AUTH_ALGO_RSNA || a == WDI_AUTH_ALGO_WPA_PSK) {
            selAuth = a;
            isRsn = TRUE;
            break;
        }
        selAuth = a;
    }
    for (i = 0U; i < reqParams.ConnectParameters.UnicastCipherAlgorithms.ElementCount; ++i) {
        WDI_CIPHER_ALGORITHM c = reqParams.ConnectParameters.UnicastCipherAlgorithms.pElements[i];
        if (c == WDI_CIPHER_ALGO_CCMP) {
            selUnicast = c;
            break;
        }
        selUnicast = c;
    }
    for (i = 0U; i < reqParams.ConnectParameters.MulticastCipherAlgorithms.ElementCount; ++i) {
        WDI_CIPHER_ALGORITHM c = reqParams.ConnectParameters.MulticastCipherAlgorithms.pElements[i];
        if (c == WDI_CIPHER_ALGO_CCMP) {
            selMulticast = c;
            break;
        }
        selMulticast = c;
    }
    if (isRsn && selUnicast == WDI_CIPHER_ALGO_NONE) {
        selUnicast = WDI_CIPHER_ALGO_CCMP;
    }
    if (isRsn && selMulticast == WDI_CIPHER_ALGO_NONE) {
        selMulticast = WDI_CIPHER_ALGO_CCMP;
    }

    /* Disconnect any prior STA session cleanly first */
    UkeWpssWifiWriteDiag(L"WifiConnCount", (ULONG)InterlockedIncrement(&DevCtx->ConnCount));
    (VOID)UkeWifiEnsureStackBooted(DevCtx);
    UkeWifiDisconnectIfConnected(DevCtx, 3U);

    /* Find target BSS in cache; if missing, run one fresh active scan first */
    if (DevCtx->BssCache != NULL) {
        KeAcquireSpinLock(&DevCtx->BssLock, &oldIrql);
        const UKE_WIFI_BSS_ENTRY *e = UkeWifiBssCacheFindBest(
            DevCtx->BssCache,
            targetSsid,
            targetSsidLen,
            (allowedCount > 0U) ? (const UINT8 (*)[6])allowedBssids : NULL,
            allowedCount
        );
        if (e != NULL) {
            *targetBss = *e;
            foundBss = TRUE;
        }
        KeReleaseSpinLock(&DevCtx->BssLock, oldIrql);
    }

    if (!foundBss && UkeWpssWifiIsStackReady(DevCtx->Device)) {
        InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
        UkeWpssWifiLock(DevCtx->Device);
        {
            UKE_WMI_CTX *wmi = UkeWpssWifiGetWmiCtx(DevCtx->Device);
            if (wmi != NULL) {
                (VOID)UkeWmiRunScan(wmi, NULL, 0U, 0U, UKE_WMI_DEFAULT_SCAN_TIMEOUT_MS);
            }
        }
        UkeWpssWifiUnlock(DevCtx->Device);
        InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

        if (DevCtx->BssCache != NULL) {
            KeAcquireSpinLock(&DevCtx->BssLock, &oldIrql);
            const UKE_WIFI_BSS_ENTRY *e = UkeWifiBssCacheFindBest(
                DevCtx->BssCache,
                targetSsid,
                targetSsidLen,
                (allowedCount > 0U) ? (const UINT8 (*)[6])allowedBssids : NULL,
                allowedCount
            );
            if (e != NULL) {
                *targetBss = *e;
                foundBss = TRUE;
            }
            KeReleaseSpinLock(&DevCtx->BssLock, oldIrql);
        }
    }

    if (!foundBss) {
        UkeWpssWifiWriteDiag(L"WifiLastConnErr", 0xE001U);
        assocStatus = WDI_ASSOC_STATUS_NO_BEACON_PROBE_RESPONSE;
        connectCompleteStatus = NDIS_STATUS_FAILURE;
        goto cleanup;
    }

    connParams = (UKE_WMI_STA_CONNECT_PARAMS *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(*connParams),
        UKE_WIFI_POOL_TAG
    );
    connRes = (UKE_WMI_STA_CONNECT_RESULT *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(*connRes),
        UKE_WIFI_POOL_TAG
    );
    if (connParams == NULL || connRes == NULL) {
        connectCompleteStatus = NDIS_STATUS_RESOURCES;
        goto cleanup;
    }

    RtlZeroMemory(connParams, sizeof(*connParams));
    RtlZeroMemory(connRes, sizeof(*connRes));

    mfpEnabled = (isRsn && reqParams.ConnectParameters.ConnectionSettings.MFPEnabled != FALSE) ? TRUE : FALSE;

    connParams->VdevId         = 0U;
    connParams->IsProtected    = isRsn ? 1U : 0U;
    connParams->IsMfp          = mfpEnabled ? 1U : 0U;
    connParams->ChanFreqMhz    = targetBss->FreqMhz;
    connParams->BeaconInterval = 100U;
    connParams->CapInfo        = isRsn ? 0x0431U : 0x0421U; /* ESS | ShortPreamble | ShortSlot | (Privacy if RSN) */
    connParams->TimeoutMs      = 5000U;
    RtlCopyMemory(connParams->Bssid, targetBss->Bssid, 6U);

    if (targetSsid != NULL && targetSsidLen > 0U) {
        connParams->SsidLen = (UINT8)targetSsidLen;
        RtlCopyMemory(connParams->Ssid, targetSsid, targetSsidLen);
    } else if (targetBss->SsidLen > 0U) {
        connParams->SsidLen = targetBss->SsidLen;
        RtlCopyMemory(connParams->Ssid, targetBss->Ssid, targetBss->SsidLen);
    }

    /* Extract beacon interval and HT/VHT/HE Wi-Fi 6 channel plan from cached Beacon/ProbeResp body */
    {
        const UINT8 *bbody = (targetBss->BeaconBodyLen >= 12U) ? targetBss->BeaconBody
                             : (targetBss->ProbeRespBodyLen >= 12U) ? targetBss->ProbeRespBody : NULL;
        UINT32 bbodyLen = (targetBss->BeaconBodyLen >= 12U) ? (UINT32)targetBss->BeaconBodyLen
                        : (targetBss->ProbeRespBodyLen >= 12U) ? (UINT32)targetBss->ProbeRespBodyLen : 0U;
        if (bbody != NULL) {
            UINT16 bi = (UINT16)((UINT16)bbody[8] | ((UINT16)bbody[9] << 8U));
            if (bi >= 20U && bi <= 1000U) {
                connParams->BeaconInterval = bi;
            }
            if (bbodyLen > 12U) {
                UkeWmiPopulatePlanFromApIes(targetBss->FreqMhz, bbody + 12U, bbodyLen - 12U, connParams);
            }
        }
    }

    /* Attach RSN IE for WPA2-PSK/RSNA connections */
    if (isRsn) {
        const UINT8 *vendorRsn = NULL;
        UINT32 vendorRsnLen = 0U;

        if (reqParams.ConnectParameters.Optional.AssociationRequestVendorIE_IsPresent &&
            reqParams.ConnectParameters.AssociationRequestVendorIE.ElementCount > 0U &&
            reqParams.ConnectParameters.AssociationRequestVendorIE.pElements != NULL) {
            if (UkeWifiFindIeInStream(
                    reqParams.ConnectParameters.AssociationRequestVendorIE.pElements,
                    reqParams.ConnectParameters.AssociationRequestVendorIE.ElementCount,
                    UKE_WIFI_IE_RSN,
                    &vendorRsn,
                    &vendorRsnLen) &&
                vendorRsnLen <= sizeof(connParams->RsnIe)) {
                RtlCopyMemory(connParams->RsnIe, vendorRsn, vendorRsnLen);
                connParams->RsnIeLen = (UINT16)vendorRsnLen;
            }
        }
        if (connParams->RsnIeLen == 0U) {
            UINT32 builtLen = 0U;
            UINT8 mfpCap = mfpEnabled ? 1U : 0U;
            if (UkeWifiBuildWpa2CcmpRsnIe(mfpCap, connParams->RsnIe, (UINT32)sizeof(connParams->RsnIe), &builtLen)) {
                connParams->RsnIeLen = (UINT16)builtLen;
            }
        }
    }

    /* Execute full QCA6750 WMI STA connect: PEER_CREATE -> VDEV_START -> Auth -> Assoc -> PEER_ASSOC -> VDEV_UP */
    InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
    UkeWpssWifiLock(DevCtx->Device);
    {
        UKE_WMI_CTX *wmi = UkeWpssWifiGetWmiCtx(DevCtx->Device);
        if (wmi != NULL && wmi->WmiReadyReceived != 0U) {
            wmiErr = UkeWmiConnectSta(wmi, connParams, connRes);
        }
    }
    UkeWpssWifiUnlock(DevCtx->Device);
    InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

    UkeWpssWifiWriteDiag(L"WifiLastConnErr", wmiErr);
    UkeWpssWifiWriteDiag(L"WifiConnStep", connRes->ConnectStep);
    UkeWpssWifiWriteDiag(L"WifiConnFreq", targetBss->FreqMhz);
    UkeWpssWifiWriteDiag(L"WifiConnCenter1", connRes->NegotiatedCenterFreq1Mhz);
    UkeWpssWifiWriteDiag(L"WifiConnPhyMode", connRes->NegotiatedPhyMode);
    UkeWpssWifiWriteDiag(L"WifiConnLinkKbps", connRes->NegotiatedLinkSpeedKbps);
    if (wmiErr == UKE_WMI_OK) {
        UkeWpssWifiWriteDiag(L"WifiAuthStatus", (ULONG)connRes->AuthStatus);
        UkeWpssWifiWriteDiag(L"WifiAssocStatus", (ULONG)connRes->AssocStatus);
        UkeWpssWifiWriteDiag(L"WifiAssocId", (ULONG)connRes->AssocId);
    }
    UkeWifiDumpDiag(DevCtx, (wmiErr == UKE_WMI_OK) ? "CONN_OK" : "CONN_ERR", wmiErr, (connRes->ConnectStep << 16U) | (targetBss->FreqMhz & 0xFFFFU));

    if (wmiErr == UKE_WMI_OK) {
        assocStatus = WDI_ASSOC_STATUS_SUCCESS;
        connectCompleteStatus = NDIS_STATUS_SUCCESS;

        KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
        DevCtx->Connected                = TRUE;
        RtlCopyMemory(DevCtx->ConnectedBssid, targetBss->Bssid, 6U);
        DevCtx->ConnectedFreqMhz         = targetBss->FreqMhz;
        DevCtx->ConnectedChannel         = targetBss->Channel;
        DevCtx->ConnectedBandId          = targetBss->BandId;
        DevCtx->ConnectedRssi            = targetBss->RssiDbm;
        DevCtx->ConnectedAuthAlgo        = selAuth;
        DevCtx->ConnectedUnicastCipher   = selUnicast;
        DevCtx->ConnectedMulticastCipher = selMulticast;
        DevCtx->PtkInstalled             = 0U;
        DevCtx->GtkInstalled             = 0U;
        DevCtx->InstalledHwEncType       = UKE_DP_TX_ENC_NO_CIPHER;
        KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);

        /* Wake poll thread immediately so EAPOL M1 & HTT PEER_MAP arrive with <1ms latency */
        KeSetEvent(&DevCtx->PollWakeEvent, IO_NO_INCREMENT, FALSE);
    } else if (wmiErr == UKE_WMI_ERR_AUTH_TIMEOUT) {
        assocStatus = WDI_ASSOC_STATUS_NO_AUTH_RESPONSE;
    } else if (wmiErr == UKE_WMI_ERR_AUTH_REJECTED) {
        assocStatus = WDI_ASSOC_STATUS_AUTH_FAILED_BY_PEER;
    } else if (wmiErr == UKE_WMI_ERR_ASSOC_TIMEOUT) {
        assocStatus = WDI_ASSOC_STATUS_NO_ASSOC_RESPONSE;
    } else {
        assocStatus = WDI_ASSOC_STATUS_FAILURE;
    }

    /* Indicate WDI_INDICATION_ASSOCIATION_RESULT */
    {
        WDI_INDICATION_ASSOCIATION_RESULT_LIST assocList;
        ULONG bufLen = 0U;
        UINT8 *buf = NULL;
        if (assocList.AssociationResults.AllocateElements(1U, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
            WDI_ASSOCIATION_RESULT_CONTAINER *ar = &assocList.AssociationResults.pElements[0];

            RtlCopyMemory(ar->BSSID.Address, targetBss->Bssid, 6U);
            ar->AssociationResultParameters.AssociationStatus              = assocStatus;
            ar->AssociationResultParameters.StatusCode                     = connRes->AssocStatus;
            ar->AssociationResultParameters.ReAssociation                  = FALSE;
            ar->AssociationResultParameters.AuthAlgorithm                  = selAuth;
            ar->AssociationResultParameters.UnicastCipherAlgorithm         = selUnicast;
            ar->AssociationResultParameters.MulticastDataCipherAlgorithm   = selMulticast;
            ar->AssociationResultParameters.MulticastMgmtCipherAlgorithm   = mfpEnabled ? WDI_CIPHER_ALGO_BIP : WDI_CIPHER_ALGO_NONE;
            ar->AssociationResultParameters.FourAddressSupported           = FALSE;

            /* ActivePhyTypeList: report actual negotiated 802.11ax (HE) / 802.11ac (VHT) / 802.11n (HT) */
            if (ar->ActivePhyTypeList.AllocateElements(1U, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                if (connRes->NegotiatedPhyMode >= UKE_WMI_PHYMODE_11AX_HE20) {
                    ar->ActivePhyTypeList.pElements[0] = WDI_PHY_TYPE_HE;
                } else if (connRes->NegotiatedPhyMode >= UKE_WMI_PHYMODE_11AC_VHT20) {
                    ar->ActivePhyTypeList.pElements[0] = WDI_PHY_TYPE_VHT;
                } else {
                    ar->ActivePhyTypeList.pElements[0] = WDI_PHY_TYPE_HT;
                }
            }

            /* AssociationRequestFrame body (excludes 24-byte 802.11 MAC header): CapInfo(2) + ListenInt(2) + IEs */
            if (wmiErr == UKE_WMI_OK) {
                UINT32 reqBodyLen = 4U + (UINT32)connRes->AssocReqIeLen;
                if (ar->AssociationRequestFrame.AllocateElements(reqBodyLen, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                    UINT8 *p = ar->AssociationRequestFrame.pElements;
                    p[0] = (UINT8)(connParams->CapInfo & 0xFFU);
                    p[1] = (UINT8)((connParams->CapInfo >> 8U) & 0xFFU);
                    p[2] = 0x0AU; /* listen interval = 10 */
                    p[3] = 0x00U;
                    if (connRes->AssocReqIeLen > 0U) {
                        RtlCopyMemory(p + 4U, connRes->AssocReqIes, connRes->AssocReqIeLen);
                    }
                    ar->Optional.AssociationRequestFrame_IsPresent = TRUE;
                }

                /* AssociationResponseFrame body (excludes 24-byte MAC header): CapInfo(2) + Status(2) + AID(2) + IEs */
                UINT32 respBodyLen = 6U + (UINT32)connRes->AssocRespIeLen;
                if (ar->AssociationResponseFrame.AllocateElements(respBodyLen, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                    UINT8 *p = ar->AssociationResponseFrame.pElements;
                    p[0] = (UINT8)(connRes->AssocRespCapInfo & 0xFFU);
                    p[1] = (UINT8)((connRes->AssocRespCapInfo >> 8U) & 0xFFU);
                    p[2] = (UINT8)(connRes->AssocStatus & 0xFFU);
                    p[3] = (UINT8)((connRes->AssocStatus >> 8U) & 0xFFU);
                    p[4] = (UINT8)((connRes->AssocId | 0xC000U) & 0xFFU);
                    p[5] = (UINT8)(((connRes->AssocId | 0xC000U) >> 8U) & 0xFFU);
                    if (connRes->AssocRespIeLen > 0U) {
                        RtlCopyMemory(p + 6U, connRes->AssocRespIes, connRes->AssocRespIeLen);
                    }
                    ar->Optional.AssociationResponseFrame_IsPresent = TRUE;
                }
            }

            /* BeaconProbeResponse body (excludes 24-byte MAC header) */
            {
                const UINT8 *bp = (targetBss->ProbeRespBodyLen > 0U) ? targetBss->ProbeRespBody : targetBss->BeaconBody;
                UINT32 bpLen      = (targetBss->ProbeRespBodyLen > 0U) ? targetBss->ProbeRespBodyLen : targetBss->BeaconBodyLen;
                if (bpLen > 0U &&
                    ar->BeaconProbeResponse.AllocateElements(bpLen, tlvCtx.AllocationContext) == NDIS_STATUS_SUCCESS) {
                    RtlCopyMemory(ar->BeaconProbeResponse.pElements, bp, bpLen);
                    ar->Optional.BeaconProbeResponse_IsPresent = TRUE;
                }
            }

            if (GenerateWdiIndicationAssociationResultFromIhv(
                    &assocList,
                    (ULONG)sizeof(WDI_MESSAGE_HEADER),
                    &tlvCtx,
                    &bufLen,
                    &buf) == NDIS_STATUS_SUCCESS && buf != NULL) {
                UkeWifiSendRawIndication(
                    DevCtx->Device,
                    WDI_INDICATION_ASSOCIATION_RESULT,
                    Node->Header.PortId,
                    0U,
                    NDIS_STATUS_SUCCESS,
                    buf,
                    bufLen
                );
                FreeGenerated(buf);
            }
        }
    }

    if (wmiErr == UKE_WMI_OK) {
        /* Indicate WDI_INDICATION_LINK_STATE_CHANGE + NetAdapterSetLinkState(Connected) */
        WDI_INDICATION_LINK_STATE_CHANGE_PARAMETERS linkParams;
        ULONG bufLen = 0U;
        UINT8 *buf = NULL;

        UINT32 linkKbps = (connRes->NegotiatedLinkSpeedKbps != 0U)
            ? connRes->NegotiatedLinkSpeedKbps
            : UKE_WIFI_DEF_LINK_SPEED_KBPS;
        RtlCopyMemory(linkParams.LinkStateChangeParameters.PeerMACAddress.Address, targetBss->Bssid, 6U);
        linkParams.LinkStateChangeParameters.TxLinkSpeed = linkKbps;
        linkParams.LinkStateChangeParameters.RxLinkSpeed = linkKbps;
        linkParams.LinkStateChangeParameters.LinkQuality = (UINT8)targetBss->LinkQuality;

        if (GenerateWdiIndicationLinkStateChangeFromIhv(
                &linkParams,
                (ULONG)sizeof(WDI_MESSAGE_HEADER),
                &tlvCtx,
                &bufLen,
                &buf) == NDIS_STATUS_SUCCESS && buf != NULL) {
            UkeWifiSendRawIndication(
                DevCtx->Device,
                WDI_INDICATION_LINK_STATE_CHANGE,
                Node->Header.PortId,
                0U,
                NDIS_STATUS_SUCCESS,
                buf,
                bufLen
            );
            FreeGenerated(buf);
        }

        UkeWifiUpdateAdapterLinkState(DevCtx, TRUE, (ULONG64)linkKbps * 1000ULL);
    }

cleanup:
    if (connParams != NULL) { ExFreePoolWithTag(connParams, UKE_WIFI_POOL_TAG); }
    if (connRes    != NULL) { ExFreePoolWithTag(connRes, UKE_WIFI_POOL_TAG); }
    if (targetBss  != NULL) { ExFreePoolWithTag(targetBss, UKE_WIFI_POOL_TAG); }

indicate_complete:
    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_CONNECT_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        connectCompleteStatus
    );
}

static VOID UkeWifiHandleTaskDisconnect(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    TLV_CONTEXT tlvCtx;
    WDI_TASK_DISCONNECT_PARAMETERS reqParams;
    UINT16 reasonCode = 3U;

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    if (Node->PayloadLen > 0U &&
        ParseWdiTaskDisconnectToIhv(Node->PayloadLen, Node->Payload, &tlvCtx, &reqParams) == NDIS_STATUS_SUCCESS) {
        if (reqParams.DisconnectParameters.Disassociation80211Reason != 0U) {
            reasonCode = reqParams.DisconnectParameters.Disassociation80211Reason;
        }
    }

    UkeWifiDisconnectIfConnected(DevCtx, reasonCode);

    UkeWifiSendEmptyTaskComplete(
        DevCtx->Device,
        WDI_INDICATION_DISCONNECT_COMPLETE,
        Node->Header.PortId,
        Node->Header.TransactionId,
        NDIS_STATUS_SUCCESS
    );
}

static NDIS_STATUS UkeWifiHandleSetAddCipherKeys(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ const UKE_WIFI_CMD_NODE *Node)
{
    TLV_CONTEXT tlvCtx;
    WDI_SET_ADD_CIPHER_KEYS_PARAMETERS reqParams;
    NDIS_STATUS parseStatus;
    UINT32 i;
    UINT32 lastWmiErr = UKE_WMI_OK;
    UINT32 lastKeyMeta = 0U;

    UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
    parseStatus = ParseWdiSetAddCipherKeysToIhv(Node->PayloadLen, Node->Payload, &tlvCtx, &reqParams);
    if (parseStatus != NDIS_STATUS_SUCCESS) {
        return parseStatus;
    }

    InterlockedExchange(&DevCtx->ControlOpBusy, 1L);
    UkeWpssWifiLock(DevCtx->Device);
    {
        UKE_WMI_CTX *wmi = UkeWpssWifiGetWmiCtx(DevCtx->Device);
        for (i = 0U; i < reqParams.SetCipherKey.ElementCount; ++i) {
            const WDI_SET_ADD_CIPHER_KEYS_CONTAINER *k = &reqParams.SetCipherKey.pElements[i];
            UKE_WMI_INSTALL_KEY_PARAMS kp;
            const UINT8 *keyBytes = NULL;
            UINT32 keyLen = 0U;
            KIRQL oldIrql;

            RtlZeroMemory(&kp, sizeof(kp));
            kp.VdevId    = 0U;
            kp.KeyIndex  = k->Optional.CipherKeyID_IsPresent ? k->CipherKeyID.CipherKeyID : 0U;
            kp.KeyCipher = UkeWifiWdiCipherToWmi((UINT32)k->CipherKeyTypeInfo.CipherAlgorithm);

            if (k->Optional.ReceiveSequenceCount_IsPresent) {
                RtlCopyMemory(kp.KeyRsc, k->ReceiveSequenceCount.ReceiveSequenceCount, 6U);
            }

            if (k->CipherKeyTypeInfo.KeyType == WDI_CIPHER_KEY_TYPE_PAIRWISE_KEY) {
                kp.KeyFlags = UKE_WMI_KEY_FLAG_PAIRWISE;
            } else {
                kp.KeyFlags = UKE_WMI_KEY_FLAG_GROUP;
            }

            {
                BOOLEAN usePeerMac = FALSE;
                if (k->CipherKeyTypeInfo.KeyType == WDI_CIPHER_KEY_TYPE_PAIRWISE_KEY &&
                    k->Optional.PeerMacAddress_IsPresent) {
                    const UINT8 *pm = k->PeerMacAddress.Address;
                    BOOLEAN allZero = (pm[0] == 0U && pm[1] == 0U && pm[2] == 0U && pm[3] == 0U && pm[4] == 0U && pm[5] == 0U);
                    BOOLEAN allBcast = (pm[0] == 0xFFU && pm[1] == 0xFFU && pm[2] == 0xFFU && pm[3] == 0xFFU && pm[4] == 0xFFU && pm[5] == 0xFFU);
                    if (!allZero && !allBcast) {
                        usePeerMac = TRUE;
                    }
                }
                if (usePeerMac) {
                    RtlCopyMemory(kp.PeerMac, k->PeerMacAddress.Address, 6U);
                } else {
                    /* QCA6750 FW expects AP BSS peer MAC for STA GTK/IGTK and wildcard peer addresses */
                    KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
                    RtlCopyMemory(kp.PeerMac, DevCtx->ConnectedBssid, 6U);
                    KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);
                }
            }

            if (k->Optional.CCMPKey_IsPresent && k->CCMPKey.ElementCount > 0U) {
                keyBytes = k->CCMPKey.pElements;
                keyLen   = k->CCMPKey.ElementCount;
            } else if (k->Optional.GCMPKey_IsPresent && k->GCMPKey.ElementCount > 0U) {
                keyBytes = k->GCMPKey.pElements;
                keyLen   = k->GCMPKey.ElementCount;
            } else if (k->Optional.BIPKey_IsPresent && k->BIPKey.ElementCount > 0U) {
                keyBytes = k->BIPKey.pElements;
                keyLen   = k->BIPKey.ElementCount;
            } else if (k->Optional.WEPKey_IsPresent && k->WEPKey.ElementCount > 0U) {
                keyBytes = k->WEPKey.pElements;
                keyLen   = k->WEPKey.ElementCount;
            } else if (k->Optional.TKIPInfo_IsPresent && k->TKIPInfo.TKIPKey.ElementCount > 0U) {
                keyBytes = k->TKIPInfo.TKIPKey.pElements;
                keyLen   = k->TKIPInfo.TKIPKey.ElementCount;
                if (keyLen <= sizeof(kp.KeyData)) {
                    RtlCopyMemory(kp.KeyData, keyBytes, keyLen);
                    if (k->TKIPInfo.TKIPMIC.ElementCount > 0U &&
                        (keyLen + k->TKIPInfo.TKIPMIC.ElementCount) <= sizeof(kp.KeyData)) {
                        RtlCopyMemory(kp.KeyData + keyLen, k->TKIPInfo.TKIPMIC.pElements, k->TKIPInfo.TKIPMIC.ElementCount);
                        keyLen += k->TKIPInfo.TKIPMIC.ElementCount;
                        if (k->TKIPInfo.TKIPMIC.ElementCount >= 16U) {
                            kp.KeyTxMicLen = 8U;
                            kp.KeyRxMicLen = 8U;
                        }
                    }
                    kp.KeyLen = (UINT16)keyLen;
                }
                keyBytes = NULL; /* already copied */
            }

            if (keyBytes != NULL && keyLen > 0U && keyLen <= sizeof(kp.KeyData)) {
                RtlCopyMemory(kp.KeyData, keyBytes, keyLen);
                kp.KeyLen = (UINT16)keyLen;
            }

            if (wmi != NULL && wmi->WmiReadyReceived != 0U && kp.KeyLen > 0U) {
                UINT32 err = UkeWmiSendInstallKey(wmi, &kp);
                lastKeyMeta = ((kp.KeyFlags & 0xFFU) << 24U) |
                              ((kp.KeyCipher & 0xFFU) << 16U) |
                              ((kp.KeyIndex & 0xFFU) << 8U) |
                              (kp.KeyLen & 0xFFU);
                if (err != UKE_WMI_OK) {
                    lastWmiErr = err;
                } else if (k->CipherKeyTypeInfo.KeyType == WDI_CIPHER_KEY_TYPE_PAIRWISE_KEY) {
                    /* Authorize peer in QCA6750 FW & enable hardware encryption on data TX! */
                    (VOID)UkeWmiSendPeerSetParam(wmi, 0U, kp.PeerMac, UKE_WMI_PEER_PARAM_AUTHORIZE, 1U);
                    KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
                    DevCtx->InstalledHwEncType = UkeWifiWdiCipherToHwEncType((UINT32)k->CipherKeyTypeInfo.CipherAlgorithm);
                    DevCtx->PtkInstalled       = 1U;
                    KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);
                } else if (k->CipherKeyTypeInfo.KeyType == WDI_CIPHER_KEY_TYPE_GROUP_KEY) {
                    KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
                    DevCtx->GtkInstalled = 1U;
                    KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);
                }
                {
                    UINT32 drainIter;
                    LARGE_INTEGER shortDelay;
                    shortDelay.QuadPart = -10000LL; /* 1 ms */
                    for (drainIter = 0U; drainIter < 8U; ++drainIter) {
                        UINT32 b;
                        for (b = 0U; b < 8U; ++b) {
                            if (UkeWmiPumpRxOnce(wmi) != UKE_CE_OK) {
                                break;
                            }
                        }
                        KeDelayExecutionThread(KernelMode, FALSE, &shortDelay);
                    }
                }
            }
        }
    }
    UkeWpssWifiUnlock(DevCtx->Device);
    InterlockedExchange(&DevCtx->ControlOpBusy, 0L);

    UkeWpssWifiWriteDiag(L"WifiKeyCount", (ULONG)InterlockedIncrement(&DevCtx->KeyCount));
    UkeWpssWifiWriteDiag(L"WifiLastKeyErr", lastWmiErr);
    UkeWifiDumpDiag(DevCtx, "KEY_ADD", lastWmiErr, lastKeyMeta);
    return (lastWmiErr == UKE_WMI_OK) ? NDIS_STATUS_SUCCESS : NDIS_STATUS_FAILURE;
}

static VOID UkeWifiHandlePropertySync(_In_ PUKE_WIFI_DEV_CTX DevCtx, _In_ UKE_WIFI_CMD_NODE *Node)
{
    WIFIREQUEST req = Node->PendingRequest;
    UINT inLen = 0U;
    UINT outLen = 0U;
    PVOID buf;
    WDI_MESSAGE_HEADER *hdr;
    NDIS_STATUS wdiStatus = NDIS_STATUS_SUCCESS;
    NTSTATUS ntStatus = STATUS_SUCCESS;
    UINT bytesWritten = (UINT)sizeof(WDI_MESSAGE_HEADER);

    if (req == NULL) {
        return;
    }

    buf = WifiRequestGetInOutBuffer(req, &inLen, &outLen);
    if (buf == NULL || outLen < sizeof(WDI_MESSAGE_HEADER)) {
        WifiRequestSetBytesNeeded(req, (UINT)sizeof(WDI_MESSAGE_HEADER));
        WifiRequestComplete(req, STATUS_BUFFER_TOO_SMALL, 0U);
        return;
    }
    hdr = (WDI_MESSAGE_HEADER *)buf;

    switch (Node->MessageId) {
    case WDI_SET_ADD_CIPHER_KEYS:
        wdiStatus = UkeWifiHandleSetAddCipherKeys(DevCtx, Node);
        break;

    case WDI_SET_DELETE_CIPHER_KEYS: {
        KIRQL oldIrql;
        KeAcquireSpinLock(&DevCtx->StateLock, &oldIrql);
        DevCtx->PtkInstalled = 0U;
        DevCtx->GtkInstalled = 0U;
        DevCtx->InstalledHwEncType = UKE_DP_TX_ENC_NO_CIPHER;
        KeReleaseSpinLock(&DevCtx->StateLock, oldIrql);
        wdiStatus = NDIS_STATUS_SUCCESS;
        break;
    }

    case WDI_SET_FLUSH_BSS_ENTRY:
        if (DevCtx->BssCache != NULL) {
            KIRQL oldIrql;
            KeAcquireSpinLock(&DevCtx->BssLock, &oldIrql);
            UkeWifiBssCacheReset(DevCtx->BssCache);
            KeReleaseSpinLock(&DevCtx->BssLock, oldIrql);
        }
        wdiStatus = NDIS_STATUS_SUCCESS;
        break;

    case WDI_GET_STATISTICS: {
        TLV_CONTEXT tlvCtx;
        WDI_GET_STATISTICS_PARAMETERS stats;
        ULONG genLen = 0U;
        UINT8 *genBuf = NULL;
        KIRQL sIrql;
        UINT8 statMac[6];
        BOOLEAN isConn;

        UkeWifiInitTlvCtx(DevCtx, &tlvCtx);
        KeAcquireSpinLock(&DevCtx->StateLock, &sIrql);
        isConn = DevCtx->Connected;
        RtlCopyMemory(statMac, DevCtx->ConnectedBssid, 6U);
        KeReleaseSpinLock(&DevCtx->StateLock, sIrql);

        if (stats.PeerMACStatistics.AllocateElements(1U, tlvCtx.AllocationContext) != NDIS_STATUS_SUCCESS ||
            stats.PhyStatistics.AllocateElements(1U, tlvCtx.AllocationContext) != NDIS_STATUS_SUCCESS) {
            wdiStatus = NDIS_STATUS_RESOURCES;
            break;
        }
        if (isConn) {
            RtlCopyMemory(stats.PeerMACStatistics.pElements[0].MACAddress.Address, statMac, 6U);
        } else {
            RtlFillMemory(stats.PeerMACStatistics.pElements[0].MACAddress.Address, 6U, 0xFFU);
        }
        stats.PeerMACStatistics.pElements[0].TransmittedFrameCount =
            (UINT64)(ULONG)InterlockedCompareExchange(&DevCtx->TxFramesOk, 0L, 0L);
        stats.PeerMACStatistics.pElements[0].ReceivedFrameCount =
            (UINT64)(ULONG)InterlockedCompareExchange(&DevCtx->RxFramesDelivered, 0L, 0L);

        if (GenerateWdiGetStatisticsFromIhv(
                &stats,
                (ULONG)sizeof(WDI_MESSAGE_HEADER),
                &tlvCtx,
                &genLen,
                &genBuf) == NDIS_STATUS_SUCCESS && genBuf != NULL) {
            if (outLen < genLen) {
                FreeGenerated(genBuf);
                WifiRequestSetBytesNeeded(req, (UINT)genLen);
                WifiRequestComplete(req, STATUS_BUFFER_TOO_SMALL, 0U);
                return;
            }
            RtlCopyMemory(
                (UINT8 *)buf + sizeof(WDI_MESSAGE_HEADER),
                genBuf + sizeof(WDI_MESSAGE_HEADER),
                genLen - sizeof(WDI_MESSAGE_HEADER)
            );
            bytesWritten = (UINT)genLen;
            FreeGenerated(genBuf);
            wdiStatus = NDIS_STATUS_SUCCESS;
        } else {
            wdiStatus = NDIS_STATUS_FAILURE;
        }
        break;
    }

    case WDI_GET_BSS_ENTRY_LIST:
        UkeWifiIndicateBssCache(DevCtx, Node->Header.PortId);
        wdiStatus = NDIS_STATUS_SUCCESS;
        break;

    case WDI_SET_DEFAULT_KEY_ID:
    case WDI_SET_PRIVACY_EXEMPTION_LIST:
    case WDI_SET_RECEIVE_PACKET_FILTER:
    case WDI_SET_MULTICAST_LIST:
    case WDI_SET_OPERATION_MODE:
    case WDI_SET_POWER_STATE:
    case WDI_SET_CONNECTION_QUALITY:
    case WDI_SET_AUTO_POWER_SAVE:
    case WDI_ABORT_TASK:
    default:
        wdiStatus = NDIS_STATUS_SUCCESS;
        break;
    }

    hdr->Status = wdiStatus;
    WifiRequestComplete(req, ntStatus, bytesWritten);
}

static VOID UkeWifiEvtCmdWorkItem(_In_ WDFWORKITEM WorkItem)
{
    WDFDEVICE device = (WDFDEVICE)WdfWorkItemGetParentObject(WorkItem);
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(device);

    for (;;) {
        UKE_WIFI_CMD_NODE *node = NULL;
        KIRQL oldIrql;

        KeAcquireSpinLock(&devCtx->CmdListLock, &oldIrql);
        if (!IsListEmpty(&devCtx->CmdListHead)) {
            PLIST_ENTRY entry = RemoveHeadList(&devCtx->CmdListHead);
            node = CONTAINING_RECORD(entry, UKE_WIFI_CMD_NODE, Link);
        }
        KeReleaseSpinLock(&devCtx->CmdListLock, oldIrql);

        if (node == NULL) {
            break;
        }

        UkeWpssWifiWriteDiag(L"WifiCmdCount", (ULONG)InterlockedCompareExchange(&devCtx->CmdCount, 0L, 0L));
        UkeWpssWifiWriteDiag(L"WifiLastMsgId", (ULONG)node->MessageId);

        if (node->IsTask) {
            switch (node->MessageId) {
            case UKE_WIFI_INTERNAL_BOOT:
                (VOID)UkeWifiEnsureStackBooted(devCtx);
                break;
            case WDI_TASK_OPEN:
                UkeWifiHandleTaskOpen(devCtx, node);
                break;
            case WDI_TASK_CLOSE:
                UkeWifiHandleTaskClose(devCtx, node);
                break;
            case WDI_TASK_CREATE_PORT:
                UkeWifiHandleTaskCreatePort(devCtx, node);
                break;
            case WDI_TASK_DELETE_PORT:
                UkeWifiHandleTaskDeletePort(devCtx, node);
                break;
            case WDI_TASK_DOT11_RESET:
                UkeWifiHandleTaskDot11Reset(devCtx, node);
                break;
            case WDI_TASK_SET_RADIO_STATE:
                UkeWifiHandleTaskSetRadioState(devCtx, node);
                break;
            case WDI_TASK_SCAN:
                UkeWifiHandleTaskScan(devCtx, node);
                break;
            case WDI_TASK_CONNECT:
                UkeWifiHandleTaskConnect(devCtx, node);
                break;
            case WDI_TASK_DISCONNECT:
                UkeWifiHandleTaskDisconnect(devCtx, node);
                break;
            case WDI_TASK_SET_READY_TO_RECEIVE_INDICATIONS:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_SET_READY_TO_RECEIVE_INDICATIONS_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_SUCCESS
                );
                break;
            case WDI_TASK_CHANGE_OPERATION_MODE:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_CHANGE_OPERATION_MODE_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_SUCCESS
                );
                break;
            case WDI_TASK_ROAM:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_ROAM_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_P2P_DISCOVER:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_P2P_DISCOVERY_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_START_AP:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_START_AP_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_STOP_AP:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_STOP_AP_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_SUCCESS
                );
                break;
            case WDI_TASK_SEND_AP_ASSOCIATION_RESPONSE:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_SEND_AP_ASSOCIATION_RESPONSE_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_P2P_SEND_REQUEST_ACTION_FRAME:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_P2P_SEND_REQUEST_ACTION_FRAME_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_P2P_SEND_RESPONSE_ACTION_FRAME:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_P2P_SEND_RESPONSE_ACTION_FRAME_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_SEND_REQUEST_ACTION_FRAME:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_SEND_REQUEST_ACTION_FRAME_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_SEND_RESPONSE_ACTION_FRAME:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_SEND_RESPONSE_ACTION_FRAME_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_IHV:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_IHV_TASK_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case WDI_TASK_REQUEST_FTM:
                UkeWifiSendEmptyTaskComplete(
                    devCtx->Device,
                    WDI_INDICATION_REQUEST_FTM_COMPLETE,
                    node->Header.PortId,
                    node->Header.TransactionId,
                    NDIS_STATUS_NOT_SUPPORTED
                );
                break;
            case UKE_WIFI_INTERNAL_AP_DEAUTH: {
                UINT8 bssid[6];
                BOOLEAN wasConn;
                KIRQL sIrql;

                KeAcquireSpinLock(&devCtx->StateLock, &sIrql);
                wasConn = devCtx->Connected;
                RtlCopyMemory(bssid, devCtx->ConnectedBssid, 6U);
                KeReleaseSpinLock(&devCtx->StateLock, sIrql);

                if (wasConn) {
                    TLV_CONTEXT tlvCtx;
                    WDI_INDICATION_DISASSOCIATION_PARAMETERS disParams;
                    ULONG genLen = 0U;
                    UINT8 *genBuf = NULL;

                    UkeWifiDisconnectIfConnected(devCtx, 3U);
                    UkeWifiInitTlvCtx(devCtx, &tlvCtx);
                    RtlCopyMemory(disParams.DisconnectIndicationParameters.MacAddress.Address, bssid, 6U);
                    disParams.DisconnectIndicationParameters.DisassociationWABIReason = WDI_ASSOC_STATUS_UNREACHABLE;

                    if (GenerateWdiIndicationDisassociationFromIhv(
                            &disParams,
                            (ULONG)sizeof(WDI_MESSAGE_HEADER),
                            &tlvCtx,
                            &genLen,
                            &genBuf) == NDIS_STATUS_SUCCESS && genBuf != NULL) {
                        UkeWifiSendRawIndication(
                            devCtx->Device,
                            WDI_INDICATION_DISASSOCIATION,
                            node->Header.PortId,
                            0U,
                            NDIS_STATUS_SUCCESS,
                            genBuf,
                            genLen
                        );
                        FreeGenerated(genBuf);
                    }
                }
                break;
            }
            default:
                break;
            }
        } else {
            UkeWifiHandlePropertySync(devCtx, node);
        }

        ExFreePoolWithTag(node, UKE_WIFI_POOL_TAG);
    }
}

static BOOLEAN UkeWifiIsAsyncTaskMessageId(_In_ UINT16 MsgId)
{
    switch (MsgId) {
    case WDI_TASK_OPEN:
    case WDI_TASK_CLOSE:
    case WDI_TASK_CREATE_PORT:
    case WDI_TASK_DELETE_PORT:
    case WDI_TASK_DOT11_RESET:
    case WDI_TASK_SET_RADIO_STATE:
    case WDI_TASK_SCAN:
    case WDI_TASK_CONNECT:
    case WDI_TASK_DISCONNECT:
    case WDI_TASK_SET_READY_TO_RECEIVE_INDICATIONS:
    case WDI_TASK_CHANGE_OPERATION_MODE:
    case WDI_TASK_ROAM:
    case WDI_TASK_P2P_DISCOVER:
    case WDI_TASK_START_AP:
    case WDI_TASK_STOP_AP:
    case WDI_TASK_SEND_AP_ASSOCIATION_RESPONSE:
    case WDI_TASK_P2P_SEND_REQUEST_ACTION_FRAME:
    case WDI_TASK_P2P_SEND_RESPONSE_ACTION_FRAME:
    case WDI_TASK_SEND_REQUEST_ACTION_FRAME:
    case WDI_TASK_SEND_RESPONSE_ACTION_FRAME:
    case WDI_TASK_IHV:
    case WDI_TASK_REQUEST_FTM:
        return TRUE;
    default:
        return FALSE;
    }
}

static VOID NTAPI UkeWifiEvtSendCommand(_In_ WDFDEVICE Device, _In_ WIFIREQUEST SendRequest)
{
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(Device);
    UINT16 msgId = WifiRequestGetMessageId(SendRequest);
    UINT inLen = 0U;
    UINT outLen = 0U;
    PVOID buf = WifiRequestGetInOutBuffer(SendRequest, &inLen, &outLen);
    BOOLEAN isTask = UkeWifiIsAsyncTaskMessageId(msgId);
    UINT32 payloadLen;
    SIZE_T nodeBytes;
    UKE_WIFI_CMD_NODE *node;
    KIRQL oldIrql;

    InterlockedIncrement(&devCtx->CmdCount);

    if (buf == NULL || inLen < sizeof(WDI_MESSAGE_HEADER)) {
        WifiRequestComplete(SendRequest, STATUS_INVALID_PARAMETER, 0U);
        return;
    }

    payloadLen = (UINT32)(inLen - sizeof(WDI_MESSAGE_HEADER));
    if (payloadLen > UKE_WIFI_MAX_CMD_BUF) {
        WifiRequestComplete(SendRequest, STATUS_INVALID_BUFFER_SIZE, 0U);
        return;
    }

    nodeBytes = FIELD_OFFSET(UKE_WIFI_CMD_NODE, Payload) + (SIZE_T)(payloadLen > 0U ? payloadLen : 1U);
    node = (UKE_WIFI_CMD_NODE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, nodeBytes, UKE_WIFI_POOL_TAG);
    if (node == NULL) {
        WifiRequestComplete(SendRequest, STATUS_INSUFFICIENT_RESOURCES, 0U);
        return;
    }

    node->MessageId  = msgId;
    node->IsTask     = isTask;
    node->PayloadLen = payloadLen;
    RtlCopyMemory(&node->Header, buf, sizeof(WDI_MESSAGE_HEADER));
    if (payloadLen > 0U) {
        RtlCopyMemory(node->Payload, (const UINT8 *)buf + sizeof(WDI_MESSAGE_HEADER), payloadLen);
    }

    if (isTask) {
        /* Tasks complete the initial request immediately, then indicate *_COMPLETE asynchronously */
        WDI_MESSAGE_HEADER *hdr = (WDI_MESSAGE_HEADER *)buf;
        node->PendingRequest = NULL;
        hdr->Status = NDIS_STATUS_SUCCESS;
        WifiRequestComplete(SendRequest, STATUS_SUCCESS, (UINT)sizeof(WDI_MESSAGE_HEADER));
    } else {
        /* Properties stay pending until the PASSIVE_LEVEL workitem completes SendRequest */
        node->PendingRequest = SendRequest;
    }

    KeAcquireSpinLock(&devCtx->CmdListLock, &oldIrql);
    if (devCtx->CmdHistCount < 16U) {
        devCtx->CmdHist[devCtx->CmdHistCount++] = msgId;
    } else {
        RtlMoveMemory(&devCtx->CmdHist[0], &devCtx->CmdHist[1], 15U * sizeof(UINT16));
        devCtx->CmdHist[15] = msgId;
    }
    InsertTailList(&devCtx->CmdListHead, &node->Link);
    KeReleaseSpinLock(&devCtx->CmdListLock, oldIrql);

    WdfWorkItemEnqueue(devCtx->CmdWorkItem);
}

/* =========================================================================
 * NetAdapterCx 2.5 TX / RX Packet Queues (IRQL <= DISPATCH_LEVEL)
 * ========================================================================= */

static void NTAPI UkeWifiEvtTxQueueAdvance(_In_ NETPACKETQUEUE PacketQueue)
{
    PUKE_WIFI_TX_QUEUE_CTX txCtx = UkeWifiGetTxQueueCtx(PacketQueue);
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(txCtx->Device);
    InterlockedOr(&devCtx->QueueFlags, 0x08L);
    NET_RING *pktRing = NetRingCollectionGetPacketRing(txCtx->Rings);
    NET_RING *fragRing = NetRingCollectionGetFragmentRing(txCtx->Rings);
    UINT32 pktIdx = pktRing->BeginIndex;
    UINT32 endIdx = pktRing->EndIndex;

    BOOLEAN connected;
    UINT8 peerBssid[6];
    UINT8 ptkInstalled;
    UINT8 installedHwEnc;
    KIRQL oldIrql;

    KeAcquireSpinLock(&devCtx->StateLock, &oldIrql);
    connected      = devCtx->Connected;
    RtlCopyMemory(peerBssid, devCtx->ConnectedBssid, 6U);
    ptkInstalled   = devCtx->PtkInstalled;
    installedHwEnc = devCtx->InstalledHwEncType;
    KeReleaseSpinLock(&devCtx->StateLock, oldIrql);

    while (pktIdx != endIdx) {
        NET_PACKET *pkt = NetRingGetPacketAtIndex(pktRing, pktIdx);
        UINT32 fragIdx = pkt->FragmentIndex;
        UINT16 f;
        UINT32 totalLen = 0U;

        if (!pkt->Ignore && pkt->FragmentCount > 0U) {
            if (connected) {
                for (f = 0U; f < pkt->FragmentCount; ++f) {
                    UINT32 curFrag = NetRingAdvanceIndex(fragRing, fragIdx, (INT32)f);
                    NET_FRAGMENT *frag = NetRingGetFragmentAtIndex(fragRing, curFrag);
                    UINT32 flen = (UINT32)frag->ValidLength;
                    if (flen > 0U && totalLen + flen <= UKE_WIFI_TX_MAX_FRAME_BYTES) {
                        void *va = NetExtensionGetFragmentVirtualAddressOffset(frag, &txCtx->VirtualAddrExt, curFrag);
                        if (va != NULL) {
                            RtlCopyMemory(txCtx->TxScratch + totalLen, va, flen);
                            totalLen += flen;
                        }
                    }
                }

                if (totalLen >= 32U) {
                    UINT32 ethLen = 0U;
                    if (UkeWifi80211DataToEth(
                            txCtx->TxScratch,
                            totalLen,
                            txCtx->EthScratch,
                            (UINT32)sizeof(txCtx->EthScratch),
                            &ethLen) != 0 &&
                        ethLen >= 14U) {
                        UINT8 exemption = UKE_WIFI_EXEMPT_NO_EXEMPTION;
                        UINT8 hwEnc;
                        NTSTATUS txStatus;

                        if (txCtx->HasExemptionExt) {
                            NET_PACKET_WIFI_EXEMPTION_ACTION *ex = WifiExtensionGetExemptionAction(&txCtx->ExemptionExt, pktIdx);
                            if (ex != NULL) {
                                exemption = ex->ExemptionAction;
                            }
                        }

                        hwEnc = UkeWifiSelectTxEncryptType(
                            txCtx->EthScratch,
                            ethLen,
                            ptkInstalled,
                            installedHwEnc,
                            exemption
                        );

                        txStatus = UkeWpssWifiTransmitEthFrame(
                            txCtx->Device,
                            txCtx->EthScratch,
                            ethLen,
                            peerBssid,
                            0U,
                            hwEnc,
                            0U,
                            NULL
                        );
                        if (NT_SUCCESS(txStatus)) {
                            InterlockedIncrement(&devCtx->TxFramesOk);
                        } else {
                            InterlockedIncrement(&devCtx->TxFramesDrop);
                        }
                    }
                }
            }

            /* Only advance fragment ring when packet is NOT ignored (FragmentIndex is undefined if Ignore==1!) */
            fragRing->BeginIndex = NetRingAdvanceIndex(fragRing, fragIdx, (INT32)pkt->FragmentCount);
        }

        pktIdx = NetRingIncrementIndex(pktRing, pktIdx);
    }

    pktRing->BeginIndex = pktIdx;
    pktRing->NextIndex  = pktIdx;
    fragRing->NextIndex = fragRing->BeginIndex;
}

static void NTAPI UkeWifiEvtTxQueueCancel(_In_ NETPACKETQUEUE PacketQueue)
{
    PUKE_WIFI_TX_QUEUE_CTX txCtx = UkeWifiGetTxQueueCtx(PacketQueue);
    NET_RING *pktRing = NetRingCollectionGetPacketRing(txCtx->Rings);
    NET_RING *fragRing = NetRingCollectionGetFragmentRing(txCtx->Rings);

    while (pktRing->BeginIndex != pktRing->EndIndex) {
        NET_PACKET *pkt = NetRingGetPacketAtIndex(pktRing, pktRing->BeginIndex);
        pkt->Ignore = 1U;
        pktRing->BeginIndex = NetRingIncrementIndex(pktRing, pktRing->BeginIndex);
    }
    pktRing->NextIndex   = pktRing->BeginIndex;
    fragRing->BeginIndex = fragRing->EndIndex;
    fragRing->NextIndex  = fragRing->BeginIndex;
}

static void NTAPI UkeWifiEvtTxQueueSetNotificationEnabled(
    _In_ NETPACKETQUEUE PacketQueue,
    _In_ BOOLEAN NotificationEnabled
)
{
    PUKE_WIFI_TX_QUEUE_CTX txCtx = UkeWifiGetTxQueueCtx(PacketQueue);
    if (txCtx != NULL && txCtx->Device != NULL) {
        PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(txCtx->Device);
        InterlockedOr(&devCtx->QueueFlags, NotificationEnabled ? 0x20L : 0x40L);
    }
}

static void NTAPI UkeWifiEvtRxQueueAdvance(_In_ NETPACKETQUEUE PacketQueue)
{
    PUKE_WIFI_RX_QUEUE_CTX rxCtx = UkeWifiGetRxQueueCtx(PacketQueue);
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(rxCtx->Device);
    InterlockedOr(&devCtx->QueueFlags, 0x10L);
    NET_RING *pktRing = NetRingCollectionGetPacketRing(rxCtx->Rings);
    NET_RING *fragRing = NetRingCollectionGetFragmentRing(rxCtx->Rings);
    UINT8 curBssid[6];
    KIRQL stateIrql;

    if (devCtx->RxRing == NULL) {
        return;
    }

    KeAcquireSpinLock(&devCtx->StateLock, &stateIrql);
    RtlCopyMemory(curBssid, devCtx->ConnectedBssid, 6U);
    KeReleaseSpinLock(&devCtx->StateLock, stateIrql);

    while (pktRing->BeginIndex != pktRing->EndIndex && fragRing->BeginIndex != fragRing->EndIndex) {
        NET_FRAGMENT *frag = NetRingGetFragmentAtIndex(fragRing, fragRing->BeginIndex);
        NET_FRAGMENT_VIRTUAL_ADDRESS *fva = NetExtensionGetFragmentVirtualAddress(&rxCtx->VirtualAddrExt, fragRing->BeginIndex);
        UINT32 cap = (UINT32)frag->Capacity;
        UINT32 poppedLen = 0U;
        UINT32 dot11Len = 0U;
        int got = 0;
        KIRQL oldIrql;

        if (fva == NULL || fva->VirtualAddress == NULL || cap < 32U) {
            break;
        }

        KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
        got = UkeWifiRxRingPop(devCtx->RxRing, rxCtx->RxScratch, (UINT32)sizeof(rxCtx->RxScratch), &poppedLen);
        KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);

        if (got == 0 || poppedLen < 14U) {
            break;
        }

        if (UkeWifiEthTo80211Data(
                rxCtx->RxScratch,
                poppedLen,
                curBssid,
                rxCtx->RxSeqNum++,
                (UINT8 *)fva->VirtualAddress,
                cap,
                &dot11Len) == 0 ||
            dot11Len < 32U) {
            continue;
        }

        frag->Offset      = 0U;
        frag->ValidLength = dot11Len;

        NET_PACKET *pkt = NetRingGetPacketAtIndex(pktRing, pktRing->BeginIndex);
        /* Leave Layout zeroed so NetAdapterCx NxInitializePacketLayout -> Layer2::ParseIeee80211Layout fills L2/L3/L4 cleanly */
        RtlZeroMemory(&pkt->Layout, sizeof(pkt->Layout));
        pkt->FragmentIndex = fragRing->BeginIndex;
        pkt->FragmentCount = 1U;
        pkt->Ignore        = 0U;

        fragRing->BeginIndex = NetRingIncrementIndex(fragRing, fragRing->BeginIndex);
        fragRing->NextIndex  = fragRing->BeginIndex;
        pktRing->BeginIndex  = NetRingIncrementIndex(pktRing, pktRing->BeginIndex);
        pktRing->NextIndex   = pktRing->BeginIndex;
        InterlockedIncrement(&devCtx->RxFramesDelivered);
    }
}

static void NTAPI UkeWifiEvtRxQueueCancel(_In_ NETPACKETQUEUE PacketQueue)
{
    PUKE_WIFI_RX_QUEUE_CTX rxCtx = UkeWifiGetRxQueueCtx(PacketQueue);
    NET_RING *pktRing = NetRingCollectionGetPacketRing(rxCtx->Rings);
    NET_RING *fragRing = NetRingCollectionGetFragmentRing(rxCtx->Rings);

    while (pktRing->BeginIndex != pktRing->EndIndex) {
        NET_PACKET *pkt = NetRingGetPacketAtIndex(pktRing, pktRing->BeginIndex);
        pkt->Ignore = 1U;
        pkt->FragmentCount = 0U;
        pktRing->BeginIndex = NetRingIncrementIndex(pktRing, pktRing->BeginIndex);
    }
    fragRing->BeginIndex = fragRing->EndIndex;
}

static void NTAPI UkeWifiEvtRxQueueSetNotificationEnabled(
    _In_ NETPACKETQUEUE PacketQueue,
    _In_ BOOLEAN NotificationEnabled
)
{
    PUKE_WIFI_RX_QUEUE_CTX rxCtx = UkeWifiGetRxQueueCtx(PacketQueue);
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(rxCtx->Device);
    InterlockedOr(&devCtx->QueueFlags, 0x10L);

    InterlockedExchange(&rxCtx->NotificationEnabled, NotificationEnabled ? 1L : 0L);
    if (NotificationEnabled) {
        InterlockedOr(&devCtx->QueueFlags, 0x04L);
    }

    if (NotificationEnabled && devCtx->RxRing != NULL) {
        KIRQL oldIrql;
        UINT32 pending;
        KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
        pending = UkeWifiRxRingCount(devCtx->RxRing);
        KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);
        if (pending > 0U) {
            NetRxQueueNotifyMoreReceivedPacketsAvailable(PacketQueue);
        }
    }
}

static VOID NTAPI UkeWifiEvtTxQueueCleanup(_In_ WDFOBJECT QueueObject)
{
    PUKE_WIFI_TX_QUEUE_CTX txCtx = UkeWifiGetTxQueueCtx((NETPACKETQUEUE)QueueObject);
    if (txCtx != NULL && txCtx->Adapter != NULL) {
        PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx(txCtx->Adapter);
        if (adapCtx != NULL && adapCtx->TxQueue == (NETPACKETQUEUE)QueueObject) {
            adapCtx->TxQueue = NULL;
        }
    }
}

static VOID NTAPI UkeWifiEvtRxQueueCleanup(_In_ WDFOBJECT QueueObject)
{
    PUKE_WIFI_RX_QUEUE_CTX rxCtx = UkeWifiGetRxQueueCtx((NETPACKETQUEUE)QueueObject);
    if (rxCtx != NULL && rxCtx->Device != NULL && rxCtx->Adapter != NULL) {
        PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(rxCtx->Device);
        PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx(rxCtx->Adapter);
        KIRQL oldIrql;

        InterlockedExchange(&rxCtx->NotificationEnabled, 0L);
        if (devCtx != NULL) {
            KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
            if (adapCtx != NULL && adapCtx->RxQueue == (NETPACKETQUEUE)QueueObject) {
                adapCtx->RxQueue = NULL;
            }
            KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);
        }
    }
}

static VOID NTAPI UkeWifiEvtAdapterCleanup(_In_ WDFOBJECT AdapterObject)
{
    PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx((NETADAPTER)AdapterObject);
    if (adapCtx != NULL && adapCtx->Device != NULL) {
        PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(adapCtx->Device);
        if (devCtx != NULL) {
            KIRQL oldIrql;
            KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
            adapCtx->RxQueue = NULL;
            if (devCtx->StaAdapter == (NETADAPTER)AdapterObject) {
                devCtx->StaAdapter = NULL;
            }
            KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);
        }
    }
}

static NTSTATUS NTAPI UkeWifiEvtCreateTxQueue(
    _In_ NETADAPTER Adapter,
    _Inout_ NETTXQUEUE_INIT *TxQueueInit
)
{
    PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx(Adapter);
    NET_PACKET_QUEUE_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attrs;
    NETPACKETQUEUE queue = NULL;
    PUKE_WIFI_TX_QUEUE_CTX txCtx;
    NET_EXTENSION_QUERY query;
    NTSTATUS status;

    NET_PACKET_QUEUE_CONFIG_INIT(
        &cfg,
        UkeWifiEvtTxQueueAdvance,
        UkeWifiEvtTxQueueSetNotificationEnabled,
        UkeWifiEvtTxQueueCancel
    );

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_WIFI_TX_QUEUE_CTX);
    attrs.EvtCleanupCallback = UkeWifiEvtTxQueueCleanup;
    status = NetTxQueueCreate(TxQueueInit, &attrs, &cfg, &queue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    txCtx = UkeWifiGetTxQueueCtx(queue);
    RtlZeroMemory(txCtx, sizeof(*txCtx));
    txCtx->Device  = adapCtx->Device;
    txCtx->Adapter = Adapter;
    txCtx->Rings   = NetTxQueueGetRingCollection(queue);

    NET_EXTENSION_QUERY_INIT(
        &query,
        NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,
        NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_VERSION_1,
        NetExtensionTypeFragment
    );
    NetTxQueueGetExtension(queue, &query, &txCtx->VirtualAddrExt);

    NET_EXTENSION_QUERY_INIT(
        &query,
        NET_PACKET_EXTENSION_WIFI_EXEMPTION_ACTION_NAME,
        NET_PACKET_EXTENSION_WIFI_EXEMPTION_ACTION_VERSION_1,
        NetExtensionTypePacket
    );
    NetTxQueueGetExtension(queue, &query, &txCtx->ExemptionExt);
    txCtx->HasExemptionExt = (txCtx->ExemptionExt.Enabled != FALSE) ? TRUE : FALSE;

    adapCtx->TxQueue = queue;
    InterlockedOr(&UkeWifiGetDevCtx(adapCtx->Device)->QueueFlags, 0x01L);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI UkeWifiEvtCreateRxQueue(
    _In_ NETADAPTER Adapter,
    _Inout_ NETRXQUEUE_INIT *RxQueueInit
)
{
    PUKE_WIFI_ADAPTER_CTX adapCtx = UkeWifiGetAdapterCtx(Adapter);
    NET_PACKET_QUEUE_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attrs;
    NETPACKETQUEUE queue = NULL;
    PUKE_WIFI_RX_QUEUE_CTX rxCtx;
    NET_EXTENSION_QUERY query;
    NTSTATUS status;

    NET_PACKET_QUEUE_CONFIG_INIT(
        &cfg,
        UkeWifiEvtRxQueueAdvance,
        UkeWifiEvtRxQueueSetNotificationEnabled,
        UkeWifiEvtRxQueueCancel
    );

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_WIFI_RX_QUEUE_CTX);
    attrs.EvtCleanupCallback = UkeWifiEvtRxQueueCleanup;
    status = NetRxQueueCreate(RxQueueInit, &attrs, &cfg, &queue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    rxCtx = UkeWifiGetRxQueueCtx(queue);
    RtlZeroMemory(rxCtx, sizeof(*rxCtx));
    rxCtx->Device  = adapCtx->Device;
    rxCtx->Adapter = Adapter;
    rxCtx->Rings   = NetRxQueueGetRingCollection(queue);

    NET_EXTENSION_QUERY_INIT(
        &query,
        NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,
        NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_VERSION_1,
        NetExtensionTypeFragment
    );
    NetRxQueueGetExtension(queue, &query, &rxCtx->VirtualAddrExt);

    {
        PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(adapCtx->Device);
        KIRQL oldIrql;
        KeAcquireSpinLock(&devCtx->RxRingLock, &oldIrql);
        adapCtx->RxQueue = queue;
        KeReleaseSpinLock(&devCtx->RxRingLock, oldIrql);
        InterlockedOr(&devCtx->QueueFlags, 0x02L);
    }
    return STATUS_SUCCESS;
}

/* =========================================================================
 * WiFiCx Adapter Creation & Static Capability Registration
 * ========================================================================= */

static void NTAPI UkeWifiEvtSetReceiveFilter(
    _In_ NETADAPTER Adapter,
    _In_ NETRECEIVEFILTER ReceiveFilter
)
{
    UNREFERENCED_PARAMETER(Adapter);
    UNREFERENCED_PARAMETER(ReceiveFilter);
}

static NTSTATUS NTAPI UkeWifiEvtCreateAdapter(
    _In_ WDFDEVICE Device,
    _Inout_ NETADAPTER_INIT *AdapterInit
)
{
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(Device);
    NET_ADAPTER_DATAPATH_CALLBACKS dpCallbacks;
    WDF_OBJECT_ATTRIBUTES attrs;
    NETADAPTER adapter = NULL;
    PUKE_WIFI_ADAPTER_CTX adapCtx;
    NET_ADAPTER_LINK_LAYER_CAPABILITIES llCaps;
    NET_ADAPTER_LINK_LAYER_ADDRESS macAddr;
    NET_ADAPTER_TX_CAPABILITIES txCaps;
    NET_ADAPTER_RX_CAPABILITIES rxCaps;
    NET_ADAPTER_RECEIVE_FILTER_CAPABILITIES rfCaps;
    NET_ADAPTER_LINK_STATE linkState;
    NTSTATUS status;

    NET_ADAPTER_DATAPATH_CALLBACKS_INIT(
        &dpCallbacks,
        UkeWifiEvtCreateTxQueue,
        UkeWifiEvtCreateRxQueue
    );
    NetAdapterInitSetDatapathCallbacks(AdapterInit, &dpCallbacks);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_WIFI_ADAPTER_CTX);
    attrs.EvtCleanupCallback = UkeWifiEvtAdapterCleanup;
    status = NetAdapterCreate(AdapterInit, &attrs, &adapter);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    adapCtx = UkeWifiGetAdapterCtx(adapter);
    RtlZeroMemory(adapCtx, sizeof(*adapCtx));
    adapCtx->Device  = Device;
    adapCtx->Adapter = adapter;

    status = WifiAdapterInitialize(adapter);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    NET_ADAPTER_LINK_LAYER_CAPABILITIES_INIT(&llCaps, 1201000000ULL, 1201000000ULL);
    NetAdapterSetLinkLayerCapabilities(adapter, &llCaps);
    NetAdapterSetLinkLayerMtuSize(adapter, 1500U);

    UkeWpssWifiGetPermanentMac(Device, devCtx->PermanentMac);
    NET_ADAPTER_LINK_LAYER_ADDRESS_INIT(&macAddr, 6U, devCtx->PermanentMac);
    NetAdapterSetPermanentLinkLayerAddress(adapter, &macAddr);
    NetAdapterSetCurrentLinkLayerAddress(adapter, &macAddr);

    NET_ADAPTER_TX_CAPABILITIES_INIT(&txCaps, 1U);
    txCaps.MappingRequirement = NetMemoryMappingRequirementNone;
    txCaps.FragmentRingNumberOfElementsHint = 512U;

    NET_ADAPTER_RX_CAPABILITIES_INIT_SYSTEM_MANAGED(&rxCaps, UKE_WIFI_RX_MAX_FRAME_BYTES, 1U);
    rxCaps.FragmentRingNumberOfElementsHint = 512U;

    NetAdapterSetDataPathCapabilities(adapter, &txCaps, &rxCaps);

    NET_ADAPTER_RECEIVE_FILTER_CAPABILITIES_INIT(&rfCaps, UkeWifiEvtSetReceiveFilter);
    rfCaps.SupportedPacketFilters =
        NetPacketFilterFlagDirected |
        NetPacketFilterFlagMulticast |
        NetPacketFilterFlagAllMulticast |
        NetPacketFilterFlagBroadcast |
        NetPacketFilterFlagPromiscuous;
    rfCaps.MaximumMulticastAddresses = 32U;
    NetAdapterSetReceiveFilterCapabilities(adapter, &rfCaps);

    NET_ADAPTER_LINK_STATE_INIT_DISCONNECTED(&linkState);
    NetAdapterSetLinkState(adapter, &linkState);

    devCtx->StaAdapter = adapter;

    status = NetAdapterStart(adapter);
    if (!NT_SUCCESS(status)) {
        devCtx->StaAdapter = NULL;
        return status;
    }

    UkeWpssWifiWriteDiag(L"WifiAdapterStarted", 1U);

    /* WiFiCx 1.2 does NOT send WDI_TASK_OPEN; kick off async WPSS hardware boot right away */
    if (devCtx->CmdWorkItem != NULL) {
        UKE_WIFI_CMD_NODE *bootNode = (UKE_WIFI_CMD_NODE *)ExAllocatePool2(
            POOL_FLAG_NON_PAGED,
            sizeof(UKE_WIFI_CMD_NODE),
            UKE_WIFI_POOL_TAG
        );
        if (bootNode != NULL) {
            KIRQL oldIrql;
            RtlZeroMemory(bootNode, sizeof(*bootNode));
            bootNode->MessageId = UKE_WIFI_INTERNAL_BOOT;
            bootNode->IsTask    = TRUE;
            KeAcquireSpinLock(&devCtx->CmdListLock, &oldIrql);
            InsertTailList(&devCtx->CmdListHead, &bootNode->Link);
            KeReleaseSpinLock(&devCtx->CmdListLock, oldIrql);
            WdfWorkItemEnqueue(devCtx->CmdWorkItem);
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS UkeWifiRegisterCapabilities(_In_ WDFDEVICE Device)
{
    NTSTATUS status;

    /* 1. Device Capabilities */
    WIFI_DEVICE_CAPABILITIES devCaps;
    WIFI_DEVICE_CAPABILITIES_INIT(&devCaps);
    devCaps.HardwareRadioState           = TRUE;
    devCaps.SoftwareRadioState           = TRUE;
    RtlCopyMemory(devCaps.FirmwareVersion, "QCA6750-WPSS-UKE", 17U);
    devCaps.ActionFramesSupported        = FALSE;
    devCaps.NumRxStreams                 = 2U;
    devCaps.NumTxStreams                 = 2U;
    devCaps.Support_eCSA                 = FALSE;
    devCaps.MACAddressRandomization      = FALSE;
    devCaps.BluetoothCoexistenceSupport  = WDI_BLUETOOTH_COEXISTENCE_UNKNOWN;
    devCaps.SupportsNonWdiOidRequests    = FALSE;
    devCaps.FastTransitionSupported      = FALSE;
    devCaps.MU_MIMOSupported             = TRUE;
    devCaps.BSSTransitionSupported       = FALSE;
    devCaps.SAEAuthenticationSupported   = FALSE; /* Use WPA2-PSK on WPA2/WPA3 transition APs */
    devCaps.MBOSupported                 = FALSE;
    devCaps.BeaconReportsImplemented     = FALSE;
    devCaps.NumRadios                    = 1U;

    status = WifiDeviceSetDeviceCapabilities(Device, &devCaps);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* 2. Station Capabilities (Open + WPA2-PSK / RSNA-PSK + AES-CCMP + TKIP + BIP) */
    static DOT11_AUTH_CIPHER_PAIR kUnicastPairs[] = {
        { DOT11_AUTH_ALGO_80211_OPEN, DOT11_CIPHER_ALGO_NONE },
        { DOT11_AUTH_ALGO_RSNA_PSK,   DOT11_CIPHER_ALGO_CCMP },
        { DOT11_AUTH_ALGO_RSNA,       DOT11_CIPHER_ALGO_CCMP },
        { DOT11_AUTH_ALGO_WPA_PSK,    DOT11_CIPHER_ALGO_CCMP },
        { DOT11_AUTH_ALGO_WPA_PSK,    DOT11_CIPHER_ALGO_TKIP },
        { DOT11_AUTH_ALGO_RSNA_PSK,   DOT11_CIPHER_ALGO_TKIP },
    };
    static DOT11_AUTH_CIPHER_PAIR kMulticastMgmtPairs[] = {
        { DOT11_AUTH_ALGO_RSNA_PSK,   DOT11_CIPHER_ALGO_BIP },
        { DOT11_AUTH_ALGO_RSNA,       DOT11_CIPHER_ALGO_BIP },
    };

    WIFI_STATION_CAPABILITIES staCaps;
    WIFI_STATION_CAPABILITIES_INIT(&staCaps);
    staCaps.ScanSSIDListSize              = 16U;
    staCaps.DesiredSSIDListSize           = 1U;
    staCaps.PrivacyExemptionListSize      = 16U;
    staCaps.KeyMappingTableSize           = 32U;
    staCaps.DefaultKeyTableSize           = 4U;
    staCaps.WEPKeyValueMaxLength          = 13U;
    staCaps.MaxNumPerSTA                  = 4U;
    staCaps.SupportedQOSFlags             = 1U;
    staCaps.HostFIPSModeImplemented       = 0U;
    staCaps.MFPCapable                    = 0U;
    staCaps.AutoPowerSaveMode             = FALSE;
    staCaps.BSSListCachemanagement        = FALSE;
    staCaps.ConnectBSSSelectionOverride   = TRUE;
    staCaps.MaxNetworkOffloadListSize     = 0U;
    staCaps.NumSupportedUnicastAlgorithms       = RTL_NUMBER_OF(kUnicastPairs);
    staCaps.UnicastAlgorithmsList               = kUnicastPairs;
    staCaps.NumSupportedMulticastDataAlgorithms = RTL_NUMBER_OF(kUnicastPairs);
    staCaps.MulticastDataAlgorithmsList         = kUnicastPairs;
    staCaps.NumSupportedMulticastMgmtAlgorithms = RTL_NUMBER_OF(kMulticastMgmtPairs);
    staCaps.MulticastMgmtAlgorithmsList         = kMulticastMgmtPairs;

    status = WifiDeviceSetStationCapabilities(Device, &staCaps);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* 3. Band Capabilities (2.4 GHz ch 1..13 + 5 GHz standard 20/40/80 MHz channels, Wi-Fi 6 HE enabled) */
    static WDI_PHY_TYPE kPhy24[] = { WDI_PHY_TYPE_HRDSSS, WDI_PHY_TYPE_ERP, WDI_PHY_TYPE_HT, WDI_PHY_TYPE_HE };
    static WDI_PHY_TYPE kPhy50[] = { WDI_PHY_TYPE_OFDM, WDI_PHY_TYPE_HT, WDI_PHY_TYPE_VHT, WDI_PHY_TYPE_HE };
    static UINT32 kBw24[] = { 20U, 40U };
    static UINT32 kBw50[] = { 20U, 40U, 80U };
    static WDI_CHANNEL_MAPPING_ENTRY kChan24[] = {
        {  1U, 2412U }, {  2U, 2417U }, {  3U, 2422U }, {  4U, 2427U },
        {  5U, 2432U }, {  6U, 2437U }, {  7U, 2442U }, {  8U, 2447U },
        {  9U, 2452U }, { 10U, 2457U }, { 11U, 2462U }, { 12U, 2467U },
        { 13U, 2472U },
    };
    static WDI_CHANNEL_MAPPING_ENTRY kChan50[] = {
        {  36U, 5180U }, {  40U, 5200U }, {  44U, 5220U }, {  48U, 5240U },
        {  52U, 5260U }, {  56U, 5280U }, {  60U, 5300U }, {  64U, 5320U },
        { 100U, 5500U }, { 104U, 5520U }, { 108U, 5540U }, { 112U, 5560U },
        { 116U, 5580U }, { 132U, 5660U }, { 136U, 5680U }, { 140U, 5700U },
        { 149U, 5745U }, { 153U, 5765U }, { 157U, 5785U }, { 161U, 5805U },
        { 165U, 5825U },
    };

    WIFI_BAND_INFO bands[2];
    RtlZeroMemory(bands, sizeof(bands));
    bands[0].BandID              = WDI_BAND_ID_2400;
    bands[0].BandState           = TRUE;
    bands[0].NumValidPhyTypes    = RTL_NUMBER_OF(kPhy24);
    bands[0].ValidPhyTypeList    = kPhy24;
    bands[0].NumValidChannelTypes = RTL_NUMBER_OF(kChan24);
    bands[0].ValidChannelTypes   = kChan24;
    bands[0].NumChannelWidths    = RTL_NUMBER_OF(kBw24);
    bands[0].ChannelWidthList    = kBw24;

    bands[1].BandID              = WDI_BAND_ID_5000;
    bands[1].BandState           = TRUE;
    bands[1].NumValidPhyTypes    = RTL_NUMBER_OF(kPhy50);
    bands[1].ValidPhyTypeList    = kPhy50;
    bands[1].NumValidChannelTypes = RTL_NUMBER_OF(kChan50);
    bands[1].ValidChannelTypes   = kChan50;
    bands[1].NumChannelWidths    = RTL_NUMBER_OF(kBw50);
    bands[1].ChannelWidthList    = kBw50;

    WIFI_BAND_CAPABILITIES bandCaps;
    WIFI_BAND_CAPABILITIES_INIT(&bandCaps);
    bandCaps.NumBands     = 2U;
    bandCaps.BandInfoList = bands;

    status = WifiDeviceSetBandCapabilities(Device, &bandCaps);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* 4. PHY Capabilities (11b, 11g, 11a, 11n, 11ac, 11ax HE) */
    static const UINT16 kRatesB[]   = { 2U, 4U, 11U, 22U };
    static const UINT16 kRatesG[]   = { 2U, 4U, 11U, 22U, 12U, 18U, 24U, 36U, 48U, 72U, 96U, 108U };
    static const UINT16 kRatesA[]   = { 12U, 18U, 24U, 36U, 48U, 72U, 96U, 108U };
    const UINT8 kTxRxFlag = (UINT8)(WDI_DATA_RATE_TX_RATE | WDI_DATA_RATE_RX_RATE);

    WIFI_PHY_INFO *phys = (WIFI_PHY_INFO *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(WIFI_PHY_INFO) * 6U,
        UKE_WIFI_POOL_TAG
    );
    if (phys == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    phys[0].PhyType = WDI_PHY_TYPE_HRDSSS;
    phys[0].NumberDataRateEntries = RTL_NUMBER_OF(kRatesB);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesB); ++r) {
        phys[0].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[0].DataRateList[r].DataRateValue = kRatesB[r];
    }

    phys[1].PhyType = WDI_PHY_TYPE_ERP;
    phys[1].NumberDataRateEntries = RTL_NUMBER_OF(kRatesG);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesG); ++r) {
        phys[1].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[1].DataRateList[r].DataRateValue = kRatesG[r];
    }

    phys[2].PhyType = WDI_PHY_TYPE_OFDM;
    phys[2].NumberDataRateEntries = RTL_NUMBER_OF(kRatesA);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesA); ++r) {
        phys[2].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[2].DataRateList[r].DataRateValue = kRatesA[r];
    }

    phys[3].PhyType = WDI_PHY_TYPE_HT;
    phys[3].NumberDataRateEntries = RTL_NUMBER_OF(kRatesG);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesG); ++r) {
        phys[3].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[3].DataRateList[r].DataRateValue = kRatesG[r];
    }

    phys[4].PhyType = WDI_PHY_TYPE_VHT;
    phys[4].NumberDataRateEntries = RTL_NUMBER_OF(kRatesA);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesA); ++r) {
        phys[4].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[4].DataRateList[r].DataRateValue = kRatesA[r];
    }

    phys[5].PhyType = WDI_PHY_TYPE_HE;
    phys[5].NumberDataRateEntries = RTL_NUMBER_OF(kRatesG);
    for (UINT32 r = 0U; r < RTL_NUMBER_OF(kRatesG); ++r) {
        phys[5].DataRateList[r].DataRateFlag  = kTxRxFlag;
        phys[5].DataRateList[r].DataRateValue = kRatesG[r];
    }

    WIFI_PHY_CAPABILITIES phyCaps;
    WIFI_PHY_CAPABILITIES_INIT(&phyCaps);
    phyCaps.NumPhyTypes = 6U;
    phyCaps.PhyInfoList = phys;

    status = WifiDeviceSetPhyCapabilities(Device, &phyCaps);
    ExFreePoolWithTag(phys, UKE_WIFI_POOL_TAG);
    return status;
}

/* =========================================================================
 * Cleanup & Lifecycle Hooks Exported to uke_wpss.c
 * ========================================================================= */

static VOID UkeWifiDrainPendingCmds(_In_ PUKE_WIFI_DEV_CTX DevCtx)
{
    for (;;) {
        UKE_WIFI_CMD_NODE *node = NULL;
        KIRQL oldIrql;

        KeAcquireSpinLock(&DevCtx->CmdListLock, &oldIrql);
        if (!IsListEmpty(&DevCtx->CmdListHead)) {
            PLIST_ENTRY entry = RemoveHeadList(&DevCtx->CmdListHead);
            node = CONTAINING_RECORD(entry, UKE_WIFI_CMD_NODE, Link);
        }
        KeReleaseSpinLock(&DevCtx->CmdListLock, oldIrql);

        if (node == NULL) {
            break;
        }
        if (node->PendingRequest != NULL) {
            WifiRequestComplete(node->PendingRequest, STATUS_CANCELLED, 0U);
            node->PendingRequest = NULL;
        }
        ExFreePoolWithTag(node, UKE_WIFI_POOL_TAG);
    }
}

static VOID NTAPI UkeWifiEvtDevCtxCleanup(_In_ WDFOBJECT DeviceObject)
{
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx((WDFDEVICE)DeviceObject);
    if (devCtx == NULL) {
        return;
    }

    UkeWpssWifiRegisterCallbacks(devCtx->Device, NULL, NULL, NULL, NULL);
    UkeWifiStopPollThread(devCtx);
    UkeWifiDrainPendingCmds(devCtx);

    if (devCtx->BssCache != NULL) {
        ExFreePoolWithTag(devCtx->BssCache, UKE_WIFI_POOL_TAG);
        devCtx->BssCache = NULL;
    }
    if (devCtx->RxRing != NULL) {
        ExFreePoolWithTag(devCtx->RxRing, UKE_WIFI_POOL_TAG);
        devCtx->RxRing = NULL;
    }
}

extern "C" NTSTATUS UkeWifiOnDeviceInit(_Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status;

    status = NetDeviceInitConfig(DeviceInit);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = WifiDeviceInitConfig(DeviceInit);
    return status;
}

extern "C" NTSTATUS UkeWifiOnDeviceCreated(_In_ WDFDEVICE Device)
{
    WDF_OBJECT_ATTRIBUTES attrs;
    PUKE_WIFI_DEV_CTX devCtx = NULL;
    WDF_WORKITEM_CONFIG wiCfg;
    WIFI_DEVICE_CONFIG wifiCfg;
    NTSTATUS status;

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_WIFI_DEV_CTX);
    attrs.EvtCleanupCallback = UkeWifiEvtDevCtxCleanup;
    status = WdfObjectAllocateContext(Device, &attrs, (PVOID *)&devCtx);
    if (!NT_SUCCESS(status) || devCtx == NULL) {
        return status;
    }

    RtlZeroMemory(devCtx, sizeof(*devCtx));
    devCtx->Device          = Device;
    devCtx->SoftwareRadioOn = TRUE;
    devCtx->HardwareRadioOn = TRUE;
    KeInitializeSpinLock(&devCtx->CmdListLock);
    InitializeListHead(&devCtx->CmdListHead);
    KeInitializeSpinLock(&devCtx->StateLock);
    KeInitializeSpinLock(&devCtx->BssLock);
    KeInitializeSpinLock(&devCtx->RxRingLock);
    KeInitializeEvent(&devCtx->PollStopEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&devCtx->PollWakeEvent, SynchronizationEvent, FALSE);

    devCtx->BssCache = (UKE_WIFI_BSS_CACHE *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(UKE_WIFI_BSS_CACHE),
        UKE_WIFI_POOL_TAG
    );
    devCtx->RxRing = (UKE_WIFI_RX_RING *)ExAllocatePool2(
        POOL_FLAG_NON_PAGED,
        sizeof(UKE_WIFI_RX_RING),
        UKE_WIFI_POOL_TAG
    );
    if (devCtx->BssCache == NULL || devCtx->RxRing == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    UkeWifiBssCacheReset(devCtx->BssCache);
    UkeWifiRxRingReset(devCtx->RxRing);

    WDF_WORKITEM_CONFIG_INIT(&wiCfg, UkeWifiEvtCmdWorkItem);
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = Device;
    status = WdfWorkItemCreate(&wiCfg, &attrs, &devCtx->CmdWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WIFI_DEVICE_CONFIG_INIT(
        &wifiCfg,
        WDI_VERSION_LATEST,
        UkeWifiEvtSendCommand,
        UkeWifiEvtCreateAdapter,
        NULL
    );

    status = WifiDeviceInitialize(Device, &wifiCfg);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    devCtx->OsWdiVersion = WifiDeviceGetOsWdiVersion(Device);
    if (devCtx->OsWdiVersion == 0U) {
        devCtx->OsWdiVersion = WDI_VERSION_LATEST;
    }

    UkeWpssWifiRegisterCallbacks(
        Device,
        UkeWifiOnMgmtRxFromHw,
        UkeWifiOnRxEthFromHw,
        UkeWifiOnTxCompFromHw,
        devCtx
    );

    return STATUS_SUCCESS;
}

extern "C" NTSTATUS UkeWifiOnPrepareHardware(_In_ WDFDEVICE Device)
{
    return UkeWifiRegisterCapabilities(Device);
}

extern "C" VOID UkeWifiOnReleaseHardware(_In_ WDFDEVICE Device)
{
    PUKE_WIFI_DEV_CTX devCtx = UkeWifiGetDevCtx(Device);
    if (devCtx != NULL) {
        UkeWifiStopPollThread(devCtx);
        if (devCtx->CmdWorkItem != NULL) {
            WdfWorkItemFlush(devCtx->CmdWorkItem);
        }
        UkeWifiDrainPendingCmds(devCtx);
        if (devCtx->StackOpened) {
            UkeWpssWifiShutdownStack(Device);
            devCtx->StackOpened = FALSE;
        }
    }
}
