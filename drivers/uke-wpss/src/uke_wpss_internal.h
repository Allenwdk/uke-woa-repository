// SPDX-License-Identifier: MIT
#pragma once

/*
 * Internal kernel-mode bridge between uke_wpss.c (KMDF HW / PIL / SMMU / QMI / CE / DP / WMI)
 * and uke_wpss_wificx.cpp (Windows 11 WiFiCx 1.2 + NetAdapterCx 2.5 adapter layer).
 *
 * Lock hierarchy (strictly ordered, NEVER invert):
 *   1. UkeWpssWifiLock (WDFWAITLOCK, PASSIVE_LEVEL)
 *   2. DpTxLock        (KSPIN_LOCK,  DISPATCH_LEVEL)
 *   3. RxRingLock / BssLock (KSPIN_LOCK, DISPATCH_LEVEL)
 */

#ifdef UKE_KERNEL_BUILD

#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <ntddk.h>
#include <wdf.h>
#pragma warning(pop)

#include "uke_wpss_dp.h"
#include "uke_wpss_wmi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*PFN_UKE_WIFI_ON_MGMT_RX)(
    void *CbCtx,
    UINT16 FrameCtrl,
    UINT32 FreqMhz,
    INT32 RssiDbm,
    const UINT8 *FrameBuf,
    UINT32 FrameLen
);

typedef void (*PFN_UKE_WIFI_ON_RX_ETH)(
    void *CbCtx,
    const UINT8 *EthFrame,
    UINT32 FrameLen,
    const UKE_DP_RX_META *Meta
);

typedef void (*PFN_UKE_WIFI_ON_TX_COMP)(
    void *CbCtx,
    UINT32 SwCookie,
    UINT32 ReleaseStatus
);

/* --- Hooks called BY uke_wpss.c INTO uke_wpss_wificx.cpp --- */
NTSTATUS UkeWifiOnDeviceInit(_Inout_ PWDFDEVICE_INIT DeviceInit);
NTSTATUS UkeWifiOnDeviceCreated(_In_ WDFDEVICE Device);
NTSTATUS UkeWifiOnPrepareHardware(_In_ WDFDEVICE Device);
VOID     UkeWifiOnReleaseHardware(_In_ WDFDEVICE Device);

/* --- Operations called BY uke_wpss_wificx.cpp INTO uke_wpss.c --- */
VOID UkeWpssWifiRegisterCallbacks(
    _In_ WDFDEVICE Device,
    _In_opt_ PFN_UKE_WIFI_ON_MGMT_RX OnMgmtRx,
    _In_opt_ PFN_UKE_WIFI_ON_RX_ETH OnRxEth,
    _In_opt_ PFN_UKE_WIFI_ON_TX_COMP OnTxComp,
    _In_opt_ void *CbCtx
);

/* Full WPSS boot (PowerOn -> PIL -> SMMU -> QMI Mission -> WMI Init + DP UMAC/HTT + TxPools) */
NTSTATUS UkeWpssWifiBootStack(_In_ WDFDEVICE Device);

/* Clean WPSS shutdown (WMI/DP/CE/QMI/SMMU/PIL/Power) */
VOID UkeWpssWifiShutdownStack(_In_ WDFDEVICE Device);

/* Control-path lock (PASSIVE_LEVEL only) */
VOID UkeWpssWifiLock(_In_ WDFDEVICE Device);
VOID UkeWpssWifiUnlock(_In_ WDFDEVICE Device);

/* Accessors (caller holds UkeWpssWifiLock for WMI/DP control ops) */
UKE_WMI_CTX  *UkeWpssWifiGetWmiCtx(_In_ WDFDEVICE Device);
UKE_DP_STATE *UkeWpssWifiGetDpState(_In_ WDFDEVICE Device);
BOOLEAN       UkeWpssWifiIsStackReady(_In_ WDFDEVICE Device);
VOID          UkeWpssWifiGetPermanentMac(_In_ WDFDEVICE Device, _Out_writes_bytes_(6) UINT8 OutMac[6]);
UINT64        UkeWpssWifiGetTimeUs(_In_ WDFDEVICE Device);

/* Poll WMI RX (CE2) + HTT RX (CE1) + REO RX + WBM TX completions (PASSIVE_LEVEL) */
UINT32 UkeWpssWifiPollOnce(_In_ WDFDEVICE Device);

/* Transmit an Ethernet II frame via TCL_DATA[0] (safe at <= DISPATCH_LEVEL!) */
NTSTATUS UkeWpssWifiTransmitEthFrame(
    _In_ WDFDEVICE Device,
    _In_reads_bytes_(FrameLen) const UINT8 *EthFrame,
    _In_ UINT32 FrameLen,
    _In_reads_bytes_(6) const UINT8 PeerBssid[6],
    _In_ UINT8 VdevId,
    _In_ UINT8 EncryptType,
    _In_ UINT8 Tid,
    _Out_opt_ UINT32 *OutTxCookie
);

/* Write WiFiCx diagnostic DWORD into Parameters\Diag (NEVER ZwFlushKey) */
VOID UkeWpssWifiWriteDiag(_In_ PCWSTR Name, _In_ ULONG Value);

/* Check if WPSS watchdog IRQ has fired */
BOOLEAN UkeWpssWifiIsWdogFired(_In_ WDFDEVICE Device);

/* Append full DP/SMMU/WDOG/SMEM-CrashReason X-ray snapshot to C:\UkeDrivers\wpss_diag.txt (PASSIVE_LEVEL) */
VOID UkeWpssWifiDumpDiagLog(
    _In_ WDFDEVICE Device,
    _In_ PCSTR Tag,
    _In_ ULONG Param1,
    _In_ ULONG Param2,
    _In_ ULONG TxOk,
    _In_ ULONG TxDrop,
    _In_ ULONG RxQueued,
    _In_ ULONG RxDelivered,
    _In_ ULONG QueueFlags,
    _In_reads_opt_(CmdHistCount) const UINT16 *CmdHist,
    _In_ ULONG CmdHistCount
);

#ifdef __cplusplus
}
#endif

#endif /* UKE_KERNEL_BUILD */
