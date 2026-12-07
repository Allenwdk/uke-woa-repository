// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4068 4201 4214 4324)
#include <ntddk.h>
#include <pepfx.h>
#pragma warning(pop)

#include "uke_epss_hw.h"

#ifndef PNP_DEVICE_NOT_DISABLEABLE
#define PNP_DEVICE_NOT_DISABLEABLE 0x00000020U
#endif

#define UKE_PPM_POOL_TAG            'ppKU'
#define UKE_PPM_REG_PATH_MAX_CHARS  220U

typedef struct _UKE_PPM_DEVICE_EXT {
    PDEVICE_OBJECT Self;
    PDEVICE_OBJECT LowerDevice;
} UKE_PPM_DEVICE_EXT, *PUKE_PPM_DEVICE_EXT;

typedef struct _UKE_PPM_DOMAIN {
    ULONG                 DomainId;
    KSPIN_LOCK            Lock;
    PUCHAR                MmioBase;
    BOOLEAN               MmioValid;
    BOOLEAN               HardwareWriteAllowed;
    UKE_EPSS_DOMAIN_TABLE Hw;

    ULONG                 InitRegEnable;
    ULONG                 InitRegDomainState;
    ULONG                 InitRegDcvsCtrl;
    ULONG                 InitRegPerfLimited;
    ULONG                 InitRegPerfState;
    ULONG                 InitFreqMhz;

    ULONG                 FreqLutRaw[UKE_EPSS_MAX_LUT_ENTRIES];
    ULONG                 VoltLutRaw[UKE_EPSS_MAX_LUT_ENTRIES];

    ULONG                 LastDesiredPerf;
    ULONG                 LastDesiredMin;
    ULONG                 LastDesiredMax;
    ULONG                 LastTargetEpssIdx;
    ULONG                 LastTargetFreqMhz;
    ULONG                 MinTargetFreqMhz;
    ULONG                 MaxTargetFreqMhz;
    ULONG                 MinHwFreqMhz;
    ULONG                 MaxHwFreqMhz;
    ULONG                 LastReadbackPerfReg;
    ULONG                 LastReadbackFreqMhz;
    ULONG                 LastPerfLimitedReg;
    volatile LONG         WriteCount;
    volatile LONG         ReadOnlySkipCount;
} UKE_PPM_DOMAIN, *PUKE_PPM_DOMAIN;

typedef struct _UKE_PPM_CPU {
    ULONG                 CpuIndex;
    ULONG                 DomainId;
    POHANDLE              KernelHandle;
    BOOLEAN               Prepared;
    BOOLEAN               Registered;
    BOOLEAN               Started;
} UKE_PPM_CPU, *PUKE_PPM_CPU;

typedef struct _UKE_PPM_STATE {
    WCHAR                 ServicePathBuf[UKE_PPM_REG_PATH_MAX_CHARS + 1U];
    UNICODE_STRING        ServicePath;
    PEP_KERNEL_INFORMATION KernelInfo;
    BOOLEAN               PepRegistered;
    NTSTATUS              PepRegisterStatus;
    NTSTATUS              AllowPepPerfStatesStatus;
    ULONG                 ReadOnlyProbe;
    ULONG                 BootStage;

    PDEVICE_OBJECT        Fdo;
    PIO_WORKITEM          TelemetryWorkItem;
    volatile LONG         TelemetryQueued;
    volatile LONG         BootTelemetryFlushed;

    UKE_PPM_DOMAIN        Domains[UKE_EPSS_DOMAIN_COUNT];
    UKE_PPM_CPU           Cpus[UKE_EPSS_CPU_COUNT];

    volatile LONG         PreparedCpuMask;
    volatile LONG         RegisteredCpuMask;
    volatile LONG         StartedCpuMask;
    volatile LONG         AbandonedCount;
    volatile LONG         RejectedDeviceCount;
    volatile LONG         QueryCapsCount;
    volatile LONG         QueryPerfCapsCount;
    volatile LONG         QueryDiscreteCount;
    volatile LONG         QueryDomainInfoCount;
    volatile LONG         QueryFeedbackCount;
    volatile LONG         FeedbackReadCount;
    volatile LONG         PerfConstraintsCount;
    volatile LONG         PerfSetCount;
    volatile LONG         PerfSetStateCount;
    volatile LONG         PerfCheckCount;
} UKE_PPM_STATE;

static UKE_PPM_STATE g_UkePpm;

static VOID UkePpmBarrier(VOID)
{
#if defined(_M_ARM64)
    __dsb(_ARM64_BARRIER_SY);
#else
    KeMemoryBarrier();
#endif
}

static ULONG UkePpmReadReg32(_In_ const UKE_PPM_DOMAIN *Dom, _In_ ULONG Offset)
{
    ULONG val = READ_REGISTER_ULONG((volatile ULONG *)(Dom->MmioBase + Offset));
    UkePpmBarrier();
    return val;
}

static VOID UkePpmWriteReg32(_In_ const UKE_PPM_DOMAIN *Dom, _In_ ULONG Offset, _In_ ULONG Value)
{
    UkePpmBarrier();
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dom->MmioBase + Offset), Value);
    UkePpmBarrier();
}

static VOID UkePpmSaveServicePath(_In_opt_ PUNICODE_STRING RegistryPath)
{
    ULONG charCount;
    ULONG i;

    if (RegistryPath == NULL || RegistryPath->Buffer == NULL || RegistryPath->Length == 0) {
        return;
    }

    charCount = (ULONG)RegistryPath->Length / (ULONG)sizeof(WCHAR);
    if (charCount == 0U || charCount > UKE_PPM_REG_PATH_MAX_CHARS) {
        return;
    }

    for (i = 0U; i < charCount; ++i) {
        g_UkePpm.ServicePathBuf[i] = RegistryPath->Buffer[i];
    }
    g_UkePpm.ServicePathBuf[charCount] = L'\0';
    g_UkePpm.ServicePath.Buffer = g_UkePpm.ServicePathBuf;
    g_UkePpm.ServicePath.Length = (USHORT)(charCount * (ULONG)sizeof(WCHAR));
    g_UkePpm.ServicePath.MaximumLength = (USHORT)((charCount + 1U) * (ULONG)sizeof(WCHAR));
}

