// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#pragma warning(pop)

#include <uke/spmi_bus_if.h>
#include "uke_pmic_rtc_hw.h"

/* Exported by ntoskrnl.lib, absent from WDK 10.0.26100 ntddk.h. */
_IRQL_requires_(PASSIVE_LEVEL)
NTSYSAPI NTSTATUS NTAPI ZwSetSystemTime(
    _In_opt_ PLARGE_INTEGER SystemTime,
    _Out_opt_ PLARGE_INTEGER PreviousTime
);

#define UKE_RTC_ANCHOR_REFRESH_SEC 86400U
#define UKE_RTC_VALUE_VALID        L"OffsetValid"
#define UKE_RTC_VALUE_OFFSET       L"UtcOffset100ns"
#define UKE_RTC_VALUE_ANCHOR       L"AnchorRawSec"

typedef struct _UKE_RTC_CTX {
    WDFDEVICE              Device;
    WDFWAITLOCK            DataLock;
    UKE_SPMI_BUS_INTERFACE SpmiIf;
    BOOLEAN                HasSpmiIf;
    volatile LONG          InD0;
    volatile LONG          DeviceReady;
    volatile LONG          PowerStarted;

    WDFWORKITEM            SyncWorkItem;
    PVOID                  TimeRegistration;
    PVOID                  PowerRegistration;
    volatile LONG          SelfSetInProgress;
    volatile LONG          SystemSleepSeen;
    volatile LONG          SyncPending;
    volatile LONG          AnchorPending;

    WDFKEY                 ParametersKey;
    BOOLEAN                OffsetValid;
    uke_i64                UtcOffset100ns;
    ULONG                  AnchorRawSec;

    ULONG                  DiagStep;
    UKE_PMIC_RTC_STATUS    Status;
    ULONG                  SyncApplyCount;
    ULONG                  AnchorSaveCount;
    uke_i64                LastSyncDeltaSec;
    NTSTATUS               LastSyncStatus;
    NTSTATUS               LastAnchorStatus;
} UKE_RTC_CTX, *PUKE_RTC_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_RTC_CTX, UkeRtcGetCtx);

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD UkeRtcEvtDeviceAdd;
static EVT_WDF_DEVICE_PREPARE_HARDWARE UkeRtcEvtPrepareHardware;
static EVT_WDF_DEVICE_RELEASE_HARDWARE UkeRtcEvtReleaseHardware;
static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL UkeRtcEvtIoDeviceControl;
static EVT_WDF_WORKITEM UkeRtcEvtSyncWorkItem;
static CALLBACK_FUNCTION UkeRtcTimeChanged;
static CALLBACK_FUNCTION UkeRtcPowerChanged;

_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS UkeRtcLoadAnchor(_Inout_ UKE_RTC_CTX *Ctx)
{
    UNICODE_STRING name;
    ULONG valid, raw, length, type;
    uke_i64 offset, ticks;
    NTSTATUS status;

    Ctx->OffsetValid = FALSE;
    Ctx->UtcOffset100ns = 0;
    Ctx->AnchorRawSec = 0U;

    RtlInitUnicodeString(&name, UKE_RTC_VALUE_VALID);
    status = WdfRegistryQueryULong(Ctx->ParametersKey, &name, &valid);
    if (!NT_SUCCESS(status) || valid == 0U) {
        return status;
    }
    if (valid != 1U) {
        return STATUS_DATA_ERROR;
    }
    RtlInitUnicodeString(&name, UKE_RTC_VALUE_ANCHOR);
    status = WdfRegistryQueryULong(Ctx->ParametersKey, &name, &raw);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    RtlInitUnicodeString(&name, UKE_RTC_VALUE_OFFSET);
    status = WdfRegistryQueryValue(Ctx->ParametersKey, &name, sizeof(offset),
                                   &offset, &length, &type);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    if (type != REG_QWORD || length != sizeof(offset)) {
        return STATUS_OBJECT_TYPE_MISMATCH;
    }

    ticks = (uke_i64)raw * UKE_RTC_TICKS_PER_SEC;
    if (offset < UKE_RTC_MIN_VALID_FILETIME - ticks || offset > UKE_RTC_MAX_VALID_FILETIME - ticks) {
        return STATUS_DATA_ERROR;
    }

    Ctx->UtcOffset100ns = offset;
    Ctx->AnchorRawSec = raw;
    Ctx->OffsetValid = TRUE;
    return STATUS_SUCCESS;
}

