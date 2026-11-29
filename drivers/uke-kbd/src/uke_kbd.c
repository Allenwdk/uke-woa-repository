// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4324)
#include <ntddk.h>
#include <wdf.h>
#include <reshub.h>
#include <spb.h>
#include <gpio.h>
#include <vhf.h>
#include <ntddvdeo.h>
#pragma warning(pop)
#include "uke_kbd_proto.h"

#define UKE_KBD_POOL_TAG      'dbKU'
#define UKE_KBD_IO_TIMEOUT_MS 1500U

typedef struct _UKE_KBD_CTX {
    WDFDEVICE       Device;
    WDFINTERRUPT    Interrupt;
    WDFWORKITEM     ReadWorkItem;
    WDFWORKITEM     LedWorkItem;
    WDFWORKITEM     DiagWorkItem;
    WDFTIMER        DiagTimer;
    WDFTIMER        LedRetryTimer;
    PEX_TIMER       HrPollTimer;
    WDFWAITLOCK     ReadLock;
    volatile ULONG *TlmmPin116;
    LONG            LastPollIsrCount;
    ULONG           StuckIrqTicks;
    ULONG           LowIrqTicks;
    ULONG           PollTriggerCount;
    BOOLEAN         PollFallbackActive;
    volatile LONG   PendingScreenBrightDelta;
    VHFHANDLE       VhfHandle;
    BOOLEAN         VhfStarted;
    volatile LONG   DeviceReady;

    BOOLEAN         HasSpb;
    LARGE_INTEGER   SpbConnId;
    WDFIOTARGET     SpbTarget;

    BOOLEAN         HasGpioOut;
    LARGE_INTEGER   GpioOutConnId;
    WDFIOTARGET     GpioOutTarget;

    BOOLEAN         HasGpioStatus;
    LARGE_INTEGER   GpioStatusConnId;
    WDFIOTARGET     GpioStatusTarget;

    volatile LONG   IrqPending;
    volatile LONG   IsrCount;
    volatile LONG   FwUploadAttempted;
    volatile LONG   VersionQueried;
    volatile LONG   HostInitDone;
    volatile LONG   NeedReactivate;
    volatile LONG   PendingLedState;
    volatile LONG   DesiredCapsLed;
    volatile LONG   LedAcked;
    volatile LONG   ForceLedResync;
    volatile LONG   PendingBacklightLevel;
    volatile LONG   TpInputMode;
    volatile LONG   TpSelectiveFlags;
    volatile LONG   TpGetFeatCount;
    volatile LONG   TpSetFeatCount;
    volatile LONG   DiagDirty;
    BOOLEAN         InHostInit;
    BOOLEAN         LastConnected;
    uke_u8          BacklightLevel;
    ULONG           DiagReadCount;
    ULONG           LastLoggedI2cStatus;
    ULONG           FirstLoggedPktHdr;
    ULONG           LastLoggedReportId;
    ULONG           LastVhfStatus;
    ULONG           VhfReportCount;
    ULONG           VhfKbdCount;
    ULONG           VhfNonZeroKbdCount;
    ULONG           VhfTpCount;
    ULONG           VhfMouseCount;
    ULONG           VhfConsCount;
    ULONG           LastKbdDw0;
    ULONG           LastKbdDw1;
    ULONG           LastKbdKeyMax;
    ULONG           LastConsUsage;
    ULONG           LastTpRawDw0;
    ULONG           LastTpRawDw1;
    ULONG           LastPogoRawStatus;
    ULONG           LedWriteCount;
    ULONG           LastLedCapsOn;
    ULONG           LastLedI2cStatus;
    ULONG           LedHist;
    ULONG           LastLedRawDw;
    ULONG           LedAckCount;
    ULONG           ReactivateCount;
    ULONG           FnComboCount;
    ULONG           ConsHist0;
    ULONG           ConsHist1;
    ULONG           KbdKeyHist0;
    ULONG           KbdKeyHist1;
    ULONG           LastConsLogged;
    ULONG           LastKeyLogged;

    uke_u8          RawReadBuf[UKE_KBD_I2C_READ_LEN];
    uke_u8          CmdWriteBuf[UKE_KBD_I2C_CMD_WRITE_LEN];
    uke_u8          BootPktBuf[UKE_KBD_BOOT_DATA_I2C_LEN];
    uke_u8          PtpReportBuf[UKE_KBD_REPORT_LEN_TP_PTP];
    uke_u8          SynthMouseBuf[UKE_KBD_REPORT_LEN_MOUSE];
    UKE_KBD_TP_MOUSE_STATE TpMouseState;
    UKE_KBD_FN_STATE       FnState;
    UKE_KBD_PARSED_REPORT  ParsedRep;
} UKE_KBD_CTX, *PUKE_KBD_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_KBD_CTX, UkeKbdGetCtx);

static VOID UkeKbdFormatResHubPath(LARGE_INTEGER ConnId, WCHAR *OutChars, UNICODE_STRING *OutStr)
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

#define UKE_KBD_REG_MAX_CHARS 191

enum {
    UKE_KBD_STEP_DRIVER_ENTRY    = 1,
    UKE_KBD_STEP_DEVICE_ADD      = 2,
    UKE_KBD_STEP_VHF_CREATE      = 3,
    UKE_KBD_STEP_DEVICE_ADD_OK   = 4,
    UKE_KBD_STEP_PREPARE_HW      = 5,
    UKE_KBD_STEP_OPEN_SPB        = 6,
    UKE_KBD_STEP_PREPARE_HW_OK   = 7,
    UKE_KBD_STEP_D0_ENTRY        = 8,
    UKE_KBD_STEP_VHF_START       = 9,
    UKE_KBD_STEP_D0_ENTRY_OK     = 10,
    UKE_KBD_STEP_SELF_MANAGED_OK = 11
};

static WCHAR g_UkeKbdSvcPathBuf[UKE_KBD_REG_MAX_CHARS + 1];
static UNICODE_STRING g_UkeKbdSvcPath = { 0, 0, NULL };

static VOID UkeKbdInitTelemetryPath(_In_opt_ PUNICODE_STRING RegistryPath)
{
    ULONG byteLen;
    ULONG charCount;
    ULONG i;

    if (RegistryPath == NULL || RegistryPath->Buffer == NULL || RegistryPath->Length == 0) {
        return;
    }

    byteLen = RegistryPath->Length;
    charCount = byteLen / (ULONG)sizeof(WCHAR);
    if (charCount == 0 || charCount > UKE_KBD_REG_MAX_CHARS) {
        return;
    }

    for (i = 0; i < charCount; i++) {
        g_UkeKbdSvcPathBuf[i] = RegistryPath->Buffer[i];
    }
    g_UkeKbdSvcPathBuf[charCount] = L'\0';

    g_UkeKbdSvcPath.Buffer = g_UkeKbdSvcPathBuf;
    g_UkeKbdSvcPath.Length = (USHORT)(charCount * (ULONG)sizeof(WCHAR));
    g_UkeKbdSvcPath.MaximumLength = (USHORT)((charCount + 1U) * (ULONG)sizeof(WCHAR));
}

static VOID UkeKbdWriteParamDword(_In_ PCWSTR ValueName, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oaSvc;
    OBJECT_ATTRIBUTES oaParams;
    HANDLE svcKey = NULL;
    HANDLE paramsKey = NULL;
    UNICODE_STRING paramsSubkey;
    UNICODE_STRING uValName;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        g_UkeKbdSvcPath.Length == 0 ||
        g_UkeKbdSvcPath.Buffer == NULL) {
        return;
    }

    InitializeObjectAttributes(
        &oaSvc,
        &g_UkeKbdSvcPath,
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

static VOID UkeKbdRecordStep(_In_ ULONG Step)
{
    UkeKbdWriteParamDword(L"DiagStep", Step);
}

static VOID UkeKbdRecordFailure(_In_ ULONG Step, _In_ NTSTATUS Status)
{
    UkeKbdWriteParamDword(L"FailStep", Step);
    UkeKbdWriteParamDword(L"LastError", (ULONG)Status);
}

static NTSTATUS UkeKbdOpenResHubTarget(WDFDEVICE Device, LARGE_INTEGER ConnId, ACCESS_MASK Access, WDFIOTARGET *OutTarget)
{
    WCHAR pathBuf[48];
    UNICODE_STRING pathStr;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    WDFIOTARGET target = NULL;
    NTSTATUS status;

    UkeKbdFormatResHubPath(ConnId, pathBuf, &pathStr);

    status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, &target);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &pathStr, Access);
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