static NTSTATUS UkePpmOpenParamsKey(_Out_ PHANDLE ParamsKey)
{
    OBJECT_ATTRIBUTES oaSvc;
    OBJECT_ATTRIBUTES oaParams;
    HANDLE svcKey = NULL;
    UNICODE_STRING paramsSubkey;
    NTSTATUS status;

    *ParamsKey = NULL;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        g_UkePpm.ServicePath.Buffer == NULL ||
        g_UkePpm.ServicePath.Length == 0) {
        return STATUS_INVALID_PARAMETER;
    }

    InitializeObjectAttributes(&oaSvc, &g_UkePpm.ServicePath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateKey(&svcKey, KEY_READ | KEY_WRITE, &oaSvc, 0U, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    status = ZwCreateKey(ParamsKey, KEY_READ | KEY_WRITE, &oaParams, 0U, NULL, REG_OPTION_NON_VOLATILE, NULL);
    ZwClose(svcKey);
    return status;
}

static ULONG UkePpmReadParamDword(_In_ PCWSTR Name, _In_ ULONG DefaultValue)
{
    HANDLE paramsKey = NULL;
    UNICODE_STRING uName;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16U];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG resultLen = 0U;
    NTSTATUS status;

    status = UkePpmOpenParamsKey(&paramsKey);
    if (!NT_SUCCESS(status)) {
        return DefaultValue;
    }

    RtlInitUnicodeString(&uName, Name);
    status = ZwQueryValueKey(
        paramsKey,
        &uName,
        KeyValuePartialInformation,
        info,
        (ULONG)sizeof(buf),
        &resultLen);
    ZwClose(paramsKey);

    if (NT_SUCCESS(status) && info->Type == REG_DWORD && info->DataLength == sizeof(ULONG)) {
        ULONG val = *(const ULONG *)info->Data;
        return val;
    }
    return DefaultValue;
}

static VOID UkePpmWriteParamDword(_In_ HANDLE ParamsKey, _In_ PCWSTR Name, _In_ ULONG Value)
{
    UNICODE_STRING uName;
    RtlInitUnicodeString(&uName, Name);
    (void)ZwSetValueKey(ParamsKey, &uName, 0U, REG_DWORD, &Value, (ULONG)sizeof(Value));
}

static VOID UkePpmWriteParamBinary(
    _In_ HANDLE ParamsKey,
    _In_ PCWSTR Name,
    _In_reads_bytes_(Length) const VOID *Data,
    _In_ ULONG Length)
{
    UNICODE_STRING uName;
    RtlInitUnicodeString(&uName, Name);
    (void)ZwSetValueKey(ParamsKey, &uName, 0U, REG_BINARY, (PVOID)Data, Length);
}