_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS UkeRtcSaveAnchorLocked(_Inout_ UKE_RTC_CTX *Ctx)
{
    const ULONG raw = Ctx->Status.RawSeconds;
    UNICODE_STRING validName, name;
    LARGE_INTEGER nowUtc;
    uke_i64 newOffset;
    NTSTATUS status;

    KeQuerySystemTimePrecise(&nowUtc);
    if (!UkePmicRtcComputeOffset(nowUtc.QuadPart, raw, &newOffset)) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Ctx->OffsetValid && raw >= Ctx->AnchorRawSec &&
        raw - Ctx->AnchorRawSec < UKE_RTC_ANCHOR_REFRESH_SEC &&
        newOffset > Ctx->UtcOffset100ns - UKE_RTC_TICKS_PER_SEC &&
        newOffset < Ctx->UtcOffset100ns + UKE_RTC_TICKS_PER_SEC) {
        return STATUS_SUCCESS;
    }

    /* Invalidate first so a partial update cannot pair two different samples. */
    RtlInitUnicodeString(&validName, UKE_RTC_VALUE_VALID);
    status = WdfRegistryAssignULong(Ctx->ParametersKey, &validName, 0U);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    Ctx->OffsetValid = FALSE;
    RtlInitUnicodeString(&name, UKE_RTC_VALUE_OFFSET);
    status = WdfRegistryAssignValue(Ctx->ParametersKey, &name, REG_QWORD,
                                    sizeof(newOffset), &newOffset);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    RtlInitUnicodeString(&name, UKE_RTC_VALUE_ANCHOR);
    status = WdfRegistryAssignULong(Ctx->ParametersKey, &name, raw);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = WdfRegistryAssignULong(Ctx->ParametersKey, &validName, 1U);
    if (NT_SUCCESS(status)) {
        Ctx->UtcOffset100ns = newOffset;
        Ctx->AnchorRawSec = raw;
        Ctx->OffsetValid = TRUE;
        Ctx->AnchorSaveCount++;
    }
    return status;
}

typedef struct _UKE_RTC_PARAM_ENTRY {
    PCWSTR Name;
    ULONG  Value;
} UKE_RTC_PARAM_ENTRY;

_IRQL_requires_(PASSIVE_LEVEL)
static VOID UkeRtcPublishTelemetry(_In_ const UKE_RTC_CTX *Ctx)
{
    const UKE_RTC_PARAM_ENTRY entries[] = {
        { L"DiagStep",          Ctx->DiagStep },
        { L"RtcApid",           Ctx->Status.RtcApid },
        { L"RtcOwner",          Ctx->Status.RtcOwner },
        { L"RtcCtrlReg",        Ctx->Status.CtrlReg },
        { L"RtcEnabled",        Ctx->Status.Enabled },
        { L"InitialSeconds",    Ctx->Status.InitialSeconds },
        { L"LastSeconds",       Ctx->Status.RawSeconds },
        { L"ReadCount",         Ctx->Status.ReadCount },
        { L"RolloverRetries",   Ctx->Status.RolloverRetries },
        { L"ReadErrors",        Ctx->Status.ReadErrors },
        { UKE_RTC_VALUE_VALID,  Ctx->OffsetValid },
        { UKE_RTC_VALUE_ANCHOR, Ctx->AnchorRawSec },
        { L"SyncApplyCount",    Ctx->SyncApplyCount },
        { L"AnchorSaveCount",   Ctx->AnchorSaveCount },
        { L"LastSyncStatus",    (ULONG)Ctx->LastSyncStatus },
        { L"LastAnchorStatus",  (ULONG)Ctx->LastAnchorStatus }
    };
    uke_i64 delta = Ctx->LastSyncDeltaSec;
    WDFKEY diagKey;
    UNICODE_STRING name;
    ULONG i;

    RtlInitUnicodeString(&name, L"Diag");
    if (!NT_SUCCESS(WdfRegistryCreateKey(Ctx->ParametersKey, &name, KEY_SET_VALUE,
            REG_OPTION_VOLATILE, NULL, WDF_NO_OBJECT_ATTRIBUTES, &diagKey))) {
        return;
    }
    for (i = 0U; i < ARRAYSIZE(entries); ++i) {
        RtlInitUnicodeString(&name, entries[i].Name);
        (void)WdfRegistryAssignULong(diagKey, &name, entries[i].Value);
    }
    RtlInitUnicodeString(&name, L"LastSyncDeltaSec");
    (void)WdfRegistryAssignValue(diagKey, &name, REG_QWORD, sizeof(delta), &delta);
    WdfRegistryClose(diagKey);
}

