// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <ntddk.h>
#include <wdf.h>
#include <wdmsec.h>
#include <reshub.h>
#include <spb.h>
#include <gpio.h>
#include <initguid.h>
#pragma warning(pop)

#include "uke_usb_phy_hw.h"
#include "uke_usb_phy_ioctl.h"
#include "../../uke-wpss/src/uke_soc_lock_p1.h"

#define UKE_USB_PHY_POOL_TAG        'puKU'
#define UKE_USB_PHY_REG_MAX_CHARS   191U
#define UKE_USB_PHY_SPB_TIMEOUT_MS  1500U
#define UKE_USB_PHY_GPIO_TIMEOUT_MS 1000U

enum {
    UKE_USB_STEP_DRIVER_ENTRY    = 1,
    UKE_USB_STEP_DEVICE_ADD      = 2,
    UKE_USB_STEP_DEVICE_ADD_OK   = 3,
    UKE_USB_STEP_PREPARE_HW      = 4,
    UKE_USB_STEP_PREPARE_HW_OK   = 5,
    UKE_USB_STEP_D0_ENTRY_OK     = 6,
    UKE_USB_STEP_SELF_MANAGED_OK = 7,
    UKE_USB_STEP_BRINGUP_DONE    = 8
};

typedef struct _UKE_USB_PHY_CTX {
    WDFDEVICE          Device;
    WDFWAITLOCK        IoLock;
    WDFWORKITEM        BringupWorkItem;
    volatile LONG      DeviceReady;

    BOOLEAN            HasI2cConn;
    LARGE_INTEGER      I2cConnId;
    WDFIOTARGET        I2cTarget;
    NTSTATUS           I2cOpenStatus;

    BOOLEAN            HasResetGpio;
    LARGE_INTEGER      ResetGpioConnId;
    WDFIOTARGET        ResetGpioTarget;
    NTSTATUS           ResetGpioOpenStatus;

    uke_u8             WcdCurrentPage;
    BOOLEAN            WcdPageValid;

    UKE_USB_PHY_STATUS Status;
} UKE_USB_PHY_CTX, *PUKE_USB_PHY_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_USB_PHY_CTX, UkeUsbPhyGetCtx);

static WCHAR g_UkeUsbSvcPathBuf[UKE_USB_PHY_REG_MAX_CHARS + 1U];
static UNICODE_STRING g_UkeUsbSvcPath = { 0, 0, NULL };

static VOID UkeUsbBarrier(VOID)
{
#if defined(_M_ARM64)
    __dsb(_ARM64_BARRIER_SY);
#else
    KeMemoryBarrier();
#endif
}

static VOID UkeUsbSleepMs(_In_ ULONG Millis)
{
    LARGE_INTEGER interval;
    if (Millis == 0U || KeGetCurrentIrql() != PASSIVE_LEVEL) {
        KeStallExecutionProcessor(Millis * 1000U);
        return;
    }
    interval.QuadPart = -((LONGLONG)Millis * 10000LL);
    (void)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

static VOID UkeUsbInitTelemetryPath(_In_opt_ PUNICODE_STRING RegistryPath)
{
    ULONG charCount;
    ULONG i;

    if (RegistryPath == NULL || RegistryPath->Buffer == NULL || RegistryPath->Length == 0) {
        return;
    }
    charCount = (ULONG)RegistryPath->Length / (ULONG)sizeof(WCHAR);
    if (charCount == 0U || charCount > UKE_USB_PHY_REG_MAX_CHARS) {
        return;
    }
    for (i = 0U; i < charCount; ++i) {
        g_UkeUsbSvcPathBuf[i] = RegistryPath->Buffer[i];
    }
    g_UkeUsbSvcPathBuf[charCount] = L'\0';
    g_UkeUsbSvcPath.Buffer = g_UkeUsbSvcPathBuf;
    g_UkeUsbSvcPath.Length = (USHORT)(charCount * (ULONG)sizeof(WCHAR));
    g_UkeUsbSvcPath.MaximumLength = (USHORT)((charCount + 1U) * (ULONG)sizeof(WCHAR));
}

static VOID UkeUsbWriteParamDword(_In_ PCWSTR ValueName, _In_ ULONG Value)
{
    OBJECT_ATTRIBUTES oaSvc;
    OBJECT_ATTRIBUTES oaParams;
    HANDLE svcKey = NULL;
    HANDLE paramsKey = NULL;
    UNICODE_STRING paramsSubkey;
    UNICODE_STRING uValName;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        g_UkeUsbSvcPath.Length == 0 ||
        g_UkeUsbSvcPath.Buffer == NULL) {
        return;
    }

    InitializeObjectAttributes(&oaSvc, &g_UkeUsbSvcPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&svcKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaSvc);
    if (!NT_SUCCESS(status)) {
        return;
    }

    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    status = ZwCreateKey(&paramsKey, KEY_SET_VALUE, &oaParams, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&uValName, ValueName);
        (void)ZwSetValueKey(paramsKey, &uValName, 0, REG_DWORD, &Value, (ULONG)sizeof(Value));
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static VOID UkeUsbWriteParamAsciiAsSz(_In_ PCWSTR ValueName, _In_reads_(Len) const CHAR *Ascii, _In_ ULONG Len)
{
    OBJECT_ATTRIBUTES oaSvc;
    OBJECT_ATTRIBUTES oaParams;
    HANDLE svcKey = NULL;
    HANDLE paramsKey = NULL;
    UNICODE_STRING paramsSubkey;
    UNICODE_STRING uValName;
    WCHAR wbuf[1025];
    ULONG i, n = (Len > 1024U) ? 1024U : Len;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        g_UkeUsbSvcPath.Length == 0 ||
        g_UkeUsbSvcPath.Buffer == NULL) {
        return;
    }
    for (i = 0U; i < n; ++i) {
        UCHAR c = (UCHAR)Ascii[i];
        wbuf[i] = (c >= 0x20U && c < 0x7FU) ? (WCHAR)c : ((c == '\n' || c == '\r') ? L'|' : L' ');
    }
    wbuf[n] = L'\0';

    InitializeObjectAttributes(&oaSvc, &g_UkeUsbSvcPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&svcKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaSvc);
    if (!NT_SUCCESS(status)) {
        return;
    }
    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    status = ZwCreateKey(&paramsKey, KEY_SET_VALUE, &oaParams, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&uValName, ValueName);
        (void)ZwSetValueKey(paramsKey, &uValName, 0, REG_SZ, wbuf, (n + 1U) * (ULONG)sizeof(WCHAR));
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static VOID UkeUsbFormatResHubPath(
    _In_ LARGE_INTEGER ConnId,
    _Out_writes_(48) WCHAR *OutChars,
    _Out_ UNICODE_STRING *OutStr
)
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

static NTSTATUS UkeUsbOpenResHubTarget(
    _In_ WDFDEVICE Device,
    _In_ LARGE_INTEGER ConnId,
    _In_ ACCESS_MASK AccessMask,
    _Outptr_ WDFIOTARGET *OutTarget
)
{
    WCHAR pathBuf[48];
    UNICODE_STRING pathStr;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    WDFIOTARGET target = NULL;
    NTSTATUS status;

    *OutTarget = NULL;
    UkeUsbFormatResHubPath(ConnId, pathBuf, &pathStr);

    status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, &target);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &pathStr, AccessMask);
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

static VOID UkeUsbCloseTargets(_Inout_ PUKE_USB_PHY_CTX Ctx)
{
    if (Ctx->I2cTarget != NULL) {
        WdfIoTargetClose(Ctx->I2cTarget);
        WdfObjectDelete(Ctx->I2cTarget);
        Ctx->I2cTarget = NULL;
    }
    if (Ctx->ResetGpioTarget != NULL) {
        WdfIoTargetClose(Ctx->ResetGpioTarget);
        WdfObjectDelete(Ctx->ResetGpioTarget);
        Ctx->ResetGpioTarget = NULL;
    }
    Ctx->WcdPageValid = FALSE;
}