static NTSTATUS UkePpmEnsureAllowPepPerfStates(VOID)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING keyPath;
    UNICODE_STRING valName;
    HANDLE keyHandle = NULL;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16U];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG resultLen = 0U;
    ULONG enableVal = 1U;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return STATUS_INVALID_LEVEL;
    }

    RtlInitUnicodeString(&keyPath, L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control\\Processor");
    InitializeObjectAttributes(&oa, &keyPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateKey(&keyHandle, KEY_READ | KEY_WRITE, &oa, 0U, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlInitUnicodeString(&valName, L"AllowPepPerfStates");
    status = ZwQueryValueKey(
        keyHandle,
        &valName,
        KeyValuePartialInformation,
        info,
        (ULONG)sizeof(buf),
        &resultLen);

    if (!NT_SUCCESS(status) || info->Type != REG_DWORD || info->DataLength != sizeof(ULONG) || (*(const ULONG *)info->Data) == 0U) {
        status = ZwSetValueKey(keyHandle, &valName, 0U, REG_DWORD, &enableVal, (ULONG)sizeof(enableVal));
    } else {
        status = STATUS_SUCCESS;
    }

    ZwClose(keyHandle);
    return status;
}

static VOID UkePpmFlushInitTelemetry(VOID)
{
    HANDLE paramsKey = NULL;
    ULONG d;
    static const PCWSTR kDomPrefix[UKE_EPSS_DOMAIN_COUNT] = { L"D0", L"D1", L"D2" };

    if (!NT_SUCCESS(UkePpmOpenParamsKey(&paramsKey))) {
        return;
    }

    UkePpmWriteParamDword(paramsKey, L"ReadOnlyProbe", g_UkePpm.ReadOnlyProbe);
    UkePpmWriteParamDword(paramsKey, L"BootStage", g_UkePpm.BootStage);
    UkePpmWriteParamDword(paramsKey, L"AllowPepPerfStatesStatus", (ULONG)g_UkePpm.AllowPepPerfStatesStatus);
    UkePpmWriteParamDword(paramsKey, L"PepRegistered", g_UkePpm.PepRegistered ? 1U : 0U);
    UkePpmWriteParamDword(paramsKey, L"PepRegisterStatus", (ULONG)g_UkePpm.PepRegisterStatus);

    for (d = 0U; d < UKE_EPSS_DOMAIN_COUNT; ++d) {
        const UKE_PPM_DOMAIN *dom = &g_UkePpm.Domains[d];
        WCHAR nameBuf[48];
        const WCHAR *p = kDomPrefix[d];

        /* Write key domain probe values using simple deterministic names */
        nameBuf[0] = p[0]; nameBuf[1] = p[1]; nameBuf[2] = L'_';

        RtlCopyMemory(&nameBuf[3], L"MmioValid", sizeof(L"MmioValid"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->MmioValid ? 1U : 0U);

        RtlCopyMemory(&nameBuf[3], L"HwWriteAllowed", sizeof(L"HwWriteAllowed"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->HardwareWriteAllowed ? 1U : 0U);

        RtlCopyMemory(&nameBuf[3], L"LutSource", sizeof(L"LutSource"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->Hw.Source);

        RtlCopyMemory(&nameBuf[3], L"StateCount", sizeof(L"StateCount"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->Hw.StateCount);

        RtlCopyMemory(&nameBuf[3], L"HighestMhz", sizeof(L"HighestMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->Hw.HighestFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"LowestMhz", sizeof(L"LowestMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->Hw.LowestFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"InitEnable", sizeof(L"InitEnable"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitRegEnable);

        RtlCopyMemory(&nameBuf[3], L"InitDomState", sizeof(L"InitDomState"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitRegDomainState);

        RtlCopyMemory(&nameBuf[3], L"InitDcvsCtrl", sizeof(L"InitDcvsCtrl"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitRegDcvsCtrl);

        RtlCopyMemory(&nameBuf[3], L"InitPerfLim", sizeof(L"InitPerfLim"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitRegPerfLimited);

        RtlCopyMemory(&nameBuf[3], L"InitPerfSt", sizeof(L"InitPerfSt"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitRegPerfState);

        RtlCopyMemory(&nameBuf[3], L"InitFreqMhz", sizeof(L"InitFreqMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->InitFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"LutRaw", sizeof(L"LutRaw"));
        UkePpmWriteParamBinary(paramsKey, nameBuf, dom->FreqLutRaw, (ULONG)sizeof(dom->FreqLutRaw));

        RtlCopyMemory(&nameBuf[3], L"VoltLutRaw", sizeof(L"VoltLutRaw"));
        UkePpmWriteParamBinary(paramsKey, nameBuf, dom->VoltLutRaw, (ULONG)sizeof(dom->VoltLutRaw));
    }

    ZwClose(paramsKey);
}

static VOID UkePpmFlushRuntimeTelemetry(VOID)
{
    HANDLE paramsKey = NULL;
    ULONG d;
    static const PCWSTR kDomPrefix[UKE_EPSS_DOMAIN_COUNT] = { L"D0", L"D1", L"D2" };

    if (!NT_SUCCESS(UkePpmOpenParamsKey(&paramsKey))) {
        return;
    }

    UkePpmWriteParamDword(paramsKey, L"PreparedCpuMask", (ULONG)g_UkePpm.PreparedCpuMask);
    UkePpmWriteParamDword(paramsKey, L"RegisteredCpuMask", (ULONG)g_UkePpm.RegisteredCpuMask);
    UkePpmWriteParamDword(paramsKey, L"StartedCpuMask", (ULONG)g_UkePpm.StartedCpuMask);
    UkePpmWriteParamDword(paramsKey, L"RejectedDevCnt", (ULONG)g_UkePpm.RejectedDeviceCount);
    UkePpmWriteParamDword(paramsKey, L"QueryCapsCnt", (ULONG)g_UkePpm.QueryCapsCount);
    UkePpmWriteParamDword(paramsKey, L"QueryPerfCapsCnt", (ULONG)g_UkePpm.QueryPerfCapsCount);
    UkePpmWriteParamDword(paramsKey, L"QueryDiscreteCnt", (ULONG)g_UkePpm.QueryDiscreteCount);
    UkePpmWriteParamDword(paramsKey, L"QueryDomainCnt", (ULONG)g_UkePpm.QueryDomainInfoCount);
    UkePpmWriteParamDword(paramsKey, L"QueryFeedbackCnt", (ULONG)g_UkePpm.QueryFeedbackCount);
    UkePpmWriteParamDword(paramsKey, L"FeedbackReadCnt", (ULONG)g_UkePpm.FeedbackReadCount);
    UkePpmWriteParamDword(paramsKey, L"PerfConstrCnt", (ULONG)g_UkePpm.PerfConstraintsCount);
    UkePpmWriteParamDword(paramsKey, L"PerfSetCnt", (ULONG)g_UkePpm.PerfSetCount);
    UkePpmWriteParamDword(paramsKey, L"PerfSetStateCnt", (ULONG)g_UkePpm.PerfSetStateCount);
    UkePpmWriteParamDword(paramsKey, L"PerfCheckCnt", (ULONG)g_UkePpm.PerfCheckCount);

    for (d = 0U; d < UKE_EPSS_DOMAIN_COUNT; ++d) {
        UKE_PPM_DOMAIN *dom = &g_UkePpm.Domains[d];
        WCHAR nameBuf[48];
        const WCHAR *p = kDomPrefix[d];
        ULONG curPerfReg = 0U;
        ULONG curFreqMhz = 0U;
        ULONG curDomState = 0U;

        if (dom->MmioValid && dom->MmioBase != NULL) {
            curPerfReg = UkePpmReadReg32(dom, UKE_EPSS_REG_PERF_STATE);
            curDomState = UkePpmReadReg32(dom, UKE_EPSS_REG_DOMAIN_STATE);
            curFreqMhz = UkeEpssFreqForRawPerfReg(&dom->Hw, curPerfReg);
        }

        nameBuf[0] = p[0]; nameBuf[1] = p[1]; nameBuf[2] = L'_';

        RtlCopyMemory(&nameBuf[3], L"WriteCount", sizeof(L"WriteCount"));
        UkePpmWriteParamDword(paramsKey, nameBuf, (ULONG)dom->WriteCount);

        RtlCopyMemory(&nameBuf[3], L"RoSkipCount", sizeof(L"RoSkipCount"));
        UkePpmWriteParamDword(paramsKey, nameBuf, (ULONG)dom->ReadOnlySkipCount);

        RtlCopyMemory(&nameBuf[3], L"LastDesPerf", sizeof(L"LastDesPerf"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->LastDesiredPerf);

        RtlCopyMemory(&nameBuf[3], L"LastTgtIdx", sizeof(L"LastTgtIdx"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->LastTargetEpssIdx);

        RtlCopyMemory(&nameBuf[3], L"LastTgtMhz", sizeof(L"LastTgtMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->LastTargetFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"MinTgtMhz", sizeof(L"MinTgtMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->MinTargetFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"MaxTgtMhz", sizeof(L"MaxTgtMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->MaxTargetFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"MinHwMhz", sizeof(L"MinHwMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->MinHwFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"MaxHwMhz", sizeof(L"MaxHwMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->MaxHwFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"CurPerfReg", sizeof(L"CurPerfReg"));
        UkePpmWriteParamDword(paramsKey, nameBuf, curPerfReg);

        RtlCopyMemory(&nameBuf[3], L"CurDomState", sizeof(L"CurDomState"));
        UkePpmWriteParamDword(paramsKey, nameBuf, curDomState);

        RtlCopyMemory(&nameBuf[3], L"CurFreqMhz", sizeof(L"CurFreqMhz"));
        UkePpmWriteParamDword(paramsKey, nameBuf, curFreqMhz);

        RtlCopyMemory(&nameBuf[3], L"LastPerfLim", sizeof(L"LastPerfLim"));
        UkePpmWriteParamDword(paramsKey, nameBuf, dom->LastPerfLimitedReg);
    }

    ZwClose(paramsKey);
}

static IO_WORKITEM_ROUTINE UkePpmTelemetryWorkItemRoutine;
static VOID UkePpmTelemetryWorkItemRoutine(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Context);

    UkePpmFlushRuntimeTelemetry();
    InterlockedExchange(&g_UkePpm.TelemetryQueued, 0L);
}

static VOID UkePpmScheduleTelemetryFlush(VOID)
{
    PIO_WORKITEM wi = g_UkePpm.TelemetryWorkItem;
    if (wi == NULL) {
        return;
    }
    if (InterlockedCompareExchange(&g_UkePpm.TelemetryQueued, 1L, 0L) == 0L) {
        IoQueueWorkItem(wi, UkePpmTelemetryWorkItemRoutine, DelayedWorkQueue, NULL);
    }
}

static PUKE_PPM_CPU UkePpmCpuFromHandle(_In_opt_ PEPHANDLE Handle)
{
    ULONG_PTR p = (ULONG_PTR)Handle;
    ULONG_PTR base = (ULONG_PTR)&g_UkePpm.Cpus[0];
    ULONG_PTR end = (ULONG_PTR)&g_UkePpm.Cpus[UKE_EPSS_CPU_COUNT];
    ULONG idx;

    if (Handle == NULL || p < base || p >= end) {
        return NULL;
    }
    if (((p - base) % sizeof(UKE_PPM_CPU)) != 0U) {
        return NULL;
    }
    idx = (ULONG)((p - base) / sizeof(UKE_PPM_CPU));
    if (idx >= UKE_EPSS_CPU_COUNT) {
        return NULL;
    }
    return &g_UkePpm.Cpus[idx];
}

static VOID UkePpmInitDomains(VOID)
{
    ULONG d;
    for (d = 0U; d < UKE_EPSS_DOMAIN_COUNT; ++d) {
        UKE_PPM_DOMAIN *dom = &g_UkePpm.Domains[d];
        PHYSICAL_ADDRESS physAddr;
        ULONG i;

        dom->DomainId = d;
        KeInitializeSpinLock(&dom->Lock);
        dom->MmioValid = FALSE;
        dom->HardwareWriteAllowed = FALSE;

        physAddr.QuadPart = (LONGLONG)UkeEpssPhysBaseForDomain(d);
        dom->MmioBase = (PUCHAR)MmMapIoSpace(physAddr, UKE_EPSS_MMIO_SIZE, MmNonCached);
        if (dom->MmioBase != NULL) {
            dom->MmioValid = TRUE;
            dom->InitRegEnable = UkePpmReadReg32(dom, UKE_EPSS_REG_ENABLE);
            dom->InitRegDomainState = UkePpmReadReg32(dom, UKE_EPSS_REG_DOMAIN_STATE);
            dom->InitRegDcvsCtrl = UkePpmReadReg32(dom, UKE_EPSS_REG_DCVS_CTRL);
            dom->InitRegPerfLimited = UkePpmReadReg32(dom, UKE_EPSS_REG_INTR_CLR);
            dom->InitRegPerfState = UkePpmReadReg32(dom, UKE_EPSS_REG_PERF_STATE);

            for (i = 0U; i < UKE_EPSS_MAX_LUT_ENTRIES; ++i) {
                dom->FreqLutRaw[i] = UkePpmReadReg32(dom, UKE_EPSS_REG_FREQ_LUT + i * UKE_EPSS_LUT_ROW_SIZE);
                dom->VoltLutRaw[i] = UkePpmReadReg32(dom, UKE_EPSS_REG_VOLT_LUT + i * UKE_EPSS_LUT_ROW_SIZE);
            }

            UkeEpssInitDomainFromRawLut((uke_u32)d, (const uke_u32 *)dom->FreqLutRaw, UKE_EPSS_MAX_LUT_ENTRIES, &dom->Hw);
            dom->InitFreqMhz = UkeEpssFreqForRawPerfReg(&dom->Hw, (uke_u32)dom->InitRegPerfState);
            dom->MinTargetFreqMhz = MAXULONG;
            dom->MaxTargetFreqMhz = 0U;
            dom->MinHwFreqMhz = dom->InitFreqMhz;
            dom->MaxHwFreqMhz = dom->InitFreqMhz;
            dom->LastReadbackPerfReg = dom->InitRegPerfState;
            dom->LastReadbackFreqMhz = dom->InitFreqMhz;
            dom->LastPerfLimitedReg = dom->InitRegPerfLimited;
        } else {
            UkeEpssInitDomainFromRawLut(d, NULL, 0U, &dom->Hw);
            dom->MinTargetFreqMhz = MAXULONG;
            dom->MaxTargetFreqMhz = 0U;
            dom->MinHwFreqMhz = MAXULONG;
            dom->MaxHwFreqMhz = 0U;
        }

        if (g_UkePpm.ReadOnlyProbe == 0U &&
            dom->MmioValid &&
            dom->Hw.Source == UKE_EPSS_LUT_SOURCE_HW) {
            dom->HardwareWriteAllowed = TRUE;
        }
    }

    for (d = 0U; d < UKE_EPSS_CPU_COUNT; ++d) {
        g_UkePpm.Cpus[d].CpuIndex = d;
        g_UkePpm.Cpus[d].DomainId = UkeEpssDomainForCpu(d);
        g_UkePpm.Cpus[d].KernelHandle = NULL;
        g_UkePpm.Cpus[d].Prepared = FALSE;
        g_UkePpm.Cpus[d].Registered = FALSE;
        g_UkePpm.Cpus[d].Started = FALSE;
    }
}

static VOID UkePpmUnmapDomains(VOID)
{
    ULONG d;
    for (d = 0U; d < UKE_EPSS_DOMAIN_COUNT; ++d) {
        if (g_UkePpm.Domains[d].MmioBase != NULL) {
            MmUnmapIoSpace(g_UkePpm.Domains[d].MmioBase, UKE_EPSS_MMIO_SIZE);
            g_UkePpm.Domains[d].MmioBase = NULL;
            g_UkePpm.Domains[d].MmioValid = FALSE;
            g_UkePpm.Domains[d].HardwareWriteAllowed = FALSE;
        }
    }
}

static BOOLEAN UkePpmMatchDeviceId(_In_opt_ PCUNICODE_STRING DeviceId, _Out_ PULONG OutCpuIdx)
{
    uke_u32 cpuIdx = UKE_U32_MAX;
    if (DeviceId == NULL || DeviceId->Buffer == NULL || DeviceId->Length < sizeof(WCHAR)) {
        *OutCpuIdx = MAXULONG;
        return FALSE;
    }
    if (UkeEpssParseDeviceIdCpuIndex(
            (const uke_u16 *)DeviceId->Buffer,
            (uke_size)(DeviceId->Length / sizeof(WCHAR)),
            &cpuIdx) &&
        cpuIdx < UKE_EPSS_CPU_COUNT) {
        *OutCpuIdx = (ULONG)cpuIdx;
        return TRUE;
    }
    *OutCpuIdx = MAXULONG;
    return FALSE;
}

static VOID UkePpmApplyTargetIndex(
    _Inout_ UKE_PPM_DOMAIN *Dom,
    _In_ ULONG EpssIdx,
    _In_ ULONG TargetFreqMhz,
    _In_ ULONG MinVal,
    _In_ ULONG MaxVal,
    _In_ ULONG DesVal)
{
    KIRQL oldIrql = PASSIVE_LEVEL;
    BOOLEAN lockAcquired = FALSE;

    if (KeGetCurrentIrql() <= DISPATCH_LEVEL) {
        KeAcquireSpinLock(&Dom->Lock, &oldIrql);
        lockAcquired = TRUE;
    }

    Dom->LastDesiredMin = MinVal;
    Dom->LastDesiredMax = MaxVal;
    Dom->LastDesiredPerf = DesVal;
    Dom->LastTargetEpssIdx = EpssIdx;
    Dom->LastTargetFreqMhz = TargetFreqMhz;
    if (TargetFreqMhz > 0U) {
        if (TargetFreqMhz < Dom->MinTargetFreqMhz) {
            Dom->MinTargetFreqMhz = TargetFreqMhz;
        }
        if (TargetFreqMhz > Dom->MaxTargetFreqMhz) {
            Dom->MaxTargetFreqMhz = TargetFreqMhz;
        }
    }

    if (Dom->HardwareWriteAllowed &&
        Dom->MmioValid &&
        Dom->MmioBase != NULL &&
        Dom->Hw.Source == UKE_EPSS_LUT_SOURCE_HW &&
        EpssIdx <= Dom->Hw.MaxValidLutIndex) {
        UkePpmWriteReg32(Dom, UKE_EPSS_REG_PERF_STATE, EpssIdx & 0x3FU);
        Dom->LastReadbackPerfReg = UkePpmReadReg32(Dom, UKE_EPSS_REG_PERF_STATE);
        Dom->LastReadbackFreqMhz = UkeEpssFreqForRawPerfReg(&Dom->Hw, Dom->LastReadbackPerfReg);
        if (Dom->LastReadbackFreqMhz > 0U) {
            if (Dom->LastReadbackFreqMhz < Dom->MinHwFreqMhz) {
                Dom->MinHwFreqMhz = Dom->LastReadbackFreqMhz;
            }
            if (Dom->LastReadbackFreqMhz > Dom->MaxHwFreqMhz) {
                Dom->MaxHwFreqMhz = Dom->LastReadbackFreqMhz;
            }
        }
        InterlockedIncrement(&Dom->WriteCount);
    } else {
        InterlockedIncrement(&Dom->ReadOnlySkipCount);
    }

    if (lockAcquired) {
        KeReleaseSpinLock(&Dom->Lock, oldIrql);
    }
}

static PEPCALLBACKNOTIFYDPM UkePepAcceptDeviceNotification;
static BOOLEAN UkePepAcceptDeviceNotification(
    _In_ ULONG Notification,
    _In_ PVOID Data)
{
    if (Data == NULL) {
        return FALSE;
    }

    switch (Notification) {
    case PEP_DPM_PREPARE_DEVICE: {
        PPEP_PREPARE_DEVICE req = (PPEP_PREPARE_DEVICE)Data;
        ULONG cpuIdx = MAXULONG;
        if (UkePpmMatchDeviceId(req->DeviceId, &cpuIdx)) {
            g_UkePpm.Cpus[cpuIdx].Prepared = TRUE;
            InterlockedOr(&g_UkePpm.PreparedCpuMask, (LONG)(1U << cpuIdx));
            req->DeviceAccepted = TRUE;
        } else {
            InterlockedIncrement(&g_UkePpm.RejectedDeviceCount);
            req->DeviceAccepted = FALSE;
        }
        return TRUE;
    }

    case PEP_DPM_ABANDON_DEVICE: {
        PPEP_ABANDON_DEVICE req = (PPEP_ABANDON_DEVICE)Data;
        ULONG cpuIdx = MAXULONG;
        if (UkePpmMatchDeviceId(req->DeviceId, &cpuIdx)) {
            InterlockedIncrement(&g_UkePpm.AbandonedCount);
            req->DeviceAccepted = TRUE;
        } else {
            req->DeviceAccepted = FALSE;
        }
        return TRUE;
    }

    case PEP_DPM_REGISTER_DEVICE: {
        PPEP_REGISTER_DEVICE_V2 req = (PPEP_REGISTER_DEVICE_V2)Data;
        ULONG cpuIdx = MAXULONG;
        if (UkePpmMatchDeviceId(req->DeviceId, &cpuIdx)) {
            g_UkePpm.Cpus[cpuIdx].KernelHandle = req->KernelHandle;
            g_UkePpm.Cpus[cpuIdx].Registered = TRUE;
            req->DeviceHandle = (PEPHANDLE)&g_UkePpm.Cpus[cpuIdx];
            req->DeviceAccepted = PepDeviceAccepted;
            InterlockedOr(&g_UkePpm.RegisteredCpuMask, (LONG)(1U << cpuIdx));
        } else {
            InterlockedIncrement(&g_UkePpm.RejectedDeviceCount);
            req->DeviceHandle = NULL;
            req->DeviceAccepted = PepDeviceNotAccepted;
        }
        return TRUE;
    }

    case PEP_DPM_UNREGISTER_DEVICE: {
        PPEP_UNREGISTER_DEVICE req = (PPEP_UNREGISTER_DEVICE)Data;
        PUKE_PPM_CPU cpu = UkePpmCpuFromHandle(req->DeviceHandle);
        if (cpu != NULL) {
            cpu->Registered = FALSE;
            cpu->Started = FALSE;
            cpu->KernelHandle = NULL;
            return TRUE;
        }
        return FALSE;
    }

    case PEP_DPM_DEVICE_STARTED: {
        PPEP_DEVICE_STARTED req = (PPEP_DEVICE_STARTED)Data;
        PUKE_PPM_CPU cpu = UkePpmCpuFromHandle(req->DeviceHandle);
        if (cpu != NULL) {
            LONG bit = (LONG)(1U << cpu->CpuIndex);
            LONG prev = InterlockedOr(&g_UkePpm.StartedCpuMask, bit);
            cpu->Started = TRUE;
            if (((prev | bit) == 0xFFL) &&
                InterlockedCompareExchange(&g_UkePpm.BootTelemetryFlushed, 1L, 0L) == 0L) {
                UkePpmScheduleTelemetryFlush();
            }
            return TRUE;
        }
        return FALSE;
    }

    case PEP_DPM_DEVICE_POWER_STATE:
    case PEP_DPM_SYSTEM_LATENCY_UPDATE:
    case PEP_DPM_REGISTER_DEBUGGER:
    case PEP_DPM_REGISTER_CRASHDUMP_DEVICE:
    case PEP_DPM_DEVICE_IDLE_CONSTRAINTS:
    case PEP_DPM_COMPONENT_IDLE_CONSTRAINTS:
    case PEP_DPM_NOTIFY_COMPONENT_IDLE_STATE:
        return FALSE;

    case PEP_DPM_WORK: {
        PPEP_WORK req = (PPEP_WORK)Data;
        req->NeedWork = FALSE;
        return TRUE;
    }

    default:
        return FALSE;
    }
}

static PEPCALLBACKNOTIFYPPM UkePepAcceptProcessorNotification;
static BOOLEAN UkePepAcceptProcessorNotification(
    _In_ PEPHANDLE Handle,
    _In_ ULONG Notification,
    _Inout_opt_ PVOID Data)
{
    PUKE_PPM_CPU cpu = UkePpmCpuFromHandle(Handle);
    UKE_PPM_DOMAIN *dom;

    if (cpu == NULL || cpu->DomainId >= UKE_EPSS_DOMAIN_COUNT) {
        return FALSE;
    }
    dom = &g_UkePpm.Domains[cpu->DomainId];

    switch (Notification) {
    case PEP_NOTIFY_PPM_QUERY_CAPABILITIES: {
        PPEP_PPM_QUERY_CAPABILITIES caps = (PPEP_PPM_QUERY_CAPABILITIES)Data;
        if (caps == NULL) {
            return FALSE;
        }
        RtlZeroMemory(caps, sizeof(*caps));
        caps->FeedbackCounterCount = 1U;
        caps->IdleStateCount = 0U;
        caps->PerformanceStatesSupported = TRUE;
        caps->ParkingSupported = FALSE;
        caps->DiscretePerformanceStateCount = (UCHAR)dom->Hw.StateCount;
        caps->Reserved = 0U;
        InterlockedIncrement(&g_UkePpm.QueryCapsCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_PLATFORM_STATES: {
        PPEP_PPM_QUERY_PLATFORM_STATES ps = (PPEP_PPM_QUERY_PLATFORM_STATES)Data;
        if (ps == NULL) {
            return FALSE;
        }
        ps->PlatformStateCount = 0U;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_VETO_REASONS: {
        PPEP_PPM_QUERY_VETO_REASONS vr = (PPEP_PPM_QUERY_VETO_REASONS)Data;
        if (vr == NULL) {
            return FALSE;
        }
        vr->VetoReasonCount = 0U;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_LPI_SUPPORTED: {
        PPEP_PPM_LPI_SUPPORTED lpi = (PPEP_PPM_LPI_SUPPORTED)Data;
        if (lpi == NULL) {
            return FALSE;
        }
        lpi->OverrideLpiStates = FALSE;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_FEEDBACK_COUNTERS: {
        PPEP_PPM_QUERY_FEEDBACK_COUNTERS fb = (PPEP_PPM_QUERY_FEEDBACK_COUNTERS)Data;
        if (fb == NULL || fb->Count < 1U) {
            return FALSE;
        }
        RtlZeroMemory(&fb->Counters[0], sizeof(fb->Counters[0]));
        fb->Counters[0].Affinitized = 0U;
        fb->Counters[0].Type = PROCESSOR_FEEDBACK_TYPE_INSTANTANEOUS;
        fb->Counters[0].Counter = PROCESSOR_FEEDBACK_COUNTER_FREQUENCY;
        fb->Counters[0].DiscountIdle = 0U;
        fb->Counters[0].NominalRate = dom->Hw.NominalFreqMhz;
        InterlockedIncrement(&g_UkePpm.QueryFeedbackCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_FEEDBACK_READ: {
        PPEP_PPM_FEEDBACK_READ read = (PPEP_PPM_FEEDBACK_READ)Data;
        ULONG freqMhz;

        if (read == NULL || read->CounterIndex != 0U) {
            return FALSE;
        }
        if (dom->MmioValid && dom->MmioBase != NULL) {
            ULONG raw320 = UkePpmReadReg32(dom, UKE_EPSS_REG_PERF_STATE);
            freqMhz = UkeEpssFreqForRawPerfReg(&dom->Hw, raw320);
            dom->LastReadbackPerfReg = raw320;
            dom->LastReadbackFreqMhz = freqMhz;
            if (freqMhz > 0U) {
                if (freqMhz < dom->MinHwFreqMhz) {
                    dom->MinHwFreqMhz = freqMhz;
                }
                if (freqMhz > dom->MaxHwFreqMhz) {
                    dom->MaxHwFreqMhz = freqMhz;
                }
            }
        } else {
            freqMhz = dom->Hw.NominalFreqMhz;
        }
        read->InstantaneousValue = (ULONG64)freqMhz;
        InterlockedIncrement(&g_UkePpm.FeedbackReadCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_PERF_CAPABILITIES: {
        PPEP_PPM_QUERY_PERF_CAPABILITIES pc = (PPEP_PPM_QUERY_PERF_CAPABILITIES)Data;
        if (pc == NULL) {
            return FALSE;
        }
        pc->HighestPerformance = dom->Hw.HighestFreqMhz;
        pc->NominalPerformance = dom->Hw.NominalFreqMhz;
        pc->LowestNonlinearPerformance = dom->Hw.LowestNonlinearFreqMhz;
        pc->LowestPerformance = dom->Hw.LowestFreqMhz;
        pc->DomainId = dom->DomainId;
        pc->DomainMembers = dom->Hw.MemberCount;
        InterlockedIncrement(&g_UkePpm.QueryPerfCapsCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_DOMAIN_INFO: {
        PPEP_PPM_QUERY_DOMAIN_INFO di = (PPEP_PPM_QUERY_DOMAIN_INFO)Data;
        if (di == NULL) {
            return FALSE;
        }
        di->DomainId = dom->DomainId;
        di->CoordinationType = PROCESSOR_DOMAIN_COORDINATION_SW_ALL;
        di->IdleProcessorsDiscounted = TRUE;
        di->SchedulerDirectedTransitionsSupported = TRUE;
        di->AffinitizePerfSet = FALSE;
        di->WorstCaseTransitionLatency = 1000U;
        di->WorstCaseTransitionOverhead = 50U;
        InterlockedIncrement(&g_UkePpm.QueryDomainInfoCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_DISCRETE_PERF_STATES: {
        PPEP_PPM_QUERY_DISCRETE_PERF_STATES dps = (PPEP_PPM_QUERY_DISCRETE_PERF_STATES)Data;
        ULONG i;

        if (dps == NULL) {
            return FALSE;
        }
        if (dps->Count == 0U || dps->States == NULL) {
            dps->Count = dom->Hw.StateCount;
            return TRUE;
        }
        if (dps->Count < dom->Hw.StateCount) {
            dps->Count = dom->Hw.StateCount;
            return FALSE;
        }
        for (i = 0U; i < dom->Hw.StateCount; ++i) {
            dps->States[i].Performance = dom->Hw.States[i].FreqMhz;
            dps->States[i].Frequency = dom->Hw.States[i].FreqMhz;
            dps->States[i].Reserved[0] = 0U;
            dps->States[i].Reserved[1] = 0U;
            dps->States[i].Reserved[2] = 0U;
            dps->States[i].Reserved[3] = 0U;
        }
        InterlockedIncrement(&g_UkePpm.QueryDiscreteCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_PERF_EPP_SUPPORT: {
        PPEP_PPM_QUERY_PERF_EPP_SUPPORT epp = (PPEP_PPM_QUERY_PERF_EPP_SUPPORT)Data;
        if (epp == NULL) {
            return FALSE;
        }
        epp->EnergyPerformancePreferenceSupported = FALSE;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_AUTONOMOUS_SUPPORT: {
        PPEP_PPM_QUERY_PERF_AUTONOMOUS_SUPPORT aut = (PPEP_PPM_QUERY_PERF_AUTONOMOUS_SUPPORT)Data;
        if (aut == NULL) {
            return FALSE;
        }
        aut->AutonomousCapability = PROCESSOR_AUTONOMOUS_CAPABILITY_UNSUPPORTED;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_PERF_CONSTRAINTS: {
        PPEP_PPM_PERF_CONSTRAINTS pc = (PPEP_PPM_PERF_CONSTRAINTS)Data;
        ULONG limReg = 0U;
        if (pc == NULL) {
            return FALSE;
        }
        if (dom->MmioValid && dom->MmioBase != NULL) {
            limReg = UkePpmReadReg32(dom, UKE_EPSS_REG_INTR_CLR);
            dom->LastPerfLimitedReg = limReg;
        }
        pc->GuaranteedPerformanceLimit = dom->Hw.HighestFreqMhz;
        /* +0x308 REG_INTR_CLR reads 0x0F at normal unthrottled boot; do not misreport thermal limit */
        pc->LimitReasons = 0U;
        InterlockedIncrement(&g_UkePpm.PerfConstraintsCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_PERF_SET: {
        PPEP_PPM_PERF_SET ps = (PPEP_PPM_PERF_SET)Data;
        uke_u32 epssIdx = 0U;
        uke_u32 freqMhz = 0U;

        if (ps == NULL) {
            return FALSE;
        }
        if (!UkeEpssSelectPerformance(
                &dom->Hw,
                (uke_u32)ps->MinimumPerformance,
                (uke_u32)ps->MaximumPerformance,
                (uke_u32)ps->DesiredPerformance,
                &epssIdx,
                &freqMhz)) {
            return FALSE;
        }
        UkePpmApplyTargetIndex(
            dom,
            (ULONG)epssIdx,
            (ULONG)freqMhz,
            ps->MinimumPerformance,
            ps->MaximumPerformance,
            ps->DesiredPerformance);
        InterlockedIncrement(&g_UkePpm.PerfSetCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_PERF_SET_STATE: {
        PPEP_PPM_PERF_SET_STATE pss = (PPEP_PPM_PERF_SET_STATE)Data;
        uke_u32 epssIdx = 0U;
        uke_u32 freqMhz = 0U;

        if (pss == NULL) {
            return FALSE;
        }
        if (!UkeEpssSelectDiscreteState(
                &dom->Hw,
                (uke_u8)pss->MinimumPerformanceState,
                (uke_u8)pss->MaximumPerformanceState,
                (uke_u8)pss->DesiredPerformanceState,
                &epssIdx,
                &freqMhz)) {
            return FALSE;
        }
        UkePpmApplyTargetIndex(
            dom,
            (ULONG)epssIdx,
            (ULONG)freqMhz,
            (ULONG)pss->MinimumPerformanceState,
            (ULONG)pss->MaximumPerformanceState,
            (ULONG)pss->DesiredPerformanceState);
        InterlockedIncrement(&g_UkePpm.PerfSetStateCount);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_PERF_CHECK_COMPLETE: {
        InterlockedIncrement(&g_UkePpm.PerfCheckCount);
        return TRUE;
    }

    default:
        return FALSE;
    }
}

static IO_COMPLETION_ROUTINE UkePpmSyncCompletion;
static NTSTATUS UkePpmSyncCompletion(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PVOID Context)
{
    PKEVENT evt = (PKEVENT)Context;
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);
    if (evt != NULL) {
        KeSetEvent(evt, IO_NO_INCREMENT, FALSE);
    }
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS UkePpmForwardIrpSync(
    _In_ PDEVICE_OBJECT LowerDevice,
    _In_ PIRP Irp)
{
    KEVENT evt;
    NTSTATUS status;

    KeInitializeEvent(&evt, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, UkePpmSyncCompletion, &evt, TRUE, TRUE, TRUE);
    status = IoCallDriver(LowerDevice, Irp);
    if (status == STATUS_PENDING) {
        (void)KeWaitForSingleObject(&evt, Executive, KernelMode, FALSE, NULL);
        status = Irp->IoStatus.Status;
    }
    return status;
}

static DRIVER_DISPATCH UkePpmDispatchCreateClose;
static NTSTATUS UkePpmDispatchCreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static DRIVER_DISPATCH UkePpmDispatchPower;
static NTSTATUS UkePpmDispatchPower(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PUKE_PPM_DEVICE_EXT ext = (PUKE_PPM_DEVICE_EXT)DeviceObject->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(ext->LowerDevice, Irp);
}

static DRIVER_DISPATCH UkePpmDispatchPnp;
static NTSTATUS UkePpmDispatchPnp(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PUKE_PPM_DEVICE_EXT ext = (PUKE_PPM_DEVICE_EXT)DeviceObject->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status;

    switch (sp->MinorFunction) {
    case IRP_MN_START_DEVICE:
        status = UkePpmForwardIrpSync(ext->LowerDevice, Irp);
        Irp->IoStatus.Status = status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        UkePpmFlushRuntimeTelemetry();
        return status;

    case IRP_MN_QUERY_CAPABILITIES:
        status = UkePpmForwardIrpSync(ext->LowerDevice, Irp);
        if (NT_SUCCESS(status) && sp->Parameters.DeviceCapabilities.Capabilities != NULL) {
            PDEVICE_CAPABILITIES caps = sp->Parameters.DeviceCapabilities.Capabilities;
            caps->Removable = FALSE;
            caps->SurpriseRemovalOK = FALSE;
        }
        Irp->IoStatus.Status = status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return status;

    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        status = UkePpmForwardIrpSync(ext->LowerDevice, Irp);
        if (NT_SUCCESS(status)) {
            Irp->IoStatus.Information |= PNP_DEVICE_NOT_DISABLEABLE;
        }
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return status;

    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_QUERY_STOP_DEVICE:
        /* PoFxRegisterPlugin cannot be unregistered on a running kernel */
        Irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_UNSUCCESSFUL;

    case IRP_MN_REMOVE_DEVICE:
        if (g_UkePpm.TelemetryWorkItem != NULL && g_UkePpm.Fdo == DeviceObject) {
            IoFreeWorkItem(g_UkePpm.TelemetryWorkItem);
            g_UkePpm.TelemetryWorkItem = NULL;
            g_UkePpm.Fdo = NULL;
        }
        IoSkipCurrentIrpStackLocation(Irp);
        status = IoCallDriver(ext->LowerDevice, Irp);
        IoDetachDevice(ext->LowerDevice);
        IoDeleteDevice(DeviceObject);
        return status;

    default:
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(ext->LowerDevice, Irp);
    }
}

static DRIVER_ADD_DEVICE UkePpmAddDevice;
static NTSTATUS UkePpmAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    PDEVICE_OBJECT fdo = NULL;
    PUKE_PPM_DEVICE_EXT ext;
    NTSTATUS status;

    status = IoCreateDevice(
        DriverObject,
        (ULONG)sizeof(UKE_PPM_DEVICE_EXT),
        NULL,
        FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &fdo);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ext = (PUKE_PPM_DEVICE_EXT)fdo->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->Self = fdo;
    ext->LowerDevice = IoAttachDeviceToDeviceStack(fdo, PhysicalDeviceObject);
    if (ext->LowerDevice == NULL) {
        IoDeleteDevice(fdo);
        return STATUS_NO_SUCH_DEVICE;
    }

    if (g_UkePpm.Fdo == NULL) {
        g_UkePpm.Fdo = fdo;
        g_UkePpm.TelemetryWorkItem = IoAllocateWorkItem(fdo);
    }

    fdo->Flags |= DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath)
{
    PEP_INFORMATION pepInfo;
    NTSTATUS status;

    RtlZeroMemory(&g_UkePpm, sizeof(g_UkePpm));
    UkePpmSaveServicePath(RegistryPath);

    g_UkePpm.ReadOnlyProbe = UkePpmReadParamDword(L"ReadOnlyProbe", 1U);
    g_UkePpm.BootStage = 1U;

    g_UkePpm.AllowPepPerfStatesStatus = UkePpmEnsureAllowPepPerfStates();
    UkePpmInitDomains();

    g_UkePpm.BootStage = 2U;
    UkePpmFlushInitTelemetry();

    RtlZeroMemory(&pepInfo, sizeof(pepInfo));
    pepInfo.Version = PEP_INFORMATION_VERSION;
    pepInfo.Size = (USHORT)sizeof(PEP_INFORMATION);
    pepInfo.AcceptDeviceNotification = UkePepAcceptDeviceNotification;
    pepInfo.AcceptProcessorNotification = UkePepAcceptProcessorNotification;
    pepInfo.AcceptAcpiNotification = NULL;

    RtlZeroMemory(&g_UkePpm.KernelInfo, sizeof(g_UkePpm.KernelInfo));
    g_UkePpm.KernelInfo.Version = PEP_KERNEL_INFORMATION_VERSION;
    g_UkePpm.KernelInfo.Size = (USHORT)sizeof(PEP_KERNEL_INFORMATION);

    status = PoFxRegisterPlugin(&pepInfo, &g_UkePpm.KernelInfo);
    g_UkePpm.PepRegisterStatus = status;
    g_UkePpm.PepRegistered = NT_SUCCESS(status);
    g_UkePpm.BootStage = NT_SUCCESS(status) ? 3U : 0xE0000001U;
    UkePpmFlushInitTelemetry();

    if (!NT_SUCCESS(status)) {
        UkePpmUnmapDomains();
        return status;
    }

    /* No PoFxUnregisterPlugin exists; prevent unsafe driver unload once PEP is live */
    DriverObject->DriverUnload = NULL;
    DriverObject->DriverExtension->AddDevice = UkePpmAddDevice;
    DriverObject->MajorFunction[IRP_MJ_CREATE] = UkePpmDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = UkePpmDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_PNP] = UkePpmDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = UkePpmDispatchPower;

    return STATUS_SUCCESS;
}
