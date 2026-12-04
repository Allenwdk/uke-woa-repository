// SPDX-License-Identifier: MIT
#pragma once

/*
 * Public cross-driver SPMI PMIC Arbiter v7 Bus Interface (SM7675 / xiaomi-uke).
 * Version 1: ReadBytes / FindApid / GetBusInfo (child PDOs: buttons, rtc, battery).
 * Version 2: Adds WriteBytes + GUID_DEVINTERFACE_UKE_SPMI_BUS for peer clients
 *            (uke-usb-phy PPID 0x072B, uke-wpss PPID 0x00BA) to eliminate H7 races.
 */

#include <ntddk.h>

/* {7A4C8D12-5F31-4E9B-92B4-554B4553504D} */
DEFINE_GUID(
    GUID_UKE_SPMI_BUS_INTERFACE,
    0x7A4C8D12U, 0x5F31U, 0x4E9BU, 0x92U, 0xB4U, 0x55U, 0x4BU, 0x45U, 0x53U, 0x50U, 0x4DU
);

/* {7A4C8D13-5F31-4E9B-92B4-554B4553504D} */
DEFINE_GUID(
    GUID_DEVINTERFACE_UKE_SPMI_BUS,
    0x7A4C8D13U, 0x5F31U, 0x4E9BU, 0x92U, 0xB4U, 0x55U, 0x4BU, 0x45U, 0x53U, 0x50U, 0x4DU
);

#define UKE_SPMI_BUS_INTERFACE_VERSION   1
#define UKE_SPMI_BUS_INTERFACE_VERSION_2 2

typedef NTSTATUS (*PFN_UKE_SPMI_READ_BYTES)(
    _In_ PVOID Context,
    _In_ UINT8 Sid,
    _In_ UINT8 PeriphId,
    _In_ UINT8 RegOff,
    _Out_writes_bytes_(Len) PUINT8 OutBuf,
    _In_ ULONG Len
);

typedef NTSTATUS (*PFN_UKE_SPMI_WRITE_BYTES)(
    _In_ PVOID Context,
    _In_ UINT8 Sid,
    _In_ UINT8 PeriphId,
    _In_ UINT8 RegOff,
    _In_reads_bytes_(Len) const UINT8 *InBuf,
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

typedef struct _UKE_SPMI_BUS_INTERFACE_V2 {
    INTERFACE                 InterfaceHeader;
    PFN_UKE_SPMI_READ_BYTES   ReadBytes;
    PFN_UKE_SPMI_FIND_APID    FindApid;
    PFN_UKE_SPMI_GET_BUS_INFO GetBusInfo;
    PFN_UKE_SPMI_WRITE_BYTES  WriteBytes;
} UKE_SPMI_BUS_INTERFACE_V2, *PUKE_SPMI_BUS_INTERFACE_V2;
