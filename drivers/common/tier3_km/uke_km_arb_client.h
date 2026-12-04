// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 3 Kernel-Mode Client Helper for uke-soc-arb.sys (PASSIVE_LEVEL attach/detach).
 * Discovers GUID_DEVINTERFACE_UKE_SOC_ARB, queries GUID_UKE_SOC_ARB_INTERFACE via
 * IRP_MN_QUERY_INTERFACE, and registers a client handle.
 *
 * Strictly enforces Single Active Owner: if uke-soc-arb.sys is absent, returns
 * STATUS_DEVICE_NOT_READY (callers MUST NOT fall back to unsynchronized legacy MMIO).
 */

#include <ntddk.h>
#include "../include/uke/soc_arb_if.h"

typedef struct _UKE_ARB_CLIENT_SESSION {
    PFILE_OBJECT          FileObj;
    PDEVICE_OBJECT        TargetDevObj;
    UKE_SOC_ARB_INTERFACE If;
    UKE_ARB_CLIENT_HANDLE ClientHandle;
    BOOLEAN               Connected;
} UKE_ARB_CLIENT_SESSION, *PUKE_ARB_CLIENT_SESSION;

static inline NTSTATUS UkeArbClientQueryInterface(
    _In_ PDEVICE_OBJECT TargetDev,
    _Out_ PUKE_SOC_ARB_INTERFACE OutIf
)
{
    KEVENT event;
    IO_STATUS_BLOCK iosb;
    PIRP irp;
    PIO_STACK_LOCATION sp;
    NTSTATUS status;

    if (TargetDev == NULL || OutIf == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(OutIf, sizeof(*OutIf));
    KeInitializeEvent(&event, NotificationEvent, FALSE);

    irp = IoBuildSynchronousFsdRequest(
        IRP_MJ_PNP,
        TargetDev,
        NULL,
        0U,
        NULL,
        &event,
        &iosb
    );
    if (irp == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = IRP_MJ_PNP;
    sp->MinorFunction = IRP_MN_QUERY_INTERFACE;
    sp->Parameters.QueryInterface.InterfaceType = &GUID_UKE_SOC_ARB_INTERFACE;
    sp->Parameters.QueryInterface.Size = (USHORT)sizeof(*OutIf);
    sp->Parameters.QueryInterface.Version = (USHORT)UKE_SOC_ARB_INTERFACE_VERSION;
    sp->Parameters.QueryInterface.Interface = &OutIf->InterfaceHeader;
    sp->Parameters.QueryInterface.InterfaceSpecificData = NULL;

    status = IoCallDriver(TargetDev, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        status = iosb.Status;
    }
    return status;
}

static inline NTSTATUS UkeArbClientConnect(
    _Out_ PUKE_ARB_CLIENT_SESSION Session,
    _In_ const GUID *ClientGuid,
    _In_z_ const char *ClientName
)
{
    PZZWSTR symList = NULL;
    UNICODE_STRING symName;
    NTSTATUS status;

    if (Session == NULL || ClientGuid == NULL || ClientName == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RtlZeroMemory(Session, sizeof(*Session));

    status = IoGetDeviceInterfaces(&GUID_DEVINTERFACE_UKE_SOC_ARB, NULL, 0U, &symList);
    if (!NT_SUCCESS(status) || symList == NULL || symList[0] == L'\0') {
        if (symList != NULL) {
            ExFreePool(symList);
        }
        return STATUS_DEVICE_NOT_READY;
    }

    RtlInitUnicodeString(&symName, symList);
    status = IoGetDeviceObjectPointer(
        &symName,
        FILE_READ_DATA | FILE_WRITE_DATA,
        &Session->FileObj,
        &Session->TargetDevObj
    );
    ExFreePool(symList);
    if (!NT_SUCCESS(status)) {
        RtlZeroMemory(Session, sizeof(*Session));
        return STATUS_DEVICE_NOT_READY;
    }

    status = UkeArbClientQueryInterface(Session->TargetDevObj, &Session->If);
    if (!NT_SUCCESS(status) || Session->If.RegisterClient == NULL) {
        ObDereferenceObject(Session->FileObj);
        RtlZeroMemory(Session, sizeof(*Session));
        return STATUS_DEVICE_NOT_READY;
    }

    status = Session->If.RegisterClient(
        Session->If.InterfaceHeader.Context,
        ClientGuid,
        ClientName,
        UKE_SOC_ARB_INTERFACE_VERSION,
        &Session->ClientHandle
    );
    if (!NT_SUCCESS(status)) {
        if (Session->If.InterfaceHeader.InterfaceDereference != NULL) {
            Session->If.InterfaceHeader.InterfaceDereference(Session->If.InterfaceHeader.Context);
        }
        ObDereferenceObject(Session->FileObj);
        RtlZeroMemory(Session, sizeof(*Session));
        return status;
    }

    Session->Connected = TRUE;
    return STATUS_OK;
}

static inline VOID UkeArbClientDisconnect(
    _Inout_ PUKE_ARB_CLIENT_SESSION Session,
    _In_ BOOLEAN DmaConfirmedStopped
)
{
    if (Session == NULL || !Session->Connected) {
        return;
    }
    if (Session->If.UnregisterClient != NULL && Session->ClientHandle != UKE_ARB_INVALID_CLIENT) {
        (VOID)Session->If.UnregisterClient(
            Session->If.InterfaceHeader.Context,
            Session->ClientHandle,
            DmaConfirmedStopped
        );
    }
    if (Session->If.InterfaceHeader.InterfaceDereference != NULL) {
        Session->If.InterfaceHeader.InterfaceDereference(Session->If.InterfaceHeader.Context);
    }
    if (Session->FileObj != NULL) {
        ObDereferenceObject(Session->FileObj);
    }
    RtlZeroMemory(Session, sizeof(*Session));
}