/* --- Step 1: Verify / Enforce APPS SMMU SID 0x40 Stage-1-off bypass --- */
static NTSTATUS UkeUsbEnsureSmmuBypass(_Inout_ PUKE_USB_PHY_CTX Ctx)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *gr0 = NULL;
    volatile ULONG *gr1 = NULL;
    volatile ULONG *cb = NULL;
    uke_u32 idr0 = 0U, idr1 = 0U;
    uke_u32 numSmrg = 0U, numCb = 0U, pageSize = 0U, globalSize = 0U;
    uke_u32 slot = 0xFFFFFFFFU;
    uke_u32 existingSlot = 0xFFFFFFFFU;
    uke_u32 bank = 0xFFFFFFFFU;
    uke_u32 i;
    uke_u32 smrWant = UkeUsbSmmuBuildSmr(UKE_USB_SMMU_SID);
    uke_u8  usedCb[128];
    UKE_SOC_LOCK_GUARD smmuLock;
    NTSTATUS status = STATUS_UNSUCCESSFUL;

    RtlZeroMemory(usedCb, sizeof(usedCb));
    (void)UkeSocLockAcquire(&smmuLock, UKE_SOC_LOCK_SMMU_W, UKE_SOC_LOCK_TIMEOUT_MS);

    pa.QuadPart = (LONGLONG)UKE_USB_APPS_SMMU_BASE;
    gr0 = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    if (gr0 == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    idr0 = READ_REGISTER_ULONG(&gr0[UKE_USB_SMMU_GR0_IDR0 / 4U]);
    idr1 = READ_REGISTER_ULONG(&gr0[UKE_USB_SMMU_GR0_IDR1 / 4U]);
    if (!UkeUsbSmmuDecodeGeometry(idr0, idr1, &numSmrg, &numCb, &pageSize, &globalSize)) {
        status = STATUS_DEVICE_CONFIGURATION_ERROR;
        goto done;
    }

    pa.QuadPart = (LONGLONG)(UKE_USB_APPS_SMMU_BASE + (uke_u64)pageSize);
    gr1 = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    if (gr1 == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    for (i = 0U; i < numSmrg; ++i) {
        uke_u32 smr = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_SMR_BASE / 4U) + i]);
        if ((smr & UKE_USB_SMMU_SMR_VALID) != 0U) {
            uke_u32 s2cr = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_S2CR_BASE / 4U) + i]);
            if (((s2cr >> 16U) & 0x3U) == 0U) {
                uke_u32 cbNdx = s2cr & 0xFFU;
                if (cbNdx < 128U) {
                    usedCb[cbNdx] = 1U;
                }
            }
            if ((smr & UKE_USB_SMMU_SMR_ID_MASK) == UKE_USB_SMMU_SID &&
                ((smr >> 16U) & UKE_USB_SMMU_SMR_ID_MASK) == 0U) {
                existingSlot = i;
            }
        } else {
            slot = i;
        }
    }

    if (existingSlot != 0xFFFFFFFFU) {
        uke_u32 curS2cr = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_S2CR_BASE / 4U) + existingSlot]);
        uke_u32 curBank = curS2cr & 0xFFU;
        slot = existingSlot;
        if (((curS2cr & (3U << 16U)) == 0U) && curBank > 0U && curBank < numCb) {
            volatile ULONG *curCb;
            pa.QuadPart = (LONGLONG)(UKE_USB_APPS_SMMU_BASE + (uke_u64)globalSize + ((uke_u64)curBank * (uke_u64)pageSize));
            curCb = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
            if (curCb != NULL) {
                uke_u32 sctlr = READ_REGISTER_ULONG(&curCb[UKE_USB_SMMU_CB_SCTLR / 4U]);
                uke_u32 cbFsr = READ_REGISTER_ULONG(&curCb[UKE_USB_SMMU_CB_FSR / 4U]);
                uke_u32 gfsr  = READ_REGISTER_ULONG(&gr0[0x48U / 4U]);
                UkeUsbWriteParamDword(L"SmmuGfsr", gfsr);
                UkeUsbWriteParamDword(L"SmmuCbFsr", cbFsr);
                MmUnmapIoSpace((PVOID)curCb, 0x1000U);
                if ((sctlr & 1U) == 0U) {
                    UkeUsbWriteParamDword(L"SmmuAlreadyConfigured", 1U);
                    Ctx->Status.SmmuSlot = slot;
                    Ctx->Status.SmmuBank = curBank;
                    Ctx->Status.SmmuSmr  = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_SMR_BASE / 4U) + slot]);
                    Ctx->Status.SmmuS2cr = curS2cr;
                    status = STATUS_SUCCESS;
                    goto done;
                }
            }
        }
    } else if (slot == 0xFFFFFFFFU) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    UkeUsbWriteParamDword(L"SmmuAlreadyConfigured", 0U);
    /* Pass 1: prefer untouched CB (unused by any valid S2CR AND CBAR == 0); Pass 2: EL2-reclaimable unused CB */
    {
        uke_u32 pass;
        for (pass = 0U; pass < 2U && cb == NULL; ++pass) {
            for (i = 1U; i < numCb; ++i) {
                uke_u32 cand = i;
                volatile ULONG *candCb;
                uke_u32 sctlr;
                if (cand < 128U && usedCb[cand] != 0U) {
                    continue;
                }
                if (pass == 0U && READ_REGISTER_ULONG(&gr1[(UKE_USB_SMMU_GR1_CBAR_BASE / 4U) + cand]) != 0U) {
                    continue;
                }
                pa.QuadPart = (LONGLONG)(UKE_USB_APPS_SMMU_BASE + (uke_u64)globalSize + ((uke_u64)cand * (uke_u64)pageSize));
                candCb = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
                if (candCb == NULL) {
                    continue;
                }
                sctlr = READ_REGISTER_ULONG(&candCb[UKE_USB_SMMU_CB_SCTLR / 4U]);
                if ((sctlr & 1U) == 0U) {
                    bank = cand;
                    cb = candCb;
                    break;
                }
                MmUnmapIoSpace((PVOID)candCb, 0x1000U);
            }
        }
    }

    if (cb == NULL || bank == 0xFFFFFFFFU) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    WRITE_REGISTER_ULONG(&cb[UKE_USB_SMMU_CB_SCTLR / 4U], 0U);
    WRITE_REGISTER_ULONG(&cb[UKE_USB_SMMU_CB_FSR / 4U], 0xFFFFFFFFU);
    UkeUsbBarrier();

    WRITE_REGISTER_ULONG(&gr1[(UKE_USB_SMMU_GR1_CBA2R_BASE / 4U) + bank], UKE_USB_SMMU_CBA2R_VA64);
    WRITE_REGISTER_ULONG(&gr1[(UKE_USB_SMMU_GR1_CBAR_BASE / 4U) + bank], UKE_USB_SMMU_CBAR_TYPE_S1_BYPASS_S2);
    UkeUsbBarrier();

    WRITE_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_S2CR_BASE / 4U) + slot], UkeUsbSmmuBuildS2crTranslate(bank));
    UkeUsbBarrier();

    WRITE_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_SMR_BASE / 4U) + slot], smrWant);
    UkeUsbBarrier();

    Ctx->Status.SmmuSlot = slot;
    Ctx->Status.SmmuBank = bank;
    Ctx->Status.SmmuSmr  = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_SMR_BASE / 4U) + slot]);
    Ctx->Status.SmmuS2cr = READ_REGISTER_ULONG(&gr0[(UKE_USB_SMMU_GR0_S2CR_BASE / 4U) + slot]);
    status = ((Ctx->Status.SmmuSmr & UKE_USB_SMMU_SMR_VALID) != 0U) ? STATUS_SUCCESS : STATUS_IO_DEVICE_ERROR;

done:
    if (cb != NULL) {
        MmUnmapIoSpace((PVOID)cb, 0x1000U);
    }
    if (gr1 != NULL) {
        MmUnmapIoSpace((PVOID)gr1, 0x1000U);
    }
    if (gr0 != NULL) {
        MmUnmapIoSpace((PVOID)gr0, 0x1000U);
    }
    UkeSocLockRelease(&smmuLock);
    Ctx->Status.SmmuStatus = (unsigned int)status;
    return status;
}

