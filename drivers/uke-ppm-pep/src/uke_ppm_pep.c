// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4068 4201 4214 4324)
#include <initguid.h>
#include <ntddk.h>
#include <pepfx.h>
#pragma warning(pop)

#include "uke_ppm_idle.h"
#include "../../uke-soc-arb/src/uke_soc_arb_sleep_if.h"
#include "../../common/include/uke/soc_arb_if.h"

#ifndef PNP_DEVICE_NOT_DISABLEABLE
#define PNP_DEVICE_NOT_DISABLEABLE 0x00000020U
#endif

#define UKE_PPM_POOL_TAG            'ppKU'
#define UKE_PPM_REG_PATH_MAX_CHARS  220U

typedef struct _UKE_PPM_DEVICE_EXT {
    PDEVICE_OBJECT Self;
    PDEVICE_OBJECT LowerDevice;
    PVOID DisplayRegistration;
    PVOID SourceRegistration;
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
    volatile LONG         WfiArmed;
    BOOLEAN               Prepared;
    BOOLEAN               Registered;
    BOOLEAN               Started;
} UKE_PPM_CPU, *PUKE_PPM_CPU;

typedef struct _UKE_PPM_TRACKED_DEVICE {
    PCWSTR AcpiPath;
    PCWSTR DeviceId;
    volatile LONG State;
    volatile LONG PowerState;
} UKE_PPM_TRACKED_DEVICE;

enum { UkePpmSpmi, UkePpmButtons, UkePpmRtc, UkePpmGpio, UkePpmArb };
static UKE_PPM_TRACKED_DEVICE g_TrackedDevices[] = {
    { L"\\_SB.SPMI", L"ACPI\\UKEM0001", 0, 0 },
    { NULL, L"UKE\\SPMI_BUTTONS", 0, 0 },
    { NULL, L"UKE\\SPMI_RTC", 0, 0 },
    { L"\\_SB.GIO0", L"ACPI\\UKEG0001", 0, 0 },
    { NULL, L"ROOT\\UKE_SOC_ARB", 0, 0 }
};

typedef struct _UKE_PPM_STATE {
    WCHAR                 ServicePathBuf[UKE_PPM_REG_PATH_MAX_CHARS + 1U];
    UNICODE_STRING        ServicePath;
    PEP_KERNEL_INFORMATION KernelInfo;
    BOOLEAN               PepRegistered;
    NTSTATUS              PepRegisterStatus;
    NTSTATUS              AllowPepPerfStatesStatus;
    ULONG                 ReadOnlyProbe;
    ULONG                 BootStage;

    WORK_QUEUE_ITEM       TelemetryWorkItem;
    KDPC                  TelemetryDpc;
    volatile LONG         PlatformQueries;
    volatile LONG         PlatformTests;
    volatile LONG         PlatformVetoes;
    volatile LONG         PlatformRejected;
    volatile LONG         PlatformPrepares;
    ULONG                 EnableWfiIdle;
    ULONG                 RequireRtcD3;
    ULONG                 EnableRpmhSleepSet;
    volatile LONG         CoordinatedIdle;
    volatile LONG64       PlatformStartTicks;
    KSPIN_LOCK            BlockingLock;
    UKE_PPM_BLOCKING      Blocking;
    volatile LONG         PlatformEntries;
    volatile LONG         PlatformExits;
    volatile LONG64       PlatformResidency100ns;
    volatile LONG         CsActive;
    volatile LONG         CsEntries;
    volatile LONG         CsExits;
    volatile LONG         SystemEntries;
    volatile LONG         SystemResumes;
    volatile LONG         RpmhStatus;
    BOOLEAN               RpmhArmed;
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
    volatile LONG         BudgetFlags;
    volatile LONG         BudgetEntries;
    volatile LONG         BudgetExits;
    volatile LONG         ConstraintPending;
    volatile LONG         ConstraintSent;
    volatile LONG         ConstraintFailed;
    volatile LONG         ConstraintStatus;
    volatile LONG         BudgetQueries;
    volatile LONG         BudgetWrites;
    volatile LONG         BudgetReadbackMask;
} UKE_PPM_STATE;

static UKE_PPM_STATE g_UkePpm;

static ULONG UkePpmDeviceVetoes(VOID)
{
    return UkePpmDeviceVetoMask(
        g_UkePpm.RequireRtcD3 != 0U,
        (ULONG)InterlockedCompareExchange(&g_TrackedDevices[UkePpmRtc].State, 0, 0),
        1U << UkePpmRtc);
}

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

static NTSTATUS UkePpmOpenDiagKey(_Out_ PHANDLE DiagKey)
{
    HANDLE paramsKey = NULL;
    OBJECT_ATTRIBUTES oaDiag;
    UNICODE_STRING diagSubkey;
    NTSTATUS status;

    *DiagKey = NULL;
    status = UkePpmOpenParamsKey(&paramsKey);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    RtlInitUnicodeString(&diagSubkey, L"Diag");
    InitializeObjectAttributes(&oaDiag, &diagSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, paramsKey, NULL);
    status = ZwCreateKey(DiagKey, KEY_READ | KEY_WRITE, &oaDiag, 0U, NULL, REG_OPTION_VOLATILE, NULL);
    ZwClose(paramsKey);
    return status;
}