typedef struct _UKE_RTC_SPMI_READ_WRAP {
    const UKE_RTC_CTX *Ctx;
    NTSTATUS           LastStatus;
} UKE_RTC_SPMI_READ_WRAP;

static int UkeRtcSpmiReadCallback(
    _Inout_ void *rawCtx,
    _In_ uke_u8 regOff,
    _Out_writes_bytes_(len) uke_u8 *outBuf,
    _In_ uke_u32 len
)
{
    UKE_RTC_SPMI_READ_WRAP *wrap = (UKE_RTC_SPMI_READ_WRAP *)rawCtx;
    NTSTATUS st;

    if (wrap == NULL || wrap->Ctx == NULL || !wrap->Ctx->HasSpmiIf || wrap->Ctx->SpmiIf.ReadBytes == NULL) {
        return -1;
    }

    st = wrap->Ctx->SpmiIf.ReadBytes(
        wrap->Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_RTC_SID,
        UKE_RTC_PERIPH,
        regOff,
        outBuf,
        len
    );
    wrap->LastStatus = st;
    return NT_SUCCESS(st) ? 0 : -1;
}

static NTSTATUS UkeRtcRefreshLocked(_Inout_ UKE_RTC_CTX *Ctx, _In_ BOOLEAN IsInitial)
{
    UKE_RTC_SPMI_READ_WRAP wrap;
    uke_u8 ctrlByte = 0U;
    uke_u32 secs = 0U;
    int retried = 0;
    NTSTATUS st;
    int rc;

    if (!Ctx->HasSpmiIf || Ctx->SpmiIf.ReadBytes == NULL) {
        Ctx->Status.ReadErrors++;
        return STATUS_DEVICE_NOT_READY;
    }

    st = Ctx->SpmiIf.ReadBytes(
        Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_RTC_SID,
        UKE_RTC_PERIPH,
        UKE_RTC_REG_CTRL,
        &ctrlByte,
        1U
    );
    if (!NT_SUCCESS(st)) {
        Ctx->Status.ReadErrors++;
        return st;
    }

    Ctx->Status.CtrlReg = (uke_u32)ctrlByte;
    Ctx->Status.Enabled = (uke_u32)UkePmicRtcIsEnabled(ctrlByte);

    wrap.Ctx = Ctx;
    wrap.LastStatus = STATUS_SUCCESS;
    rc = UkePmicRtcReadSeconds(UkeRtcSpmiReadCallback, &wrap, &secs, &retried);
    if (rc != 0) {
        Ctx->Status.ReadErrors++;
        return NT_SUCCESS(wrap.LastStatus) ? STATUS_IO_DEVICE_ERROR : wrap.LastStatus;
    }

    Ctx->Status.RawSeconds = secs;
    if (IsInitial) {
        Ctx->Status.InitialSeconds = secs;
    }
    if (retried != 0) {
        Ctx->Status.RolloverRetries++;
    }
    Ctx->Status.ReadCount++;
    return STATUS_SUCCESS;
}