/* --- Step 2: PM7550BA eUSB2 Repeater (SPMI v7 EE 0, PPID 0x7FD) --- */
static NTSTATUS UkeUsbSpmiWaitDone(_In_ volatile ULONG *Base, _In_ ULONG StatusRegOff)
{
    ULONG i;
    for (i = 0U; i < 1000U; ++i) {
        ULONG st = READ_REGISTER_ULONG(&Base[StatusRegOff / 4U]);
        if (st == 0xFFFFFFFFU) {
            return STATUS_IO_DEVICE_ERROR;
        }
        if ((st & UKE_USB_SPMI_STATUS_DONE) != 0U) {
            if ((st & UKE_USB_SPMI_STATUS_ERR_MASK) != 0U) {
                return STATUS_ACCESS_DENIED;
            }
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(1U);
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS UkeUsbSpmiReadReg8(
    _In_ volatile ULONG *ObsPage,
    _In_ ULONG ObsInPageOff,
    _In_ uke_u8 RegOff,
    _Out_ uke_u8 *OutVal
)
{
    NTSTATUS status;
    ULONG cmd = UkeUsbSpmiBuildCmd(UKE_USB_SPMI_OP_EXT_READL, RegOff, 1U);

    *OutVal = 0U;
    WRITE_REGISTER_ULONG(&ObsPage[(ObsInPageOff + UKE_USB_SPMI_REG_CMD) / 4U], cmd);
    UkeUsbBarrier();
    status = UkeUsbSpmiWaitDone(ObsPage, ObsInPageOff + UKE_USB_SPMI_REG_STATUS);
    if (NT_SUCCESS(status)) {
        *OutVal = (uke_u8)(READ_REGISTER_ULONG(&ObsPage[(ObsInPageOff + UKE_USB_SPMI_REG_RDATA0) / 4U]) & 0xFFU);
    }
    return status;
}

static NTSTATUS UkeUsbSpmiWriteReg8(
    _In_ volatile ULONG *ChnlPage,
    _In_ uke_u8 RegOff,
    _In_ uke_u8 Val
)
{
    ULONG cmd = UkeUsbSpmiBuildCmd(UKE_USB_SPMI_OP_EXT_WRITEL, RegOff, 1U);

    WRITE_REGISTER_ULONG(&ChnlPage[UKE_USB_SPMI_REG_WDATA0 / 4U], (ULONG)Val);
    UkeUsbBarrier();
    WRITE_REGISTER_ULONG(&ChnlPage[UKE_USB_SPMI_REG_CMD / 4U], cmd);
    UkeUsbBarrier();
    return UkeUsbSpmiWaitDone(ChnlPage, UKE_USB_SPMI_REG_STATUS);
}

static NTSTATUS UkeUsbSpmiUpdateBits8(
    _In_ volatile ULONG *ObsPage,
    _In_ ULONG ObsInPageOff,
    _In_ volatile ULONG *ChnlPage,
    _In_ uke_u8 RegOff,
    _In_ uke_u8 Mask,
    _In_ uke_u8 Val
)
{
    uke_u8 cur = 0U;
    uke_u8 next;
    NTSTATUS status;

    status = UkeUsbSpmiReadReg8(ObsPage, ObsInPageOff, RegOff, &cur);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    next = (uke_u8)((cur & (uke_u8)(~Mask)) | (Val & Mask));
    return UkeUsbSpmiWriteReg8(ChnlPage, RegOff, next);
}

static NTSTATUS UkeUsbConfigureEusb2Repeater(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ BOOLEAN ApplyHost)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *core = NULL;
    volatile ULONG *cnfg = NULL;
    volatile ULONG *obsPage = NULL;
    volatile ULONG *chnlPage = NULL;
    uke_u32 ver;
    uke_u32 features;
    uke_u32 limit;
    uke_u32 apid = 0xFFFFFFFFU;
    uke_u8 owner = 0xFFU;
    uke_u32 i;
    uke_u32 obsOff;
    uke_u32 obsInPage;
    uke_u32 chnlOff;
    uke_u8 reg08 = 0U, reg46 = 0U, regE8 = 0U, regED = 0U;
    NTSTATUS status = STATUS_NOT_FOUND;

    pa.QuadPart = (LONGLONG)UKE_USB_SPMI_CORE_BASE;
    core = (volatile ULONG *)MmMapIoSpaceEx(pa, UKE_USB_SPMI_CORE_SPAN, PAGE_READWRITE | PAGE_NOCACHE);
    if (core == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    ver = READ_REGISTER_ULONG(&core[UKE_USB_SPMI_CORE_VERSION_REG / 4U]);
    if (ver == 0U || ver == 0xFFFFFFFFU || ((ver >> 28U) != 7U)) {
        status = STATUS_DEVICE_CONFIGURATION_ERROR;
        goto done;
    }

    features = READ_REGISTER_ULONG(&core[UKE_USB_SPMI_CORE_FEATURES_REG / 4U]);
    limit = features & 0x07FFU;
    if (limit == 0U || limit > UKE_USB_SPMI_MAX_APIDS) {
        limit = UKE_USB_SPMI_MAX_APIDS;
    }

    pa.QuadPart = (LONGLONG)UKE_USB_SPMI_CNFG_BASE;
    cnfg = (volatile ULONG *)MmMapIoSpaceEx(pa, UKE_USB_SPMI_CNFG_SPAN, PAGE_READWRITE | PAGE_NOCACHE);
    if (cnfg == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    for (i = 0U; i < limit; ++i) {
        uke_u32 entry = READ_REGISTER_ULONG(&core[(UKE_USB_SPMI_CORE_APID_MAP_OFF / 4U) + i]);
        if (UkeUsbSpmiDecodePpid(entry) == UKE_USB_EUSB2_PPID) {
            uke_u32 rawOwner = READ_REGISTER_ULONG(&cnfg[i]);
            owner = (uke_u8)(rawOwner & UKE_USB_SPMI_CNFG_OWNER_MASK);
            apid = i;
            if (owner == UKE_USB_SPMI_EE_HLOS) {
                break;
            }
        }
    }

    Ctx->Status.RepeaterApid = apid;
    Ctx->Status.RepeaterOwner = owner;
    if (apid == 0xFFFFFFFFU) {
        status = STATUS_NOT_FOUND;
        goto done;
    }

    obsOff = UkeUsbSpmiObsOffset(UKE_USB_SPMI_EE_HLOS, apid);
    obsInPage = obsOff & 0x0FFFU;
    pa.QuadPart = (LONGLONG)(UKE_USB_SPMI_OBSRVR_BASE + (uke_u64)(obsOff & ~0x0FFFU));
    obsPage = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    if (obsPage == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }

    /* Check current repeater state first: if Rev55+ UEFI already reset & configured Host mode,
     * avoid disturbing the live eUSB2 link while inbox USBXHCI is running. */
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_STATUS, &reg08);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_EN_CTL1, &reg46);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_HOST_CTL1, &regE8);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_HOST_CTL2, &regED);

    if (ApplyHost && owner == UKE_USB_SPMI_EE_HLOS &&
        ((reg08 & UKE_USB_EUSB2_STATUS_READY_BIT) != 0U) &&
        ((reg46 & UKE_USB_EUSB2_EN_CTL1_ENABLE_BIT) != 0U) &&
        ((regE8 & UKE_USB_EUSB2_HOST_MODE_BIT) != 0U) &&
        ((regED & UKE_USB_EUSB2_HOST_MODE_BIT) != 0U)) {
        UkeUsbWriteParamDword(L"RepeaterAlreadyHost", 1U);
        status = STATUS_SUCCESS;
    } else if (ApplyHost && owner == UKE_USB_SPMI_EE_HLOS) {
        const UKE_USB_REG_PAIR8 *tuneTbl;
        uke_u32 tuneCount = 0U;

        UkeUsbWriteParamDword(L"RepeaterAlreadyHost", 0U);
        chnlOff = UkeUsbSpmiChnlOffset(apid);
        pa.QuadPart = (LONGLONG)(UKE_USB_SPMI_CHNLS_BASE + (uke_u64)chnlOff);
        chnlPage = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
        if (chnlPage == NULL) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }

        /* Reset & enable repeater (0x46 bit 7: 0 -> 1) */
        status = UkeUsbSpmiUpdateBits8(
            obsPage, obsInPage, chnlPage,
            UKE_USB_EUSB2_REG_EN_CTL1,
            UKE_USB_EUSB2_EN_CTL1_ENABLE_BIT,
            0x00U
        );
        if (!NT_SUCCESS(status)) {
            goto readback;
        }
        KeStallExecutionProcessor(200U);

        status = UkeUsbSpmiUpdateBits8(
            obsPage, obsInPage, chnlPage,
            UKE_USB_EUSB2_REG_EN_CTL1,
            UKE_USB_EUSB2_EN_CTL1_ENABLE_BIT,
            UKE_USB_EUSB2_EN_CTL1_ENABLE_BIT
        );
        if (!NT_SUCCESS(status)) {
            goto readback;
        }
        KeStallExecutionProcessor(100U);

        /* Apply Pad 7 DTS host tuning table (0x50..0x5B) */
        tuneTbl = UkeUsbGetEusb2TuneTable(1, &tuneCount);
        for (i = 0U; i < tuneCount; ++i) {
            status = UkeUsbSpmiWriteReg8(chnlPage, tuneTbl[i].Offset, tuneTbl[i].Value);
            if (!NT_SUCCESS(status)) {
                goto readback;
            }
        }

        /* Set Host mode in 0xE8 and 0xED (bit 6 = 0x40) */
        status = UkeUsbSpmiUpdateBits8(
            obsPage, obsInPage, chnlPage,
            UKE_USB_EUSB2_REG_HOST_CTL1,
            UKE_USB_EUSB2_HOST_MODE_BIT,
            UKE_USB_EUSB2_HOST_MODE_BIT
        );
        if (NT_SUCCESS(status)) {
            status = UkeUsbSpmiUpdateBits8(
                obsPage, obsInPage, chnlPage,
                UKE_USB_EUSB2_REG_HOST_CTL2,
                UKE_USB_EUSB2_HOST_MODE_BIT,
                UKE_USB_EUSB2_HOST_MODE_BIT
            );
        }

        /* Poll STATUS (0x08) bit 7 for repeater ready */
        for (i = 0U; i < 40U; ++i) {
            if (NT_SUCCESS(UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_STATUS, &reg08)) &&
                ((reg08 & UKE_USB_EUSB2_STATUS_READY_BIT) != 0U)) {
                break;
            }
            KeStallExecutionProcessor(20U);
        }
    } else {
        status = STATUS_SUCCESS;
    }