static VOID UkePpmFlushInitTelemetry(VOID)
{
    HANDLE paramsKey = NULL;
    ULONG d;
    static const PCWSTR kDomPrefix[UKE_EPSS_DOMAIN_COUNT] = { L"D0", L"D1", L"D2" };

    if (!NT_SUCCESS(UkePpmOpenDiagKey(&paramsKey))) {
        return;
    }

    UkePpmWriteParamDword(paramsKey, L"PsciCpuIdleAvailable", 0U);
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

    if (!NT_SUCCESS(UkePpmOpenDiagKey(&paramsKey))) {
        return;
    }

    static const PCWSTR powerNames[] = {
        L"SpmiDState", L"ButtonsDState", L"RtcDState", L"GpioDState", L"SocArbDState"
    };
    UNICODE_STRING residencyName = RTL_CONSTANT_STRING(L"PlatformStateResidencyUs");
    ULONGLONG residencyUs =
        (ULONGLONG)InterlockedCompareExchange64(&g_UkePpm.PlatformResidency100ns, 0, 0) / 10U;
    ULONG trackedMask = 0U;

    for (d = 0; d < ARRAYSIZE(g_TrackedDevices); ++d) {
        UkePpmWriteParamDword(paramsKey, powerNames[d], (ULONG)g_TrackedDevices[d].PowerState);
        if (g_TrackedDevices[d].State != UkePpmDeviceEmpty) {
            trackedMask |= 1U << d;
        }
    }
    (void)ZwSetValueKey(paramsKey, &residencyName, 0, REG_QWORD, &residencyUs, sizeof(residencyUs));
    UkePpmWriteParamDword(paramsKey, L"TrackedDeviceMask", trackedMask);
    UkePpmWriteParamDword(paramsKey, L"ActiveDeviceVetoMask", UkePpmDeviceVetoes());
    UkePpmWriteParamDword(paramsKey, L"PlatformQueries", (ULONG)g_UkePpm.PlatformQueries);
    UkePpmWriteParamDword(paramsKey, L"PlatformTests", (ULONG)g_UkePpm.PlatformTests);
    UkePpmWriteParamDword(paramsKey, L"PlatformVetoes", (ULONG)g_UkePpm.PlatformVetoes);
    UkePpmWriteParamDword(paramsKey, L"PlatformRejected", (ULONG)g_UkePpm.PlatformRejected);
    UkePpmWriteParamDword(paramsKey, L"PlatformPrepares", (ULONG)g_UkePpm.PlatformPrepares);
    /* Legacy keys count coordinated WFI only. No hardware residency is inferred. */
    UkePpmWriteParamDword(paramsKey, L"DripsEntryCount", (ULONG)g_UkePpm.PlatformEntries);
    UkePpmWriteParamDword(paramsKey, L"DripsExitCount", (ULONG)g_UkePpm.PlatformExits);
    UkePpmWriteParamDword(paramsKey, L"CsEnterCount", (ULONG)g_UkePpm.CsEntries);
    UkePpmWriteParamDword(paramsKey, L"CsExitCount", (ULONG)g_UkePpm.CsExits);
    UkePpmWriteParamDword(paramsKey, L"SystemEnterCount", (ULONG)g_UkePpm.SystemEntries);
    UkePpmWriteParamDword(paramsKey, L"SystemResumeCount", (ULONG)g_UkePpm.SystemResumes);
    UkePpmWriteParamDword(paramsKey, L"RpmhSleepSetStatus", (ULONG)g_UkePpm.RpmhStatus);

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
    UkePpmWriteParamDword(paramsKey, L"BudgetFlags", (ULONG)g_UkePpm.BudgetFlags);
    UkePpmWriteParamDword(paramsKey, L"BudgetEntries", (ULONG)g_UkePpm.BudgetEntries);
    UkePpmWriteParamDword(paramsKey, L"BudgetExits", (ULONG)g_UkePpm.BudgetExits);
    UkePpmWriteParamDword(paramsKey, L"ConstraintSent", (ULONG)g_UkePpm.ConstraintSent);
    UkePpmWriteParamDword(paramsKey, L"ConstraintFailed", (ULONG)g_UkePpm.ConstraintFailed);
    UkePpmWriteParamDword(paramsKey, L"ConstraintStatus", (ULONG)g_UkePpm.ConstraintStatus);
    UkePpmWriteParamDword(paramsKey, L"BudgetQueries", (ULONG)g_UkePpm.BudgetQueries);
    UkePpmWriteParamDword(paramsKey, L"BudgetReadbackMask", (ULONG)g_UkePpm.BudgetReadbackMask);
    UkePpmWriteParamDword(paramsKey, L"BudgetWrites", (ULONG)g_UkePpm.BudgetWrites);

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

static WORKER_THREAD_ROUTINE UkePpmTelemetryWorkItemRoutine;
/* PASSIVE_LEVEL only. The plugin and its work item have boot lifetime. */
static NTSTATUS UkePpmSetRpmhSleepSet(BOOLEAN Arm)
{
    UNICODE_STRING interfaceGuidName;
    PWSTR paths = NULL;
    IO_STATUS_BLOCK iosb;
    HANDLE target = NULL;
    OBJECT_ATTRIBUTES attrs;
    NTSTATUS status;

    status = IoGetDeviceInterfaces(&GUID_DEVINTERFACE_UKE_SOC_ARB, NULL, 0U, &paths);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    if (*paths == L'\0') {
        ExFreePool(paths);
        return STATUS_NO_SUCH_DEVICE;
    }
    RtlInitUnicodeString(&interfaceGuidName, paths);
    if (paths[interfaceGuidName.Length / sizeof(WCHAR) + 1U] != L'\0') {
        ExFreePool(paths);
        return STATUS_OBJECT_NAME_COLLISION;
    }
    InitializeObjectAttributes(&attrs, &interfaceGuidName, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&target, FILE_READ_DATA | SYNCHRONIZE, &attrs, &iosb,
                          NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0U);
    if (NT_SUCCESS(status)) {
        ULONG arm = Arm ? 1U : 0U;
        status = ZwDeviceIoControlFile(target, NULL, NULL, NULL, &iosb,
                                      IOCTL_UKE_ARB_SET_SLEEP_EPOCH, &arm, sizeof(arm), NULL, 0U);
        ZwClose(target);
    }
    ExFreePool(paths);
    return status;
}

static VOID UkePpmTelemetryWorkItemRoutine(_In_ PVOID Context)
{
    LONG observed;
    UNREFERENCED_PARAMETER(Context);

    do {
        observed = g_UkePpm.CsActive;
        if (g_UkePpm.EnableRpmhSleepSet != 0U && (observed != 0) != g_UkePpm.RpmhArmed) {
            NTSTATUS status = UkePpmSetRpmhSleepSet(observed != 0);
            g_UkePpm.RpmhStatus = status;
            if (NT_SUCCESS(status)) {
                g_UkePpm.RpmhArmed = observed != 0;
            }
        }
        UkePpmFlushRuntimeTelemetry();
        InterlockedExchange(&g_UkePpm.TelemetryQueued, 0L);
        /* Reacquire if a system transition arrived while the work was in flight. */
    } while (observed != g_UkePpm.CsActive &&
             InterlockedCompareExchange(&g_UkePpm.TelemetryQueued, 1L, 0L) == 0L);
}

static VOID UkePpmScheduleTelemetryFlush(VOID)
{
    if (!g_UkePpm.PepRegistered) {
        return;
    }
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) {
        (void)KeInsertQueueDpc(&g_UkePpm.TelemetryDpc, NULL, NULL);
        return;
    }
    if (InterlockedCompareExchange(&g_UkePpm.TelemetryQueued, 1L, 0L) == 0L) {
        ExQueueWorkItem(&g_UkePpm.TelemetryWorkItem, DelayedWorkQueue);
    }
}

