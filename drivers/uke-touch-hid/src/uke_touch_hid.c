// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4324)
#include <ntddk.h>
#include <wdf.h>
#include <reshub.h>
#include <spb.h>
#include <gpio.h>
#include <vhf.h>
#pragma warning(pop)
#include "uke_touch_proto.h"

#define UKE_TOUCH_POOL_TAG       'hcTU'
#define UKE_TOUCH_SPI_BUF_SIZE   (UKE_TOUCH_MAX_SPI_PAYLOAD + UKE_TOUCH_SPI_TURNAROUND)
#define UKE_TOUCH_SPB_TIMEOUT_MS 1500U

typedef struct _UKE_TOUCH_CTX {
    WDFDEVICE       Device;
    WDFINTERRUPT    Interrupt;
    WDFWORKITEM     ReadWorkItem;
    WDFWORKITEM     ProbeWorkItem;
    WDFTIMER        PollTimer;
    WDFWAITLOCK     ReadLock;
    volatile ULONG *TlmmPin54;
    LONG            LastPollIsrCount;
    ULONG           StuckIrqTicks;
    ULONG           PollTriggerCount;
    BOOLEAN         PollFallbackActive;
    VHFHANDLE       VhfHandle;
    BOOLEAN         VhfStarted;
    volatile LONG   DeviceReady;
    volatile LONG   ProbeDone;
    volatile LONG   TrimReady;
    volatile LONG   MissedIrqDuringProbe;

    BOOLEAN         HasSpb;
    LARGE_INTEGER   SpbConnId;
    WDFIOTARGET     SpbTarget;

    BOOLEAN         HasLcdIdGpio;
    LARGE_INTEGER   LcdIdConnId;
    NTSTATUS        LastLcdIdStatus;
    uke_u8          LcdIdValue;

    uke_u32         DetectedChipId;
    BOOLEAN         TrimMatched;
    uke_u32         MatchedProfileIdx;
    NTSTATUS        LastProbeStatus;
    uke_u8          LastTrimBytes[6];

    BOOLEAN         IsCascade;
    uke_u32         EventBufAddr;
    uke_u32         RawPipe0Addr;
    uke_u32         SwrstN8Addr;
    BOOLEAN         FwInfoValid;
    uke_u8          FwVer;
    uke_u16         FwPid;
    uke_u8          FwXNum;
    uke_u8          FwYNum;

    NTSTATUS        FwLoadStatus;
    NTSTATUS        FwDlStatus;
    ULONG           FwDlStage;
    ULONG           FwDlAttempts;
    ULONG           FwCrcFlags;
    ULONG           FwResetState;
    BOOLEAN         FwDownloaded;
    BOOLEAN         FwScanning;

    volatile LONG   IsrCount;
    ULONG           ThpFramesRead;
    ULONG           ThpFramesValid;
    ULONG           ThpStrictOk;
    ULONG           ThpRelaxedOk;
    ULONG           ThpLastCounter;
    ULONG           ThpLastType;
    ULONG           ThpHdrDw[4];
    ULONG           WatchdogResets;
    ULONG           PointChecksumsOk;
    ULONG           PrevContactCount;
    UKE_TOUCH_CONTACT PrevContacts[UKE_TOUCH_MAX_CONTACTS];
    ULONG           ContactsTotal;
    ULONG           LastContactCount;
    ULONG           LastContactX;
    ULONG           LastContactY;
    ULONG           HidReportsSent;
    ULONG           TelemetryFlushCounter;
    BOOLEAN         FirstContactLogged;

    UKE_TOUCH_THP_STATE ThpState;
    UKE_TOUCH_TRACK_CORE *TrackCore;
    uke_u8          SpiTxBuf[UKE_TOUCH_SPI_BUF_SIZE];
    uke_u8          SpiRxBuf[UKE_TOUCH_SPI_BUF_SIZE];
    uke_u8          ThpFrameBuf[UKE_TOUCH_THP_FRAME_SIZE];
    uke_u8          InputReport[UKE_TOUCH_INPUT_REPORT_LEN];
    uke_u16         ScanTicks;
} UKE_TOUCH_CTX, *PUKE_TOUCH_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_TOUCH_CTX, UkeTouchGetCtx);

static VOID UkeTouchFormatResHubPath(LARGE_INTEGER ConnId, WCHAR *OutChars, UNICODE_STRING *OutStr)
{
    static const WCHAR prefix[] = L"\\Device\\RESOURCE_HUB\\";
    static const WCHAR hexDigits[] = L"0123456789abcdef";
    UINT64 val = (UINT64)ConnId.QuadPart;
    ULONG prefixChars = (ULONG)(sizeof(prefix) / sizeof(WCHAR) - 1U);
    ULONG i;

    RtlCopyMemory(OutChars, prefix, prefixChars * sizeof(WCHAR));
    for (i = 0U; i < 16U; ++i) {
        ULONG shift = (15U - i) * 4U;
        OutChars[prefixChars + i] = hexDigits[(val >> shift) & 0xFULL];
    }
    OutChars[prefixChars + 16U] = L'\0';
    OutStr->Buffer = OutChars;
    OutStr->Length = (USHORT)((prefixChars + 16U) * sizeof(WCHAR));
    OutStr->MaximumLength = (USHORT)((prefixChars + 17U) * sizeof(WCHAR));
}

#define UKE_TOUCH_REG_MAX_CHARS 260

enum {
    UKE_TOUCH_STEP_DRIVER_ENTRY    = 1,
    UKE_TOUCH_STEP_DEVICE_ADD      = 2,
    UKE_TOUCH_STEP_VHF_CREATE      = 3,
    UKE_TOUCH_STEP_DEVICE_ADD_OK   = 4,
    UKE_TOUCH_STEP_PREPARE_HW      = 5,
    UKE_TOUCH_STEP_OPEN_SPB        = 6,
    UKE_TOUCH_STEP_PREPARE_HW_OK   = 7,
    UKE_TOUCH_STEP_D0_ENTRY        = 8,
    UKE_TOUCH_STEP_VHF_START       = 9,
    UKE_TOUCH_STEP_D0_ENTRY_OK     = 10,
    UKE_TOUCH_STEP_SELF_MANAGED_OK = 11
};

enum {
    UKE_TOUCH_PREP_PARSE_RES       = 1,
    UKE_TOUCH_PREP_IRQ_CREATE      = 2,
    UKE_TOUCH_PREP_READ_WI_CREATE  = 3,
    UKE_TOUCH_PREP_PROBE_WI_CREATE = 4,
    UKE_TOUCH_PREP_OPEN_SPB        = 5,
    UKE_TOUCH_PREP_OK              = 6
};

enum {
    UKE_TOUCH_PROBE_ENTER          = 1,
    UKE_TOUCH_PROBE_LCD_ID_OPEN    = 2,
    UKE_TOUCH_PROBE_LCD_ID_DONE    = 3,
    UKE_TOUCH_PROBE_ENG_RST        = 4,
    UKE_TOUCH_PROBE_BOOT_RST       = 5,
    UKE_TOUCH_PROBE_TRIM_IO        = 6,
    UKE_TOUCH_PROBE_MMAP_FWINFO    = 7,
    UKE_TOUCH_PROBE_TELEMETRY      = 8,
    UKE_TOUCH_PROBE_DONE           = 9
};

static WCHAR g_UkeTouchSvcPathBuf[UKE_TOUCH_REG_MAX_CHARS + 1];
static UNICODE_STRING g_UkeTouchSvcPath = { 0, 0, NULL };

static VOID UkeTouchInitTelemetryPath(_In_opt_ PUNICODE_STRING RegistryPath)
{
    ULONG byteLen;
    ULONG charCount;
    ULONG i;

    if (RegistryPath == NULL || RegistryPath->Buffer == NULL || RegistryPath->Length == 0) {
        return;
    }

    byteLen = RegistryPath->Length;
    if ((byteLen % (ULONG)sizeof(WCHAR)) != 0U) {
        return;
    }
    charCount = byteLen / (ULONG)sizeof(WCHAR);
    if (charCount == 0 || charCount > UKE_TOUCH_REG_MAX_CHARS) {
        return;
    }

    RtlZeroMemory(g_UkeTouchSvcPathBuf, sizeof(g_UkeTouchSvcPathBuf));
    for (i = 0; i < charCount; i++) {
        g_UkeTouchSvcPathBuf[i] = RegistryPath->Buffer[i];
    }
    g_UkeTouchSvcPathBuf[charCount] = L'\0';

    g_UkeTouchSvcPath.Buffer = g_UkeTouchSvcPathBuf;
    g_UkeTouchSvcPath.Length = (USHORT)(charCount * (ULONG)sizeof(WCHAR));
    g_UkeTouchSvcPath.MaximumLength = (USHORT)((charCount + 1U) * (ULONG)sizeof(WCHAR));
}