static VOID UkeKbdInitTimeoutOpts(_Out_ PWDF_REQUEST_SEND_OPTIONS Opts)
{
    WDF_REQUEST_SEND_OPTIONS_INIT(Opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(Opts, WDF_REL_TIMEOUT_IN_MS(UKE_KBD_IO_TIMEOUT_MS));
}

static NTSTATUS UkeKbdWriteGpioOutPins(_In_ PUKE_KBD_CTX Ctx, _In_ UCHAR PinMask)
{
    WDF_MEMORY_DESCRIPTOR inDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    UCHAR val = PinMask;

    if (Ctx->GpioOutTarget == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &val, sizeof(val));
    UkeKbdInitTimeoutOpts(&reqOpts);
    return WdfIoTargetSendIoctlSynchronously(Ctx->GpioOutTarget, NULL, IOCTL_GPIO_WRITE_PINS, &inDesc, NULL, &reqOpts, NULL);
}

static VOID UkeKbdSampleGpioStatusPin(_In_ PUKE_KBD_CTX Ctx)
{
    WDF_MEMORY_DESCRIPTOR outDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    UCHAR pinVal = 0U;
    NTSTATUS status;

    if (Ctx->GpioStatusTarget == NULL) {
        return;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, &pinVal, sizeof(pinVal));
    UkeKbdInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendIoctlSynchronously(Ctx->GpioStatusTarget, NULL, IOCTL_GPIO_READ_PINS, NULL, &outDesc, &reqOpts, NULL);
    UkeKbdWriteParamDword(L"GpioStatusReadSt", (ULONG)status);
    if (NT_SUCCESS(status)) {
        UkeKbdWriteParamDword(L"GpioStatusPin", (ULONG)pinVal);
    }
}

static VOID UkeKbdPulseResetPin(PUKE_KBD_CTX Ctx)
{
    LARGE_INTEGER delay;
    NTSTATUS status;

    if (Ctx->GpioOutTarget == NULL) {
        return;
    }

    /* Nanosic_GPIO_register: reset=0,sleep=0 (2ms) -> reset=1 (500ms) -> sleep=1 (50ms). */
    status = UkeKbdWriteGpioOutPins(Ctx, 0x00U);
    UkeKbdWriteParamDword(L"GpioOutLowStatus", (ULONG)status);
    delay.QuadPart = -20000LL; /* 2 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);

    status = UkeKbdWriteGpioOutPins(Ctx, 0x02U);
    UkeKbdWriteParamDword(L"GpioOutMidStatus", (ULONG)status);
    delay.QuadPart = -5000000LL; /* 500 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);

    status = UkeKbdWriteGpioOutPins(Ctx, 0x03U);
    UkeKbdWriteParamDword(L"GpioOutStatus", (ULONG)status);
    delay.QuadPart = -500000LL; /* 50 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static VOID UkeKbdRecordConsHist(_In_ PUKE_KBD_CTX Ctx, _In_ ULONG Usage)
{
    if (Usage == 0U || Usage == Ctx->LastConsLogged) {
        return;
    }
    Ctx->LastConsLogged = Usage;
    Ctx->ConsHist1 = (Ctx->ConsHist1 << 16U) | ((Ctx->ConsHist0 >> 16U) & 0xFFFFU);
    Ctx->ConsHist0 = (Ctx->ConsHist0 << 16U) | (Usage & 0xFFFFU);
}

static VOID UkeKbdRecordKeyHist(_In_ PUKE_KBD_CTX Ctx, _In_ ULONG KeyCode)
{
    if (KeyCode == 0U || KeyCode == Ctx->LastKeyLogged) {
        return;
    }
    Ctx->LastKeyLogged = KeyCode;
    Ctx->KbdKeyHist1 = (Ctx->KbdKeyHist1 << 8U) | ((Ctx->KbdKeyHist0 >> 24U) & 0xFFU);
    Ctx->KbdKeyHist0 = (Ctx->KbdKeyHist0 << 8U) | (KeyCode & 0xFFU);
}

static NTSTATUS UkeKbdReadAndDispatchOnce(_In_ PUKE_KBD_CTX Ctx)
{
    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    WDF_MEMORY_DESCRIPTOR inDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    UCHAR cmdByte = UKE_KBD_I2C_READ_CMD_BYTE;
    ULONG_PTR bytesDone = 0;
    uke_u32 readLen;
    uke_u32 offset;
    ULONG hdr;
    UKE_KBD_VENDOR_INFO vendorInfo;
    NTSTATUS status;
    BOOLEAN logI2cDiag;

    if (Ctx->SpbTarget == NULL || !Ctx->VhfStarted ||
        InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    RtlZeroMemory(Ctx->RawReadBuf, sizeof(Ctx->RawReadBuf));

    /* Nanosic_i2c_read: combined 2-msg transfer [W 1B 0x4C, R 68B]. */
    SPB_TRANSFER_LIST_INIT(&seq.List, 2);
    seq.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, &cmdByte, sizeof(cmdByte));
    seq.ExtraTransfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, Ctx->RawReadBuf, sizeof(Ctx->RawReadBuf));

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &seq, sizeof(seq));
    UkeKbdInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_EXECUTE_SEQUENCE, &inDesc, NULL, &reqOpts, &bytesDone);

    Ctx->DiagReadCount++;
    logI2cDiag = (!NT_SUCCESS(status) || Ctx->DiagReadCount <= 2U || (ULONG)status != Ctx->LastLoggedI2cStatus);
    if (logI2cDiag) {
        Ctx->LastLoggedI2cStatus = (ULONG)status;
        UkeKbdWriteParamDword(L"LastI2cStatus", (ULONG)status);
        UkeKbdWriteParamDword(L"LastI2cBytes", (ULONG)bytesDone);
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* SpbCx/uke-qup-i2c sums TX+RX bytes (69); clamp strictly to RawReadBuf capacity (68). */
    readLen = (bytesDone > (ULONG_PTR)sizeof(Ctx->RawReadBuf))
        ? (uke_u32)sizeof(Ctx->RawReadBuf)
        : (uke_u32)bytesDone;

    hdr = ((ULONG)Ctx->RawReadBuf[0]) |
          ((ULONG)Ctx->RawReadBuf[1] << 8U) |
          ((ULONG)Ctx->RawReadBuf[2] << 16U) |
          ((ULONG)Ctx->RawReadBuf[3] << 24U);
    if (hdr != 0U && Ctx->FirstLoggedPktHdr == 0U) {
        Ctx->FirstLoggedPktHdr = hdr;
        UkeKbdWriteParamDword(L"FirstPktHdr", hdr);
    } else if (Ctx->DiagReadCount == 1U) {
        UkeKbdWriteParamDword(L"FirstPktHdr", hdr);
    }

    RtlZeroMemory(&vendorInfo, sizeof(vendorInfo));
    offset = UKE_KBD_I2C_FRAME_HDR_LEN;
    while (UkeKbdParseI2cFrameNext(Ctx->RawReadBuf, readLen, &offset, &Ctx->ParsedRep, &vendorInfo)) {
        HID_XFER_PACKET pkt;
        NTSTATUS vhfSt = STATUS_SUCCESS;
        BOOLEAN submitted = FALSE;

        RtlZeroMemory(&pkt, sizeof(pkt));

        if (Ctx->ParsedRep.ReportId == UKE_KBD_REPORT_ID_TP) {
            LONG tpMode = InterlockedCompareExchange(&Ctx->TpInputMode, 0, 0);
            ULONGLONG qit = KeQueryInterruptTime();
            ULONG tpDw0 = ((ULONG)Ctx->ParsedRep.Data[0]) |
                          ((ULONG)Ctx->ParsedRep.Data[1] << 8U) |
                          ((ULONG)Ctx->ParsedRep.Data[2] << 16U) |
                          ((ULONG)Ctx->ParsedRep.Data[3] << 24U);
            ULONG tpDw1 = ((ULONG)Ctx->ParsedRep.Data[4]) |
                          ((ULONG)Ctx->ParsedRep.Data[5] << 8U) |
                          ((ULONG)Ctx->ParsedRep.Data[6] << 16U) |
                          ((ULONG)Ctx->ParsedRep.Data[7] << 24U);

            Ctx->VhfTpCount++;
            if (Ctx->LastTpRawDw0 == 0U && (Ctx->ParsedRep.Data[2] & 0x01U) != 0U) {
                Ctx->LastTpRawDw0 = tpDw0;
                Ctx->LastTpRawDw1 = tpDw1;
            }

            if (tpMode == (LONG)UKE_KBD_TP_INPUT_MODE_PTP) {
                LONG tpSel = InterlockedCompareExchange(&Ctx->TpSelectiveFlags, 0, 0);
                uke_u16 scanTime100us = (uke_u16)((qit / 1000ULL) & 0xFFFFU);
                if (UkeKbdBuildPtpReport(Ctx->ParsedRep.Data, scanTime100us, Ctx->PtpReportBuf, sizeof(Ctx->PtpReportBuf))) {
                    if ((tpSel & 0x01L) == 0L) {
                        RtlZeroMemory(Ctx->PtpReportBuf + 2U, 19U);
                    }
                    if ((tpSel & 0x02L) == 0L) {
                        Ctx->PtpReportBuf[1] = 0U;
                    }
                    pkt.reportBuffer = Ctx->PtpReportBuf;
                    pkt.reportBufferLen = UKE_KBD_REPORT_LEN_TP_PTP;
                    pkt.reportId = UKE_KBD_REPORT_ID_TP;
                    vhfSt = VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
                    submitted = TRUE;
                }
            } else {
                uke_u32 nowMs = (uke_u32)(qit / 10000ULL);
                uke_u8 tapClick = 0U;
                if (UkeKbdSynthMouseFromTp(&Ctx->TpMouseState, Ctx->ParsedRep.Data, nowMs, Ctx->SynthMouseBuf, &tapClick)) {
                    pkt.reportBuffer = Ctx->SynthMouseBuf;
                    pkt.reportBufferLen = UKE_KBD_REPORT_LEN_MOUSE;
                    pkt.reportId = UKE_KBD_REPORT_ID_MOUSE;
                    vhfSt = VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
                    Ctx->VhfMouseCount++;
                    submitted = TRUE;
                }
                if (tapClick != 0U) {
                    uke_u8 tapBuf[UKE_KBD_REPORT_LEN_MOUSE];
                    RtlZeroMemory(tapBuf, sizeof(tapBuf));
                    tapBuf[0] = UKE_KBD_REPORT_ID_MOUSE;
                    tapBuf[1] = tapClick;
                    pkt.reportBuffer = tapBuf;
                    pkt.reportBufferLen = sizeof(tapBuf);
                    pkt.reportId = UKE_KBD_REPORT_ID_MOUSE;
                    vhfSt = VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
                    tapBuf[1] = 0U;
                    (void)VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
                    Ctx->VhfMouseCount += 2U;
                    submitted = TRUE;
                }
            }
            InterlockedExchange(&Ctx->DiagDirty, 1);
        } else if (Ctx->ParsedRep.ReportId == UKE_KBD_REPORT_ID_KBD) {
            ULONG ki;
            uke_u8 cycleBl = 0U;
            uke_u8 capsReleased = 0U;
            int translated;

            Ctx->VhfKbdCount++;
            for (ki = 3U; ki < UKE_KBD_REPORT_LEN_KBD; ++ki) {
                ULONG kc = (ULONG)Ctx->ParsedRep.Data[ki];
                if (kc > Ctx->LastKbdKeyMax) {
                    Ctx->LastKbdKeyMax = kc;
                }
                if (kc != 0U) {
                    UkeKbdRecordKeyHist(Ctx, kc);
                }
            }

            translated = UkeKbdFilterKeyReport(&Ctx->FnState, Ctx->ParsedRep.Data, &cycleBl, &capsReleased);
            if (translated != 0) {
                Ctx->FnComboCount++;
            }
            if (cycleBl != 0U) {
                Ctx->BacklightLevel = UkeKbdStepBacklightLevel(Ctx->BacklightLevel, 0);
                InterlockedExchange(&Ctx->PendingBacklightLevel, (LONG)Ctx->BacklightLevel);
                if (Ctx->LedWorkItem != NULL) {
                    WdfWorkItemEnqueue(Ctx->LedWorkItem);
                }
            }
            if (capsReleased != 0U &&
                InterlockedCompareExchange(&Ctx->DesiredCapsLed, 0, 0) != 0 &&
                Ctx->LedRetryTimer != NULL) {
                /* Re-assert Caps Lock LED right after Caps Lock key-up so it never drops on release. */
                InterlockedExchange(&Ctx->ForceLedResync, 1);
                WdfTimerStart(Ctx->LedRetryTimer, WDF_REL_TIMEOUT_IN_MS(40U));
            }

            pkt.reportBuffer = Ctx->ParsedRep.Data;
            pkt.reportBufferLen = Ctx->ParsedRep.ReportLength;
            pkt.reportId = Ctx->ParsedRep.ReportId;
            vhfSt = VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
            submitted = TRUE;

            if ((Ctx->ParsedRep.Data[1] | Ctx->ParsedRep.Data[3] | Ctx->ParsedRep.Data[4] |
                 Ctx->ParsedRep.Data[5] | Ctx->ParsedRep.Data[6] | Ctx->ParsedRep.Data[7] |
                 Ctx->ParsedRep.Data[8]) != 0U) {
                Ctx->VhfNonZeroKbdCount++;
                Ctx->LastKbdDw0 = ((ULONG)Ctx->ParsedRep.Data[0]) |
                                  ((ULONG)Ctx->ParsedRep.Data[1] << 8U) |
                                  ((ULONG)Ctx->ParsedRep.Data[2] << 16U) |
                                  ((ULONG)Ctx->ParsedRep.Data[3] << 24U);
                Ctx->LastKbdDw1 = ((ULONG)Ctx->ParsedRep.Data[4]) |
                                  ((ULONG)Ctx->ParsedRep.Data[5] << 8U) |
                                  ((ULONG)Ctx->ParsedRep.Data[6] << 16U) |
                                  ((ULONG)Ctx->ParsedRep.Data[7] << 24U);
            }
            InterlockedExchange(&Ctx->DiagDirty, 1);
        } else {
            pkt.reportBuffer = Ctx->ParsedRep.Data;
            pkt.reportBufferLen = Ctx->ParsedRep.ReportLength;
            pkt.reportId = Ctx->ParsedRep.ReportId;
            vhfSt = VhfReadReportSubmit(Ctx->VhfHandle, &pkt);
            submitted = TRUE;

            if (Ctx->ParsedRep.ReportId == UKE_KBD_REPORT_ID_MOUSE) {
                Ctx->VhfMouseCount++;
            } else if (Ctx->ParsedRep.ReportId == UKE_KBD_REPORT_ID_CONS) {
                ULONG usage = ((ULONG)Ctx->ParsedRep.Data[1]) | ((ULONG)Ctx->ParsedRep.Data[2] << 8U);
                Ctx->VhfConsCount++;
                if (usage != 0U) {
                    Ctx->LastConsUsage = usage;
                    UkeKbdRecordConsHist(Ctx, usage);
                    /* Keyboard backlight Fn combos (HID Consumer 0x0079 Up / 0x007A Down / 0x007C Toggle) */
                    if (usage == 0x0079U || usage == 0x007AU || usage == 0x007CU) {
                        int dir = (usage == 0x0079U) ? 1 : ((usage == 0x007AU) ? -1 : 0);
                        Ctx->BacklightLevel = UkeKbdStepBacklightLevel(Ctx->BacklightLevel, dir);
                        InterlockedExchange(&Ctx->PendingBacklightLevel, (LONG)Ctx->BacklightLevel);
                        if (Ctx->LedWorkItem != NULL) {
                            WdfWorkItemEnqueue(Ctx->LedWorkItem);
                        }
                    } else if (usage == 0x006FU || usage == 0x0070U) {
                        /* Display Brightness Increment (0x6F) / Decrement (0x70) -> \DosDevices\UkeBacklight */
                        LONG delta = (usage == 0x006FU) ? 10L : -10L;
                        InterlockedAdd(&Ctx->PendingScreenBrightDelta, delta);
                        if (Ctx->LedWorkItem != NULL) {
                            WdfWorkItemEnqueue(Ctx->LedWorkItem);
                        }
                    }
                }
            }
            InterlockedExchange(&Ctx->DiagDirty, 1);
        }

        if (submitted) {
            Ctx->VhfReportCount++;
            if (!NT_SUCCESS(vhfSt) || Ctx->VhfReportCount == 1U) {
                Ctx->LastVhfStatus = (ULONG)vhfSt;
            }
            Ctx->LastLoggedReportId = (ULONG)pkt.reportId;
        }
    }

    if (vendorInfo.HasPogoStatus) {
        BOOLEAN nowConn = (vendorInfo.Connected != 0U);
        if ((ULONG)vendorInfo.PogoRawStatus != Ctx->LastPogoRawStatus) {
            Ctx->LastPogoRawStatus = (ULONG)vendorInfo.PogoRawStatus;
            InterlockedExchange(&Ctx->DiagDirty, 1);
        }
        /*
         * Only re-run host activation on a real Disconnected -> Connected pogo hotplug transition.
         * Active Pad 7 XM_O firmware reports PogoRawStatus=0x23 (Connected=1, PogoOk=1, Power=1)
         * in normal operation; do NOT re-activate on bit4==0.
         */
        if (!Ctx->LastConnected && nowConn &&
            InterlockedCompareExchange(&Ctx->HostInitDone, 0, 0) != 0 &&
            !Ctx->InHostInit) {
            InterlockedExchange(&Ctx->NeedReactivate, 1);
        }
        Ctx->LastConnected = nowConn;
    }
    if (vendorInfo.HasLedAck) {
        Ctx->LedAckCount++;
        InterlockedExchange(&Ctx->LedAcked, 1);
        InterlockedExchange(&Ctx->DiagDirty, 1);
    }
    if (vendorInfo.HasHallStatus) {
        UkeKbdWriteParamDword(L"HallNear", (ULONG)vendorInfo.HallNear);
    }
    if (vendorInfo.HasFwVersion) {
        UkeKbdWriteParamDword(L"FwVersionHdr", (ULONG)vendorInfo.FwVersionHdr);
    }
    if (vendorInfo.HasKbdVersion) {
        UkeKbdWriteParamDword(L"KbdVersion", (ULONG)vendorInfo.KbdVersion);
        UkeKbdWriteParamDword(L"TpVersion", (ULONG)vendorInfo.TpVersion);
    }

    return STATUS_SUCCESS;
}