static KDEFERRED_ROUTINE UkePpmTelemetryDpc;
static VOID UkePpmTelemetryDpc(
    KDPC *Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(DeferredContext);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    UkePpmScheduleTelemetryFlush();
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

static VOID UkePpmAtomicUpdateMin(_Inout_ ULONG *Target, _In_ ULONG Val)
{
    LONG cur;
    if (Val == 0U) {
        return;
    }
    for (;;) {
        cur = InterlockedCompareExchange((volatile LONG *)Target, 0L, 0L);
        if ((ULONG)cur <= Val) {
            return;
        }
        if (InterlockedCompareExchange((volatile LONG *)Target, (LONG)Val, cur) == cur) {
            return;
        }
    }
}

static VOID UkePpmAtomicUpdateMax(_Inout_ ULONG *Target, _In_ ULONG Val)
{
    LONG cur;
    if (Val == 0U) {
        return;
    }
    for (;;) {
        cur = InterlockedCompareExchange((volatile LONG *)Target, 0L, 0L);
        if ((ULONG)cur >= Val) {
            return;
        }
        if (InterlockedCompareExchange((volatile LONG *)Target, (LONG)Val, cur) == cur) {
            return;
        }
    }
}

static VOID UkePpmApplyTargetIndex(
    _Inout_ UKE_PPM_DOMAIN *Dom,
    _In_ ULONG EpssIdx,
    _In_ ULONG TargetFreqMhz,
    _In_ ULONG MinVal,
    _In_ ULONG MaxVal,
    _In_ ULONG DesVal)
{
    InterlockedExchange((volatile LONG *)&Dom->LastDesiredMin, (LONG)MinVal);
    InterlockedExchange((volatile LONG *)&Dom->LastDesiredMax, (LONG)MaxVal);
    InterlockedExchange((volatile LONG *)&Dom->LastDesiredPerf, (LONG)DesVal);
    InterlockedExchange((volatile LONG *)&Dom->LastTargetEpssIdx, (LONG)EpssIdx);
    InterlockedExchange((volatile LONG *)&Dom->LastTargetFreqMhz, (LONG)TargetFreqMhz);
    UkePpmAtomicUpdateMin(&Dom->MinTargetFreqMhz, TargetFreqMhz);
    UkePpmAtomicUpdateMax(&Dom->MaxTargetFreqMhz, TargetFreqMhz);

    if (Dom->HardwareWriteAllowed &&
        Dom->MmioValid &&
        Dom->MmioBase != NULL &&
        Dom->Hw.Source == UKE_EPSS_LUT_SOURCE_HW &&
        EpssIdx <= Dom->Hw.MaxValidLutIndex) {
        ULONG readbackReg;
        ULONG readbackFreq;
        UkePpmWriteReg32(Dom, UKE_EPSS_REG_PERF_STATE, EpssIdx & 0x3FU);
        readbackReg = UkePpmReadReg32(Dom, UKE_EPSS_REG_PERF_STATE);
        readbackFreq = UkeEpssFreqForRawPerfReg(&Dom->Hw, readbackReg);
        InterlockedExchange((volatile LONG *)&Dom->LastReadbackPerfReg, (LONG)readbackReg);
        InterlockedExchange((volatile LONG *)&Dom->LastReadbackFreqMhz, (LONG)readbackFreq);
        UkePpmAtomicUpdateMin(&Dom->MinHwFreqMhz, readbackFreq);
        UkePpmAtomicUpdateMax(&Dom->MaxHwFreqMhz, readbackFreq);
        InterlockedIncrement(&Dom->WriteCount);
        if (UkePpmBudgetActive((ULONG)g_UkePpm.BudgetFlags) &&
            readbackFreq != 0U && readbackFreq <= Dom->Hw.LowestNonlinearFreqMhz) {
            InterlockedIncrement(&g_UkePpm.BudgetWrites);
            InterlockedOr(&g_UkePpm.BudgetReadbackMask, (LONG)(1U << Dom->DomainId));
        }
    } else {
        InterlockedIncrement(&Dom->ReadOnlySkipCount);
    }
}

static UKE_PPM_TRACKED_DEVICE *UkePpmDeviceFromId(PCUNICODE_STRING Id)
{
    if (Id == NULL || Id->Buffer == NULL) {
        return NULL;
    }

    for (ULONG i = 0; i < ARRAYSIZE(g_TrackedDevices); ++i) {
        UKE_PPM_TRACKED_DEVICE *dev = &g_TrackedDevices[i];
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, dev->DeviceId);
        if (RtlPrefixUnicodeString(&name, Id, TRUE) &&
            (Id->Length == name.Length || Id->Buffer[name.Length / sizeof(WCHAR)] == L'\\')) {
            return dev;
        }
        if (dev->AcpiPath != NULL) {
            RtlInitUnicodeString(&name, dev->AcpiPath);
            if (RtlEqualUnicodeString(&name, Id, TRUE)) {
                return dev;
            }
        }
    }
    return NULL;
}

static UKE_PPM_TRACKED_DEVICE *UkePpmDeviceFromHandle(PEPHANDLE Handle)
{
    for (ULONG i = 0; i < ARRAYSIZE(g_TrackedDevices); ++i) {
        if (Handle == (PEPHANDLE)&g_TrackedDevices[i] &&
            g_TrackedDevices[i].State != UkePpmDeviceEmpty) {
            return &g_TrackedDevices[i];
        }
    }
    return NULL;
}

/* Let PoFx recalculate performance for every member of each SW_ALL
 * domain. A pending bit means "query the latest policy", never "write a
 * saved OPP". A rapid wake can therefore coalesce with a queued entry. */
static VOID UkePpmRefreshConstraints(LONG mask)
{
    if (mask != 0 && InterlockedOr(&g_UkePpm.ConstraintPending, mask) == 0) {
        g_UkePpm.KernelInfo.RequestWorker(g_UkePpm.KernelInfo.Plugin);
    }
}

static VOID UkePpmSetBudgetFlag(LONG bit, BOOLEAN enabled)
{
    LONG old = enabled ? InterlockedOr(&g_UkePpm.BudgetFlags, bit) :
                         InterlockedAnd(&g_UkePpm.BudgetFlags, ~bit);
    ULONG updated = (ULONG)(enabled ? old | bit : old & ~bit);
    if (UkePpmBudgetActive((ULONG)old) == UkePpmBudgetActive(updated)) {
        return;
    }
    if (UkePpmBudgetActive(updated)) {
        InterlockedExchange(&g_UkePpm.BudgetReadbackMask, 0L);
        InterlockedIncrement(&g_UkePpm.BudgetEntries);
    } else {
        InterlockedIncrement(&g_UkePpm.BudgetExits);
    }
    UkePpmRefreshConstraints(InterlockedCompareExchange(&g_UkePpm.StartedCpuMask, 0, 0));
    if (!UkePpmBudgetActive(updated)) {
        UkePpmScheduleTelemetryFlush();
    }
}