_IRQL_requires_(PASSIVE_LEVEL)
static VOID UkeRtcSyncLocked(_Inout_ UKE_RTC_CTX *Ctx)
{
    LARGE_INTEGER nowUtc, target;
    uke_i64 delta;

    KeQuerySystemTimePrecise(&nowUtc);
    if (!UkePmicRtcComputeSyncTarget(Ctx->OffsetValid, Ctx->UtcOffset100ns,
            Ctx->AnchorRawSec, Ctx->Status.RawSeconds, nowUtc.QuadPart, &target.QuadPart, &delta)) {
        return;
    }

    InterlockedExchange(&Ctx->SelfSetInProgress, 1);
    Ctx->LastSyncStatus = ZwSetSystemTime(&target, NULL);
    InterlockedExchange(&Ctx->SelfSetInProgress, 0);
    Ctx->SyncApplyCount++;
    Ctx->LastSyncDeltaSec = delta;
}

_IRQL_requires_(PASSIVE_LEVEL)
static VOID UkeRtcProcessPendingLocked(_Inout_ UKE_RTC_CTX *Ctx)
{
    /* Take both requests before sampling. A later notification queues
     * another pass with its own fresh RTC reading. */
    const LONG sync = InterlockedExchange(&Ctx->SyncPending, 0);
    const LONG anchor = InterlockedExchange(&Ctx->AnchorPending, 0);

    if (!sync && !anchor) {
        return;
    }
    if (NT_SUCCESS(UkeRtcRefreshLocked(Ctx, FALSE)) && Ctx->Status.Enabled) {
        if (sync && Ctx->OffsetValid) {
            UkeRtcSyncLocked(Ctx);
        }
        if (anchor || (sync && !Ctx->OffsetValid)) {
            Ctx->LastAnchorStatus = UkeRtcSaveAnchorLocked(Ctx);
        }
    }
    UkeRtcPublishTelemetry(Ctx);
}

static VOID UkeRtcEvtSyncWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(WdfWorkItemGetParentObject(WorkItem));
    NTSTATUS status;

    /* StopIdle(TRUE) must run outside DataLock and after the first D0Entry.
     * Leave work pending during an Sx transition for the resume notification. */
    if (!ReadAcquire(&ctx->DeviceReady) || !ReadAcquire(&ctx->PowerStarted) ||
        ReadAcquire(&ctx->SystemSleepSeen)) {
        return;
    }
    status = WdfDeviceStopIdle(ctx->Device, TRUE);
    if (!NT_SUCCESS(status)) {
        return;
    }

    WdfWaitLockAcquire(ctx->DataLock, NULL);
    if (ReadAcquire(&ctx->DeviceReady) && ReadAcquire(&ctx->InD0) &&
        !ReadAcquire(&ctx->SystemSleepSeen)) {
        UkeRtcProcessPendingLocked(ctx);
    }
    WdfWaitLockRelease(ctx->DataLock);
    WdfDeviceResumeIdle(ctx->Device);
}

_Use_decl_annotations_
static VOID UkeRtcTimeChanged(PVOID CallbackContext, PVOID Argument1, PVOID Argument2)
{
    PUKE_RTC_CTX ctx = (PUKE_RTC_CTX)CallbackContext;
    UNREFERENCED_PARAMETER(Argument1);
    UNREFERENCED_PARAMETER(Argument2);

    NT_ASSERT(ctx != NULL);
    if (ReadAcquire(&ctx->SelfSetInProgress)) {
        return;
    }
    InterlockedExchange(&ctx->AnchorPending, 1);
    WdfWorkItemEnqueue(ctx->SyncWorkItem);
}