static VOID UkeKbdSleepMs(_In_ ULONG Millis);

static NTSTATUS UkeKbdSendHostCmd1(
    _In_ PUKE_KBD_CTX Ctx,
    _In_ uke_u8 Dst,
    _In_ uke_u8 Target,
    _In_ uke_u8 Cmd,
    _In_ uke_u8 Val
)
{
    WDF_MEMORY_DESCRIPTOR writeDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    ULONG_PTR written = 0;

    if (Ctx->SpbTarget == NULL || !UkeKbdBuildHostCmd1(Ctx->CmdWriteBuf, sizeof(Ctx->CmdWriteBuf), Dst, Target, Cmd, Val)) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&writeDesc, Ctx->CmdWriteBuf, sizeof(Ctx->CmdWriteBuf));
    UkeKbdInitTimeoutOpts(&reqOpts);
    return WdfIoTargetSendWriteSynchronously(Ctx->SpbTarget, NULL, &writeDesc, NULL, &reqOpts, &written);
}

static VOID UkeKbdActivateKeyboardAndTouchpad(_In_ PUKE_KBD_CTX Ctx)
{
    NTSTATUS st;

    if (Ctx->SpbTarget == NULL || !Ctx->VhfStarted ||
        InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    if (InterlockedCompareExchange(&Ctx->HostInitDone, 0, 0) != 0) {
        Ctx->ReactivateCount++;
    }
    Ctx->InHostInit = TRUE;

    /* 1. Screen ON / Set keyboard power on (0x25 = 0x01) */
    st = UkeKbdSendHostCmd1(Ctx, 0x31U, 0x38U, 0x25U, 0x01U);
    UkeKbdWriteParamDword(L"PowerOnWriteSt", (ULONG)st);
    UkeKbdSleepMs(30U);
    (void)UkeKbdReadAndDispatchOnce(Ctx);

    if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        Ctx->InHostInit = FALSE;
        return;
    }

    /* 2. Enable Precision Touchpad HID reporting (0x21 = 0x01) */
    st = UkeKbdSendHostCmd1(Ctx, 0x31U, 0x38U, 0x21U, 0x01U);
    UkeKbdWriteParamDword(L"TpEnableWriteSt", (ULONG)st);
    UkeKbdSleepMs(20U);
    (void)UkeKbdReadAndDispatchOnce(Ctx);

    /* 3. Query MCU / Pogo status (0xA1 = 0x01 -> expects A2 reply) */
    st = UkeKbdSendHostCmd1(Ctx, 0x31U, 0x38U, 0xA1U, 0x01U);
    UkeKbdWriteParamDword(L"StatusQueryWriteSt", (ULONG)st);
    UkeKbdSleepMs(20U);
    (void)UkeKbdReadAndDispatchOnce(Ctx);

    /* 4. Query Keyboard & Touchpad firmware versions (dst=0x30, target=0x38, cmd=0x01, val=0x00) */
    st = UkeKbdSendHostCmd1(Ctx, 0x30U, 0x38U, 0x01U, 0x00U);
    UkeKbdWriteParamDword(L"KbdVerQueryWriteSt", (ULONG)st);
    UkeKbdSleepMs(20U);
    (void)UkeKbdReadAndDispatchOnce(Ctx);

    /* 5. Set keyboard backlight level (default 60% = 0x3C on initial boot; preserve on reattach) */
    st = UkeKbdSendHostCmd1(Ctx, 0x31U, 0x38U, 0x23U, Ctx->BacklightLevel);
    UkeKbdWriteParamDword(L"BacklightWriteSt", (ULONG)st);
    UkeKbdSleepMs(15U);
    (void)UkeKbdReadAndDispatchOnce(Ctx);

    /* 6. Sync Caps Lock LED preserving DesiredCapsLed (0x2E = 0xFD ON / 0xFC OFF) */
    {
        LONG pend = InterlockedExchange(&Ctx->PendingLedState, -1L);
        LONG desired = (pend >= 0L) ? pend : InterlockedCompareExchange(&Ctx->DesiredCapsLed, 0, 0);
        uke_u8 ledVal = (desired != 0L) ? UKE_KBD_CAPS_LED_ON : UKE_KBD_CAPS_LED_OFF;
        (void)UkeKbdSendHostCmd1(Ctx, 0x31U, 0x38U, UKE_KBD_CAPS_LED_CMD, ledVal);
        Ctx->LastLedCapsOn = (ULONG)(desired != 0L ? 1U : 0U);
        InterlockedExchange(&Ctx->DiagDirty, 1);
    }

    Ctx->LastConnected = TRUE;
    Ctx->InHostInit = FALSE;
    InterlockedExchange(&Ctx->HostInitDone, 1);
    UkeKbdWriteParamDword(L"HostInitDone", 1U);
}