static POWER_SETTING_CALLBACK UkePpmSettingChanged;
static NTSTATUS UkePpmSettingChanged(LPCGUID Setting, PVOID Value, ULONG Length, PVOID Context)
{
    ULONG value;
    UNREFERENCED_PARAMETER(Context);
    if (Value == NULL || Length != sizeof(value)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(&value, Value, sizeof(value));
    if (IsEqualGUID(Setting, &GUID_CONSOLE_DISPLAY_STATE)) {
        UkePpmSetBudgetFlag(UKE_PPM_DISPLAY_OFF, value == PowerMonitorOff);
    } else if (IsEqualGUID(Setting, &GUID_ACDC_POWER_SOURCE)) {
        UkePpmSetBudgetFlag(UKE_PPM_ON_BATTERY, value == PoDc);
    } else {
        return STATUS_NOT_SUPPORTED;
    }
    return STATUS_SUCCESS;
}

static VOID UkePpmUnregisterSettings(PUKE_PPM_DEVICE_EXT ext)
{
    if (ext->DisplayRegistration != NULL) {
        PoUnregisterPowerSettingCallback(ext->DisplayRegistration);
        ext->DisplayRegistration = NULL;
    }
    if (ext->SourceRegistration != NULL) {
        PoUnregisterPowerSettingCallback(ext->SourceRegistration);
        ext->SourceRegistration = NULL;
    }
    UkePpmSetBudgetFlag(UKE_PPM_DISPLAY_OFF | UKE_PPM_ON_BATTERY, FALSE);
}

static NTSTATUS UkePpmRegisterSettings(PUKE_PPM_DEVICE_EXT ext)
{
    NTSTATUS status;
    if (ext->DisplayRegistration != NULL) {
        return STATUS_SUCCESS;
    }
    if (g_UkePpm.KernelInfo.RequestWorker == NULL) {
        return STATUS_NOT_SUPPORTED;
    }
    status = PoRegisterPowerSettingCallback(ext->Self, &GUID_ACDC_POWER_SOURCE,
        UkePpmSettingChanged, ext, &ext->SourceRegistration);
    if (NT_SUCCESS(status)) {
        status = PoRegisterPowerSettingCallback(ext->Self, &GUID_CONSOLE_DISPLAY_STATE,
            UkePpmSettingChanged, ext, &ext->DisplayRegistration);
    }
    if (!NT_SUCCESS(status)) {
        UkePpmUnregisterSettings(ext);
    }
    return status;
}

static VOID UkePpmConstraintWork(PPEP_WORK work)
{
    PPEP_WORK_INFORMATION info = work->WorkInformation;
    work->NeedWork = FALSE;
    for (ULONG i = 0U; i < UKE_EPSS_CPU_COUNT; ++i) {
        LONG bit = (LONG)(1U << i);
        POHANDLE handle;
        if ((InterlockedAnd(&g_UkePpm.ConstraintPending, ~bit) & bit) == 0) {
            continue;
        }
        handle = (POHANDLE)InterlockedCompareExchangePointer(&g_UkePpm.Cpus[i].KernelHandle, NULL, NULL);
        if (handle == NULL || (g_UkePpm.StartedCpuMask & bit) == 0) {
            continue;
        }
        RtlZeroMemory(info, sizeof(*info));
        info->WorkType = PepWorkRequestPowerControl;
        info->PowerControl.DeviceHandle = handle;
        info->PowerControl.PowerControlCode = &GUID_PPM_PERF_CONSTRAINT_CHANGE;
        info->PowerControl.RequestContext = &g_UkePpm.Cpus[i];
        work->NeedWork = TRUE;
        InterlockedIncrement(&g_UkePpm.ConstraintSent);
        break;
    }
    if (InterlockedCompareExchange(&g_UkePpm.ConstraintPending, 0, 0) != 0) {
        g_UkePpm.KernelInfo.RequestWorker(g_UkePpm.KernelInfo.Plugin);
    }
}

static ULONG UkePpmPlatformVeto(_In_ ULONG Platform)
{
    return UkePpmWfiVeto(Platform,
        (ULONG)InterlockedCompareExchange(&g_UkePpm.RegisteredCpuMask, 0, 0),
        UkePpmDeviceVetoes());
}

/* Only DPM changes the veto inputs. Serialize each change with accounting
 * and reset. The high-IRQL idle path reads the inputs without this lock. */
_IRQL_requires_max_(DISPATCH_LEVEL)
static VOID UkePpmUpdateBlockingLocked(_In_ BOOLEAN Reset)
{
    UkePpmUpdateBlocking(&g_UkePpm.Blocking, KeQueryInterruptTime(),
        UkePpmPlatformVeto(UKE_PPM_PLATFORM_WFI), Reset);
}

_IRQL_requires_(PASSIVE_LEVEL)
static VOID UkePpmSetRegistered(_In_ ULONG Index, _In_ BOOLEAN Registered)
{
    LONG bit = (LONG)(1U << Index);
    KIRQL irql;
    KeAcquireSpinLock(&g_UkePpm.BlockingLock, &irql);
    if (Registered) {
        InterlockedOr(&g_UkePpm.RegisteredCpuMask, bit);
    } else {
        InterlockedAnd(&g_UkePpm.RegisteredCpuMask, ~bit);
    }
    UkePpmUpdateBlockingLocked(FALSE);
    KeReleaseSpinLock(&g_UkePpm.BlockingLock, irql);
}

_IRQL_requires_(PASSIVE_LEVEL)
static VOID UkePpmSetDevicePower(_Inout_ UKE_PPM_TRACKED_DEVICE *Device,
    _In_ DEVICE_POWER_STATE Power)
{
    LONG state = Power == PowerDeviceUnspecified ? UkePpmDeviceEmpty :
                 Power == PowerDeviceD3 ? UkePpmDeviceIdle : UkePpmDeviceActive;
    KIRQL irql;
    KeAcquireSpinLock(&g_UkePpm.BlockingLock, &irql);
    InterlockedExchange(&Device->PowerState, (LONG)Power);
    InterlockedExchange(&Device->State, state);
    UkePpmUpdateBlockingLocked(FALSE);
    KeReleaseSpinLock(&g_UkePpm.BlockingLock, irql);
}

_IRQL_requires_max_(APC_LEVEL)
static BOOLEAN UkePpmCopySocString(_Inout_ PUNICODE_STRING Destination, _In_z_ PCWSTR Source)
{
    UNICODE_STRING value;
    RtlInitUnicodeString(&value, Source);
    if (Destination->Buffer == NULL || Destination->MaximumLength < value.Length + sizeof(WCHAR)) {
        return FALSE;
    }
    RtlCopyMemory(Destination->Buffer, value.Buffer, value.Length + sizeof(WCHAR));
    Destination->Length = value.Length;
    return TRUE;
}

_IRQL_requires_max_(APC_LEVEL)
static BOOLEAN UkePpmSocNotification(_In_ ULONG Notification, _Inout_ PVOID Data)
{
    KIRQL irql;
    if (!g_UkePpm.EnableWfiIdle) {
        return FALSE;
    }
    switch (Notification) {
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_COUNT: {
        PPEP_QUERY_SOC_SUBSYSTEM_COUNT req = (PPEP_QUERY_SOC_SUBSYSTEM_COUNT)Data;
        req->Flags = 0U;
        req->SubsystemCount = UkePpmSocSupported(req->PlatformIdleStateIndex, 0U) ? 1U : 0U;
        return req->SubsystemCount != 0U;
    }
    case PEP_DPM_QUERY_SOC_SUBSYSTEM: {
        PPEP_QUERY_SOC_SUBSYSTEM req = (PPEP_QUERY_SOC_SUBSYSTEM)Data;
        if (!UkePpmSocSupported(req->PlatformIdleStateIndex, req->SubsystemIndex) ||
            !UkePpmCopySocString(&req->ParentName, L"SM7675") ||
            !UkePpmCopySocString(&req->SubsystemName, L"Platform WFI veto")) {
            return FALSE;
        }
        req->SubsystemHandle = &g_UkePpm.Blocking;
        req->MetadataCount = 1U;
        req->Flags = 0U;
        return TRUE;
    }
    case PEP_DPM_RESET_SOC_SUBSYSTEM_ACCOUNTING: {
        PPEP_RESET_SOC_SUBSYSTEM_ACCOUNTING req = (PPEP_RESET_SOC_SUBSYSTEM_ACCOUNTING)Data;
        if (req->PlatformIdleStateIndex != UKE_PPM_PLATFORM_WFI) {
            return FALSE;
        }
        req->Flags = 0U;
        KeAcquireSpinLock(&g_UkePpm.BlockingLock, &irql);
        UkePpmUpdateBlockingLocked(TRUE);
        KeReleaseSpinLock(&g_UkePpm.BlockingLock, irql);
        return TRUE;
    }
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_BLOCKING_TIME: {
        PPEP_QUERY_SOC_SUBSYSTEM_BLOCKING_TIME req = (PPEP_QUERY_SOC_SUBSYSTEM_BLOCKING_TIME)Data;
        ULONGLONG elapsed;
        if (req->PlatformIdleStateIndex != UKE_PPM_PLATFORM_WFI ||
            req->SubsystemHandle != &g_UkePpm.Blocking) {
            return FALSE;
        }
        KeAcquireSpinLock(&g_UkePpm.BlockingLock, &irql);
        elapsed = UkePpmBlockingTime(&g_UkePpm.Blocking, KeQueryInterruptTime());
        KeReleaseSpinLock(&g_UkePpm.BlockingLock, irql);
        req->BlockingTime = elapsed;
        req->Flags = 0U;
        return TRUE;
    }
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_METADATA: {
        PPEP_QUERY_SOC_SUBSYSTEM_METADATA req = (PPEP_QUERY_SOC_SUBSYSTEM_METADATA)Data;
        if (req->PlatformIdleStateIndex != UKE_PPM_PLATFORM_WFI ||
            req->SubsystemHandle != &g_UkePpm.Blocking ||
            req->MetadataCount != 1U || req->Metadata[0] == NULL) {
            return FALSE;
        }
        req->Flags = 0U;
        return UkePpmCopySocString(&req->Metadata[0]->Key, L"Tracked constraints") &&
               UkePpmCopySocString(&req->Metadata[0]->Value, g_UkePpm.RequireRtcD3 ?
                   L"CPU registration and RTC D3" : L"CPU registration");
    }
    default:
        return FALSE;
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
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_COUNT:
    case PEP_DPM_QUERY_SOC_SUBSYSTEM:
    case PEP_DPM_RESET_SOC_SUBSYSTEM_ACCOUNTING:
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_BLOCKING_TIME:
    case PEP_DPM_QUERY_SOC_SUBSYSTEM_METADATA:
        return UkePpmSocNotification(Notification, Data);

    case PEP_DPM_PREPARE_DEVICE: {
        PPEP_PREPARE_DEVICE req = (PPEP_PREPARE_DEVICE)Data;
        ULONG cpuIdx = MAXULONG;
        if (UkePpmMatchDeviceId(req->DeviceId, &cpuIdx)) {
            g_UkePpm.Cpus[cpuIdx].Prepared = TRUE;
            InterlockedOr(&g_UkePpm.PreparedCpuMask, (LONG)(1U << cpuIdx));
            req->DeviceAccepted = TRUE;
        } else if (UkePpmDeviceFromId(req->DeviceId) != NULL) {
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
            InterlockedAnd(&g_UkePpm.PreparedCpuMask, (LONG)~(1U << cpuIdx));
            g_UkePpm.Cpus[cpuIdx].Prepared = FALSE;
            req->DeviceAccepted = TRUE;
        } else if (UkePpmDeviceFromId(req->DeviceId) != NULL) {
            req->DeviceAccepted = TRUE;
        } else {
            req->DeviceAccepted = FALSE;
        }
        return TRUE;
    }

    case PEP_DPM_REGISTER_DEVICE: {
        PPEP_REGISTER_DEVICE_V2 req = (PPEP_REGISTER_DEVICE_V2)Data;
        ULONG cpuIdx = MAXULONG;
        UKE_PPM_TRACKED_DEVICE *tracked;
        if (req->KernelHandle != NULL && UkePpmMatchDeviceId(req->DeviceId, &cpuIdx)) {
            InterlockedExchangePointer(&g_UkePpm.Cpus[cpuIdx].KernelHandle, req->KernelHandle);
            g_UkePpm.Cpus[cpuIdx].Registered = TRUE;
            req->DeviceHandle = (PEPHANDLE)&g_UkePpm.Cpus[cpuIdx];
            req->DeviceAccepted = PepDeviceAccepted;
            UkePpmSetRegistered(cpuIdx, TRUE);
        } else if (req->KernelHandle != NULL && (tracked = UkePpmDeviceFromId(req->DeviceId)) != NULL) {
            UkePpmSetDevicePower(tracked, PowerDeviceD0);
            req->DeviceHandle = (PEPHANDLE)tracked;
            req->DeviceAccepted = PepDeviceAccepted;
            UkePpmScheduleTelemetryFlush();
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
        UKE_PPM_TRACKED_DEVICE *dev = UkePpmDeviceFromHandle(req->DeviceHandle);
        if (cpu != NULL) {
            LONG mask = (LONG)~(1U << cpu->CpuIndex);
            InterlockedAnd(&g_UkePpm.StartedCpuMask, mask);
            InterlockedAnd(&g_UkePpm.ConstraintPending, mask);
            UkePpmSetRegistered(cpu->CpuIndex, FALSE);
            cpu->Registered = FALSE;
            cpu->Started = FALSE;
            InterlockedExchangePointer(&cpu->KernelHandle, NULL);
            return TRUE;
        }
        if (dev != NULL) {
            UkePpmSetDevicePower(dev, PowerDeviceUnspecified);
            UkePpmScheduleTelemetryFlush();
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
            if (UkePpmBudgetActive((ULONG)g_UkePpm.BudgetFlags)) {
                UkePpmRefreshConstraints(bit);
            }
            if (((prev | bit) == 0xFFL) &&
                InterlockedCompareExchange(&g_UkePpm.BootTelemetryFlushed, 1L, 0L) == 0L) {
                UkePpmScheduleTelemetryFlush();
            }
            return TRUE;
        }
        return UkePpmDeviceFromHandle(req->DeviceHandle) != NULL;
    }

    case PEP_DPM_DEVICE_POWER_STATE: {
        PPEP_DEVICE_POWER_STATE req = (PPEP_DEVICE_POWER_STATE)Data;
        UKE_PPM_TRACKED_DEVICE *dev = UkePpmDeviceFromHandle(req->DeviceHandle);
        if (dev == NULL && UkePpmCpuFromHandle(req->DeviceHandle) == NULL) {
            return FALSE;
        }
        if (dev != NULL && req->PowerState >= PowerDeviceD0 && req->PowerState <= PowerDeviceD3) {
            UkePpmSetDevicePower(dev, req->PowerState);
        }
        req->Complete = TRUE;
        return TRUE;
    }

    case PEP_DPM_DEVICE_IDLE_CONSTRAINTS: {
        PPEP_DEVICE_PLATFORM_CONSTRAINTS req = (PPEP_DEVICE_PLATFORM_CONSTRAINTS)Data;
        UKE_PPM_TRACKED_DEVICE *dev = UkePpmDeviceFromHandle(req->DeviceHandle);
        if (dev == NULL && UkePpmCpuFromHandle(req->DeviceHandle) == NULL) {
            return FALSE;
        }
        if (req->MinimumDStates == NULL && req->PlatformStateCount != 0U) {
            return FALSE;
        }
        for (ULONG i = 0; i < req->PlatformStateCount; ++i) {
            req->MinimumDStates[i] = (i == UKE_PPM_PLATFORM_WFI &&
                dev == &g_TrackedDevices[UkePpmRtc] && g_UkePpm.RequireRtcD3 != 0U)
                ? PowerDeviceD3 : PowerDeviceUnspecified;
        }
        return TRUE;
    }

    case PEP_DPM_COMPONENT_IDLE_CONSTRAINTS: {
        PPEP_COMPONENT_PLATFORM_CONSTRAINTS req = (PPEP_COMPONENT_PLATFORM_CONSTRAINTS)Data;
        if (UkePpmDeviceFromHandle(req->DeviceHandle) == NULL &&
            UkePpmCpuFromHandle(req->DeviceHandle) == NULL) {
            return FALSE;
        }
        if (req->MinimumFStates == NULL && req->PlatformStateCount != 0U) {
            return FALSE;
        }
        for (ULONG i = 0; i < req->PlatformStateCount; ++i) {
            req->MinimumFStates[i] = PEP_UNSPECIFIED_MINIMUM_STATE;
        }
        return TRUE;
    }

    case PEP_DPM_NOTIFY_COMPONENT_IDLE_STATE: {
        PPEP_NOTIFY_COMPONENT_IDLE_STATE req = (PPEP_NOTIFY_COMPONENT_IDLE_STATE)Data;
        if (UkePpmDeviceFromHandle(req->DeviceHandle) == NULL &&
            UkePpmCpuFromHandle(req->DeviceHandle) == NULL) {
            return FALSE;
        }
        req->Completed = TRUE;
        return TRUE;
    }

    case PEP_DPM_REGISTER_DEBUGGER:
    case PEP_DPM_SYSTEM_LATENCY_UPDATE:
    case PEP_DPM_REGISTER_CRASHDUMP_DEVICE:
        /* No debug transport, dump callback, or latency override is owned here. */
        return FALSE;

    case PEP_DPM_WORK:
        UkePpmConstraintWork((PPEP_WORK)Data);
        return TRUE;

    case PEP_DPM_POWER_CONTROL_COMPLETE: {
        PPEP_POWER_CONTROL_COMPLETE done = (PPEP_POWER_CONTROL_COMPLETE)Data;
        if (done->RequestContext != done->DeviceHandle ||
            UkePpmCpuFromHandle(done->DeviceHandle) == NULL ||
            !IsEqualGUID(done->PowerControlCode, &GUID_PPM_PERF_CONSTRAINT_CHANGE)) {
            return FALSE;
        }
        if (!NT_SUCCESS(done->Status)) {
            InterlockedExchange(&g_UkePpm.ConstraintStatus, done->Status);
            InterlockedIncrement(&g_UkePpm.ConstraintFailed);
        }
        return TRUE;
    }

    default:
        return FALSE;
    }
}

static POHANDLE UkePpmKernelCpu(ULONG Cpu)
{
    return (POHANDLE)InterlockedCompareExchangePointer(&g_UkePpm.Cpus[Cpu].KernelHandle, NULL, NULL);
}

static BOOLEAN UkePpmCopyIdleName(PCWSTR Name, PUSHORT Size, PWSTR Buffer)
{
    UNICODE_STRING name;
    USHORT requiredChars;
    RtlInitUnicodeString(&name, Name);
    /* WDK PEP_PPM_QUERY_STATE_NAME / PEP_PPM_QUERY_VETO_REASON NameSize is in WCHARs including NUL. */
    requiredChars = (USHORT)((name.Length / sizeof(WCHAR)) + 1U);
    if (Buffer != NULL && *Size >= requiredChars) {
        RtlCopyMemory(Buffer, Name, (SIZE_T)requiredChars * sizeof(WCHAR));
    }
    *Size = requiredChars;
    return TRUE;
}

static ULONGLONG UkePpmReadCntvct(VOID)
{
#if defined(_M_ARM64)
    ULONGLONG v;
    __isb(_ARM64_BARRIER_SY);
    v = _ReadStatusReg(ARM64_CNTVCT);
    __isb(_ARM64_BARRIER_SY);
    return v;
#else
    return 0ULL;
#endif
}

_IRQL_requires_max_(HIGH_LEVEL)
static BOOLEAN UkePpmNotifyIdle(_In_opt_ PUKE_PPM_CPU Cpu, _In_ ULONG Notification,
    _Inout_opt_ PVOID Data)
{
    if (Data == NULL) {
        return FALSE;
    }

    switch (Notification) {
    case PEP_NOTIFY_PPM_LPI_SUPPORTED:
        /* Native LPI override requires the separate LPI descriptor callbacks.
           Production firmware leaves _LPI absent and uses the PPM idle ABI. */
        ((PPEP_PPM_LPI_SUPPORTED)Data)->OverrideLpiStates = FALSE;
        return TRUE;

    case PEP_NOTIFY_PPM_QUERY_PLATFORM_STATES:
        ((PPEP_PPM_QUERY_PLATFORM_STATES)Data)->PlatformStateCount = g_UkePpm.EnableWfiIdle != 0U;
        return TRUE;

    case PEP_NOTIFY_PPM_ENTER_SYSTEM_STATE:
    case PEP_NOTIFY_PPM_RESUME_FROM_SYSTEM_STATE: {
        BOOLEAN entering = Notification == PEP_NOTIFY_PPM_ENTER_SYSTEM_STATE;
        SYSTEM_POWER_STATE target = entering ?
            ((PPEP_PPM_ENTER_SYSTEM_STATE)Data)->TargetState :
            ((PPEP_PPM_RESUME_FROM_SYSTEM_STATE)Data)->TargetState;
        if (entering) {
            InterlockedIncrement(&g_UkePpm.SystemEntries);
        } else {
            InterlockedIncrement(&g_UkePpm.SystemResumes);
        }
        /* The public ABI supplies a system target, with S0 represented by Working. */
        if (target == PowerSystemWorking || g_UkePpm.CsActive != 0) {
            BOOLEAN active = entering && target == PowerSystemWorking;
            ULONG edge = UkePpmCsEdge(TRUE,
                InterlockedExchange(&g_UkePpm.CsActive, active ? 1L : 0L) != 0, active);
            if (edge == 1U) {
                InterlockedIncrement(&g_UkePpm.CsEntries);
            } else if (edge == 2U) {
                InterlockedIncrement(&g_UkePpm.CsExits);
            }
        }
        /* ENTER runs with all CPUs at DISPATCH_LEVEL. PoFx forbids
         * queuing work or DPCs here. Publish once on the resume side. */
        if (!entering && (Cpu == NULL || Cpu->CpuIndex == UKE_PPM_INITIATOR)) {
            UkePpmScheduleTelemetryFlush();
        }
        return TRUE;
    }
    }

    if (g_UkePpm.EnableWfiIdle == 0U) {
        return FALSE;
    }

    switch (Notification) {
    case PEP_NOTIFY_PPM_QUERY_IDLE_STATES_V2: {
        PPEP_PPM_QUERY_IDLE_STATES_V2 req = (PPEP_PPM_QUERY_IDLE_STATES_V2)Data;
        PEP_PROCESSOR_IDLE_STATE_V2 *state = &req->IdleStates[UKE_PPM_WFI_STATE];
        if (Cpu == NULL || req->Count != 1U) {
            return FALSE;
        }
        state->Ulong = 0U;
        state->Interruptible = TRUE;
        state->CacheCoherent = TRUE;
        state->ThreadContextRetained = TRUE;
        state->WakesSpuriously = UKE_PPM_WFI_WAKES_SPURIOUSLY;
        state->Latency = 10U;
        state->BreakEvenDuration = 10U;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_PLATFORM_STATE: {
        PEP_PPM_QUERY_PLATFORM_STATE *req = (PPEP_PPM_QUERY_PLATFORM_STATE)Data;
        PEP_PLATFORM_IDLE_STATE *state = &req->State;
        ULONG used = 0U;
        state->DependencyArrayUsed = 0U;
        if (req->StateIndex != UKE_PPM_PLATFORM_WFI ||
            state->DependencyArrayCount < UKE_EPSS_CPU_COUNT - 1U) {
            return FALSE;
        }
        state->InitiatingProcessor = UkePpmKernelCpu(UKE_PPM_INITIATOR);
        if (state->InitiatingProcessor == NULL) {
            return FALSE;
        }
        state->InitiatingState = UKE_PPM_WFI_STATE;
        state->Latency = 10U;
        state->BreakEvenDuration = 10U;
        /* InitiatingProcessor already contributes its own WFI requirement. */
        for (ULONG i = 0; i < UKE_EPSS_CPU_COUNT; ++i) {
            if (i != UKE_PPM_INITIATOR) {
                PEP_PROCESSOR_IDLE_DEPENDENCY *dep = &state->DependencyArray[used++];
                dep->TargetProcessor = UkePpmKernelCpu(i);
                if (dep->TargetProcessor == NULL) {
                    return FALSE;
                }
                dep->ExpectedState = UKE_PPM_WFI_STATE;
                dep->AllowDeeperStates = FALSE;
                dep->LooseDependency = UKE_PPM_WFI_LOOSE_DEPENDENCY;
            }
        }
        state->DependencyArrayUsed = used;
        InterlockedExchange(&g_UkePpm.CoordinatedIdle, 0L);
        InterlockedIncrement(&g_UkePpm.PlatformQueries);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_PLATFORM_STATE_RESIDENCIES: {
        PPEP_PPM_PLATFORM_STATE_RESIDENCIES req = (PPEP_PPM_PLATFORM_STATE_RESIDENCIES)Data;
        if (req->Count != 1U || req->States == NULL) {
            return FALSE;
        }
        req->States[0].Residency =
            (ULONGLONG)InterlockedCompareExchange64(&g_UkePpm.PlatformResidency100ns, 0, 0);
        req->States[0].TransitionCount =
            (ULONGLONG)(ULONG)InterlockedCompareExchange(&g_UkePpm.PlatformExits, 0, 0);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_COORDINATED_STATES: {
        PPEP_PPM_QUERY_COORDINATED_STATES req = (PPEP_PPM_QUERY_COORDINATED_STATES)Data;
        if (req->Count != 1U) {
            return FALSE;
        }
        RtlZeroMemory(&req->States[0], sizeof(req->States[0]));
        req->States[0].Latency = 10U;
        req->States[0].BreakEvenDuration = 10U;
        req->States[0].DependencyCount = UKE_EPSS_CPU_COUNT;
        req->States[0].MaximumDependencySize = 1U;
        /* Accepting QUERY_COORDINATED_STATES selects the V2 idle ABI. */
        InterlockedExchange(&g_UkePpm.CoordinatedIdle, 1L);
        InterlockedIncrement(&g_UkePpm.PlatformQueries);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_COORDINATED_DEPENDENCY: {
        PPEP_PPM_QUERY_COORDINATED_DEPENDENCY req = (PPEP_PPM_QUERY_COORDINATED_DEPENDENCY)Data;
        req->DependencySizeUsed = 0U;
        if (req->StateIndex != UKE_PPM_PLATFORM_WFI ||
            req->DependencyIndex >= UKE_EPSS_CPU_COUNT || req->DependencySize == 0U) {
            return FALSE;
        }
        req->TargetProcessor = UkePpmKernelCpu(req->DependencyIndex);
        if (req->TargetProcessor == NULL) {
            return FALSE;
        }
        req->Options[0].ExpectedStateIndex = UKE_PPM_WFI_STATE;
        req->Options[0].LooseDependency = UKE_PPM_WFI_LOOSE_DEPENDENCY;
        req->Options[0].InitiatingState = TRUE;
        req->Options[0].DependentState = TRUE;
        req->DependencySizeUsed = 1U;
        return TRUE;
    }

    case PEP_NOTIFY_PPM_QUERY_COORDINATED_STATE_NAME:
    case PEP_NOTIFY_PPM_QUERY_PROCESSOR_STATE_NAME: {
        PPEP_PPM_QUERY_STATE_NAME req = (PPEP_PPM_QUERY_STATE_NAME)Data;
        if (req->StateIndex != 0U) {
            return FALSE;
        }
        return UkePpmCopyIdleName(Notification == PEP_NOTIFY_PPM_QUERY_COORDINATED_STATE_NAME ?
                                 L"Uke Platform WFI" : L"WFI", &req->NameSize, req->Name);
    }

    case PEP_NOTIFY_PPM_QUERY_VETO_REASONS:
        ((PPEP_PPM_QUERY_VETO_REASONS)Data)->VetoReasonCount = UKE_PPM_VETO_COUNT;
        return TRUE;

    case PEP_NOTIFY_PPM_QUERY_VETO_REASON: {
        PPEP_PPM_QUERY_VETO_REASON req = (PPEP_PPM_QUERY_VETO_REASON)Data;
        switch (req->VetoReason) {
        case UKE_PPM_VETO_TOPOLOGY:
            return UkePpmCopyIdleName(L"Uke CPU topology unavailable", &req->NameSize, req->Name);
        case UKE_PPM_VETO_DEVICE:
            return UkePpmCopyIdleName(L"Uke PMIC RTC active", &req->NameSize, req->Name);
        default:
            return FALSE;
        }
    }

    case PEP_NOTIFY_PPM_TEST_IDLE_STATE: {
        PPEP_PPM_TEST_IDLE_STATE req = (PPEP_PPM_TEST_IDLE_STATE)Data;
        if (!UkePpmValidIdle(req->ProcessorState, req->PlatformState)) {
            return FALSE;
        }
        req->VetoReason = UkePpmPlatformVeto(req->PlatformState);
        if (req->PlatformState == UKE_PPM_PLATFORM_WFI) {
            InterlockedIncrement(&g_UkePpm.PlatformTests);
            if (req->VetoReason != 0U) {
                InterlockedIncrement(&g_UkePpm.PlatformVetoes);
            }
        }
        return TRUE;
    }

    case PEP_NOTIFY_PPM_IS_PROCESSOR_HALTED:
    case PEP_NOTIFY_PPM_INITIATE_WAKE: {
        UKE_PPM_WAKE wake;
        if (Cpu == NULL) {
            return FALSE;
        }
        wake = UkePpmWfiWake(InterlockedCompareExchange(&Cpu->WfiArmed, 0, 0) != 0);
        if (Notification == PEP_NOTIFY_PPM_IS_PROCESSOR_HALTED) {
            ((PPEP_PPM_IS_PROCESSOR_HALTED)Data)->Halted = wake.Halted;
        } else {
            ((PPEP_PPM_INITIATE_WAKE)Data)->NeedInterruptForCompletion = wake.NeedInterruptForCompletion;
        }
        return TRUE;
    }

    case PEP_NOTIFY_PPM_IDLE_PRE_EXECUTE:
    case PEP_NOTIFY_PPM_IDLE_EXECUTE: {
        PPEP_PPM_IDLE_EXECUTE req = (PPEP_PPM_IDLE_EXECUTE)Data;
        BOOLEAN prepare = Notification == PEP_NOTIFY_PPM_IDLE_PRE_EXECUTE;
        ULONG count = 0U;
        PULONG states = NULL;
        uke_u32 platform;
        if (InterlockedCompareExchange(&g_UkePpm.CoordinatedIdle, 0, 0)) {
            PPEP_PPM_IDLE_EXECUTE_V2 v2 = (PPEP_PPM_IDLE_EXECUTE_V2)Data;
            count = v2->CoordinatedStateCount;
            if (count == 1U) {
                states = v2->CoordinatedStates;
            }
        }
        if (Cpu == NULL || !UkePpmResolvePlatform(req->PlatformState, count, states, &platform) ||
            !(prepare ? UkePpmValidPlatformNotification(req->ProcessorState, platform) :
                        UkePpmValidIdle(req->ProcessorState, platform))) {
            req->Status = STATUS_INVALID_PARAMETER;
            return TRUE;
        }
        if (UkePpmValidPlatformAttempt(Cpu->CpuIndex, platform) && UkePpmPlatformVeto(platform)) {
            InterlockedIncrement(&g_UkePpm.PlatformRejected);
            req->Status = STATUS_DEVICE_BUSY;
            return TRUE;
        }
        req->Status = STATUS_SUCCESS;
        if (UkePpmStartsResidency(prepare, req->ProcessorState, platform)) {
            /* COMPLETE can arrive on a different CPU with loose dependencies. */
            if (InterlockedCompareExchange64(&g_UkePpm.PlatformStartTicks,
                    (LONG64)UkePpmReadCntvct(), 0) == 0) {
                InterlockedIncrement(&g_UkePpm.PlatformEntries);
            }
        }
        if (prepare) {
            if (platform == UKE_PPM_PLATFORM_WFI) {
                InterlockedIncrement(&g_UkePpm.PlatformPrepares);
            }
            return TRUE;
        }
        /* Preserve PoFx's interrupt mask. WFI is interruptible throughout. */
        InterlockedExchange(&Cpu->WfiArmed, 1L);
        UkePpmBarrier();
        __wfi();
        InterlockedExchange(&Cpu->WfiArmed, 0L);
        return TRUE;
    }

    case PEP_NOTIFY_PPM_IDLE_COMPLETE: {
        PPEP_PPM_IDLE_COMPLETE req = (PPEP_PPM_IDLE_COMPLETE)Data;
        ULONG count = 0U;
        PULONG states = NULL;
        uke_u32 platform;
        if (InterlockedCompareExchange(&g_UkePpm.CoordinatedIdle, 0, 0)) {
            PPEP_PPM_IDLE_COMPLETE_V2 v2 = (PPEP_PPM_IDLE_COMPLETE_V2)Data;
            count = v2->CoordinatedStateCount;
            if (count == 1U) {
                states = v2->CoordinatedStates;
            }
        }
        if (Cpu == NULL || !UkePpmResolvePlatform(req->PlatformState, count, states, &platform) ||
            !UkePpmValidPlatformNotification(req->ProcessorState, platform)) {
            return FALSE;
        }
        if (platform == UKE_PPM_PLATFORM_WFI) {
            LONG64 start = InterlockedExchange64(&g_UkePpm.PlatformStartTicks, 0);
            if (start != 0) {
                ULONGLONG elapsed = UkePpmResidency100ns((ULONGLONG)start, UkePpmReadCntvct());
                InterlockedAdd64(&g_UkePpm.PlatformResidency100ns, (LONG64)elapsed);
                InterlockedIncrement(&g_UkePpm.PlatformExits);
            }
        }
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
        return UkePpmNotifyIdle(NULL, Notification, Data);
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
        caps->IdleStateCount = g_UkePpm.EnableWfiIdle != 0U;
        caps->PerformanceStatesSupported = TRUE;
        caps->ParkingSupported = FALSE;
        caps->DiscretePerformanceStateCount = (UCHAR)dom->Hw.StateCount;
        caps->Reserved = 0U;
        InterlockedIncrement(&g_UkePpm.QueryCapsCount);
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
        pc->GuaranteedPerformanceLimit = UkePpmBudgetLimit(&dom->Hw,
            (ULONG)InterlockedCompareExchange(&g_UkePpm.BudgetFlags, 0, 0));
        /* REG_INTR_CLR is not a thermal limit register. */
        pc->LimitReasons = 0U;
        if (pc->GuaranteedPerformanceLimit < dom->Hw.HighestFreqMhz) {
            pc->LimitReasons = PERFORMANCE_LIMIT_POWER;
            InterlockedIncrement(&g_UkePpm.BudgetQueries);
        }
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
        return UkePpmNotifyIdle(cpu, Notification, Data);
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
        if (NT_SUCCESS(status)) {
            status = UkePpmRegisterSettings(ext);
        }
        Irp->IoStatus.Status = status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        UkePpmScheduleTelemetryFlush();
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

    case IRP_MN_SURPRISE_REMOVAL:
    case IRP_MN_STOP_DEVICE:
        UkePpmUnregisterSettings(ext);
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(ext->LowerDevice, Irp);

    case IRP_MN_REMOVE_DEVICE:
        UkePpmUnregisterSettings(ext);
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

    KeInitializeSpinLock(&g_UkePpm.BlockingLock);
    UkePpmUpdateBlocking(&g_UkePpm.Blocking, KeQueryInterruptTime(), UKE_PPM_VETO_TOPOLOGY, TRUE);
    KeInitializeDpc(&g_UkePpm.TelemetryDpc, UkePpmTelemetryDpc, NULL);
    ExInitializeWorkItem(&g_UkePpm.TelemetryWorkItem, UkePpmTelemetryWorkItemRoutine, NULL);
    g_UkePpm.EnableWfiIdle = UkePpmReadParamDword(L"EnableWfiIdle", 1U);
    g_UkePpm.RequireRtcD3 = UkePpmReadParamDword(L"RequireRtcD3", 0U);
    g_UkePpm.EnableRpmhSleepSet = UkePpmReadParamDword(L"EnableRpmhSleepSet", 0U);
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
    UkePpmScheduleTelemetryFlush();

    return STATUS_SUCCESS;
}