static VOID UkeTouchWriteParamDword(_In_ PCWSTR ValueName, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oaSvc;
    OBJECT_ATTRIBUTES oaParams;
    HANDLE svcKey = NULL;
    HANDLE paramsKey = NULL;
    UNICODE_STRING paramsSubkey;
    UNICODE_STRING uValName;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        g_UkeTouchSvcPath.Length == 0 ||
        g_UkeTouchSvcPath.Buffer == NULL) {
        return;
    }

    InitializeObjectAttributes(
        &oaSvc,
        &g_UkeTouchSvcPath,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
        NULL,
        NULL
    );
    status = ZwOpenKey(&svcKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaSvc);
    if (!NT_SUCCESS(status)) {
        return;
    }

    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(
        &oaParams,
        &paramsSubkey,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
        svcKey,
        NULL
    );
    status = ZwCreateKey(
        &paramsKey,
        KEY_SET_VALUE,
        &oaParams,
        0,
        NULL,
        REG_OPTION_NON_VOLATILE,
        NULL
    );
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&uValName, ValueName);
        (void)ZwSetValueKey(paramsKey, &uValName, 0, REG_DWORD, &Value, (ULONG)sizeof(Value));
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static VOID UkeTouchRecordStep(_In_ ULONG Step)
{
    UkeTouchWriteParamDword(L"DiagStep", Step);
}

static VOID UkeTouchRecordFailure(_In_ ULONG Step, _In_ NTSTATUS Status)
{
    UkeTouchWriteParamDword(L"FailStep", Step);
    UkeTouchWriteParamDword(L"LastError", (ULONG)Status);
}

static VOID UkeTouchRecordPrepStep(_In_ ULONG Step)
{
    UkeTouchWriteParamDword(L"PrepStep", Step);
}

static VOID UkeTouchRecordProbeStep(_In_ ULONG Step)
{
    UkeTouchWriteParamDword(L"ProbeStep", Step);
}

static VOID UkeTouchRecordProbeFailure(_In_ ULONG Step, _In_ NTSTATUS Status)
{
    UkeTouchWriteParamDword(L"ProbeFailStep", Step);
    UkeTouchWriteParamDword(L"ProbeLastError", (ULONG)Status);
}

static NTSTATUS UkeTouchOpenResHubTarget(
    WDFDEVICE Device,
    LARGE_INTEGER ConnId,
    ACCESS_MASK DesiredAccess,
    WDFIOTARGET *OutTarget
)
{
    WCHAR pathBuf[48];
    UNICODE_STRING pathStr;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    WDFIOTARGET target = NULL;
    NTSTATUS status;

    UkeTouchFormatResHubPath(ConnId, pathBuf, &pathStr);
    status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, &target);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &pathStr, DesiredAccess);
    openParams.ShareAccess = 0;
    openParams.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    status = WdfIoTargetOpen(target, &openParams);
    if (!NT_SUCCESS(status)) {
        WdfObjectDelete(target);
        return status;
    }

    *OutTarget = target;
    return STATUS_SUCCESS;
}

static VOID UkeTouchDelayMs(_In_ ULONG Ms)
{
    LARGE_INTEGER interval;

    if (Ms == 0U || KeGetCurrentIrql() > APC_LEVEL) {
        return;
    }
    interval.QuadPart = -((LONGLONG)Ms * 10000LL);
    (void)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

static VOID UkeTouchInitTimeoutOpts(_Out_ PWDF_REQUEST_SEND_OPTIONS Opts)
{
    WDF_REQUEST_SEND_OPTIONS_INIT(Opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(Opts, WDF_REL_TIMEOUT_IN_MS(UKE_TOUCH_SPB_TIMEOUT_MS));
}

static BOOLEAN UkeTouchIsFatalBusStatus(_In_ NTSTATUS Status)
{
    return (Status == STATUS_IO_TIMEOUT ||
            Status == STATUS_CANCELLED ||
            Status == STATUS_DEVICE_NOT_CONNECTED ||
            Status == STATUS_NO_SUCH_DEVICE ||
            Status == STATUS_INVALID_DEVICE_STATE ||
            Status == STATUS_IO_DEVICE_ERROR);
}

static NTSTATUS UkeTouchSpiSetPage(PUKE_TOUCH_CTX Ctx, uke_u32 Addr)
{
    uke_u8 pageCmd[3];
    WDF_MEMORY_DESCRIPTOR wrDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;

    if (Ctx == NULL || Ctx->SpbTarget == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    UkeTouchBuildSetPageCmd(Addr, pageCmd);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&wrDesc, pageCmd, sizeof(pageCmd));
    UkeTouchInitTimeoutOpts(&reqOpts);
    return WdfIoTargetSendWriteSynchronously(Ctx->SpbTarget, NULL, &wrDesc, NULL, &reqOpts, NULL);
}

static NTSTATUS UkeTouchSpiWriteAddr(
    PUKE_TOUCH_CTX Ctx,
    uke_u32 Addr,
    const uke_u8 *Payload,
    uke_u32 PayloadLen
)
{
    WDF_MEMORY_DESCRIPTOR wrDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    uke_u32 wireLen = 0U;
    NTSTATUS status;

    if (Ctx == NULL || Ctx->SpbTarget == NULL || Payload == NULL ||
        PayloadLen == 0U || PayloadLen > (sizeof(Ctx->SpiTxBuf) - 1U)) {
        return STATUS_INVALID_PARAMETER;
    }

    status = UkeTouchSpiSetPage(Ctx, Addr);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    UkeTouchPrepareSpiWrite((uke_u8)(Addr & 0x7FU), Payload, PayloadLen, Ctx->SpiTxBuf, &wireLen);
    if (wireLen == 0U || wireLen > sizeof(Ctx->SpiTxBuf)) {
        return STATUS_INVALID_PARAMETER;
    }
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&wrDesc, Ctx->SpiTxBuf, wireLen);
    UkeTouchInitTimeoutOpts(&reqOpts);
    return WdfIoTargetSendWriteSynchronously(Ctx->SpbTarget, NULL, &wrDesc, NULL, &reqOpts, NULL);
}

static NTSTATUS UkeTouchSpiWriteByte(PUKE_TOUCH_CTX Ctx, uke_u32 Addr, uke_u8 Val)
{
    return UkeTouchSpiWriteAddr(Ctx, Addr, &Val, 1U);
}

static NTSTATUS UkeTouchSpiReadAddr(PUKE_TOUCH_CTX Ctx, uke_u32 Addr, uke_u8 *OutBuf, uke_u32 PayloadLen)
{
    WDF_MEMORY_DESCRIPTOR ioctlDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    SPB_TRANSFER_LIST_AND_ENTRIES(2) fdList;
    uke_u32 wireLen = 0U;
    NTSTATUS status;

    if (Ctx == NULL || Ctx->SpbTarget == NULL || OutBuf == NULL || PayloadLen == 0U ||
        PayloadLen > (sizeof(Ctx->SpiTxBuf) - UKE_TOUCH_SPI_TURNAROUND) ||
        PayloadLen > (sizeof(Ctx->SpiRxBuf) - UKE_TOUCH_SPI_TURNAROUND)) {
        return STATUS_INVALID_PARAMETER;
    }

    status = UkeTouchSpiSetPage(Ctx, Addr);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    UkeTouchPrepareSpiRead((uke_u8)(Addr & 0x7FU), PayloadLen, Ctx->SpiTxBuf, &wireLen);
    if (wireLen <= UKE_TOUCH_SPI_TURNAROUND || wireLen > sizeof(Ctx->SpiTxBuf)) {
        return STATUS_INVALID_PARAMETER;
    }
    SPB_TRANSFER_LIST_INIT(&fdList.List, 2);
    fdList.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, Ctx->SpiTxBuf, wireLen);
    fdList.ExtraTransfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, Ctx->SpiRxBuf, wireLen);

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&ioctlDesc, &fdList, sizeof(fdList));
    UkeTouchInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_FULL_DUPLEX, &ioctlDesc, NULL, &reqOpts, NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    if (!UkeTouchExtractSpiReadPayload(Ctx->SpiRxBuf, wireLen, OutBuf, PayloadLen)) {
        return STATUS_DATA_ERROR;
    }
    return STATUS_SUCCESS;
}

static VOID UkeTouchReadLcdIdGpio(PUKE_TOUCH_CTX Ctx)
{
    WDFIOTARGET gpioTarget = NULL;
    WDF_MEMORY_DESCRIPTOR outDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    UCHAR pinVal = 0xFFU;
    NTSTATUS status;

    Ctx->LcdIdValue = 0xFFU;
    if (!Ctx->HasLcdIdGpio) {
        Ctx->LastLcdIdStatus = STATUS_NOT_FOUND;
        return;
    }
    if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        Ctx->LastLcdIdStatus = STATUS_CANCELLED;
        return;
    }

    status = UkeTouchOpenResHubTarget(Ctx->Device, Ctx->LcdIdConnId, GENERIC_READ, &gpioTarget);
    if (!NT_SUCCESS(status)) {
        Ctx->LastLcdIdStatus = status;
        return;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, &pinVal, sizeof(pinVal));
    UkeTouchInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendIoctlSynchronously(gpioTarget, NULL, IOCTL_GPIO_READ_PINS, NULL, &outDesc, &reqOpts, NULL);
    Ctx->LastLcdIdStatus = status;
    if (NT_SUCCESS(status)) {
        Ctx->LcdIdValue = (uke_u8)(pinVal & 0x01U);
    }

    WdfIoTargetClose(gpioTarget);
    WdfObjectDelete(gpioTarget);
}

static NTSTATUS UkeTouchSpiWrite3(PUKE_TOUCH_CTX Ctx, uke_u32 Addr, uke_u32 Val)
{
    uke_u8 b[3];
    b[0] = (uke_u8)(Val & 0xFFU);
    b[1] = (uke_u8)((Val >> 8) & 0xFFU);
    b[2] = (uke_u8)((Val >> 16) & 0xFFU);
    return UkeTouchSpiWriteAddr(Ctx, Addr, b, 3U);
}