static VOID UkeKbdQueryFirmwareVersion(_In_ PUKE_KBD_CTX Ctx)
{
    WDF_MEMORY_DESCRIPTOR writeDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    ULONG_PTR written = 0;
    LARGE_INTEGER delay;
    NTSTATUS status;

    if (Ctx->SpbTarget == NULL || !Ctx->VhfStarted ||
        InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    UkeKbdBuildVersionQueryCmd(Ctx->CmdWriteBuf, sizeof(Ctx->CmdWriteBuf));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&writeDesc, Ctx->CmdWriteBuf, sizeof(Ctx->CmdWriteBuf));
    UkeKbdInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendWriteSynchronously(Ctx->SpbTarget, NULL, &writeDesc, NULL, &reqOpts, &written);
    UkeKbdWriteParamDword(L"VerWriteStatus", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        return;
    }

    if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    delay.QuadPart = -20000LL; /* 2 ms per Nanosic_i2c_read_version */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    status = UkeKbdReadAndDispatchOnce(Ctx);
    UkeKbdWriteParamDword(L"VerReadStatus", (ULONG)status);
}

static VOID UkeKbdSleepMs(_In_ ULONG Millis)
{
    LARGE_INTEGER delay;
    if (Millis == 0U) {
        return;
    }
    delay.QuadPart = -((LONGLONG)Millis * 10000LL);
    (void)KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static NTSTATUS UkeKbdBootWriteRaw(_In_ PUKE_KBD_CTX Ctx, _In_reads_(Len) const uke_u8 *Buf, _In_ ULONG Len)
{
    WDF_MEMORY_DESCRIPTOR writeDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    ULONG_PTR written = 0;
    NTSTATUS status;

    if (Ctx->SpbTarget == NULL || Buf == NULL || Len == 0U) {
        return STATUS_INVALID_PARAMETER;
    }
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&writeDesc, (PVOID)Buf, Len);
    UkeKbdInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendWriteSynchronously(Ctx->SpbTarget, NULL, &writeDesc, NULL, &reqOpts, &written);
    UkeKbdSleepMs(3U);
    return status;
}

static NTSTATUS UkeKbdBootWriteCmd1(_In_ PUKE_KBD_CTX Ctx, _In_ uke_u8 Cmd)
{
    uke_u8 wire[2];
    wire[0] = UKE_KBD_BOOT_I2C_PREFIX;
    wire[1] = Cmd;
    return UkeKbdBootWriteRaw(Ctx, wire, sizeof(wire));
}

static NTSTATUS UkeKbdBootRead1(_In_ PUKE_KBD_CTX Ctx, _Out_ uke_u8 *OutByte)
{
    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    WDF_MEMORY_DESCRIPTOR inDesc;
    WDF_REQUEST_SEND_OPTIONS reqOpts;
    UCHAR prefix = UKE_KBD_BOOT_I2C_PREFIX;
    UCHAR rx = 0U;
    ULONG_PTR done = 0;
    NTSTATUS status;

    *OutByte = 0U;
    if (Ctx->SpbTarget == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    SPB_TRANSFER_LIST_INIT(&seq.List, 2);
    seq.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, &prefix, sizeof(prefix));
    seq.ExtraTransfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, &rx, sizeof(rx));

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &seq, sizeof(seq));
    UkeKbdInitTimeoutOpts(&reqOpts);
    status = WdfIoTargetSendIoctlSynchronously(Ctx->SpbTarget, NULL, IOCTL_SPB_EXECUTE_SEQUENCE, &inDesc, NULL, &reqOpts, &done);
    if (NT_SUCCESS(status)) {
        *OutByte = rx;
    }
    return status;
}

static NTSTATUS UkeKbdLoadFirmwareFile(
    _In_ PCWSTR Path,
    _Outptr_result_bytebuffer_(*OutLen) uke_u8 **OutBuf,
    _Out_ ULONG *OutLen
)
{
    UNICODE_STRING uPath;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE hFile = NULL;
    FILE_STANDARD_INFORMATION fsi;
    uke_u8 *buf = NULL;
    ULONG fileLen;
    NTSTATUS status;

    *OutBuf = NULL;
    *OutLen = 0U;

    RtlInitUnicodeString(&uPath, Path);
    InitializeObjectAttributes(&oa, &uPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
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
        0
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlZeroMemory(&fsi, sizeof(fsi));
    status = ZwQueryInformationFile(hFile, &iosb, &fsi, sizeof(fsi), FileStandardInformation);
    if (!NT_SUCCESS(status) || fsi.EndOfFile.QuadPart <= 0 || fsi.EndOfFile.QuadPart > (256LL * 1024LL)) {
        ZwClose(hFile);
        return NT_SUCCESS(status) ? STATUS_INVALID_IMAGE_FORMAT : status;
    }

    fileLen = (ULONG)fsi.EndOfFile.QuadPart;
    buf = (uke_u8 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, fileLen, UKE_KBD_POOL_TAG);
    if (buf == NULL) {
        ZwClose(hFile);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    status = ZwReadFile(hFile, NULL, NULL, NULL, &iosb, buf, fileLen, NULL, NULL);
    ZwClose(hFile);
    if (!NT_SUCCESS(status) || iosb.Information < fileLen) {
        ExFreePoolWithTag(buf, UKE_KBD_POOL_TAG);
        return NT_SUCCESS(status) ? STATUS_END_OF_FILE : status;
    }

    *OutBuf = buf;
    *OutLen = fileLen;
    return STATUS_SUCCESS;
}

static VOID UkeKbdTryBootloaderFirmwareUpload(_In_ PUKE_KBD_CTX Ctx)
{
    static const WCHAR kFwPath[] = L"\\SystemRoot\\System32\\drivers\\uke_nanosic_fw.bin";
    uke_u8 bootId = 0U;
    uke_u8 bootSt = 0U;
    uke_u8 *fwBuf = NULL;
    ULONG fwLen = 0U;
    const uke_u8 *imgSlice = NULL;
    uke_u32 binLen = 0U;
    uke_u32 off = 0U;
    ULONG chunksSent = 0U;
    NTSTATUS status;

    if (Ctx->SpbTarget == NULL || InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    /* Probe Nanosic 803 ROM bootloader ID (0x5C, 0x04 -> expect 0xC8). */
    status = UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_READ_ID);
    if (NT_SUCCESS(status)) {
        status = UkeKbdBootRead1(Ctx, &bootId);
    }
    UkeKbdWriteParamDword(L"BootIdStatus", (ULONG)status);
    UkeKbdWriteParamDword(L"BootId", (ULONG)bootId);
    if (!NT_SUCCESS(status) || bootId != UKE_KBD_BOOT_EXPECTED_ID) {
        UkeKbdWriteParamDword(L"FwUploadDone", 0U);
        return;
    }

    status = UkeKbdLoadFirmwareFile(kFwPath, &fwBuf, &fwLen);
    UkeKbdWriteParamDword(L"FwFileStatus", (ULONG)status);
    UkeKbdWriteParamDword(L"FwFileBytes", fwLen);
    if (!NT_SUCCESS(status) || fwBuf == NULL) {
        return;
    }

    if (!UkeKbdValidateFwImage(fwBuf, fwLen, &imgSlice, &binLen)) {
        UkeKbdWriteParamDword(L"FwValidateOk", 0U);
        ExFreePoolWithTag(fwBuf, UKE_KBD_POOL_TAG);
        return;
    }
    UkeKbdWriteParamDword(L"FwValidateOk", 1U);
    UkeKbdWriteParamDword(L"FwBinBytes", binLen);

    /* Read pre-header status (0x05). */
    if (NT_SUCCESS(UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_STATUS)) &&
        NT_SUCCESS(UkeKbdBootRead1(Ctx, &bootSt))) {
        UkeKbdWriteParamDword(L"BootStatusPre", (ULONG)bootSt);
    }

    /* Send 66-byte header command (0x5C + 0x06 + header + checksums). */
    if (!UkeKbdBuildBootHeaderPkt(imgSlice, binLen, Ctx->BootPktBuf, sizeof(Ctx->BootPktBuf))) {
        ExFreePoolWithTag(fwBuf, UKE_KBD_POOL_TAG);
        return;
    }
    status = UkeKbdBootWriteRaw(Ctx, Ctx->BootPktBuf, UKE_KBD_BOOT_HDR_I2C_LEN);
    UkeKbdWriteParamDword(L"FwHeaderStatus", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(fwBuf, UKE_KBD_POOL_TAG);
        return;
    }

    if (NT_SUCCESS(UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_STATUS)) &&
        NT_SUCCESS(UkeKbdBootRead1(Ctx, &bootSt))) {
        UkeKbdWriteParamDword(L"BootStatusPostHdr", (ULONG)bootSt);
    }

    /* Stream firmware payload in 513-byte I2C packets (0x5C + 0x07 + BE32 off + BE32 len + <=503B data). */
    while (off < binLen) {
        uke_u32 chunkLen = 0U;
        if (InterlockedCompareExchange(&Ctx->DeviceReady, 0, 0) == 0) {
            status = STATUS_CANCELLED;
            break;
        }
        if (!UkeKbdBuildBootDataPkt(
                imgSlice + UKE_KBD_FW_HDR_LEN,
                binLen,
                off,
                Ctx->BootPktBuf,
                sizeof(Ctx->BootPktBuf),
                &chunkLen)) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        status = UkeKbdBootWriteRaw(Ctx, Ctx->BootPktBuf, UKE_KBD_BOOT_DATA_I2C_LEN);
        if (!NT_SUCCESS(status)) {
            break;
        }
        off += chunkLen;
        chunksSent++;
    }
    UkeKbdWriteParamDword(L"FwBinStatus", (ULONG)status);
    UkeKbdWriteParamDword(L"FwChunksSent", chunksSent);
    ExFreePoolWithTag(fwBuf, UKE_KBD_POOL_TAG);
    if (!NT_SUCCESS(status)) {
        return;
    }

    /* Finish (0x08) -> read status (0x05) -> Start application firmware (0x09). */
    status = UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_FINISH);
    if (NT_SUCCESS(status)) {
        if (NT_SUCCESS(UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_STATUS)) &&
            NT_SUCCESS(UkeKbdBootRead1(Ctx, &bootSt))) {
            UkeKbdWriteParamDword(L"BootStatusPostBin", (ULONG)bootSt);
        }
        status = UkeKbdBootWriteCmd1(Ctx, UKE_KBD_BOOT_CMD_START);
    }
    UkeKbdWriteParamDword(L"FwStartStatus", (ULONG)status);
    if (NT_SUCCESS(status)) {
        UkeKbdSleepMs(120U);
        UkeKbdSampleGpioStatusPin(Ctx);
        UkeKbdWriteParamDword(L"FwUploadDone", 1U);
    }
}