readback:
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_STATUS, &reg08);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_EN_CTL1, &reg46);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_HOST_CTL1, &regE8);
    (void)UkeUsbSpmiReadReg8(obsPage, obsInPage, UKE_USB_EUSB2_REG_HOST_CTL2, &regED);
    Ctx->Status.RepeaterReg08 = reg08;
    Ctx->Status.RepeaterReg46 = reg46;
    Ctx->Status.RepeaterRegE8 = regE8;
    Ctx->Status.RepeaterRegED = regED;

    /* Scan PM7550BA (SID 7) charger/DCDC/TYPE_C/VBUS peripherals (0x10..0x5F), log type/subtype/owner,
     * and configure HW-autonomous DRP + Type-C OTG VBUS if HLOS-owned. */
    {
        uke_u32 dcdcApid = 0xFFFFFFFFU, typecApid = 0xFFFFFFFFU;
        uke_u8 dcdcOwner = 0xFFU, typecOwner = 0xFFU;
        uke_u32 scanIdx = 0U;

        for (i = 0U; i < limit; ++i) {
            uke_u32 entry = READ_REGISTER_ULONG(&core[(UKE_USB_SPMI_CORE_APID_MAP_OFF / 4U) + i]);
            uke_u16 ppid = UkeUsbSpmiDecodePpid(entry);
            uke_u8 sid = (uke_u8)((ppid >> 8U) & 0x0FU);
            uke_u8 per = (uke_u8)(ppid & 0xFFU);

            if (sid == UKE_USB_EUSB2_SID && per >= 0x20U && per <= 0x4FU) {
                uke_u8 own = (uke_u8)(READ_REGISTER_ULONG(&cnfg[i]) & UKE_USB_SPMI_CNFG_OWNER_MASK);
                uke_u32 pObsOff = UkeUsbSpmiObsOffset(UKE_USB_SPMI_EE_HLOS, i);
                uke_u32 pObsIn = pObsOff & 0x0FFFU;
                PHYSICAL_ADDRESS pPa;
                volatile ULONG *pObs;
                uke_u8 t04 = 0U, s05 = 0U;

                pPa.QuadPart = (LONGLONG)(UKE_USB_SPMI_OBSRVR_BASE + (uke_u64)(pObsOff & ~0x0FFFU));
                pObs = (volatile ULONG *)MmMapIoSpaceEx(pPa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
                if (pObs != NULL) {
                    (void)UkeUsbSpmiReadReg8(pObs, pObsIn, 0x04U, &t04);
                    (void)UkeUsbSpmiReadReg8(pObs, pObsIn, 0x05U, &s05);
                    MmUnmapIoSpace((PVOID)pObs, 0x1000U);
                }

                if (scanIdx < 16U) {
                    WCHAR nameBuf[12];
                    static const WCHAR hex[] = L"0123456789ABCDEF";
                    ULONG packed = (((ULONG)ppid & 0x0FFFU) << 20) |
                                   (((ULONG)own & 0x0FU) << 16) |
                                   (((ULONG)t04) << 8) |
                                   ((ULONG)s05);
                    nameBuf[0] = L'P'; nameBuf[1] = L'm'; nameBuf[2] = L'7';
                    nameBuf[3] = L'P'; nameBuf[4] = hex[(scanIdx >> 4) & 0xFU];
                    nameBuf[5] = hex[scanIdx & 0xFU]; nameBuf[6] = L'\0';
                    UkeUsbWriteParamDword(nameBuf, packed);
                }
                scanIdx++;

                /* Match PM7550BA SCPQ DCDC (PPID 0x727) and TYPE_C (PPID 0x72B) */
                if ((ppid == UKE_USB_SCPQ_DCDC_PPID || (t04 == 0x1BU && s05 == 0x02U)) && dcdcApid == 0xFFFFFFFFU) {
                    dcdcApid = i;
                    dcdcOwner = own;
                }
                if ((ppid == UKE_USB_SCPQ_TYPEC_PPID || (t04 == 0x1BU && s05 == 0x06U)) && typecApid == 0xFFFFFFFFU) {
                    typecApid = i;
                    typecOwner = own;
                }
            }
        }
        UkeUsbWriteParamDword(L"Pm7ScanCount", scanIdx);
        UkeUsbWriteParamDword(L"PmDcdcApid", dcdcApid);
        UkeUsbWriteParamDword(L"PmDcdcOwner", dcdcOwner);
        UkeUsbWriteParamDword(L"PmTypecApid", typecApid);
        UkeUsbWriteParamDword(L"PmTypecOwner", typecOwner);

        if (dcdcApid != 0xFFFFFFFFU) {
            uke_u32 dObsOff = UkeUsbSpmiObsOffset(UKE_USB_SPMI_EE_HLOS, dcdcApid);
            uke_u32 dObsIn = dObsOff & 0x0FFFU;
            PHYSICAL_ADDRESS dPa;
            volatile ULONG *dObs;
            dPa.QuadPart = (LONGLONG)(UKE_USB_SPMI_OBSRVR_BASE + (uke_u64)(dObsOff & ~0x0FFFU));
            dObs = (volatile ULONG *)MmMapIoSpaceEx(dPa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
            if (dObs != NULL) {
                uke_u8 r04 = 0U, r05 = 0U, r0B = 0U, r10 = 0U, r40 = 0U, r52 = 0U, r53 = 0U;
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_TYPE, &r04);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_SUBTYPE, &r05);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_STATUS, &r0B);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_INT_RT_STS, &r10);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_CMD_OTG, &r40);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_OTG_ILIM, &r52);
                (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_OTG_CFG, &r53);
                UkeUsbWriteParamDword(L"PmDcdcTypeSub", ((ULONG)r04 << 8) | r05);
                UkeUsbWriteParamDword(L"PmDcdcStsRt", ((ULONG)r0B << 8) | r10);
                UkeUsbWriteParamDword(L"PmDcdcOtgBefore", ((ULONG)r40 << 16) | ((ULONG)r52 << 8) | r53);

                if (ApplyHost && dcdcOwner == UKE_USB_SPMI_EE_HLOS) {
                    PHYSICAL_ADDRESS dChPa;
                    volatile ULONG *dCh;
                    dChPa.QuadPart = (LONGLONG)(UKE_USB_SPMI_CHNLS_BASE + (uke_u64)UkeUsbSpmiChnlOffset(dcdcApid));
                    dCh = (volatile ULONG *)MmMapIoSpaceEx(dChPa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
                    if (dCh != NULL) {
                        NTSTATUS wrSt = UkeUsbSpmiUpdateBits8(
                            dObs, dObsIn, dCh,
                            UKE_USB_SCPQ_DCDC_REG_OTG_CFG,
                            UKE_USB_SCPQ_DCDC_OTG_EN_SRC_TYPEC,
                            UKE_USB_SCPQ_DCDC_OTG_EN_SRC_TYPEC
                        );
                        UkeUsbWriteParamDword(L"PmDcdcWriteSt", (ULONG)wrSt);
                        (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_CMD_OTG, &r40);
                        (void)UkeUsbSpmiReadReg8(dObs, dObsIn, UKE_USB_SCPQ_DCDC_REG_OTG_CFG, &r53);
                        UkeUsbWriteParamDword(L"PmDcdcOtgAfter", ((ULONG)r40 << 8) | r53);
                        MmUnmapIoSpace((PVOID)dCh, 0x1000U);
                    }
                }
                MmUnmapIoSpace((PVOID)dObs, 0x1000U);
            }
        }

        if (typecApid != 0xFFFFFFFFU) {
            uke_u32 tObsOff = UkeUsbSpmiObsOffset(UKE_USB_SPMI_EE_HLOS, typecApid);
            uke_u32 tObsIn = tObsOff & 0x0FFFU;
            PHYSICAL_ADDRESS tPa;
            volatile ULONG *tObs;
            tPa.QuadPart = (LONGLONG)(UKE_USB_SPMI_OBSRVR_BASE + (uke_u64)(tObsOff & ~0x0FFFU));
            tObs = (volatile ULONG *)MmMapIoSpaceEx(tPa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
            if (tObs != NULL) {
                uke_u8 r06 = 0U, r08 = 0U, r0B = 0U, r44 = 0U, r46 = 0U;
                (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_SNK_STS, &r06);
                (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_SRC_STS, &r08);
                (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_MISC_STS, &r0B);
                (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_MODE_CFG, &r44);
                (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_VCONN_CTL, &r46);
                UkeUsbWriteParamDword(L"PmTypecSts", ((ULONG)r06 << 16) | ((ULONG)r08 << 8) | r0B);
                UkeUsbWriteParamDword(L"PmTypecCfgBefore", ((ULONG)r44 << 8) | r46);

                if (ApplyHost && typecOwner == UKE_USB_SPMI_EE_HLOS) {
                    PHYSICAL_ADDRESS tChPa;
                    volatile ULONG *tCh;
                    tChPa.QuadPart = (LONGLONG)(UKE_USB_SPMI_CHNLS_BASE + (uke_u64)UkeUsbSpmiChnlOffset(typecApid));
                    tCh = (volatile ULONG *)MmMapIoSpaceEx(tChPa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
                    if (tCh != NULL) {
                        NTSTATUS wrSt = UkeUsbSpmiUpdateBits8(
                            tObs, tObsIn, tCh,
                            UKE_USB_SCPQ_TYPEC_REG_MODE_CFG,
                            (uke_u8)(UKE_USB_SCPQ_TYPEC_EN_SNK_ONLY | UKE_USB_SCPQ_TYPEC_EN_SRC_ONLY),
                            0x00U
                        );
                        UkeUsbWriteParamDword(L"PmTypecWriteSt", (ULONG)wrSt);
                        (void)UkeUsbSpmiReadReg8(tObs, tObsIn, UKE_USB_SCPQ_TYPEC_REG_MODE_CFG, &r44);
                        UkeUsbWriteParamDword(L"PmTypecCfgAfter", ((ULONG)r44 << 8) | r46);
                        MmUnmapIoSpace((PVOID)tCh, 0x1000U);
                    }
                }
                MmUnmapIoSpace((PVOID)tObs, 0x1000U);
            }
        }
    }

done:
    if (chnlPage != NULL) {
        MmUnmapIoSpace((PVOID)chnlPage, 0x1000U);
    }
    if (obsPage != NULL) {
        MmUnmapIoSpace((PVOID)obsPage, 0x1000U);
    }
    if (cnfg != NULL) {
        MmUnmapIoSpace((PVOID)cnfg, UKE_USB_SPMI_CNFG_SPAN);
    }
    if (core != NULL) {
        MmUnmapIoSpace((PVOID)core, UKE_USB_SPMI_CORE_SPAN);
    }
    Ctx->Status.RepeaterStatus = (unsigned int)status;
    return status;
}