static NTSTATUS UkeTouchSpiWrite4(PUKE_TOUCH_CTX Ctx, uke_u32 Addr, uke_u32 Val)
{
    uke_u8 b[4];
    b[0] = (uke_u8)(Val & 0xFFU);
    b[1] = (uke_u8)((Val >> 8) & 0xFFU);
    b[2] = (uke_u8)((Val >> 16) & 0xFFU);
    b[3] = (uke_u8)((Val >> 24) & 0xFFU);
    return UkeTouchSpiWriteAddr(Ctx, Addr, b, 4U);
}

static NTSTATUS UkeTouchLoadFwFile(_In_ PCWSTR Path, _Outptr_ uke_u8 **OutBuf, _Out_ uke_u32 *OutSize)
{
    UNICODE_STRING uPath;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    FILE_STANDARD_INFORMATION fsi;
    HANDLE hFile = NULL;
    uke_u8 *buf = NULL;
    uke_u32 totalBytes = 0U;
    uke_u32 readSoFar = 0U;
    NTSTATUS status;

    *OutBuf = NULL;
    *OutSize = 0U;

    RtlInitUnicodeString(&uPath, Path);
    InitializeObjectAttributes(&oa, &uPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    RtlZeroMemory(&iosb, sizeof(iosb));
    status = ZwCreateFile(
        &hFile,
        GENERIC_READ | SYNCHRONIZE,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ,
        FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
        NULL,
        0U
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlZeroMemory(&fsi, sizeof(fsi));
    RtlZeroMemory(&iosb, sizeof(iosb));
    status = ZwQueryInformationFile(hFile, &iosb, &fsi, (ULONG)sizeof(fsi), FileStandardInformation);
    if (!NT_SUCCESS(status)) {
        ZwClose(hFile);
        return status;
    }

    if (fsi.EndOfFile.QuadPart < 0x40LL || fsi.EndOfFile.QuadPart > (512LL * 1024LL)) {
        ZwClose(hFile);
        return STATUS_INVALID_IMAGE_FORMAT;
    }

    totalBytes = (uke_u32)fsi.EndOfFile.QuadPart;
    buf = (uke_u8 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, totalBytes, UKE_TOUCH_POOL_TAG);
    if (buf == NULL) {
        ZwClose(hFile);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    while (readSoFar < totalBytes) {
        RtlZeroMemory(&iosb, sizeof(iosb));
        status = ZwReadFile(
            hFile,
            NULL,
            NULL,
            NULL,
            &iosb,
            buf + readSoFar,
            totalBytes - readSoFar,
            NULL,
            NULL
        );
        if (!NT_SUCCESS(status) || iosb.Information == 0U) {
            if (NT_SUCCESS(status)) {
                status = STATUS_END_OF_FILE;
            }
            ExFreePoolWithTag(buf, UKE_TOUCH_POOL_TAG);
            ZwClose(hFile);
            return status;
        }
        readSoFar += (uke_u32)iosb.Information;
    }

    ZwClose(hFile);
    *OutBuf = buf;
    *OutSize = totalBytes;
    return STATUS_SUCCESS;
}

static NTSTATUS UkeTouchSetCustomCmd(PUKE_TOUCH_CTX Ctx, uke_u8 Cmd, uke_u16 Value)
{
    uke_u32 tries;
    NTSTATUS st = STATUS_IO_TIMEOUT;

    UkeTouchDelayMs(35U);
    for (tries = 0U; tries < 5U; ++tries) {
        uke_u8 buf[5];
        uke_u8 ack = 0xFFU;

        if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
            return STATUS_CANCELLED;
        }
        buf[0] = 0xBFU;
        buf[1] = Cmd;
        buf[2] = 0x00U;
        buf[3] = (uke_u8)(Value & 0xFFU);
        buf[4] = (uke_u8)((Value >> 8) & 0xFFU);
        st = UkeTouchSpiWriteAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_EVENT_HOST_CMD_OFF, buf, sizeof(buf));
        if (!NT_SUCCESS(st)) {
            return st;
        }
        UkeTouchDelayMs(20U);
        st = UkeTouchSpiReadAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_EVENT_HOST_CMD_OFF, &ack, 1U);
        if (!NT_SUCCESS(st)) {
            return st;
        }
        if (ack == 0U) {
            return STATUS_SUCCESS;
        }
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS UkeTouchDownloadAndStartScanning(PUKE_TOUCH_CTX Ctx)
{
    PCWSTR fwPath = (Ctx->LcdIdValue == 0U)
        ? L"\\SystemRoot\\System32\\drivers\\novatek_nt36532_o82_fw_tm.bin"
        : L"\\SystemRoot\\System32\\drivers\\novatek_nt36532_o82_fw_csot.bin";
    uke_u8 *fwBuf = NULL;
    uke_u32 fwSize = 0U;
    UKE_NVT_FW_IMAGE *fw = NULL;
    NTSTATUS st = STATUS_UNSUCCESSFUL;
    uke_u32 attempt;
    uke_u8 crcFlags = 0U;

    Ctx->FwDownloaded = FALSE;
    Ctx->FwScanning = FALSE;
    Ctx->FwDlStage = 0U;
    Ctx->FwDlAttempts = 0U;
    Ctx->FwCrcFlags = 0U;
    Ctx->FwResetState = 0U;

    st = UkeTouchLoadFwFile(fwPath, &fwBuf, &fwSize);
    Ctx->FwLoadStatus = st;
    if (!NT_SUCCESS(st)) {
        Ctx->FwDlStatus = st;
        return st;
    }

    fw = (UKE_NVT_FW_IMAGE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*fw), UKE_TOUCH_POOL_TAG);
    if (fw == NULL) {
        ExFreePoolWithTag(fwBuf, UKE_TOUCH_POOL_TAG);
        Ctx->FwDlStatus = STATUS_INSUFFICIENT_RESOURCES;
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    if (!UkeTouchParseFwImage(fwBuf, fwSize, fw) || fw->Count < 2U || fw->Parts[0].Size == 0U || fw->Parts[1].Size == 0U) {
        ExFreePoolWithTag(fw, UKE_TOUCH_POOL_TAG);
        ExFreePoolWithTag(fwBuf, UKE_TOUCH_POOL_TAG);
        Ctx->FwDlStatus = STATUS_INVALID_IMAGE_FORMAT;
        return STATUS_INVALID_IMAGE_FORMAT;
    }

    for (attempt = 0U; attempt < 3U; ++attempt) {
        uke_u32 i;
        uke_u8 clear7[7];

        if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
            st = STATUS_CANCELLED;
            break;
        }
        Ctx->FwDlAttempts = attempt + 1U;

        /* Stage 1: Bootloader reset */
        Ctx->FwDlStage = 1U;
        st = UkeTouchSpiWriteByte(Ctx, Ctx->SwrstN8Addr, UKE_NVT_CMD_BOOTLOADER_RST);
        if (!NT_SUCCESS(st)) {
            continue;
        }
        UkeTouchDelayMs(5U);

        /* Stage 2: Program ILM/DLM SRAM destinations, lengths, and golden CRC-32 */
        Ctx->FwDlStage = 2U;
        st = UkeTouchSpiWrite3(Ctx, UKE_NVT_ILM_DES_ADDR, fw->Parts[0].SramAddr);
        if (NT_SUCCESS(st)) st = UkeTouchSpiWrite3(Ctx, UKE_NVT_ILM_LEN_ADDR, fw->Parts[0].Size);
        if (NT_SUCCESS(st)) st = UkeTouchSpiWrite4(Ctx, UKE_NVT_G_ILM_CRC_ADDR, fw->Parts[0].Crc);
        if (NT_SUCCESS(st)) st = UkeTouchSpiWrite3(Ctx, UKE_NVT_DLM_DES_ADDR, fw->Parts[1].SramAddr);
        if (NT_SUCCESS(st)) st = UkeTouchSpiWrite3(Ctx, UKE_NVT_DLM_LEN_ADDR, fw->Parts[1].Size);
        if (NT_SUCCESS(st)) st = UkeTouchSpiWrite4(Ctx, UKE_NVT_G_DLM_CRC_ADDR, fw->Parts[1].Crc);
        if (!NT_SUCCESS(st)) {
            continue;
        }

        /* Stage 3: Enable TX auto-copy for Cascade 2nd header */
        if (fw->Cascade2ndHeader != 0U) {
            Ctx->FwDlStage = 3U;
            st = UkeTouchSpiWriteByte(Ctx, UKE_NVT_TX_AUTO_COPY_EN_ADDR, 0x56U);
            if (!NT_SUCCESS(st)) {
                continue;
            }
        }

        /* Stage 4: Stream all partitions into SRAM in 4 KiB chunks (size + 1 per vendor spec, clamped to image) */
        Ctx->FwDlStage = 4U;
        for (i = 0U; i < fw->Count; ++i) {
            const UKE_NVT_FW_PARTITION *p = &fw->Parts[i];
            uke_u32 rem;
            uke_u32 sramOff = p->SramAddr;
            uke_u32 binOff = p->BinAddr;

            if (p->Size == 0U) {
                continue;
            }
            rem = p->Size + 1U;
            if (rem > (fwSize - binOff)) {
                rem = p->Size;
            }
            while (rem > 0U) {
                uke_u32 chunk = (rem > UKE_NVT_FW_CHUNK_BYTES) ? UKE_NVT_FW_CHUNK_BYTES : rem;
                st = UkeTouchSpiWriteAddr(Ctx, sramOff, fwBuf + binOff, chunk);
                if (!NT_SUCCESS(st)) {
                    break;
                }
                sramOff += chunk;
                binOff += chunk;
                rem -= chunk;
            }
            if (!NT_SUCCESS(st)) {
                break;
            }
        }
        if (!NT_SUCCESS(st)) {
            continue;
        }

        /* Stage 5: Wait for Cascade TX auto-copy completion */
        if (fw->Cascade2ndHeader != 0U) {
            uke_u32 poll;
            Ctx->FwDlStage = 5U;
            st = STATUS_IO_TIMEOUT;
            for (poll = 0U; poll < 200U; ++poll) {
                uke_u8 v = 0xFFU;
                NTSTATUS rSt = UkeTouchSpiReadAddr(Ctx, UKE_NVT_TX_AUTO_COPY_EN_ADDR, &v, 1U);
                if (!NT_SUCCESS(rSt)) {
                    st = rSt;
                    break;
                }
                if (v == 0U) {
                    st = STATUS_SUCCESS;
                    break;
                }
                UkeTouchDelayMs(1U);
            }
            if (!NT_SUCCESS(st)) {
                continue;
            }
        }

        /* Stage 6: Clear reset-complete buffer and enable FW CRC */
        Ctx->FwDlStage = 6U;
        RtlZeroMemory(clear7, sizeof(clear7));
        st = UkeTouchSpiWriteAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_EVENT_RESET_COMP_OFF, clear7, sizeof(clear7));
        if (NT_SUCCESS(st)) {
            st = UkeTouchSpiWriteByte(Ctx, Ctx->EventBufAddr + UKE_NVT_EVENT_HOST_CMD_OFF, UKE_NVT_HOST_CMD_ENABLE_CRC);
        }
        if (!NT_SUCCESS(st)) {
            continue;
        }

        /* Stage 7: Assert BOOT_RDY */
        Ctx->FwDlStage = 7U;
        st = UkeTouchSpiWriteByte(Ctx, UKE_NVT_BOOT_RDY_ADDR, 1U);
        if (!NT_SUCCESS(st)) {
            continue;
        }
        UkeTouchDelayMs(5U);

        /* Stage 8: Poll reset-complete state (0xA0..0xAF) up to 60 x 10 ms */
        {
            uke_u32 poll;
            Ctx->FwDlStage = 8U;
            st = STATUS_IO_TIMEOUT;
            for (poll = 0U; poll <= 60U; ++poll) {
                uke_u8 rst[5];
                NTSTATUS rSt;
                RtlZeroMemory(rst, sizeof(rst));
                rSt = UkeTouchSpiReadAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_EVENT_RESET_COMP_OFF, rst, sizeof(rst));
                if (!NT_SUCCESS(rSt)) {
                    st = rSt;
                    break;
                }
                Ctx->FwResetState = (ULONG)rst[0] | ((ULONG)rst[1] << 8) | ((ULONG)rst[2] << 16) | ((ULONG)rst[3] << 24);
                if (rst[0] >= UKE_NVT_RESET_STATE_MIN && rst[0] <= UKE_NVT_RESET_STATE_MAX) {
                    st = STATUS_SUCCESS;
                    break;
                }
                UkeTouchDelayMs(10U);
            }
            if (NT_SUCCESS(st)) {
                Ctx->FwDlStage = 0U;
                Ctx->FwDownloaded = TRUE;
                break;
            }
        }
    }

    if (NT_SUCCESS(UkeTouchSpiReadAddr(Ctx, UKE_NVT_BLD_CRC_FLAGS_ADDR, &crcFlags, 1U))) {
        Ctx->FwCrcFlags = (ULONG)crcFlags;
    }

    ExFreePoolWithTag(fw, UKE_TOUCH_POOL_TAG);
    ExFreePoolWithTag(fwBuf, UKE_TOUCH_POOL_TAG);
    Ctx->FwDlStatus = st;
    if (!NT_SUCCESS(st)) {
        return st;
    }

    /* Read running FW info block (version, PID, X/Y matrix dimensions) */
    {
        uke_u32 tries;
        uke_u8 fwInfo[UKE_NVT_FW_INFO_PAYLOAD_LEN];
        for (tries = 0U; tries < 4U; ++tries) {
            if (NT_SUCCESS(UkeTouchSpiReadAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_FW_INFO_OFFSET, fwInfo, sizeof(fwInfo)))) {
                uke_u16 maxX = 0U, maxY = 0U;
                if (UkeTouchValidateFwInfo(fwInfo, sizeof(fwInfo), &Ctx->FwVer, &maxX, &maxY)) {
                    Ctx->FwInfoValid = TRUE;
                    Ctx->FwXNum = fwInfo[2];
                    Ctx->FwYNum = fwInfo[3];
                    Ctx->FwPid = (uke_u16)(((uke_u16)fwInfo[35] << 8) | (uke_u16)fwInfo[34]);
                    break;
                }
            }
            UkeTouchDelayMs(10U);
        }
    }

    /* Start scanning: idle baseline update (0x19/0), doze delay (120), doze mode (0x01/2) */
    {
        uke_u8 dozeDelay[2] = { 120U, 0U };
        NTSTATUS scSt = UkeTouchSetCustomCmd(Ctx, 0x19U, 0x0000U);
        if (NT_SUCCESS(scSt)) {
            scSt = UkeTouchSpiWriteAddr(Ctx, UKE_NVT_DOZE_DELAY_ADDR, dozeDelay, sizeof(dozeDelay));
        }
        if (NT_SUCCESS(scSt)) {
            scSt = UkeTouchSetCustomCmd(Ctx, 0x01U, 0x0002U);
        }
        if (NT_SUCCESS(scSt)) {
            Ctx->FwScanning = TRUE;
        }
    }

    return STATUS_SUCCESS;
}

