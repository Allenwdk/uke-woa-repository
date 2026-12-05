/* SPDX-License-Identifier: MIT
 *
 * uke_pen_hidfix.c - Minimal KMDF lower filter between mshidumdf and WUDFRd
 * (HidOverGatt) for Xiaomi Focus Pen Pro (VID 0x0022 / PID 0x5081).
 *
 * Fixes P81c's malformed 137-byte BLE HID Report Map in-place on
 * IOCTL_HID_GET_REPORT_DESCRIPTOR before hidparse.sys validates it:
 *   05 20 09 20 [09 03] [A1 01] 85 06  ->  05 20 09 20 [A1 01] [09 03] 85 06
 *
 * All other IOCTLs (including hot-path IOCTL_HID_READ_REPORT) pass through
 * via WDF_REQUEST_SEND_OPTION_SEND_AND_FORGET with zero completion overhead.
 */
#pragma warning(push)
#pragma warning(disable: 4324)
#include <ntddk.h>
#include <wdf.h>
#include <hidport.h>
#pragma warning(pop)

#define UKE_P81C_RDESC_LEN 137U

static const UCHAR kP81cBadSeq[10] = {
    0x05U, 0x20U, 0x09U, 0x20U, 0x09U, 0x03U, 0xA1U, 0x01U, 0x85U, 0x06U
};

static const UCHAR kP81cFixedSeq[10] = {
    0x05U, 0x20U, 0x09U, 0x20U, 0xA1U, 0x01U, 0x09U, 0x03U, 0x85U, 0x06U
};

static BOOLEAN UkeHidFixScanAndPatch(_Inout_updates_bytes_(Len) PUCHAR Buf, _In_ SIZE_T Len)
{
    SIZE_T i;
    if (Buf == NULL || Len < UKE_P81C_RDESC_LEN || Len > 1024U) {
        return FALSE;
    }
    for (i = 0; i + sizeof(kP81cBadSeq) <= Len; ++i) {
        if (Buf[i] == 0x05U && RtlEqualMemory(Buf + i, kP81cBadSeq, sizeof(kP81cBadSeq))) {
            RtlCopyMemory(Buf + i, kP81cFixedSeq, sizeof(kP81cFixedSeq));
            return TRUE;
        }
    }
    return FALSE;
}

static VOID EvtReportDescCompletion(
    _In_ WDFREQUEST Request,
    _In_ WDFIOTARGET Target,
    _In_ PWDF_REQUEST_COMPLETION_PARAMS Params,
    _In_ WDFCONTEXT Context)
{
    NTSTATUS status = Params->IoStatus.Status;
    ULONG_PTR info = Params->IoStatus.Information;

    UNREFERENCED_PARAMETER(Target);
    UNREFERENCED_PARAMETER(Context);

    if (NT_SUCCESS(status) && info >= UKE_P81C_RDESC_LEN && info <= 1024U) {
        PIRP irp = WdfRequestWdmGetIrp(Request);
        PUCHAR buf = NULL;
        SIZE_T bufLen = 0;
        WDFMEMORY outMem = NULL;

        if (NT_SUCCESS(WdfRequestRetrieveOutputMemory(Request, &outMem)) && outMem != NULL) {
            buf = (PUCHAR)WdfMemoryGetBuffer(outMem, &bufLen);
        } else if (irp != NULL) {
            if (irp->AssociatedIrp.SystemBuffer != NULL) {
                buf = (PUCHAR)irp->AssociatedIrp.SystemBuffer;
                bufLen = info;
            } else if (irp->MdlAddress != NULL) {
                buf = (PUCHAR)MmGetSystemAddressForMdlSafe(irp->MdlAddress, NormalPagePriority | MdlMappingNoExecute);
                bufLen = info;
            } else if (irp->UserBuffer != NULL && irp->RequestorMode == KernelMode) {
                buf = (PUCHAR)irp->UserBuffer;
                bufLen = info;
            }
        }

        if (buf != NULL && bufLen >= info) {
            (void)UkeHidFixScanAndPatch(buf, info);
        }
    }

    WdfRequestComplete(Request, status);
}

static VOID EvtIoControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    WDFIOTARGET target = WdfDeviceGetIoTarget(device);

    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    if (IoControlCode == IOCTL_HID_GET_REPORT_DESCRIPTOR) {
        WdfRequestFormatRequestUsingCurrentType(Request);
        WdfRequestSetCompletionRoutine(Request, EvtReportDescCompletion, WDF_NO_CONTEXT);
        if (!WdfRequestSend(Request, target, WDF_NO_SEND_OPTIONS)) {
            WdfRequestComplete(Request, WdfRequestGetStatus(Request));
        }
        return;
    }

    {
        WDF_REQUEST_SEND_OPTIONS opts;
        WDF_REQUEST_SEND_OPTIONS_INIT(&opts, WDF_REQUEST_SEND_OPTION_SEND_AND_FORGET);
        if (!WdfRequestSend(Request, target, &opts)) {
            WdfRequestComplete(Request, WdfRequestGetStatus(Request));
        }
    }
}

static NTSTATUS EvtDriverDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDFDEVICE device;
    WDF_IO_QUEUE_CONFIG qCfg;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WdfFdoInitSetFilter(DeviceInit);
    status = WdfDeviceCreate(&DeviceInit, WDF_NO_OBJECT_ATTRIBUTES, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qCfg, WdfIoQueueDispatchParallel);
    qCfg.EvtIoInternalDeviceControl = EvtIoControl;
    qCfg.EvtIoDeviceControl = EvtIoControl;
    return WdfIoQueueCreate(device, &qCfg, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
}

DRIVER_INITIALIZE DriverEntry;

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, EvtDriverDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