/* --- Step 3: WCD939x USB-C D+/D- Switch over SpbCx I2C0 (0x0E) + GPIO 119 --- */
static NTSTATUS UkeUsbWriteResetGpio(_In_ WDFIOTARGET GpioTarget, _In_ uke_u8 Level)
{
    WDF_MEMORY_DESCRIPTOR inDesc;
    WDF_REQUEST_SEND_OPTIONS opts;
    UCHAR val = (Level != 0U) ? 1U : 0U;
    ULONG_PTR done = 0;

    if (GpioTarget == NULL) {
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &val, sizeof(val));
    WDF_REQUEST_SEND_OPTIONS_INIT(&opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opts, WDF_REL_TIMEOUT_IN_MS(UKE_USB_PHY_GPIO_TIMEOUT_MS));
    return WdfIoTargetSendIoctlSynchronously(
        GpioTarget, NULL, IOCTL_GPIO_WRITE_PINS, &inDesc, NULL, &opts, &done
    );
}

static NTSTATUS UkeUsbI2cWriteByte(_In_ WDFIOTARGET Target, _In_ uke_u8 Reg, _In_ uke_u8 Val)
{
    WDF_MEMORY_DESCRIPTOR writeDesc;
    WDF_REQUEST_SEND_OPTIONS opts;
    UCHAR buf[2];
    ULONG_PTR written = 0;

    buf[0] = Reg;
    buf[1] = Val;
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&writeDesc, buf, sizeof(buf));
    WDF_REQUEST_SEND_OPTIONS_INIT(&opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opts, WDF_REL_TIMEOUT_IN_MS(UKE_USB_PHY_SPB_TIMEOUT_MS));
    return WdfIoTargetSendWriteSynchronously(Target, NULL, &writeDesc, NULL, &opts, &written);
}

static NTSTATUS UkeUsbI2cReadByte(_In_ WDFIOTARGET Target, _In_ uke_u8 Reg, _Out_ uke_u8 *OutVal)
{
    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    WDF_MEMORY_DESCRIPTOR inDesc;
    WDF_REQUEST_SEND_OPTIONS opts;
    UCHAR regAddr = Reg;
    UCHAR rxVal = 0U;
    ULONG_PTR done = 0;
    NTSTATUS status;

    *OutVal = 0U;
    SPB_TRANSFER_LIST_INIT(&seq.List, 2);
    seq.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, &regAddr, sizeof(regAddr));
    seq.ExtraTransfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, &rxVal, sizeof(rxVal));

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &seq, sizeof(seq));
    WDF_REQUEST_SEND_OPTIONS_INIT(&opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opts, WDF_REL_TIMEOUT_IN_MS(UKE_USB_PHY_SPB_TIMEOUT_MS));
    status = WdfIoTargetSendIoctlSynchronously(Target, NULL, IOCTL_SPB_EXECUTE_SEQUENCE, &inDesc, NULL, &opts, &done);
    if (NT_SUCCESS(status)) {
        *OutVal = rxVal;
    }
    return status;
}

static NTSTATUS UkeUsbWcdSelectPage(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ uke_u8 Page)
{
    NTSTATUS status;
    if (Ctx->WcdPageValid && Ctx->WcdCurrentPage == Page) {
        return STATUS_SUCCESS;
    }
    status = UkeUsbI2cWriteByte(Ctx->I2cTarget, UKE_USB_WCD939X_REG_PAGE_SEL, Page);
    if (NT_SUCCESS(status)) {
        Ctx->WcdCurrentPage = Page;
        Ctx->WcdPageValid = TRUE;
    }
    return status;
}

static NTSTATUS UkeUsbWcdReadReg(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ uke_u16 Reg, _Out_ uke_u8 *OutVal)
{
    NTSTATUS status = UkeUsbWcdSelectPage(Ctx, UkeUsbWcdPageOf(Reg));
    if (!NT_SUCCESS(status)) {
        *OutVal = 0U;
        return status;
    }
    return UkeUsbI2cReadByte(Ctx->I2cTarget, UkeUsbWcdOffsetOf(Reg), OutVal);
}

static NTSTATUS UkeUsbWcdUpdateBits(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ uke_u16 Reg, _In_ uke_u8 Mask, _In_ uke_u8 Val)
{
    uke_u8 cur = 0U;
    uke_u8 next;
    NTSTATUS status;

    status = UkeUsbWcdReadReg(Ctx, Reg, &cur);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    next = (uke_u8)((cur & (uke_u8)(~Mask)) | (Val & Mask));
    return UkeUsbI2cWriteByte(Ctx->I2cTarget, UkeUsbWcdOffsetOf(Reg), next);
}