static VOID UkeTouchProbeTrim(PUKE_TOUCH_CTX Ctx)
{
    static const uke_u8 kZero6[6] = { 0U, 0U, 0U, 0U, 0U, 0U };
    uke_u32 retry;
    uke_u32 profIdx;
    uke_u8 cascadeReg = 0U;
    uke_u8 fwInfo[UKE_NVT_FW_INFO_PAYLOAD_LEN];
    NTSTATUS st = STATUS_UNSUCCESSFUL;

    InterlockedExchange(&Ctx->TrimReady, 0);
    Ctx->TrimMatched = FALSE;
    Ctx->DetectedChipId = 0U;
    Ctx->MatchedProfileIdx = 0xFFFFFFFFU;
    Ctx->IsCascade = TRUE;
    Ctx->EventBufAddr = UKE_NVT_CASCADE_EVENT_BUF_ADDR;
    Ctx->RawPipe0Addr = UKE_NVT_CASCADE_RAW_PIPE0_ADDR;
    Ctx->SwrstN8Addr = g_UkeNvtRegProfiles[0].SwrstN8Addr;
    Ctx->FwInfoValid = FALSE;
    Ctx->FwVer = 0U;
    RtlZeroMemory(Ctx->LastTrimBytes, sizeof(Ctx->LastTrimBytes));

    if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        Ctx->LastProbeStatus = STATUS_CANCELLED;
        return;
    }

    /* nvt_ts_probe: nvt_eng_reset() (0x7FFF80 <- 0x5A, 1ms + 10ms) */
    UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_ENG_RST);
    st = UkeTouchSpiWriteByte(Ctx, UKE_NVT_ENG_RST_ADDR, UKE_NVT_CMD_ENG_RST);
    if (!NT_SUCCESS(st)) {
        Ctx->LastProbeStatus = st;
        UkeTouchRecordProbeFailure(UKE_TOUCH_PROBE_ENG_RST, st);
        return;
    }
    UkeTouchDelayMs(11U);

    for (retry = 0U; retry < 5U; ++retry) {
        BOOLEAN fatalBus = FALSE;

        if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
            Ctx->LastProbeStatus = STATUS_CANCELLED;
            return;
        }

        for (profIdx = 0U; profIdx < UKE_NVT_REG_PROFILE_COUNT; ++profIdx) {
            const UKE_NVT_REG_PROFILE *prof = &g_UkeNvtRegProfiles[profIdx];

            if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
                Ctx->LastProbeStatus = STATUS_CANCELLED;
                return;
            }

            /* nvt_bootloader_reset() (SwrstN8Addr <- 0x69, 5ms) */
            UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_BOOT_RST);
            st = UkeTouchSpiWriteByte(Ctx, prof->SwrstN8Addr, UKE_NVT_CMD_BOOTLOADER_RST);
            if (!NT_SUCCESS(st)) {
                fatalBus = UkeTouchIsFatalBusStatus(st);
                UkeTouchRecordProbeFailure(UKE_TOUCH_PROBE_BOOT_RST, st);
                break;
            }
            UkeTouchDelayMs(5U);
            if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
                Ctx->LastProbeStatus = STATUS_CANCELLED;
                return;
            }

            /* Latch-clear write of 6 zeros before reading trim ID */
            UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_TRIM_IO);
            st = UkeTouchSpiWriteAddr(Ctx, prof->TrimAddr, kZero6, sizeof(kZero6));
            if (!NT_SUCCESS(st)) {
                fatalBus = UkeTouchIsFatalBusStatus(st);
                UkeTouchRecordProbeFailure(UKE_TOUCH_PROBE_TRIM_IO, st);
                break;
            }

            st = UkeTouchSpiReadAddr(Ctx, prof->TrimAddr, Ctx->LastTrimBytes, sizeof(Ctx->LastTrimBytes));
            if (!NT_SUCCESS(st)) {
                fatalBus = UkeTouchIsFatalBusStatus(st);
                UkeTouchRecordProbeFailure(UKE_TOUCH_PROBE_TRIM_IO, st);
                break;
            }

            if (UkeTouchMatchTrimId(Ctx->LastTrimBytes, &Ctx->DetectedChipId)) {
                Ctx->TrimMatched = TRUE;
                Ctx->MatchedProfileIdx = profIdx;
                Ctx->SwrstN8Addr = prof->SwrstN8Addr;

                UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_MMAP_FWINFO);
                if (NT_SUCCESS(UkeTouchSpiReadAddr(Ctx, UKE_NVT_CASCADE_ID_ADDR, &cascadeReg, 1U))) {
                    Ctx->IsCascade = UkeTouchSelectMmap(cascadeReg, &Ctx->EventBufAddr, &Ctx->RawPipe0Addr) ? TRUE : FALSE;
                }

                (void)UkeTouchDownloadAndStartScanning(Ctx);
                if (!Ctx->FwInfoValid &&
                    NT_SUCCESS(UkeTouchSpiReadAddr(Ctx, Ctx->EventBufAddr + UKE_NVT_FW_INFO_OFFSET, fwInfo, sizeof(fwInfo)))) {
                    uke_u16 maxX = 0U;
                    uke_u16 maxY = 0U;
                    if (UkeTouchValidateFwInfo(fwInfo, sizeof(fwInfo), &Ctx->FwVer, &maxX, &maxY)) {
                        Ctx->FwInfoValid = TRUE;
                        Ctx->FwXNum = fwInfo[2];
                        Ctx->FwYNum = fwInfo[3];
                        Ctx->FwPid = (uke_u16)(((uke_u16)fwInfo[35] << 8) | (uke_u16)fwInfo[34]);
                    }
                }

                (void)UkeTouchSpiSetPage(Ctx, Ctx->EventBufAddr);
                InterlockedExchange(&Ctx->TrimReady, 1);
                Ctx->LastProbeStatus = STATUS_SUCCESS;
                return;
            }
        }

        if (fatalBus || (!NT_SUCCESS(st) && retry >= 1U)) {
            break;
        }
        UkeTouchDelayMs(10U);
    }

    if (NT_SUCCESS(st) && !Ctx->TrimMatched) {
        st = STATUS_DEVICE_DATA_ERROR;
    }
    Ctx->LastProbeStatus = st;
    if (!NT_SUCCESS(st)) {
        UkeTouchRecordProbeFailure(UKE_TOUCH_PROBE_TRIM_IO, st);
    }
}