static VOID EvtReadWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfWorkItemGetParentObject(WorkItem));
    ULONG iter;
    BOOLEAN requeue = FALSE;

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    if (ctx->ReadLock != NULL) {
        WdfWaitLockAcquire(ctx->ReadLock, NULL);
    }

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 &&
        InterlockedExchange(&ctx->FwUploadAttempted, 1) == 0) {
        UkeKbdTryBootloaderFirmwareUpload(ctx);
    }

    for (iter = 0U; iter < 16U; ++iter) {
        NTSTATUS status;
        if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
            break;
        }
        if (InterlockedExchange(&ctx->IrqPending, 0) == 0) {
            break;
        }
        status = UkeKbdReadAndDispatchOnce(ctx);
        if (NT_SUCCESS(status) &&
            InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 &&
            InterlockedCompareExchange(&ctx->VersionQueried, 1, 0) == 0) {
            UkeKbdQueryFirmwareVersion(ctx);
            UkeKbdActivateKeyboardAndTouchpad(ctx);
        }
        if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 &&
            InterlockedExchange(&ctx->NeedReactivate, 0) != 0) {
            UkeKbdActivateKeyboardAndTouchpad(ctx);
        }
        /* Drain back-to-back 125 Hz Nanosic packets immediately without waiting for next timer tick. */
        if (ctx->PollFallbackActive && ctx->TlmmPin116 != NULL &&
            (READ_REGISTER_ULONG(&ctx->TlmmPin116[0x0CU / 4U]) & 1U) != 0U) {
            WRITE_REGISTER_ULONG(&ctx->TlmmPin116[0x0CU / 4U], 0U);
            ctx->PollTriggerCount++;
            InterlockedExchange(&ctx->IrqPending, 1);
        }
    }

    if (iter == 16U &&
        InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 &&
        InterlockedCompareExchange(&ctx->IrqPending, 1, 1) != 0) {
        requeue = TRUE;
    }

    if (ctx->ReadLock != NULL) {
        WdfWaitLockRelease(ctx->ReadLock);
    }

    if (requeue && InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0) {
        WdfWorkItemEnqueue(WorkItem);
    }
}

static BOOLEAN EvtInterruptIsr(_In_ WDFINTERRUPT Interrupt, _In_ ULONG MessageID)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfInterruptGetDevice(Interrupt));
    UNREFERENCED_PARAMETER(MessageID);

    InterlockedIncrement(&ctx->IsrCount);
    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return TRUE;
    }

    InterlockedExchange(&ctx->IrqPending, 1);
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->ReadWorkItem);
    }
    return TRUE;
}

static VOID UkeKbdAdjustScreenBrightness(_In_ LONG DeltaPct)
{
    UNICODE_STRING devPath;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE hDev = NULL;
    DISPLAY_BRIGHTNESS db;
    LONG curPct;
    LONG newPct;
    NTSTATUS st;

    if (DeltaPct == 0L || KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }

    RtlInitUnicodeString(&devPath, L"\\DosDevices\\UkeBacklight");
    InitializeObjectAttributes(&oa, &devPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ZwCreateFile(
        &hDev,
        FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE,
        &oa,
        &iosb,
        NULL,
        FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT,
        NULL,
        0
    );
    if (!NT_SUCCESS(st) || hDev == NULL) {
        return;
    }

    RtlZeroMemory(&db, sizeof(db));
    st = ZwDeviceIoControlFile(
        hDev, NULL, NULL, NULL, &iosb,
        IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS,
        NULL, 0, &db, sizeof(db)
    );
    if (NT_SUCCESS(st)) {
        curPct = (LONG)db.ucACBrightness;
        newPct = curPct + DeltaPct;
        if (newPct < 1L) {
            newPct = 1L;
        } else if (newPct > 100L) {
            newPct = 100L;
        }
        db.ucDisplayPolicy = DISPLAYPOLICY_BOTH;
        db.ucACBrightness = (UCHAR)newPct;
        db.ucDCBrightness = (UCHAR)newPct;
        (void)ZwDeviceIoControlFile(
            hDev, NULL, NULL, NULL, &iosb,
            IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS,
            &db, sizeof(db), NULL, 0
        );
    }

    ZwClose(hDev);
}

static VOID EvtLedWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfWorkItemGetParentObject(WorkItem));
    LONG capsOn;
    LONG blLevel;
    LONG screenDelta;

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    screenDelta = InterlockedExchange(&ctx->PendingScreenBrightDelta, 0L);
    if (screenDelta != 0L) {
        UkeKbdAdjustScreenBrightness(screenDelta);
    }

    if (InterlockedCompareExchange(&ctx->HostInitDone, 0, 0) == 0) {
        return;
    }

    if (ctx->ReadLock != NULL) {
        WdfWaitLockAcquire(ctx->ReadLock, NULL);
    }

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 && ctx->SpbTarget != NULL) {
        capsOn = InterlockedExchange(&ctx->PendingLedState, -1L);
        if (capsOn >= 0L) {
            uke_u8 val = (capsOn != 0L) ? UKE_KBD_CAPS_LED_ON : UKE_KBD_CAPS_LED_OFF;
            NTSTATUS st = UkeKbdSendHostCmd1(ctx, 0x31U, 0x38U, UKE_KBD_CAPS_LED_CMD, val);
            ctx->LedWriteCount++;
            ctx->LastLedCapsOn = (ULONG)(capsOn != 0L ? 1U : 0U);
            ctx->LastLedI2cStatus = (ULONG)st;
            InterlockedExchange(&ctx->DiagDirty, 1);
        }

        blLevel = InterlockedExchange(&ctx->PendingBacklightLevel, -1L);
        if (blLevel >= 0L) {
            NTSTATUS st = UkeKbdSendHostCmd1(ctx, 0x31U, 0x38U, 0x23U, (uke_u8)(blLevel & 0xFFL));
            UkeKbdWriteParamDword(L"BacklightWriteSt", (ULONG)st);
            InterlockedExchange(&ctx->DiagDirty, 1);
        }
    }

    if (ctx->ReadLock != NULL) {
        WdfWaitLockRelease(ctx->ReadLock);
    }
}

static VOID EvtDiagWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfWorkItemGetParentObject(WorkItem));

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0) {
        return;
    }

    UkeKbdWriteParamDword(L"IsrCount", (ULONG)InterlockedCompareExchange(&ctx->IsrCount, 0, 0));
    UkeKbdWriteParamDword(L"VhfReportCount", ctx->VhfReportCount);
    UkeKbdWriteParamDword(L"VhfKbdCount", ctx->VhfKbdCount);
    UkeKbdWriteParamDword(L"VhfNonZeroKbdCount", ctx->VhfNonZeroKbdCount);
    UkeKbdWriteParamDword(L"VhfTpCount", ctx->VhfTpCount);
    UkeKbdWriteParamDword(L"VhfMouseCount", ctx->VhfMouseCount);
    UkeKbdWriteParamDword(L"VhfConsCount", ctx->VhfConsCount);
    UkeKbdWriteParamDword(L"TpInputMode", (ULONG)InterlockedCompareExchange(&ctx->TpInputMode, 0, 0));
    UkeKbdWriteParamDword(L"TpGetFeatCount", (ULONG)InterlockedCompareExchange(&ctx->TpGetFeatCount, 0, 0));
    UkeKbdWriteParamDword(L"TpSetFeatCount", (ULONG)InterlockedCompareExchange(&ctx->TpSetFeatCount, 0, 0));
    UkeKbdWriteParamDword(L"LastVhfStatus", ctx->LastVhfStatus);
    UkeKbdWriteParamDword(L"LastVhfReportId", ctx->LastLoggedReportId);
    UkeKbdWriteParamDword(L"LastTpRawDw0", ctx->LastTpRawDw0);
    UkeKbdWriteParamDword(L"LastTpRawDw1", ctx->LastTpRawDw1);
    UkeKbdWriteParamDword(L"LastKbdKeyMax", ctx->LastKbdKeyMax);
    UkeKbdWriteParamDword(L"LastKbdDw0", ctx->LastKbdDw0);
    UkeKbdWriteParamDword(L"LastKbdDw1", ctx->LastKbdDw1);
    UkeKbdWriteParamDword(L"LastConsUsage", ctx->LastConsUsage);
    UkeKbdWriteParamDword(L"ConsHist0", ctx->ConsHist0);
    UkeKbdWriteParamDword(L"ConsHist1", ctx->ConsHist1);
    UkeKbdWriteParamDword(L"KbdKeyHist0", ctx->KbdKeyHist0);
    UkeKbdWriteParamDword(L"KbdKeyHist1", ctx->KbdKeyHist1);
    UkeKbdWriteParamDword(L"FnComboCount", ctx->FnComboCount);
    UkeKbdWriteParamDword(L"BacklightLevel", (ULONG)ctx->BacklightLevel);
    UkeKbdWriteParamDword(L"PogoRawStatus", ctx->LastPogoRawStatus);
    UkeKbdWriteParamDword(L"ReactivateCount", ctx->ReactivateCount);
    UkeKbdWriteParamDword(L"LedWriteCount", ctx->LedWriteCount);
    UkeKbdWriteParamDword(L"LastLedCapsOn", ctx->LastLedCapsOn);
    UkeKbdWriteParamDword(L"LastLedI2cStatus", ctx->LastLedI2cStatus);
    UkeKbdWriteParamDword(L"LedHist", ctx->LedHist);
    UkeKbdWriteParamDword(L"LastLedRawDw", ctx->LastLedRawDw);
    UkeKbdWriteParamDword(L"LedAckCount", ctx->LedAckCount);
    UkeKbdWriteParamDword(L"PollTriggerCount", ctx->PollTriggerCount);
}