static NTSTATUS UkeUsbConfigureWcd939x(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ BOOLEAN ApplySwitch)
{
    NTSTATUS status;
    uke_u8 chipId = 0U;
    uke_u8 r403 = 0U, r404 = 0U, r415 = 0U, r419 = 0U;
    const UKE_USB_WCD_RMW_OP *seq;
    uke_u32 seqCount = 0U;
    uke_u32 i;

    if (!Ctx->HasI2cConn) {
        Ctx->Status.WcdStatus = (unsigned int)STATUS_DEVICE_NOT_CONNECTED;
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    if (Ctx->I2cTarget == NULL) {
        status = UkeUsbOpenResHubTarget(Ctx->Device, Ctx->I2cConnId, GENERIC_READ | GENERIC_WRITE, &Ctx->I2cTarget);
        Ctx->I2cOpenStatus = status;
        if (!NT_SUCCESS(status)) {
            Ctx->Status.WcdStatus = (unsigned int)status;
            return status;
        }
    }

    if (Ctx->HasResetGpio && Ctx->ResetGpioTarget == NULL) {
        Ctx->ResetGpioOpenStatus = UkeUsbOpenResHubTarget(
            Ctx->Device, Ctx->ResetGpioConnId, GENERIC_WRITE, &Ctx->ResetGpioTarget
        );
    }

    Ctx->WcdPageValid = FALSE;
    status = UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_CHIP_ID1, &chipId);
    if (!NT_SUCCESS(status) && Ctx->ResetGpioTarget != NULL) {
        /* Pulse active-low reset pin (GPIO 119): low 20ms -> high 20ms */
        (void)UkeUsbWriteResetGpio(Ctx->ResetGpioTarget, 0U);
        UkeUsbSleepMs(20U);
        (void)UkeUsbWriteResetGpio(Ctx->ResetGpioTarget, 1U);
        UkeUsbSleepMs(20U);
        Ctx->WcdPageValid = FALSE;
        status = UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_CHIP_ID1, &chipId);
    }

    Ctx->Status.WcdChipId1 = chipId;
    if (!NT_SUCCESS(status)) {
        Ctx->Status.WcdStatus = (unsigned int)status;
        return status;
    }

    if (ApplySwitch) {
        seq = UkeUsbGetWcdHostSwitchSeq(&seqCount);
        for (i = 0U; i < seqCount; ++i) {
            status = UkeUsbWcdUpdateBits(Ctx, seq[i].Reg, seq[i].Mask, seq[i].Value);
            if (!NT_SUCCESS(status)) {
                break;
            }
        }
    }

    (void)UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_SW_EN, &r403);
    (void)UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_SW_SEL0, &r404);
    (void)UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_EQ1, &r415);
    (void)UkeUsbWcdReadReg(Ctx, UKE_USB_WCD939X_REG_FUNC_EN, &r419);
    Ctx->Status.WcdReg403 = r403;
    Ctx->Status.WcdReg404 = r404;
    Ctx->Status.WcdReg415 = r415;
    Ctx->Status.WcdReg419 = r419;
    Ctx->Status.WcdStatus = (unsigned int)status;
    return status;
}