static VOID UkeTouchRecordTelemetry(PUKE_TOUCH_CTX Ctx)
{
    WDFKEY key = NULL;
    ULONG trimLo = (ULONG)Ctx->LastTrimBytes[0] |
                   ((ULONG)Ctx->LastTrimBytes[1] << 8) |
                   ((ULONG)Ctx->LastTrimBytes[2] << 16) |
                   ((ULONG)Ctx->LastTrimBytes[3] << 24);
    ULONG trimHi = (ULONG)Ctx->LastTrimBytes[4] |
                   ((ULONG)Ctx->LastTrimBytes[5] << 8);
    DECLARE_CONST_UNICODE_STRING(uChipId, L"DetectedChipId");
    DECLARE_CONST_UNICODE_STRING(uMatched, L"TrimMatched");
    DECLARE_CONST_UNICODE_STRING(uProfIdx, L"MatchedProfileIdx");
    DECLARE_CONST_UNICODE_STRING(uStatus, L"LastProbeStatus");
    DECLARE_CONST_UNICODE_STRING(uEventBuf, L"EventBufAddr");
    DECLARE_CONST_UNICODE_STRING(uCascade, L"IsCascade");
    DECLARE_CONST_UNICODE_STRING(uFwValid, L"FwInfoValid");
    DECLARE_CONST_UNICODE_STRING(uFwVer, L"FwVer");
    DECLARE_CONST_UNICODE_STRING(uLcdId, L"LcdIdValue");
    DECLARE_CONST_UNICODE_STRING(uLcdStat, L"LastLcdIdStatus");
    DECLARE_CONST_UNICODE_STRING(uHasSpb, L"HasSpb");
    DECLARE_CONST_UNICODE_STRING(uHasLcdId, L"HasLcdIdGpio");
    DECLARE_CONST_UNICODE_STRING(uHasIrq, L"HasInterrupt");
    DECLARE_CONST_UNICODE_STRING(uTrimLo, L"TrimBytesLo");
    DECLARE_CONST_UNICODE_STRING(uTrimHi, L"TrimBytesHi");
    DECLARE_CONST_UNICODE_STRING(uIsrCnt, L"IsrCount");
    DECLARE_CONST_UNICODE_STRING(uFwLoadSt, L"FwLoadStatus");
    DECLARE_CONST_UNICODE_STRING(uFwDlSt, L"FwDlStatus");
    DECLARE_CONST_UNICODE_STRING(uFwDlStage, L"FwDlStage");
    DECLARE_CONST_UNICODE_STRING(uFwDlAtt, L"FwDlAttempts");
    DECLARE_CONST_UNICODE_STRING(uFwCrcFl, L"FwCrcFlags");
    DECLARE_CONST_UNICODE_STRING(uFwRstSt, L"FwResetState");
    DECLARE_CONST_UNICODE_STRING(uFwDlOk, L"FwDownloaded");
    DECLARE_CONST_UNICODE_STRING(uFwScan, L"FwScanning");
    DECLARE_CONST_UNICODE_STRING(uFwPid, L"FwPid");
    DECLARE_CONST_UNICODE_STRING(uFwXNum, L"FwXNum");
    DECLARE_CONST_UNICODE_STRING(uFwYNum, L"FwYNum");
    DECLARE_CONST_UNICODE_STRING(uThpRd, L"ThpFramesRead");
    DECLARE_CONST_UNICODE_STRING(uThpVal, L"ThpFramesValid");
    DECLARE_CONST_UNICODE_STRING(uThpStr, L"ThpStrictOk");
    DECLARE_CONST_UNICODE_STRING(uThpRel, L"ThpRelaxedOk");
    DECLARE_CONST_UNICODE_STRING(uThpCnt, L"ThpLastCounter");
    DECLARE_CONST_UNICODE_STRING(uThpTyp, L"ThpLastType");
    DECLARE_CONST_UNICODE_STRING(uThpH0, L"ThpHdrDw0");
    DECLARE_CONST_UNICODE_STRING(uThpH1, L"ThpHdrDw1");
    DECLARE_CONST_UNICODE_STRING(uThpH2, L"ThpHdrDw2");
    DECLARE_CONST_UNICODE_STRING(uThpH3, L"ThpHdrDw3");
    DECLARE_CONST_UNICODE_STRING(uCntTot, L"ContactsTotal");
    DECLARE_CONST_UNICODE_STRING(uCntLst, L"LastContactCount");
    DECLARE_CONST_UNICODE_STRING(uLstX, L"LastContactX");
    DECLARE_CONST_UNICODE_STRING(uLstY, L"LastContactY");
    DECLARE_CONST_UNICODE_STRING(uHidRpts, L"HidReportsSent");

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }

    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(Ctx->Device, PLUGPLAY_REGKEY_DEVICE, KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        (void)WdfRegistryAssignULong(key, &uChipId, Ctx->DetectedChipId);
        (void)WdfRegistryAssignULong(key, &uMatched, Ctx->TrimMatched ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uProfIdx, Ctx->MatchedProfileIdx);
        (void)WdfRegistryAssignULong(key, &uStatus, (ULONG)Ctx->LastProbeStatus);
        (void)WdfRegistryAssignULong(key, &uEventBuf, Ctx->EventBufAddr);
        (void)WdfRegistryAssignULong(key, &uCascade, Ctx->IsCascade ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uFwValid, Ctx->FwInfoValid ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uFwVer, (ULONG)Ctx->FwVer);
        (void)WdfRegistryAssignULong(key, &uLcdId, (ULONG)Ctx->LcdIdValue);
        (void)WdfRegistryAssignULong(key, &uLcdStat, (ULONG)Ctx->LastLcdIdStatus);
        (void)WdfRegistryAssignULong(key, &uHasSpb, Ctx->HasSpb ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uHasLcdId, Ctx->HasLcdIdGpio ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uHasIrq, (Ctx->Interrupt != NULL) ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uTrimLo, trimLo);
        (void)WdfRegistryAssignULong(key, &uTrimHi, trimHi);
        (void)WdfRegistryAssignULong(key, &uIsrCnt, (ULONG)InterlockedCompareExchange(&Ctx->IsrCount, 0, 0));
        (void)WdfRegistryAssignULong(key, &uFwLoadSt, (ULONG)Ctx->FwLoadStatus);
        (void)WdfRegistryAssignULong(key, &uFwDlSt, (ULONG)Ctx->FwDlStatus);
        (void)WdfRegistryAssignULong(key, &uFwDlStage, Ctx->FwDlStage);
        (void)WdfRegistryAssignULong(key, &uFwDlAtt, Ctx->FwDlAttempts);
        (void)WdfRegistryAssignULong(key, &uFwCrcFl, Ctx->FwCrcFlags);
        (void)WdfRegistryAssignULong(key, &uFwRstSt, Ctx->FwResetState);
        (void)WdfRegistryAssignULong(key, &uFwDlOk, Ctx->FwDownloaded ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uFwScan, Ctx->FwScanning ? 1U : 0U);
        (void)WdfRegistryAssignULong(key, &uFwPid, (ULONG)Ctx->FwPid);
        (void)WdfRegistryAssignULong(key, &uFwXNum, (ULONG)Ctx->FwXNum);
        (void)WdfRegistryAssignULong(key, &uFwYNum, (ULONG)Ctx->FwYNum);
        (void)WdfRegistryAssignULong(key, &uThpRd, Ctx->ThpFramesRead);
        (void)WdfRegistryAssignULong(key, &uThpVal, Ctx->ThpFramesValid);
        (void)WdfRegistryAssignULong(key, &uThpStr, Ctx->ThpStrictOk);
        (void)WdfRegistryAssignULong(key, &uThpRel, Ctx->ThpRelaxedOk);
        (void)WdfRegistryAssignULong(key, &uThpCnt, Ctx->ThpLastCounter);
        (void)WdfRegistryAssignULong(key, &uThpTyp, Ctx->ThpLastType);
        (void)WdfRegistryAssignULong(key, &uThpH0, Ctx->ThpHdrDw[0]);
        (void)WdfRegistryAssignULong(key, &uThpH1, Ctx->ThpHdrDw[1]);
        (void)WdfRegistryAssignULong(key, &uThpH2, Ctx->ThpHdrDw[2]);
        (void)WdfRegistryAssignULong(key, &uThpH3, Ctx->ThpHdrDw[3]);
        (void)WdfRegistryAssignULong(key, &uCntTot, Ctx->ContactsTotal);
        (void)WdfRegistryAssignULong(key, &uCntLst, Ctx->LastContactCount);
        (void)WdfRegistryAssignULong(key, &uLstX, Ctx->LastContactX);
        (void)WdfRegistryAssignULong(key, &uLstY, Ctx->LastContactY);
        (void)WdfRegistryAssignULong(key, &uHidRpts, Ctx->HidReportsSent);
        WdfRegistryClose(key);
    }
}