static EXT_CALLBACK UkeKbdHrPollTimerCb;

static VOID UkeKbdHrPollTimerCb(_In_ PEX_TIMER Timer, _In_opt_ PVOID Context)
{
    PUKE_KBD_CTX ctx = (PUKE_KBD_CTX)Context;
    LONG curIsr;
    ULONG sts;
    UNREFERENCED_PARAMETER(Timer);

    if (ctx == NULL || ctx->TlmmPin116 == NULL ||
        InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0 ||
        InterlockedCompareExchange(&ctx->HostInitDone, 0, 0) == 0) {
        return;
    }

    curIsr = InterlockedCompareExchange(&ctx->IsrCount, 0, 0);
    if (curIsr != ctx->LastPollIsrCount) {
        ctx->LastPollIsrCount = curIsr;
        ctx->StuckIrqTicks = 0U;
        ctx->LowIrqTicks = 0U;
        ctx->PollFallbackActive = FALSE;
        return;
    }

    /* Strictly poll TLMM GPIO 116 rising-edge latch INTR_STATUS (GPIO 116 idles HIGH on Nanosic 8030). */
    sts = READ_REGISTER_ULONG(&ctx->TlmmPin116[0x0CU / 4U]);
    if ((sts & 1U) != 0U) {
        ctx->LowIrqTicks = 0U;
        ctx->StuckIrqTicks++;
        if (ctx->StuckIrqTicks >= 2U || ctx->PollFallbackActive) {
            if (!ctx->PollFallbackActive) {
                ULONG cfg = READ_REGISTER_ULONG(&ctx->TlmmPin116[0x08U / 4U]);
                if ((cfg & 0x10U) == 0U) {
                    WRITE_REGISTER_ULONG(&ctx->TlmmPin116[0x08U / 4U], cfg | 0x10U);
                }
                ctx->PollFallbackActive = TRUE;
            }
            WRITE_REGISTER_ULONG(&ctx->TlmmPin116[0x0CU / 4U], 0U);
            ctx->PollTriggerCount++;
            InterlockedExchange(&ctx->IrqPending, 1);
            if (ctx->ReadWorkItem != NULL) {
                WdfWorkItemEnqueue(ctx->ReadWorkItem);
            }
        }
    } else {
        ctx->StuckIrqTicks = 0U;
        if ((READ_REGISTER_ULONG(&ctx->TlmmPin116[0x04U / 4U]) & 1U) != 0U) {
            ctx->LowIrqTicks = 0U;
        } else if (++ctx->LowIrqTicks >= 8U) {
            /* A low line cannot produce a rising edge. Try draining once per 32 ms. */
            ctx->LowIrqTicks = 0U;
            if (ctx->ReadWorkItem != NULL && InterlockedCompareExchange(&ctx->IrqPending, 1, 0) == 0) {
                ctx->PollTriggerCount++;
                WdfWorkItemEnqueue(ctx->ReadWorkItem);
            }
        }
    }
}

static VOID UkeKbdDumpGicdAndTlmmDiag(VOID)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *gic;
    volatile ULONG *tlmm;
    ULONG pin;
    ULONG stuckCnt = 0U;
    ULONG firstStuck = 0xFFFFFFFFU;

    pa.QuadPart = 0x17100000LL;
    gic = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x8000U, PAGE_READONLY | PAGE_NOCACHE);
    if (gic != NULL) {
        UkeKbdWriteParamDword(L"GicdCtlr", READ_REGISTER_ULONG(&gic[0x0000U / 4U]));
        UkeKbdWriteParamDword(L"GicdEn240", READ_REGISTER_ULONG(&gic[0x011CU / 4U]));
        UkeKbdWriteParamDword(L"GicdPend240", READ_REGISTER_ULONG(&gic[0x021CU / 4U]));
        UkeKbdWriteParamDword(L"GicdAct240", READ_REGISTER_ULONG(&gic[0x031CU / 4U]));
        UkeKbdWriteParamDword(L"GicdPrio240", READ_REGISTER_ULONG(&gic[0x04F0U / 4U]));
        UkeKbdWriteParamDword(L"GicdRoute240Lo", READ_REGISTER_ULONG(&gic[0x6780U / 4U]));
        UkeKbdWriteParamDword(L"GicdRoute800Lo", READ_REGISTER_ULONG(&gic[0x7900U / 4U]));
        UkeKbdWriteParamDword(L"GicdPrio388", READ_REGISTER_ULONG(&gic[0x0584U / 4U]));
        UkeKbdWriteParamDword(L"GicdPrio800", READ_REGISTER_ULONG(&gic[0x0720U / 4U]));
        MmUnmapIoSpace((PVOID)gic, 0x8000U);
    }

    pa.QuadPart = 0x0F100000LL;
    tlmm = (volatile ULONG *)MmMapIoSpaceEx(pa, 179U * 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (tlmm != NULL) {
        for (pin = 0U; pin < 179U; ++pin) {
            ULONG base;
            ULONG cfg, sts, io;
            if ((pin >= 8U && pin <= 11U) || (pin >= 56U && pin <= 60U)) {
                continue;
            }
            base = (pin * 0x1000U) / 4U;
            io = READ_REGISTER_ULONG(&tlmm[base + 1U]);
            cfg = READ_REGISTER_ULONG(&tlmm[base + 2U]);
            sts = READ_REGISTER_ULONG(&tlmm[base + 3U]);
            if (pin == 54U) {
                UkeKbdWriteParamDword(L"Pin54Io", io);
                UkeKbdWriteParamDword(L"Pin54Cfg", cfg);
                UkeKbdWriteParamDword(L"Pin54Sts", sts);
            } else if (pin == 116U) {
                UkeKbdWriteParamDword(L"Pin116Io", io);
                UkeKbdWriteParamDword(L"Pin116Cfg", cfg);
                UkeKbdWriteParamDword(L"Pin116Sts", sts);
            }
            if ((cfg & 1U) != 0U && ((cfg >> 8U) & 7U) == 3U && (sts & 1U) != 0U) {
                stuckCnt++;
                if (firstStuck == 0xFFFFFFFFU) {
                    firstStuck = pin;
                }
            }
        }
        UkeKbdWriteParamDword(L"TlmmStuckKpssCnt", stuckCnt);
        UkeKbdWriteParamDword(L"TlmmFirstStuckPin", firstStuck);
        MmUnmapIoSpace((PVOID)tlmm, 179U * 0x1000U);
    }
}

static VOID EvtDiagTimer(_In_ WDFTIMER Timer)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfTimerGetParentObject(Timer));

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0 &&
        InterlockedExchange(&ctx->DiagDirty, 0) != 0 &&
        ctx->DiagWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->DiagWorkItem);
    }
}