_Use_decl_annotations_
static VOID UkeRtcPowerChanged(PVOID CallbackContext, PVOID Argument1, PVOID Argument2)
{
    PUKE_RTC_CTX ctx = (PUKE_RTC_CTX)CallbackContext;

    NT_ASSERT(ctx != NULL);
    if ((ULONG_PTR)Argument1 != PO_CB_SYSTEM_STATE_LOCK) {
        return;
    }
    if (Argument2 == NULL) {
        InterlockedExchange(&ctx->SystemSleepSeen, 1);
    } else if ((ULONG_PTR)Argument2 == 1U && InterlockedExchange(&ctx->SystemSleepSeen, 0) != 0) {
        InterlockedExchange(&ctx->SyncPending, 1);
        WdfWorkItemEnqueue(ctx->SyncWorkItem);
    }
}

_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS UkeRtcRegisterCallback(
    _Inout_ UKE_RTC_CTX *Ctx,
    _In_z_ PCWSTR Name,
    _In_ PCALLBACK_FUNCTION Callback,
    _Outptr_ PVOID *Registration
)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    PCALLBACK_OBJECT object;
    NTSTATUS status;

    RtlInitUnicodeString(&path, Name);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ExCreateCallback(&object, &attributes, FALSE, TRUE);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    *Registration = ExRegisterCallback(object, Callback, Ctx);
    ObDereferenceObject(object);
    return *Registration != NULL ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS UkeRtcReadAlarmStatusLocked(
    _In_ const UKE_RTC_CTX *Ctx,
    _Out_ UKE_PMIC_RTC_ALARM_STATUS *Alarm)
{
    ULONG apid;
    UINT8 owner;
    UINT8 irqStatus;
    UINT8 irqEnable;
    NTSTATUS status;

    if (!Ctx->HasSpmiIf || Ctx->SpmiIf.ReadBytes == NULL || Ctx->SpmiIf.FindApid == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    status = Ctx->SpmiIf.FindApid(Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_RTC_SID, UKE_RTC_ALARM_PERIPH, &apid, &owner);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = Ctx->SpmiIf.ReadBytes(Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_RTC_SID, UKE_RTC_ALARM_PERIPH, UKE_RTC_ALARM_IRQ_RT_STS, &irqStatus, 1U);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = Ctx->SpmiIf.ReadBytes(Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_RTC_SID, UKE_RTC_ALARM_PERIPH, UKE_RTC_ALARM_IRQ_EN_SET, &irqEnable, 1U);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    Alarm->Version = UKE_PMIC_RTC_ALARM_STATUS_VERSION;
    Alarm->AlarmApid = apid;
    Alarm->AlarmOwner = owner;
    Alarm->IrqAsserted = (irqStatus & UKE_RTC_ALARM_IRQ_BIT) != 0U;
    Alarm->IrqEnabled = (irqEnable & UKE_RTC_ALARM_IRQ_BIT) != 0U;
    return STATUS_SUCCESS;
}

static VOID UkeRtcEvtIoDeviceControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode
)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(WdfIoQueueGetDevice(Queue));
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR info = 0;

    UNREFERENCED_PARAMETER(InputBufferLength);
    UNREFERENCED_PARAMETER(OutputBufferLength);

    /* The power-managed queue drains before D0Exit. */
    if (!UkeRtcAccessAllowed(ctx->HasSpmiIf, ReadAcquire(&ctx->InD0))) {
        WdfRequestComplete(Request, STATUS_DEVICE_NOT_READY);
        return;
    }
    if (IoControlCode == IOCTL_UKE_RTC_GET_STATUS) {
        UKE_PMIC_RTC_STATUS *outStatus = NULL;
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(UKE_PMIC_RTC_STATUS), (PVOID *)&outStatus, NULL);
        if (NT_SUCCESS(status)) {
            WdfWaitLockAcquire(ctx->DataLock, NULL);
            status = UkeRtcRefreshLocked(ctx, FALSE);
            *outStatus = ctx->Status;
            UkeRtcPublishTelemetry(ctx);
            WdfWaitLockRelease(ctx->DataLock);

            if (NT_SUCCESS(status)) {
                info = sizeof(UKE_PMIC_RTC_STATUS);
            }
        }
    } else if (IoControlCode == IOCTL_UKE_RTC_GET_ALARM_STATUS) {
        UKE_PMIC_RTC_ALARM_STATUS *alarm;
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*alarm), (PVOID *)&alarm, NULL);
        if (NT_SUCCESS(status)) {
            WdfWaitLockAcquire(ctx->DataLock, NULL);
            status = UkeRtcReadAlarmStatusLocked(ctx, alarm);
            WdfWaitLockRelease(ctx->DataLock);
            if (NT_SUCCESS(status)) {
                info = sizeof(*alarm);
            }
        }
    }

    WdfRequestCompleteWithInformation(Request, status, info);
}