/* --- Step 4: Verify TCSR Clock Refs, TLMM GPIO 122, QMP PHY & Read-Only DWC3/xHCI Snapshot --- */
static VOID UkeUsbRefreshPhyAndControllerTelemetry(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ BOOLEAN EnforceClkRef)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *page;

    /* TCSR USB2 / USB3 clock ref enables */
    pa.QuadPart = (LONGLONG)UKE_USB_TCSR_CLKREF_PAGE;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    if (page != NULL) {
        ULONG usb2 = READ_REGISTER_ULONG(&page[UKE_USB_TCSR_USB2_CLKREF_OFF / 4U]);
        ULONG usb3 = READ_REGISTER_ULONG(&page[UKE_USB_TCSR_USB3_CLKREF_OFF / 4U]);
        if (EnforceClkRef) {
            if ((usb2 & UKE_USB_TCSR_CLKREF_EN_BIT) == 0U) {
                WRITE_REGISTER_ULONG(&page[UKE_USB_TCSR_USB2_CLKREF_OFF / 4U], usb2 | UKE_USB_TCSR_CLKREF_EN_BIT);
                UkeUsbBarrier();
                usb2 = READ_REGISTER_ULONG(&page[UKE_USB_TCSR_USB2_CLKREF_OFF / 4U]);
            }
            if ((usb3 & UKE_USB_TCSR_CLKREF_EN_BIT) == 0U) {
                WRITE_REGISTER_ULONG(&page[UKE_USB_TCSR_USB3_CLKREF_OFF / 4U], usb3 | UKE_USB_TCSR_CLKREF_EN_BIT);
                UkeUsbBarrier();
                usb3 = READ_REGISTER_ULONG(&page[UKE_USB_TCSR_USB3_CLKREF_OFF / 4U]);
            }
        }
        Ctx->Status.TcsrUsb2ClkRef = usb2;
        Ctx->Status.TcsrUsb3ClkRef = usb3;
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }

    /* TLMM GPIO 122 (usb0_phy_ps) readback */
    pa.QuadPart = (LONGLONG)UKE_USB_TLMM_GPIO122_PAGE;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READWRITE | PAGE_NOCACHE);
    if (page != NULL) {
        Ctx->Status.Gpio122Cfg = READ_REGISTER_ULONG(&page[0]);
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }

    /* QMP USB3 Combo PHY read-only status */
    pa.QuadPart = (LONGLONG)UKE_USB_QMP_PHY_BASE;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, UKE_USB_QMP_PHY_SPAN, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        Ctx->Status.QmpTypecStatus = READ_REGISTER_ULONG(&page[UKE_USB_QMP_COM_TYPEC_STATUS / 4U]);
        Ctx->Status.QmpPcsStatus   = READ_REGISTER_ULONG(&page[UKE_USB_QMP_PCS_STATUS / 4U]);
        MmUnmapIoSpace((PVOID)page, UKE_USB_QMP_PHY_SPAN);
    }

    /* eUSB2 HSPHY (hsphy@0x088E3000) read-only state snapshot */
    pa.QuadPart = (LONGLONG)UKE_USB_HSPHY_BASE;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, UKE_USB_HSPHY_SPAN, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        UkeUsbWriteParamDword(L"HsphyReg50", READ_REGISTER_ULONG(&page[0x50U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg54", READ_REGISTER_ULONG(&page[0x54U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg58", READ_REGISTER_ULONG(&page[0x58U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg5C", READ_REGISTER_ULONG(&page[0x5CU / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg60", READ_REGISTER_ULONG(&page[0x60U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg64", READ_REGISTER_ULONG(&page[0x64U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg68", READ_REGISTER_ULONG(&page[0x68U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg6C", READ_REGISTER_ULONG(&page[0x6CU / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg78", READ_REGISTER_ULONG(&page[0x78U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg7C", READ_REGISTER_ULONG(&page[0x7CU / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg94", READ_REGISTER_ULONG(&page[0x94U / 4U]));
        UkeUsbWriteParamDword(L"HsphyReg9C", READ_REGISTER_ULONG(&page[0x9CU / 4U]));
        UkeUsbWriteParamDword(L"HsphyRegA8", READ_REGISTER_ULONG(&page[0xA8U / 4U]));
        MmUnmapIoSpace((PVOID)page, UKE_USB_HSPHY_SPAN);
    }

    /* EUD detect/enable read-only snapshot (hsphy@88e3000 DTS reg: 0x088E2000 & 0x0C278000) */
    pa.QuadPart = (LONGLONG)0x088E2000ULL;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        UkeUsbWriteParamDword(L"EudEnableReg", READ_REGISTER_ULONG(&page[0]));
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }
    pa.QuadPart = (LONGLONG)0x0C278000ULL;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        UkeUsbWriteParamDword(L"EudDetectReg", READ_REGISTER_ULONG(&page[0]));
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }

    /* DWC3 / xHCI read-only live telemetry (3 small non-overlapping page maps) */
    pa.QuadPart = (LONGLONG)UKE_USB_DWC3_BASE;
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        Ctx->Status.XhciUsbCmd  = READ_REGISTER_ULONG(&page[UKE_USB_XHCI_USBCMD_OFF / 4U]);
        Ctx->Status.XhciUsbSts  = READ_REGISTER_ULONG(&page[UKE_USB_XHCI_USBSTS_OFF / 4U]);
        Ctx->Status.XhciPortSc1 = READ_REGISTER_ULONG(&page[UKE_USB_XHCI_PORTSC1_OFF / 4U]);
        Ctx->Status.XhciPortSc2 = READ_REGISTER_ULONG(&page[UKE_USB_XHCI_PORTSC2_OFF / 4U]);
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }

    pa.QuadPart = (LONGLONG)(UKE_USB_DWC3_BASE + 0xC000ULL);
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        Ctx->Status.Dwc3Gctl         = READ_REGISTER_ULONG(&page[(UKE_USB_DWC3_GCTL_OFF - 0xC000U) / 4U]);
        Ctx->Status.Dwc3Gusb2PhyCfg  = READ_REGISTER_ULONG(&page[(UKE_USB_DWC3_GUSB2PHYCFG_OFF - 0xC000U) / 4U]);
        Ctx->Status.Dwc3Gusb3PipeCtl = READ_REGISTER_ULONG(&page[(UKE_USB_DWC3_GUSB3PIPECTL_OFF - 0xC000U) / 4U]);
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }

    pa.QuadPart = (LONGLONG)(UKE_USB_DWC3_BASE + 0xF8000ULL);
    page = (volatile ULONG *)MmMapIoSpaceEx(pa, 0x1000U, PAGE_READONLY | PAGE_NOCACHE);
    if (page != NULL) {
        Ctx->Status.QscratchGenCfg = READ_REGISTER_ULONG(&page[(UKE_USB_QSCRATCH_GENERAL_CFG_OFF - 0xF8000U) / 4U]);
        MmUnmapIoSpace((PVOID)page, 0x1000U);
    }
}

static VOID UkeUsbPublishRegistryTelemetry(_In_ const UKE_USB_PHY_STATUS *St)
{
    UkeUsbWriteParamDword(L"ApplyCount",        St->ApplyCount);
    UkeUsbWriteParamDword(L"SmmuStatus",        St->SmmuStatus);
    UkeUsbWriteParamDword(L"SmmuSlot",          St->SmmuSlot);
    UkeUsbWriteParamDword(L"SmmuBank",          St->SmmuBank);
    UkeUsbWriteParamDword(L"SmmuSmr",           St->SmmuSmr);
    UkeUsbWriteParamDword(L"SmmuS2cr",          St->SmmuS2cr);
    UkeUsbWriteParamDword(L"RepeaterStatus",    St->RepeaterStatus);
    UkeUsbWriteParamDword(L"RepeaterApid",      St->RepeaterApid);
    UkeUsbWriteParamDword(L"RepeaterOwner",     St->RepeaterOwner);
    UkeUsbWriteParamDword(L"RepeaterReg08",     St->RepeaterReg08);
    UkeUsbWriteParamDword(L"RepeaterReg46",     St->RepeaterReg46);
    UkeUsbWriteParamDword(L"RepeaterRegE8",     St->RepeaterRegE8);
    UkeUsbWriteParamDword(L"RepeaterRegED",     St->RepeaterRegED);
    UkeUsbWriteParamDword(L"WcdStatus",         St->WcdStatus);
    UkeUsbWriteParamDword(L"WcdChipId1",        St->WcdChipId1);
    UkeUsbWriteParamDword(L"WcdReg403",         St->WcdReg403);
    UkeUsbWriteParamDword(L"WcdReg404",         St->WcdReg404);
    UkeUsbWriteParamDword(L"WcdReg415",         St->WcdReg415);
    UkeUsbWriteParamDword(L"WcdReg419",         St->WcdReg419);
    UkeUsbWriteParamDword(L"TcsrUsb2ClkRef",    St->TcsrUsb2ClkRef);
    UkeUsbWriteParamDword(L"TcsrUsb3ClkRef",    St->TcsrUsb3ClkRef);
    UkeUsbWriteParamDword(L"Gpio122Cfg",        St->Gpio122Cfg);
    UkeUsbWriteParamDword(L"QmpPcsStatus",      St->QmpPcsStatus);
    UkeUsbWriteParamDword(L"QmpTypecStatus",    St->QmpTypecStatus);
    UkeUsbWriteParamDword(L"Dwc3Gctl",          St->Dwc3Gctl);
    UkeUsbWriteParamDword(L"Dwc3Gusb2PhyCfg",   St->Dwc3Gusb2PhyCfg);
    UkeUsbWriteParamDword(L"Dwc3Gusb3PipeCtl",  St->Dwc3Gusb3PipeCtl);
    UkeUsbWriteParamDword(L"QscratchGenCfg",    St->QscratchGenCfg);
    UkeUsbWriteParamDword(L"XhciUsbCmd",        St->XhciUsbCmd);
    UkeUsbWriteParamDword(L"XhciUsbSts",        St->XhciUsbSts);
    UkeUsbWriteParamDword(L"XhciPortSc1",       St->XhciPortSc1);
    UkeUsbWriteParamDword(L"XhciPortSc2",       St->XhciPortSc2);
}

static VOID UkeUsbPublishUefiTelemetry(VOID)
{
    /* {A9E3C8B2-4F1D-4A6B-9E20-7C5D3B1A8E42} matches UkeUsbHostDxe mUkePogoVarGuid */
    static GUID ukeVarGuid = {
        0xA9E3C8B2U, 0x4F1DU, 0x4A6BU, { 0x9EU, 0x20U, 0x7CU, 0x5DU, 0x3BU, 0x1AU, 0x8EU, 0x42U }
    };
    UNICODE_STRING varName;
    ULONG buf[32];
    ULONG bufLen = (ULONG)sizeof(buf);
    ULONG attrs = 0U;
    NTSTATUS status;

    RtlZeroMemory(buf, sizeof(buf));
    RtlInitUnicodeString(&varName, L"UkeUsbTelemetry");
    status = ExGetFirmwareEnvironmentVariable(&varName, &ukeVarGuid, buf, &bufLen, &attrs);
    UkeUsbWriteParamDword(L"UefiTelReadStatus", (ULONG)status);
    UkeUsbWriteParamDword(L"UefiTelReadBytes", bufLen);
    if (NT_SUCCESS(status) && bufLen >= (28U * sizeof(ULONG))) {
        UkeUsbWriteParamDword(L"UefiTelVersion",      buf[0]);
        UkeUsbWriteParamDword(L"UefiRailsMask",       buf[1]);
        UkeUsbWriteParamDword(L"UefiSmmuConfigured",  buf[2]);
        UkeUsbWriteParamDword(L"UefiRepConfigured",   buf[7]);
        UkeUsbWriteParamDword(L"UefiRepReg08",        buf[9]);
        UkeUsbWriteParamDword(L"UefiQmpPcsBefore",    buf[16]);
        UkeUsbWriteParamDword(L"UefiQmpPcsAfter",     buf[17]);
        UkeUsbWriteParamDword(L"UefiQmpInitRan",      buf[18]);
        UkeUsbWriteParamDword(L"UefiUtmiFallback",    buf[19]);
        UkeUsbWriteParamDword(L"UefiVbusLocateSt",    buf[24]);
        UkeUsbWriteParamDword(L"UefiVbusEnSt",        buf[25]);
        UkeUsbWriteParamDword(L"UefiVconnEnSt",       buf[26]);
        UkeUsbWriteParamDword(L"UefiVbusSourceOk",    buf[27]);
        if (bufLen >= (32U * sizeof(ULONG))) {
            UkeUsbWriteParamDword(L"UefiAdspPilLocateSt", buf[28]);
            UkeUsbWriteParamDword(L"UefiAdspPilStatus",   buf[29]);
            UkeUsbWriteParamDword(L"UefiAdspPilCalled",   buf[30]);
            UkeUsbWriteParamDword(L"UefiAdspPilExtra",    buf[31]);
        }
    }

    {
        CHAR pilLog[1024];
        ULONG pilLogLen = (ULONG)sizeof(pilLog);
        UNICODE_STRING pilVarName;
        ULONG pilAttrs = 0U;
        NTSTATUS pilSt;

        RtlZeroMemory(pilLog, sizeof(pilLog));
        RtlInitUnicodeString(&pilVarName, L"UkePilLog");
        pilSt = ExGetFirmwareEnvironmentVariable(&pilVarName, &ukeVarGuid, pilLog, &pilLogLen, &pilAttrs);
        UkeUsbWriteParamDword(L"UefiPilLogStatus", (ULONG)pilSt);
        UkeUsbWriteParamDword(L"UefiPilLogBytes", pilLogLen);
        if (NT_SUCCESS(pilSt) && pilLogLen > 0U) {
            UkeUsbWriteParamAsciiAsSz(L"UefiPilLog", pilLog, pilLogLen);
        }
    }
}

static VOID UkeUsbExecuteBringupLocked(_Inout_ PUKE_USB_PHY_CTX Ctx, _In_ BOOLEAN ApplyHost)
{
    Ctx->Status.StructSize = (unsigned int)sizeof(UKE_USB_PHY_STATUS);
    Ctx->Status.AbiVersion = UKE_USB_PHY_ABI_VERSION;

    if (ApplyHost) {
        UkeUsbPublishUefiTelemetry();
        (void)UkeUsbEnsureSmmuBypass(Ctx);
        (void)UkeUsbConfigureEusb2Repeater(Ctx, TRUE);
        (void)UkeUsbConfigureWcd939x(Ctx, TRUE);
        UkeUsbRefreshPhyAndControllerTelemetry(Ctx, TRUE);
        Ctx->Status.ApplyCount++;
    } else {
        (void)UkeUsbConfigureEusb2Repeater(Ctx, FALSE);
        (void)UkeUsbConfigureWcd939x(Ctx, FALSE);
        UkeUsbRefreshPhyAndControllerTelemetry(Ctx, FALSE);
    }

    UkeUsbPublishRegistryTelemetry(&Ctx->Status);
}

static EVT_WDF_WORKITEM UkeUsbBringupWorkItemCb;
static VOID UkeUsbBringupWorkItemCb(_In_ WDFWORKITEM WorkItem)
{
    WDFDEVICE device = (WDFDEVICE)WdfWorkItemGetParentObject(WorkItem);
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(device);

    if (InterlockedCompareExchange(&ctx->DeviceReady, 1, 1) == 0) {
        return;
    }

    WdfWaitLockAcquire(ctx->IoLock, NULL);
    if (InterlockedCompareExchange(&ctx->DeviceReady, 1, 1) != 0) {
        UkeUsbExecuteBringupLocked(ctx, TRUE);
        UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_BRINGUP_DONE);
    }
    WdfWaitLockRelease(ctx->IoLock);
}

static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL UkeUsbEvtIoDeviceControl;
static VOID UkeUsbEvtIoDeviceControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode
)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(device);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    size_t infoBytes = 0;

    UNREFERENCED_PARAMETER(InputBufferLength);

    /* Enforce SYSTEM / elevated Administrator access on USB PHY control IOCTLs (S2). */
    if (WdfRequestGetRequestorMode(Request) != KernelMode &&
        !SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_LOAD_DRIVER_PRIVILEGE), UserMode)) {
        WdfRequestComplete(Request, STATUS_ACCESS_DENIED);
        return;
    }

    if (IoControlCode == IOCTL_UKE_USB_PHY_GET_STATUS ||
        IoControlCode == IOCTL_UKE_USB_PHY_REAPPLY_HOST) {
        UKE_USB_PHY_STATUS *outBuf = NULL;
        size_t outLen = 0;

        if (OutputBufferLength < sizeof(UKE_USB_PHY_STATUS)) {
            WdfRequestCompleteWithInformation(Request, STATUS_BUFFER_TOO_SMALL, 0);
            return;
        }
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(UKE_USB_PHY_STATUS), (PVOID *)&outBuf, &outLen);
        if (NT_SUCCESS(status)) {
            WdfWaitLockAcquire(ctx->IoLock, NULL);
            UkeUsbExecuteBringupLocked(ctx, (IoControlCode == IOCTL_UKE_USB_PHY_REAPPLY_HOST) ? TRUE : FALSE);
            RtlCopyMemory(outBuf, &ctx->Status, sizeof(UKE_USB_PHY_STATUS));
            WdfWaitLockRelease(ctx->IoLock);
            infoBytes = sizeof(UKE_USB_PHY_STATUS);
        }
    }

    WdfRequestCompleteWithInformation(Request, status, infoBytes);
}

