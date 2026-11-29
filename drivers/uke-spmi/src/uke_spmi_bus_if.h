// SPDX-License-Identifier: MIT
#pragma once

#include <ntddk.h>

/* {7A4C8D12-5F31-4E9B-92B4-554B4553504D} */
DEFINE_GUID(
    GUID_UKE_SPMI_BUS_INTERFACE,
    0x7A4C8D12U, 0x5F31U, 0x4E9BU, 0x92U, 0xB4U, 0x55U, 0x4BU, 0x45U, 0x53U, 0x50U, 0x4DU
);

#define UKE_SPMI_BUS_INTERFACE_VERSION 1

typedef NTSTATUS (*PFN_UKE_SPMI_READ_BYTES)(
    _In_ PVOID Context,
    _In_ UINT8 Sid,
    _In_ UINT8 PeriphId,
    _In_ UINT8 RegOff,
    _Out_writes_bytes_(Len) PUINT8 OutBuf,
    _In_ ULONG Len
);

typedef NTSTATUS (*PFN_UKE_SPMI_FIND_APID)(
    _In_ PVOID Context,
    _In_ UINT8 Sid,
    _In_ UINT8 PeriphId,
    _Out_ PULONG OutApid,
    _Out_opt_ PUINT8 OutOwner
);

typedef NTSTATUS (*PFN_UKE_SPMI_GET_BUS_INFO)(
    _In_ PVOID Context,
    _Out_ PULONG OutCoreId,
    _Out_ PULONG OutHwApidCount
);

typedef struct _UKE_SPMI_BUS_INTERFACE {
    INTERFACE                 InterfaceHeader;
    PFN_UKE_SPMI_READ_BYTES   ReadBytes;
    PFN_UKE_SPMI_FIND_APID    FindApid;
    PFN_UKE_SPMI_GET_BUS_INFO GetBusInfo;
} UKE_SPMI_BUS_INTERFACE, *PUKE_SPMI_BUS_INTERFACE;