static VOID EvtReadWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(WdfWorkItemGetParentObject(WorkItem));
    UKE_TOUCH_CONTACT contacts[UKE_TOUCH_MAX_CONTACTS];
    uke_u32 count = 0U;
    uke_u8 resetCode = 0U;
    NTSTATUS status;

    if (ctx == NULL || ctx->ReadLock == NULL || InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    WdfWaitLockAcquire(ctx->ReadLock, NULL);
    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0 ||
        ctx->SpbTarget == NULL ||
        !ctx->VhfStarted) {
        WdfWaitLockRelease(ctx->ReadLock);
        return;
    }
    if (InterlockedCompareExchange(&ctx->ProbeDone, 0, 0) == 0) {
        InterlockedExchange(&ctx->MissedIrqDuringProbe, 1);
        WdfWaitLockRelease(ctx->ReadLock);
        return;
    }
    if (!ctx->TrimMatched || InterlockedCompareExchange(&ctx->TrimReady, 0, 0) == 0) {
        WdfWaitLockRelease(ctx->ReadLock);
        return;
    }

    status = UkeTouchSpiReadAddr(ctx, ctx->EventBufAddr, ctx->ThpFrameBuf, UKE_TOUCH_THP_FRAME_SIZE);
    if (!NT_SUCCESS(status)) {
        WdfWaitLockRelease(ctx->ReadLock);
        return;
    }
    ctx->ThpFramesRead++;
    {
        const uke_u8 *h = ctx->ThpFrameBuf + UKE_TOUCH_THP_HDR_OFFSET;
        uke_u16 fCnt = 0U;
        uke_u8 fType = 0U;
        BOOLEAN strictOk = UkeTouchValidateThpPacket(ctx->ThpFrameBuf, UKE_TOUCH_THP_FRAME_SIZE, &fCnt, &fType) ? TRUE : FALSE;
        BOOLEAN relaxOk = strictOk ? TRUE : (UkeTouchCheckThpHeader(ctx->ThpFrameBuf, UKE_TOUCH_THP_FRAME_SIZE, &fCnt, &fType) ? TRUE : FALSE);
        BOOLEAN flushTelemetry = FALSE;

        if (ctx->ThpFramesRead == 1U || relaxOk) {
            ctx->ThpHdrDw[0] = (ULONG)h[0] | ((ULONG)h[1] << 8) | ((ULONG)h[2] << 16) | ((ULONG)h[3] << 24);
            ctx->ThpHdrDw[1] = (ULONG)h[4] | ((ULONG)h[5] << 8) | ((ULONG)h[6] << 16) | ((ULONG)h[7] << 24);
            ctx->ThpHdrDw[2] = (ULONG)h[8] | ((ULONG)h[9] << 8) | ((ULONG)h[10] << 16) | ((ULONG)h[11] << 24);
            ctx->ThpHdrDw[3] = (ULONG)h[12] | ((ULONG)h[13] << 8) | ((ULONG)h[14] << 16) | ((ULONG)h[15] << 24);
        }

        if (UkeTouchCheckWatchdog(&ctx->ThpState, ctx->ThpFrameBuf, UKE_TOUCH_THP_FRAME_SIZE, &resetCode)) {
            if (resetCode != 0U) {
                ctx->WatchdogResets++;
                (void)UkeTouchSpiWriteByte(ctx, ctx->SwrstN8Addr, UKE_NVT_CMD_SW_RST_IDLE);
                if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0) {
                    UkeTouchDelayMs(15U);
                    (void)UkeTouchSpiSetPage(ctx, ctx->EventBufAddr);
                }
            }
            WdfWaitLockRelease(ctx->ReadLock);
            return;
        }

        if (strictOk) {
            ctx->ThpStrictOk++;
        } else if (relaxOk) {
            ctx->ThpRelaxedOk++;
        }

        if (relaxOk && ctx->TrackCore != NULL &&
            UkeTouchTrackProcessThp(ctx->TrackCore, ctx->ThpFrameBuf, contacts, UKE_TOUCH_MAX_CONTACTS, &count)) {
            UKE_TOUCH_CONTACT emitContacts[UKE_TOUCH_MAX_CONTACTS];
            uke_u32 emitCount = 0U;

            ctx->ThpFramesValid++;
            ctx->ThpLastCounter = (ULONG)fCnt;
            ctx->ThpLastType = (ULONG)fType;
            ctx->ScanTicks += 80U;

            UkeTouchMergeLiftContacts(
                ctx->PrevContacts,
                ctx->PrevContactCount,
                contacts,
                count,
                emitContacts,
                UKE_TOUCH_MAX_CONTACTS,
                &emitCount
            );
            if (emitCount > 0U) {
                HID_XFER_PACKET pkt;
                UkeTouchBuildInputReport(emitContacts, emitCount, ctx->ScanTicks, ctx->InputReport);
                pkt.reportBuffer = ctx->InputReport;
                pkt.reportBufferLen = UKE_TOUCH_INPUT_REPORT_LEN;
                pkt.reportId = UKE_TOUCH_REPORT_ID_INPUT;
                if (NT_SUCCESS(VhfReadReportSubmit(ctx->VhfHandle, &pkt))) {
                    ctx->HidReportsSent++;
                }
            }
            if (count > 0U) {
                RtlCopyMemory(ctx->PrevContacts, contacts, count * sizeof(UKE_TOUCH_CONTACT));
            }
            ctx->PrevContactCount = count;
            ctx->LastContactCount = count;
            if (count > 0U) {
                ctx->ContactsTotal += count;
                ctx->LastContactX = contacts[0].X;
                ctx->LastContactY = contacts[0].Y;
                if (!ctx->FirstContactLogged) {
                    ctx->FirstContactLogged = TRUE;
                    flushTelemetry = TRUE;
                }
            }
            if (ctx->ThpFramesValid == 1U || (++ctx->TelemetryFlushCounter & 63U) == 0U) {
                flushTelemetry = TRUE;
            }
        } else if (UkeTouchValidatePointChecksum(ctx->ThpFrameBuf, 65U)) {
            ctx->PointChecksumsOk++;
        } else if (ctx->ThpFramesRead == 1U) {
            flushTelemetry = TRUE;
        }

        if (flushTelemetry) {
            UkeTouchRecordTelemetry(ctx);
        }
    }

    WdfWaitLockRelease(ctx->ReadLock);
}

static VOID EvtProbeWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(WdfWorkItemGetParentObject(WorkItem));
    BOOLEAN enqueueRead = FALSE;

    if (ctx == NULL || ctx->ReadLock == NULL || InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_ENTER);
    WdfWaitLockAcquire(ctx->ReadLock, NULL);
    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 && ctx->SpbTarget != NULL) {
        RtlZeroMemory(&ctx->ThpState, sizeof(ctx->ThpState));
        if (ctx->TrackCore != NULL) {
            /* Pad 7 landscape: short axis (rows 0..39) is bottom-to-top -> InvertY = 1 */
            UkeTouchTrackCoreReset(ctx->TrackCore, 0U, 1U);
        }
        UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_LCD_ID_OPEN);
        UkeTouchReadLcdIdGpio(ctx);
        UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_LCD_ID_DONE);
        UkeTouchProbeTrim(ctx);
        UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_TELEMETRY);
        UkeTouchRecordTelemetry(ctx);
        InterlockedExchange(&ctx->ProbeDone, 1);
        UkeTouchRecordProbeStep(UKE_TOUCH_PROBE_DONE);
        if (ctx->TrimMatched &&
            InterlockedCompareExchange(&ctx->TrimReady, 0, 0) != 0 &&
            (ctx->FwScanning || InterlockedExchange(&ctx->MissedIrqDuringProbe, 0) != 0)) {
            enqueueRead = TRUE;
        }
    }
    WdfWaitLockRelease(ctx->ReadLock);

    if (enqueueRead && InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 && ctx->ReadWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->ReadWorkItem);
    }
}