static EVT_WDF_DEVICE_PREPARE_HARDWARE UkeUsbEvtPrepareHardware;
static NTSTATUS UkeUsbEvtPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(Device);
    ULONG count = WdfCmResourceListGetCount(ResourcesTranslated);
    ULONG i;

    UNREFERENCED_PARAMETER(ResourcesRaw);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_PREPARE_HW);

    ctx->HasI2cConn = FALSE;
    ctx->HasResetGpio = FALSE;

    for (i = 0U; i < count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc == NULL || desc->Type != CmResourceTypeConnection) {
            continue;
        }
        if (desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C) {
            if (!ctx->HasI2cConn) {
                ctx->I2cConnId.LowPart = desc->u.Connection.IdLowPart;
                ctx->I2cConnId.HighPart = (LONG)desc->u.Connection.IdHighPart;
                ctx->HasI2cConn = TRUE;
            }
        } else if (desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
                   desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO) {
            if (!ctx->HasResetGpio) {
                ctx->ResetGpioConnId.LowPart = desc->u.Connection.IdLowPart;
                ctx->ResetGpioConnId.HighPart = (LONG)desc->u.Connection.IdHighPart;
                ctx->HasResetGpio = TRUE;
            }
        }
    }

    UkeUsbWriteParamDword(L"HasI2cConn", ctx->HasI2cConn ? 1U : 0U);
    UkeUsbWriteParamDword(L"HasResetGpio", ctx->HasResetGpio ? 1U : 0U);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_PREPARE_HW_OK);
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_RELEASE_HARDWARE UkeUsbEvtReleaseHardware;
static NTSTATUS UkeUsbEvtReleaseHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(Device);

    UNREFERENCED_PARAMETER(ResourcesTranslated);

    InterlockedExchange(&ctx->DeviceReady, 0);
    if (ctx->BringupWorkItem != NULL) {
        WdfWorkItemFlush(ctx->BringupWorkItem);
    }

    WdfWaitLockAcquire(ctx->IoLock, NULL);
    UkeUsbCloseTargets(ctx);
    WdfWaitLockRelease(ctx->IoLock);
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_D0_ENTRY UkeUsbEvtD0Entry;
static NTSTATUS UkeUsbEvtD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(Device);

    UNREFERENCED_PARAMETER(PreviousState);
    InterlockedExchange(&ctx->DeviceReady, 1);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_D0_ENTRY_OK);
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_D0_EXIT UkeUsbEvtD0Exit;
static NTSTATUS UkeUsbEvtD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(Device);

    UNREFERENCED_PARAMETER(TargetState);
    InterlockedExchange(&ctx->DeviceReady, 0);
    return STATUS_SUCCESS;
}

static EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT UkeUsbEvtSelfManagedIoInit;
static NTSTATUS UkeUsbEvtSelfManagedIoInit(_In_ WDFDEVICE Device)
{
    PUKE_USB_PHY_CTX ctx = UkeUsbPhyGetCtx(Device);

    if (ctx->BringupWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->BringupWorkItem);
    }
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_SELF_MANAGED_OK);
    return STATUS_SUCCESS;
}

static EVT_WDF_DRIVER_DEVICE_ADD UkeUsbEvtDeviceAdd;
static NTSTATUS UkeUsbEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCallbacks;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_IO_QUEUE_CONFIG queueCfg;
    WDF_WORKITEM_CONFIG workCfg;
    WDFDEVICE device = NULL;
    WDFQUEUE queue = NULL;
    PUKE_USB_PHY_CTX ctx;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_DEVICE_ADD);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCallbacks);
    pnpCallbacks.EvtDevicePrepareHardware = UkeUsbEvtPrepareHardware;
    pnpCallbacks.EvtDeviceReleaseHardware = UkeUsbEvtReleaseHardware;
    pnpCallbacks.EvtDeviceD0Entry = UkeUsbEvtD0Entry;
    pnpCallbacks.EvtDeviceD0Exit = UkeUsbEvtD0Exit;
    pnpCallbacks.EvtDeviceSelfManagedIoInit = UkeUsbEvtSelfManagedIoInit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCallbacks);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_USB_PHY_CTX);
    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = UkeUsbPhyGetCtx(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = device;

    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    status = WdfWaitLockCreate(&attrs, &ctx->IoLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_WORKITEM_CONFIG_INIT(&workCfg, UkeUsbBringupWorkItemCb);
    workCfg.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    status = WdfWorkItemCreate(&workCfg, &attrs, &ctx->BringupWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueCfg, WdfIoQueueDispatchSequential);
    queueCfg.EvtIoDeviceControl = UkeUsbEvtIoDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfIoQueueCreate(device, &queueCfg, &attrs, &queue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    (void)WdfDeviceCreateDeviceInterface(device, &GUID_DEVINTERFACE_UKE_USB_PHY, NULL);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_DEVICE_ADD_OK);
    return STATUS_SUCCESS;
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    NTSTATUS status;

    UkeUsbInitTelemetryPath(RegistryPath);
    UkeUsbWriteParamDword(L"DiagStep", UKE_USB_STEP_DRIVER_ENTRY);

    WDF_DRIVER_CONFIG_INIT(&cfg, UkeUsbEvtDeviceAdd);
    cfg.DriverPoolTag = UKE_USB_PHY_POOL_TAG;

    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
    return status;
}