static VOID EvtLedRetryTimer(_In_ WDFTIMER Timer)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(WdfTimerGetParentObject(Timer));

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) == 0 ||
        InterlockedCompareExchange(&ctx->HostInitDone, 0, 0) == 0) {
        return;
    }

    if (InterlockedExchange(&ctx->ForceLedResync, 0) != 0 ||
        InterlockedCompareExchange(&ctx->LedAcked, 0, 0) == 0) {
        LONG desired = InterlockedCompareExchange(&ctx->DesiredCapsLed, 0, 0);
        InterlockedExchange(&ctx->PendingLedState, desired);
        if (ctx->LedWorkItem != NULL) {
            WdfWorkItemEnqueue(ctx->LedWorkItem);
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
    PUKE_KBD_CTX ctx = (PUKE_KBD_CTX)VhfClientContext;
    uke_u8 featBuf[UKE_KBD_TP_FEATURE_LEN];
    uke_u32 written = 0U;
    uke_u8 tpMode = UKE_KBD_TP_INPUT_MODE_MOUSE;
    uke_u8 tpSel = 0x03U;

    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (ctx != NULL) {
        InterlockedIncrement(&ctx->TpGetFeatCount);
        tpMode = (uke_u8)(InterlockedCompareExchange(&ctx->TpInputMode, 0, 0) & 0xFFL);
        tpSel = (uke_u8)(InterlockedCompareExchange(&ctx->TpSelectiveFlags, 0, 0) & 0x03L);
    }

    if (HidTransferPacket != NULL &&
        HidTransferPacket->reportBuffer != NULL &&
        UkeKbdBuildFeatureReport(HidTransferPacket->reportId, tpMode, tpSel, featBuf, sizeof(featBuf), &written) &&
        HidTransferPacket->reportBufferLen >= written) {
        RtlCopyMemory(HidTransferPacket->reportBuffer, featBuf, written);
        (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
    } else {
        (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_INVALID_PARAMETER);
    }
}

static VOID EvtVhfSetFeature(
    _In_ PVOID VhfClientContext,
    _In_ VHFOPERATIONHANDLE VhfOperationHandle,
    _In_opt_ PVOID VhfOperationContext,
    _In_ PHID_XFER_PACKET HidTransferPacket
)
{
    PUKE_KBD_CTX ctx = (PUKE_KBD_CTX)VhfClientContext;

    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (ctx != NULL && HidTransferPacket != NULL && HidTransferPacket->reportBuffer != NULL &&
        HidTransferPacket->reportBufferLen >= 1U) {
        uke_u8 rid = HidTransferPacket->reportId;
        uke_u8 val = (HidTransferPacket->reportBufferLen >= 2U && HidTransferPacket->reportBuffer[0] == rid)
            ? HidTransferPacket->reportBuffer[1]
            : HidTransferPacket->reportBuffer[0];

        InterlockedIncrement(&ctx->TpSetFeatCount);
        if (rid == UKE_KBD_REPORT_ID_TP_MODE) {
            InterlockedExchange(&ctx->TpInputMode, (LONG)val);
        } else if (rid == UKE_KBD_REPORT_ID_TP_SEL) {
            InterlockedExchange(&ctx->TpSelectiveFlags, (LONG)(val & 0x03U));
        }
    }
    (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
}

static VOID EvtVhfWriteReport(
    _In_ PVOID VhfClientContext,
    _In_ VHFOPERATIONHANDLE VhfOperationHandle,
    _In_opt_ PVOID VhfOperationContext,
    _In_ PHID_XFER_PACKET HidTransferPacket
)
{
    PUKE_KBD_CTX ctx = (PUKE_KBD_CTX)VhfClientContext;
    uke_u8 capsOn = 0U;

    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (ctx != NULL && HidTransferPacket != NULL) {
        ULONG b0 = (HidTransferPacket->reportBuffer != NULL && HidTransferPacket->reportBufferLen >= 1U)
            ? (ULONG)HidTransferPacket->reportBuffer[0] : 0U;
        ULONG b1 = (HidTransferPacket->reportBuffer != NULL && HidTransferPacket->reportBufferLen >= 2U)
            ? (ULONG)HidTransferPacket->reportBuffer[1] : 0U;
        ctx->LastLedRawDw = ((ULONG)HidTransferPacket->reportId) |
                            (((ULONG)HidTransferPacket->reportBufferLen & 0xFFU) << 8U) |
                            (b0 << 16U) |
                            (b1 << 24U);

        if (UkeKbdParseLedOutputReport(
                HidTransferPacket->reportId,
                HidTransferPacket->reportBuffer,
                HidTransferPacket->reportBufferLen,
                &capsOn)) {
            ULONG nib = (((ULONG)HidTransferPacket->reportBufferLen & 0x03U) << 2U) |
                        ((capsOn != 0U) ? 2U : 0U) | 1U;
            ctx->LedHist = (ctx->LedHist << 4U) | nib;
            InterlockedExchange(&ctx->DesiredCapsLed, (LONG)capsOn);
            InterlockedExchange(&ctx->PendingLedState, (LONG)capsOn);
            InterlockedExchange(&ctx->LedAcked, 0);
            InterlockedExchange(&ctx->DiagDirty, 1);
            if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0) {
                if (ctx->LedWorkItem != NULL) {
                    WdfWorkItemEnqueue(ctx->LedWorkItem);
                }
                if (ctx->LedRetryTimer != NULL) {
                    WdfTimerStart(ctx->LedRetryTimer, WDF_REL_TIMEOUT_IN_MS(80U));
                }
            }
        }
    }
    (void)VhfAsyncOperationComplete(VhfOperationHandle, STATUS_SUCCESS);
}

static NTSTATUS UkeKbdEnsureTargetsOpen(_In_ WDFDEVICE Device, _In_ PUKE_KBD_CTX Ctx)
{
    NTSTATUS status;

    if (Ctx->SpbTarget == NULL && Ctx->HasSpb) {
        UkeKbdRecordStep(UKE_KBD_STEP_OPEN_SPB);
        status = UkeKbdOpenResHubTarget(Device, Ctx->SpbConnId, GENERIC_READ | GENERIC_WRITE, &Ctx->SpbTarget);
        if (!NT_SUCCESS(status)) {
            UkeKbdRecordFailure(UKE_KBD_STEP_OPEN_SPB, status);
            return status;
        }
    }
    if (Ctx->GpioOutTarget == NULL && Ctx->HasGpioOut) {
        status = UkeKbdOpenResHubTarget(Device, Ctx->GpioOutConnId, GENERIC_WRITE, &Ctx->GpioOutTarget);
        UkeKbdWriteParamDword(L"GpioOutStatus", (ULONG)status);
    }
    if (Ctx->GpioStatusTarget == NULL && Ctx->HasGpioStatus) {
        status = UkeKbdOpenResHubTarget(Device, Ctx->GpioStatusConnId, GENERIC_READ, &Ctx->GpioStatusTarget);
        UkeKbdWriteParamDword(L"GpioStatusOpenSt", (ULONG)status);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDevicePrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);
    ULONG i, count = WdfCmResourceListGetCount(ResourcesTranslated);
    NTSTATUS status;

    UkeKbdRecordStep(UKE_KBD_STEP_PREPARE_HW);
    ctx->HasSpb = FALSE;
    ctx->HasGpioOut = FALSE;
    ctx->HasGpioStatus = FALSE;

    for (i = 0U; i < count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc->Type == CmResourceTypeConnection &&
            desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C &&
            !ctx->HasSpb) {
            ctx->SpbConnId.LowPart = desc->u.Connection.IdLowPart;
            ctx->SpbConnId.HighPart = desc->u.Connection.IdHighPart;
            ctx->HasSpb = TRUE;
        } else if (desc->Type == CmResourceTypeConnection &&
                   desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
                   desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO) {
            if (!ctx->HasGpioOut) {
                ctx->GpioOutConnId.LowPart = desc->u.Connection.IdLowPart;
                ctx->GpioOutConnId.HighPart = desc->u.Connection.IdHighPart;
                ctx->HasGpioOut = TRUE;
            } else if (!ctx->HasGpioStatus) {
                ctx->GpioStatusConnId.LowPart = desc->u.Connection.IdLowPart;
                ctx->GpioStatusConnId.HighPart = desc->u.Connection.IdHighPart;
                ctx->HasGpioStatus = TRUE;
            }
        } else if (desc->Type == CmResourceTypeInterrupt && ctx->Interrupt == NULL) {
            WDF_INTERRUPT_CONFIG irqCfg;
            WDF_INTERRUPT_CONFIG_INIT(&irqCfg, EvtInterruptIsr, NULL);
            irqCfg.InterruptRaw = WdfCmResourceListGetDescriptor(ResourcesRaw, i);
            irqCfg.InterruptTranslated = desc;
            irqCfg.PassiveHandling = TRUE;
            status = WdfInterruptCreate(Device, &irqCfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->Interrupt);
            if (!NT_SUCCESS(status)) {
                return status;
            }
        }
    }

    if (!ctx->HasSpb) {
        UkeKbdRecordFailure(UKE_KBD_STEP_PREPARE_HW, STATUS_DEVICE_CONFIGURATION_ERROR);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    if (ctx->ReadWorkItem == NULL) {
        WDF_WORKITEM_CONFIG wiCfg;
        WDF_OBJECT_ATTRIBUTES wiAttrs;
        WDF_WORKITEM_CONFIG_INIT(&wiCfg, EvtReadWorkItem);
        WDF_OBJECT_ATTRIBUTES_INIT(&wiAttrs);
        wiAttrs.ParentObject = Device;
        status = WdfWorkItemCreate(&wiCfg, &wiAttrs, &ctx->ReadWorkItem);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (ctx->LedWorkItem == NULL) {
        WDF_WORKITEM_CONFIG wiCfg;
        WDF_OBJECT_ATTRIBUTES wiAttrs;
        WDF_WORKITEM_CONFIG_INIT(&wiCfg, EvtLedWorkItem);
        WDF_OBJECT_ATTRIBUTES_INIT(&wiAttrs);
        wiAttrs.ParentObject = Device;
        status = WdfWorkItemCreate(&wiCfg, &wiAttrs, &ctx->LedWorkItem);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (ctx->DiagWorkItem == NULL) {
        WDF_WORKITEM_CONFIG wiCfg;
        WDF_OBJECT_ATTRIBUTES wiAttrs;
        WDF_WORKITEM_CONFIG_INIT(&wiCfg, EvtDiagWorkItem);
        wiCfg.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&wiAttrs);
        wiAttrs.ParentObject = Device;
        status = WdfWorkItemCreate(&wiCfg, &wiAttrs, &ctx->DiagWorkItem);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (ctx->DiagTimer == NULL) {
        WDF_TIMER_CONFIG tCfg;
        WDF_OBJECT_ATTRIBUTES tAttrs;
        WDF_TIMER_CONFIG_INIT_PERIODIC(&tCfg, EvtDiagTimer, 1000U);
        tCfg.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&tAttrs);
        tAttrs.ParentObject = Device;
        status = WdfTimerCreate(&tCfg, &tAttrs, &ctx->DiagTimer);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (ctx->LedRetryTimer == NULL) {
        WDF_TIMER_CONFIG tCfg;
        WDF_OBJECT_ATTRIBUTES tAttrs;
        WDF_TIMER_CONFIG_INIT(&tCfg, EvtLedRetryTimer);
        tCfg.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT(&tAttrs);
        tAttrs.ParentObject = Device;
        status = WdfTimerCreate(&tCfg, &tAttrs, &ctx->LedRetryTimer);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    if (ctx->HrPollTimer == NULL) {
        ctx->HrPollTimer = ExAllocateTimer(UkeKbdHrPollTimerCb, ctx, EX_TIMER_HIGH_RESOLUTION);
    }

    if (ctx->TlmmPin116 == NULL) {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = 0x0F174000LL; /* SM7675 TLMM GPIO 116 (Nanosic IRQ) */
        ctx->TlmmPin116 = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    }

    status = UkeKbdEnsureTargetsOpen(Device, ctx);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    UkeKbdRecordStep(UKE_KBD_STEP_PREPARE_HW_OK);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceReleaseHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    InterlockedExchange(&ctx->DeviceReady, 0);
    if (ctx->DiagTimer != NULL) {
        WdfTimerStop(ctx->DiagTimer, TRUE);
    }
    if (ctx->LedRetryTimer != NULL) {
        WdfTimerStop(ctx->LedRetryTimer, TRUE);
    }
    if (ctx->HrPollTimer != NULL) {
        EXT_DELETE_PARAMETERS delParams;
        ExInitializeDeleteTimerParameters(&delParams);
        (void)ExDeleteTimer(ctx->HrPollTimer, TRUE, TRUE, &delParams);
        ctx->HrPollTimer = NULL;
    }
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ReadWorkItem);
    }
    if (ctx->LedWorkItem != NULL) {
        WdfWorkItemFlush(ctx->LedWorkItem);
    }
    if (ctx->DiagWorkItem != NULL) {
        WdfWorkItemFlush(ctx->DiagWorkItem);
    }
    if (ctx->SpbTarget != NULL) {
        WdfIoTargetClose(ctx->SpbTarget);
        WdfObjectDelete(ctx->SpbTarget);
        ctx->SpbTarget = NULL;
    }
    if (ctx->GpioOutTarget != NULL) {
        WdfIoTargetClose(ctx->GpioOutTarget);
        WdfObjectDelete(ctx->GpioOutTarget);
        ctx->GpioOutTarget = NULL;
    }
    if (ctx->GpioStatusTarget != NULL) {
        WdfIoTargetClose(ctx->GpioStatusTarget);
        WdfObjectDelete(ctx->GpioStatusTarget);
        ctx->GpioStatusTarget = NULL;
    }
    if (ctx->TlmmPin116 != NULL) {
        MmUnmapIoSpace((PVOID)ctx->TlmmPin116, 0x1000U);
        ctx->TlmmPin116 = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);
    NTSTATUS status;

    UNREFERENCED_PARAMETER(PreviousState);

    UkeKbdRecordStep(UKE_KBD_STEP_D0_ENTRY);
    InterlockedExchange(&ctx->FwUploadAttempted, 0);
    InterlockedExchange(&ctx->VersionQueried, 0);
    InterlockedExchange(&ctx->HostInitDone, 0);
    InterlockedExchange(&ctx->NeedReactivate, 0);
    ctx->LowIrqTicks = 0U;

    status = UkeKbdEnsureTargetsOpen(Device, ctx);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    UkeKbdPulseResetPin(ctx);
    UkeKbdSampleGpioStatusPin(ctx);

    if (ctx->VhfHandle != NULL && !ctx->VhfStarted) {
        UkeKbdRecordStep(UKE_KBD_STEP_VHF_START);
        status = VhfStart(ctx->VhfHandle);
        if (!NT_SUCCESS(status)) {
            UkeKbdRecordFailure(UKE_KBD_STEP_VHF_START, status);
            return status;
        }
        ctx->VhfStarted = TRUE;
    }

    InterlockedExchange(&ctx->DeviceReady, 1);
    if (ctx->DiagTimer != NULL) {
        WdfTimerStart(ctx->DiagTimer, WDF_REL_TIMEOUT_IN_MS(1000U));
    }
    if (ctx->HrPollTimer != NULL) {
        EXT_SET_PARAMETERS setParams;
        ExInitializeSetTimerParameters(&setParams);
        setParams.NoWakeTolerance = 0;
        (void)ExSetTimer(ctx->HrPollTimer, -40000LL, 40000LL, &setParams);
    }
    UkeKbdRecordStep(UKE_KBD_STEP_D0_ENTRY_OK);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);
    UNREFERENCED_PARAMETER(TargetState);

    InterlockedExchange(&ctx->DeviceReady, 0);
    if (ctx->DiagTimer != NULL) {
        WdfTimerStop(ctx->DiagTimer, TRUE);
    }
    if (ctx->LedRetryTimer != NULL) {
        WdfTimerStop(ctx->LedRetryTimer, TRUE);
    }
    if (ctx->HrPollTimer != NULL) {
        (void)ExCancelTimer(ctx->HrPollTimer, NULL);
    }
    if (ctx->ReadWorkItem != NULL) {
        WdfWorkItemFlush(ctx->ReadWorkItem);
    }
    if (ctx->LedWorkItem != NULL) {
        WdfWorkItemFlush(ctx->LedWorkItem);
    }
    if (ctx->DiagWorkItem != NULL) {
        WdfWorkItemFlush(ctx->DiagWorkItem);
    }
    if (ctx->SpbTarget != NULL && InterlockedCompareExchange(&ctx->HostInitDone, 0, 0) != 0) {
        /* Set keyboard power low (0x25 = 0x00) cleanly before driving sleep_pin = 0. */
        (void)UkeKbdSendHostCmd1(ctx, 0x31U, 0x38U, 0x25U, 0x00U);
    }
    if (ctx->GpioOutTarget != NULL) {
        /* Nanosic_PM_sleep: keep reset_pin=1, drive sleep_pin=0. */
        (void)UkeKbdWriteGpioOutPins(ctx, 0x02U);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceSelfManagedIoInit(_In_ WDFDEVICE Device)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);

    UkeKbdWriteParamDword(L"FailStep", 0);
    UkeKbdWriteParamDword(L"LastError", 0);
    UkeKbdDumpGicdAndTlmmDiag();
    UkeKbdRecordStep(UKE_KBD_STEP_SELF_MANAGED_OK);
    /* Probe I2C3 @ 0x4C once after wake/interrupt setup to verify Nanosic ACK & drain any latched boot packet. */
    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0) {
        InterlockedExchange(&ctx->IrqPending, 1);
        if (ctx->ReadWorkItem != NULL) {
            WdfWorkItemEnqueue(ctx->ReadWorkItem);
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtDeviceSelfManagedIoRestart(_In_ WDFDEVICE Device)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx(Device);

    if (InterlockedCompareExchange(&ctx->DeviceReady, 0, 0) != 0) {
        InterlockedExchange(&ctx->IrqPending, 1);
        if (ctx->ReadWorkItem != NULL) {
            WdfWorkItemEnqueue(ctx->ReadWorkItem);
        }
    }
    return STATUS_SUCCESS;
}

static VOID EvtDeviceCleanup(_In_ WDFOBJECT Object)
{
    PUKE_KBD_CTX ctx = UkeKbdGetCtx((WDFDEVICE)Object);
    InterlockedExchange(&ctx->DeviceReady, 0);
    if (ctx->VhfHandle != NULL) {
        VhfDelete(ctx->VhfHandle, TRUE);
        ctx->VhfHandle = NULL;
        ctx->VhfStarted = FALSE;
    }
}

static NTSTATUS EvtDriverDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCfg;
    WDF_OBJECT_ATTRIBUTES devAttrs;
    WDFDEVICE device;
    PUKE_KBD_CTX ctx;
    VHF_CONFIG vhfCfg;

    UNREFERENCED_PARAMETER(Driver);

    UkeKbdRecordStep(UKE_KBD_STEP_DEVICE_ADD);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCfg);
    pnpCfg.EvtDevicePrepareHardware = EvtDevicePrepareHardware;
    pnpCfg.EvtDeviceReleaseHardware = EvtDeviceReleaseHardware;
    pnpCfg.EvtDeviceD0Entry = EvtDeviceD0Entry;
    pnpCfg.EvtDeviceD0Exit = EvtDeviceD0Exit;
    pnpCfg.EvtDeviceSelfManagedIoInit = EvtDeviceSelfManagedIoInit;
    pnpCfg.EvtDeviceSelfManagedIoRestart = EvtDeviceSelfManagedIoRestart;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCfg);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&devAttrs, UKE_KBD_CTX);
    devAttrs.EvtCleanupCallback = EvtDeviceCleanup;
    status = WdfDeviceCreate(&DeviceInit, &devAttrs, &device);
    if (!NT_SUCCESS(status)) {
        UkeKbdRecordFailure(UKE_KBD_STEP_DEVICE_ADD, status);
        return status;
    }

    ctx = UkeKbdGetCtx(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = device;
    ctx->PendingLedState = -1L;
    ctx->PendingBacklightLevel = -1L;
    ctx->TpInputMode = (LONG)UKE_KBD_TP_INPUT_MODE_MOUSE;
    ctx->TpSelectiveFlags = 0x03L;
    ctx->BacklightLevel = 0x3CU;

    {
        WDF_OBJECT_ATTRIBUTES lockAttrs;
        WDF_OBJECT_ATTRIBUTES_INIT(&lockAttrs);
        lockAttrs.ParentObject = device;
        status = WdfWaitLockCreate(&lockAttrs, &ctx->ReadLock);
        if (!NT_SUCCESS(status)) {
            UkeKbdRecordFailure(UKE_KBD_STEP_DEVICE_ADD, status);
            return status;
        }
    }

    VHF_CONFIG_INIT(&vhfCfg, WdfDeviceWdmGetDeviceObject(device), UKE_KBD_HID_DESC_LEN, (PUCHAR)g_UkeKbdHidDescriptor);
    vhfCfg.VhfClientContext = ctx;
    vhfCfg.VendorID = UKE_KBD_VID;
    vhfCfg.ProductID = UKE_KBD_PID;
    vhfCfg.VersionNumber = 0x0100U;
    vhfCfg.EvtVhfAsyncOperationGetFeature = EvtVhfGetFeature;
    vhfCfg.EvtVhfAsyncOperationSetFeature = EvtVhfSetFeature;
    vhfCfg.EvtVhfAsyncOperationWriteReport = EvtVhfWriteReport;

    UkeKbdRecordStep(UKE_KBD_STEP_VHF_CREATE);
    status = VhfCreate(&vhfCfg, &ctx->VhfHandle);
    if (!NT_SUCCESS(status)) {
        UkeKbdRecordFailure(UKE_KBD_STEP_VHF_CREATE, status);
        return status;
    }

    UkeKbdRecordStep(UKE_KBD_STEP_DEVICE_ADD_OK);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    NTSTATUS status;

    UkeKbdInitTelemetryPath(RegistryPath);
    UkeKbdWriteParamDword(L"FailStep", 0);
    UkeKbdWriteParamDword(L"LastError", 0);
    UkeKbdRecordStep(UKE_KBD_STEP_DRIVER_ENTRY);

    WDF_DRIVER_CONFIG_INIT(&config, EvtDriverDeviceAdd);
    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        UkeKbdRecordFailure(UKE_KBD_STEP_DRIVER_ENTRY, status);
    }
    return status;
}