static BOOLEAN EvtInterruptIsr(_In_ WDFINTERRUPT Interrupt, _In_ ULONG MessageID)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(WdfInterruptGetDevice(Interrupt));
    UNREFERENCED_PARAMETER(MessageID);

    if (ctx == NULL) {
        return FALSE;
    }

    InterlockedIncrement(&ctx->IsrCount);
    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return TRUE;
    }
    if (InterlockedCompareExchange(&ctx->ProbeDone, 0, 0) == 0) {
        InterlockedExchange(&ctx->MissedIrqDuringProbe, 1);
        return TRUE;
    }
    if (InterlockedCompareExchange(&ctx->TrimReady, 0, 0) == 0) {
        return TRUE;
    }
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->ReadWorkItem);
    }
    return TRUE;
}

static VOID EvtPollTimer(_In_ WDFTIMER Timer)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(WdfTimerGetParentObject(Timer));
    LONG curIsr;
    ULONG sts;

    if (ctx == NULL || ctx->TlmmPin54 == NULL ||
        InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0 ||
        InterlockedCompareExchange(&ctx->ProbeDone, 0, 0) == 0 ||
        InterlockedCompareExchange(&ctx->TrimReady, 0, 0) == 0) {
        return;
    }

    curIsr = InterlockedCompareExchange(&ctx->IsrCount, 0, 0);
    if (curIsr != ctx->LastPollIsrCount) {
        ctx->LastPollIsrCount = curIsr;
        ctx->StuckIrqTicks = 0U;
        ctx->PollFallbackActive = FALSE;
        return;
    }

    if (!ctx->PollFallbackActive) {
        ctx->StuckIrqTicks++;
        if (ctx->StuckIrqTicks >= 16U) {
            /* No GPIO ISR for >=128 ms: ensure TLMM RAW_STATUS_EN (bit 4) is set so rising edges latch */
            ULONG cfg = READ_REGISTER_ULONG(&ctx->TlmmPin54[0x08U / 4U]);
            if ((cfg & 0x10U) == 0U) {
                WRITE_REGISTER_ULONG(&ctx->TlmmPin54[0x08U / 4U], cfg | 0x16U); /* rising edge + raw_status */
            }
            ctx->PollFallbackActive = TRUE;
        }
    }

    sts = READ_REGISTER_ULONG(&ctx->TlmmPin54[0x0CU / 4U]);
    if ((sts & 1U) != 0U && (ctx->PollFallbackActive || ctx->StuckIrqTicks >= 2U)) {
        ctx->PollFallbackActive = TRUE;
        WRITE_REGISTER_ULONG(&ctx->TlmmPin54[0x0CU / 4U], 0U);
        ctx->PollTriggerCount++;
        if (ctx->ReadWorkItem != NULL) {
            WdfWorkItemEnqueue(ctx->ReadWorkItem);
        }
    }
}

static VOID EvtVhfGetFeature(
    _In_ PVOID VhfClientContext,
    _In_ VHFOPERATIONHANDLE VhfOperationHandle,
    _In_opt_ PVOID VhfOperationContext,
    _In_ PHID_XFER_PACKET HidTransferPacket
)
{
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (HidTransferPacket != NULL &&
        HidTransferPacket->reportBuffer != NULL &&
        HidTransferPacket->reportId == UKE_TOUCH_REPORT_ID_MAXCNT &&
        HidTransferPacket->reportBufferLen >= UKE_TOUCH_MAXCNT_FEAT_LEN) {
        HidTransferPacket->reportBuffer[0] = UKE_TOUCH_REPORT_ID_MAXCNT;
        HidTransferPacket->reportBuffer[1] = (UCHAR)UKE_TOUCH_MAX_CONTACTS;
        (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
    } else {
        (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
    }
}

static VOID EvtVhfNoOpSuccess(
    _In_ PVOID VhfClientContext,
    _In_ VHFOPERATIONHANDLE VhfOperationHandle,
    _In_opt_ PVOID VhfOperationContext,
    _In_ PHID_XFER_PACKET HidTransferPacket
)
{
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationContext);
    UNREFERENCED_PARAMETER(HidTransferPacket);
    (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
}

static NTSTATUS EvtDevicePrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(Device);
    ULONG i, count;
    NTSTATUS status;

    if (ctx == NULL || ResourcesTranslated == NULL) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, STATUS_INVALID_PARAMETER);
        return STATUS_INVALID_PARAMETER;
    }

    UkeTouchRecordStep(UKE_TOUCH_STEP_PREPARE_HW);
    UkeTouchRecordPrepStep(UKE_TOUCH_PREP_PARSE_RES);
    count = WdfCmResourceListGetCount(ResourcesTranslated);
    ctx->HasSpb = FALSE;
    ctx->HasLcdIdGpio = FALSE;

    for (i = 0U; i < count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc == NULL) {
            continue;
        }
        if (desc->Type == CmResourceTypeConnection &&
            desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI &&
            !ctx->HasSpb) {
            ctx->SpbConnId.LowPart = desc->u.Connection.IdLowPart;
            ctx->SpbConnId.HighPart = desc->u.Connection.IdHighPart;
            ctx->HasSpb = TRUE;
        } else if (desc->Type == CmResourceTypeConnection &&
                   desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
                   desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO &&
                   !ctx->HasLcdIdGpio) {
            ctx->LcdIdConnId.LowPart = desc->u.Connection.IdLowPart;
            ctx->LcdIdConnId.HighPart = desc->u.Connection.IdHighPart;
            ctx->HasLcdIdGpio = TRUE;
        } else if (desc->Type == CmResourceTypeInterrupt && ctx->Interrupt == NULL) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR rawDesc = (ResourcesRaw != NULL) ? WdfCmResourceListGetDescriptor(ResourcesRaw, i) : NULL;
            WDF_INTERRUPT_CONFIG irqCfg;

            UkeTouchRecordPrepStep(UKE_TOUCH_PREP_IRQ_CREATE);
            if (rawDesc == NULL) {
                UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, STATUS_DEVICE_CONFIGURATION_ERROR);
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            }
            WDF_INTERRUPT_CONFIG_INIT(&irqCfg, EvtInterruptIsr, NULL);
            irqCfg.InterruptRaw = rawDesc;
            irqCfg.InterruptTranslated = desc;
            irqCfg.PassiveHandling = TRUE;
            status = WdfInterruptCreate(Device, &irqCfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->Interrupt);
            if (!NT_SUCCESS(status)) {
                UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, status);
                return status;
            }
        }
    }

    if (!ctx->HasSpb) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, STATUS_DEVICE_CONFIGURATION_ERROR);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    if (ctx->ReadWorkItem == NULL) {
        WDF_WORKITEM_CONFIG wiCfg;
        WDF_OBJECT_ATTRIBUTES wiAttrs;
        UkeTouchRecordPrepStep(UKE_TOUCH_PREP_READ_WI_CREATE);
        WDF_WORKITEM_CONFIG_INIT(&wiCfg, EvtReadWorkItem);
        WDF_OBJECT_ATTRIBUTES_INIT(&wiAttrs);
        wiAttrs.ParentObject = Device;
        status = WdfWorkItemCreate(&wiCfg, &wiAttrs, &ctx->ReadWorkItem);
        if (!NT_SUCCESS(status)) {
            UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, status);
            return status;
        }
    }

    if (ctx->ProbeWorkItem == NULL) {
        WDF_WORKITEM_CONFIG wiCfg;
        WDF_OBJECT_ATTRIBUTES wiAttrs;
        UkeTouchRecordPrepStep(UKE_TOUCH_PREP_PROBE_WI_CREATE);
        WDF_WORKITEM_CONFIG_INIT(&wiCfg, EvtProbeWorkItem);
        WDF_OBJECT_ATTRIBUTES_INIT(&wiAttrs);
        wiAttrs.ParentObject = Device;
        status = WdfWorkItemCreate(&wiCfg, &wiAttrs, &ctx->ProbeWorkItem);
        if (!NT_SUCCESS(status)) {
            UkeTouchRecordFailure(UKE_TOUCH_STEP_PREPARE_HW, status);
            return status;
        }
    }

    if (ctx->SpbTarget == NULL && ctx->HasSpb) {
        UkeTouchRecordPrepStep(UKE_TOUCH_PREP_OPEN_SPB);
        UkeTouchRecordStep(UKE_TOUCH_STEP_OPEN_SPB);
        status = UkeTouchOpenResHubTarget(Device, ctx->SpbConnId, GENERIC_READ | GENERIC_WRITE, &ctx->SpbTarget);
        if (!NT_SUCCESS(status)) {
            UkeTouchRecordFailure(UKE_TOUCH_STEP_OPEN_SPB, status);
            return status;
        }
    }

    if (ctx->TlmmPin54 == NULL) {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = 0x0F136000LL; /* SM7675 TLMM GPIO 54 (Novatek IRQ) */
        ctx->TlmmPin54 = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    }

    if (ctx->PollTimer == NULL) {
        WDF_TIMER_CONFIG tCfg;
        WDF_OBJECT_ATTRIBUTES tAttrs;
        WDF_TIMER_CONFIG_INIT_PERIODIC(&tCfg, EvtPollTimer, 8U);
        tCfg.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&tAttrs);
        tAttrs.ParentObject = Device;
        (void)WdfTimerCreate(&tCfg, &tAttrs, &ctx->PollTimer);
    }

    UkeTouchRecordPrepStep(UKE_TOUCH_PREP_OK);
    UkeTouchRecordStep(UKE_TOUCH_STEP_PREPARE_HW_OK);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceReleaseHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    InterlockedExchange(&ctx->DeviceReady, 0);
    InterlockedExchange(&ctx->ProbeDone, 0);
    InterlockedExchange(&ctx->TrimReady, 0);
    InterlockedExchange(&ctx->MissedIrqDuringProbe, 0);
    if (ctx->PollTimer != NULL) {
        WdfTimerStop(ctx->PollTimer, TRUE);
    }
    if (ctx->ProbeWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ProbeWorkItem);
    }
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ReadWorkItem);
    }
    if (ctx->TlmmPin54 != NULL) {
        MmUnmapIoSpace((PVOID)ctx->TlmmPin54, 0x1000U);
        ctx->TlmmPin54 = NULL;
    }
    if (ctx->SpbTarget != NULL) {
        WdfIoTargetClose(ctx->SpbTarget);
        WdfObjectDelete(ctx->SpbTarget);
        ctx->SpbTarget = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(Device);
    NTSTATUS status;

    UNREFERENCED_PARAMETER(PreviousState);

    UkeTouchRecordStep(UKE_TOUCH_STEP_D0_ENTRY);
    InterlockedExchange(&ctx->ProbeDone, 0);
    InterlockedExchange(&ctx->TrimReady, 0);
    InterlockedExchange(&ctx->MissedIrqDuringProbe, 0);

    if (ctx->SpbTarget == NULL && ctx->HasSpb) {
        UkeTouchRecordStep(UKE_TOUCH_STEP_OPEN_SPB);
        status = UkeTouchOpenResHubTarget(Device, ctx->SpbConnId, GENERIC_READ | GENERIC_WRITE, &ctx->SpbTarget);
        if (!NT_SUCCESS(status)) {
            UkeTouchRecordFailure(UKE_TOUCH_STEP_OPEN_SPB, status);
            return status;
        }
    }

    if (ctx->VhfHandle != NULL && !ctx->VhfStarted) {
        UkeTouchRecordStep(UKE_TOUCH_STEP_VHF_START);
        status = VhfStart(ctx->VhfHandle);
        if (!NT_SUCCESS(status)) {
            UkeTouchRecordFailure(UKE_TOUCH_STEP_VHF_START, status);
            return status;
        }
        ctx->VhfStarted = TRUE;
    }

    InterlockedExchange(&ctx->DeviceReady, 1);
    if (ctx->PollTimer != NULL) {
        WdfTimerStart(ctx->PollTimer, WDF_REL_TIMEOUT_IN_MS(8U));
    }
    if (ctx->ProbeWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->ProbeWorkItem);
    }
    UkeTouchRecordStep(UKE_TOUCH_STEP_D0_ENTRY_OK);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx(Device);
    UNREFERENCED_PARAMETER(TargetState);

    InterlockedExchange(&ctx->DeviceReady, 0);
    InterlockedExchange(&ctx->ProbeDone, 0);
    InterlockedExchange(&ctx->TrimReady, 0);
    InterlockedExchange(&ctx->MissedIrqDuringProbe, 0);
    if (ctx->PollTimer != NULL) {
        WdfTimerStop(ctx->PollTimer, TRUE);
    }
    if (ctx->ProbeWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ProbeWorkItem);
    }
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ReadWorkItem);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceSelfManagedIoInit(_In_ WDFDEVICE Device)
{
    UNREFERENCED_PARAMETER(Device);

    UkeTouchWriteParamDword(L"FailStep", 0);
    UkeTouchWriteParamDword(L"LastError", 0);
    UkeTouchRecordStep(UKE_TOUCH_STEP_SELF_MANAGED_OK);
    return STATUS_SUCCESS;
}