static NTSTATUS UkeRtcEvtPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(Device);
    NTSTATUS status;

    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    status = WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(Device),
        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_CREATE_SUB_KEY, WDF_NO_OBJECT_ATTRIBUTES, &ctx->ParametersKey);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    ctx->LastAnchorStatus = UkeRtcLoadAnchor(ctx);
    ctx->DiagStep = 1U;
    RtlZeroMemory(&ctx->Status, sizeof(ctx->Status));
    ctx->Status.Version = UKE_PMIC_RTC_STATUS_VERSION;
    ctx->Status.RtcApid = 0xFFFFFFFFU;
    ctx->Status.RtcOwner = 0xFFU;

    status = WdfFdoQueryForInterface(
        Device,
        &GUID_UKE_SPMI_BUS_INTERFACE,
        (PINTERFACE)&ctx->SpmiIf,
        (USHORT)sizeof(ctx->SpmiIf),
        UKE_SPMI_BUS_INTERFACE_VERSION,
        NULL
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }
    ctx->HasSpmiIf = TRUE;

    if (ctx->SpmiIf.FindApid != NULL) {
        ULONG apid = 0xFFFFFFFFU;
        UINT8 owner = 0xFFU;
        if (NT_SUCCESS(ctx->SpmiIf.FindApid(
                ctx->SpmiIf.InterfaceHeader.Context,
                UKE_RTC_SID,
                UKE_RTC_PERIPH,
                &apid,
                &owner))) {
            ctx->Status.RtcApid = apid;
            ctx->Status.RtcOwner = (uke_u32)owner;
        }
    }

    WdfWaitLockAcquire(ctx->DataLock, NULL);
    status = UkeRtcRefreshLocked(ctx, TRUE);
    WdfWaitLockRelease(ctx->DataLock);

    if (NT_SUCCESS(status)) {
        status = UkeRtcRegisterCallback(ctx, L"\\Callback\\SetSystemTime",
                                        UkeRtcTimeChanged, &ctx->TimeRegistration);
    }
    if (NT_SUCCESS(status)) {
        status = UkeRtcRegisterCallback(ctx, L"\\Callback\\PowerState",
                                        UkeRtcPowerChanged, &ctx->PowerRegistration);
    }
    ctx->DiagStep = NT_SUCCESS(status) ? 2U : 99U;
    UkeRtcPublishTelemetry(ctx);
    if (NT_SUCCESS(status)) {
        InterlockedExchange(&ctx->DeviceReady, 1);
    }
    return status;
}

static NTSTATUS UkeRtcEvtReleaseHardware(_In_ WDFDEVICE Device, _In_ WDFCMRESLIST ResourcesTranslated)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    /* KMDF also calls ReleaseHardware after a partial PrepareHardware. */
    InterlockedExchange(&ctx->DeviceReady, 0);
    if (ctx->PowerRegistration != NULL) {
        ExUnregisterCallback(ctx->PowerRegistration);
        ctx->PowerRegistration = NULL;
    }
    if (ctx->TimeRegistration != NULL) {
        ExUnregisterCallback(ctx->TimeRegistration);
        ctx->TimeRegistration = NULL;
    }
    WdfWorkItemFlush(ctx->SyncWorkItem);
    InterlockedExchange(&ctx->PowerStarted, 0);
    InterlockedExchange(&ctx->SystemSleepSeen, 0);
    InterlockedExchange(&ctx->SyncPending, 0);
    InterlockedExchange(&ctx->AnchorPending, 0);

    if (ctx->HasSpmiIf) {
        if (ctx->SpmiIf.InterfaceHeader.InterfaceDereference != NULL) {
            ctx->SpmiIf.InterfaceHeader.InterfaceDereference(ctx->SpmiIf.InterfaceHeader.Context);
        }
        RtlZeroMemory(&ctx->SpmiIf, sizeof(ctx->SpmiIf));
        ctx->HasSpmiIf = FALSE;
    }
    if (ctx->ParametersKey != NULL) {
        UkeRtcPublishTelemetry(ctx);
        WdfRegistryClose(ctx->ParametersKey);
        ctx->ParametersKey = NULL;
    }
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_D0_ENTRY UkeRtcEvtD0Entry;
static NTSTATUS UkeRtcEvtD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE Previous)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(Device);
    LONG resumed;

    if (!ctx->HasSpmiIf) { return STATUS_DEVICE_NOT_READY; }
    InterlockedExchange(&ctx->InD0, TRUE);
    InterlockedExchange(&ctx->PowerStarted, 1);
    resumed = InterlockedExchange(&ctx->SystemSleepSeen, 0);
    if (Previous == WdfPowerDeviceD3Final || resumed) {
        InterlockedExchange(&ctx->SyncPending, 1);
        WdfWorkItemEnqueue(ctx->SyncWorkItem);
    }
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_D0_EXIT UkeRtcEvtD0Exit;
static NTSTATUS UkeRtcEvtD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE Target)
{
    PUKE_RTC_CTX ctx = UkeRtcGetCtx(Device);

    /* Never wait for work here. Ordinary idle D3 still permits StopIdle. */
    InterlockedExchange(&ctx->InD0, FALSE);
    if (Target == WdfPowerDeviceD3Final) {
        InterlockedExchange(&ctx->PowerStarted, 0);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS UkeRtcEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCfg;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_IO_QUEUE_CONFIG qCfg;
    WDF_WORKITEM_CONFIG workCfg;
    WDFDEVICE device;
    PUKE_RTC_CTX ctx;
    UNICODE_STRING symLink;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCfg);
    pnpCfg.EvtDeviceD0Entry = UkeRtcEvtD0Entry;
    pnpCfg.EvtDeviceD0Exit = UkeRtcEvtD0Exit;
    pnpCfg.EvtDevicePrepareHardware = UkeRtcEvtPrepareHardware;
    pnpCfg.EvtDeviceReleaseHardware = UkeRtcEvtReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCfg);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_RTC_CTX);
    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = UkeRtcGetCtx(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = device;

    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    status = WdfWaitLockCreate(&attrs, &ctx->DataLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_WORKITEM_CONFIG_INIT(&workCfg, UkeRtcEvtSyncWorkItem);
    workCfg.AutomaticSerialization = FALSE;
    status = WdfWorkItemCreate(&workCfg, &attrs, &ctx->SyncWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS idle;
    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS_INIT(&idle, IdleCannotWakeFromS0);
    idle.DxState = PowerDeviceD3;
    idle.IdleTimeout = 5000U;
    idle.IdleTimeoutType = SystemManagedIdleTimeoutWithHint;
    status = WdfDeviceAssignS0IdleSettings(device, &idle);
    if (!NT_SUCCESS(status)) { return status; }
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qCfg, WdfIoQueueDispatchSequential);
    qCfg.PowerManaged = WdfTrue;
    qCfg.EvtIoDeviceControl = UkeRtcEvtIoDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfIoQueueCreate(device, &qCfg, &attrs, NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlInitUnicodeString(&symLink, L"\\DosDevices\\UkePmicRtc");
    (VOID)WdfDeviceCreateSymbolicLink(device, &symLink);

    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, UkeRtcEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