static VOID EvtDeviceCleanup(_In_ WDFOBJECT Object)
{
    PUKE_TOUCH_CTX ctx = UkeTouchGetCtx((WDFDEVICE)Object);
    if (ctx == NULL) {
        return;
    }
    InterlockedExchange(&ctx->DeviceReady, 0);
    InterlockedExchange(&ctx->ProbeDone, 0);
    InterlockedExchange(&ctx->TrimReady, 0);
    if (ctx->VhfHandle != NULL) {
        VhfDelete(ctx->VhfHandle, (KeGetCurrentIrql() == PASSIVE_LEVEL) ? TRUE : FALSE);
        ctx->VhfHandle = NULL;
        ctx->VhfStarted = FALSE;
    }
    if (ctx->TrackCore != NULL) {
        ExFreePoolWithTag(ctx->TrackCore, UKE_TOUCH_POOL_TAG);
        ctx->TrackCore = NULL;
    }
}

static NTSTATUS EvtDriverDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCfg;
    WDF_OBJECT_ATTRIBUTES devAttrs;
    WDF_OBJECT_ATTRIBUTES lockAttrs;
    WDFDEVICE device;
    PUKE_TOUCH_CTX ctx;
    VHF_CONFIG vhfCfg;

    UNREFERENCED_PARAMETER(Driver);

    UkeTouchRecordStep(UKE_TOUCH_STEP_DEVICE_ADD);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCfg);
    pnpCfg.EvtDevicePrepareHardware = EvtDevicePrepareHardware;
    pnpCfg.EvtDeviceReleaseHardware = EvtDeviceReleaseHardware;
    pnpCfg.EvtDeviceD0Entry = EvtDeviceD0Entry;
    pnpCfg.EvtDeviceD0Exit = EvtDeviceD0Exit;
    pnpCfg.EvtDeviceSelfManagedIoInit = EvtDeviceSelfManagedIoInit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCfg);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&devAttrs, UKE_TOUCH_CTX);
    devAttrs.EvtCleanupCallback = EvtDeviceCleanup;
    status = WdfDeviceCreate(&DeviceInit, &devAttrs, &device);
    if (!NT_SUCCESS(status)) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_DEVICE_ADD, status);
        return status;
    }

    ctx = UkeTouchGetCtx(device);
    if (ctx == NULL) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_DEVICE_ADD, STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = device;
    ctx->MatchedProfileIdx = 0xFFFFFFFFU;
    ctx->IsCascade = TRUE;
    ctx->EventBufAddr = UKE_NVT_CASCADE_EVENT_BUF_ADDR;
    ctx->RawPipe0Addr = UKE_NVT_CASCADE_RAW_PIPE0_ADDR;
    ctx->SwrstN8Addr = g_UkeNvtRegProfiles[0].SwrstN8Addr;
    ctx->LcdIdValue = 0xFFU;
    ctx->LastLcdIdStatus = STATUS_NOT_FOUND;
    ctx->TrackCore = (UKE_TOUCH_TRACK_CORE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*ctx->TrackCore), UKE_TOUCH_POOL_TAG);
    if (ctx->TrackCore == NULL) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_DEVICE_ADD, STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    UkeTouchTrackCoreReset(ctx->TrackCore, 0U, 1U);

    WDF_OBJECT_ATTRIBUTES_INIT(&lockAttrs);
    lockAttrs.ParentObject = device;
    status = WdfWaitLockCreate(&lockAttrs, &ctx->ReadLock);
    if (!NT_SUCCESS(status)) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_DEVICE_ADD, status);
        return status;
    }

    VHF_CONFIG_INIT(&vhfCfg, WdfDeviceWdmGetDeviceObject(device), UKE_TOUCH_HID_DESC_LEN, (PUCHAR)g_UkeTouchHidDescriptor);
    vhfCfg.VhfClientContext = ctx;
    vhfCfg.VendorID = 0x0603U;
    vhfCfg.ProductID = 0x6532U;
    vhfCfg.VersionNumber = 0x0100U;
    vhfCfg.EvtVhfAsyncOperationGetFeature = EvtVhfGetFeature;
    vhfCfg.EvtVhfAsyncOperationSetFeature = EvtVhfNoOpSuccess;
    vhfCfg.EvtVhfAsyncOperationWriteReport = EvtVhfNoOpSuccess;

    UkeTouchRecordStep(UKE_TOUCH_STEP_VHF_CREATE);
    status = VhfCreate(&vhfCfg, &ctx->VhfHandle);
    if (!NT_SUCCESS(status)) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_VHF_CREATE, status);
        return status;
    }

    UkeTouchRecordStep(UKE_TOUCH_STEP_DEVICE_ADD_OK);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    NTSTATUS status;

    UkeTouchInitTelemetryPath(RegistryPath);
    UkeTouchWriteParamDword(L"FailStep", 0);
    UkeTouchWriteParamDword(L"LastError", 0);
    UkeTouchWriteParamDword(L"PrepStep", 0);
    UkeTouchWriteParamDword(L"ProbeStep", 0);
    UkeTouchWriteParamDword(L"ProbeFailStep", 0);
    UkeTouchWriteParamDword(L"ProbeLastError", 0);
    UkeTouchRecordStep(UKE_TOUCH_STEP_DRIVER_ENTRY);

    WDF_DRIVER_CONFIG_INIT(&config, EvtDriverDeviceAdd);
    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        UkeTouchRecordFailure(UKE_TOUCH_STEP_DRIVER_ENTRY, status);
    }
    return status;
}
