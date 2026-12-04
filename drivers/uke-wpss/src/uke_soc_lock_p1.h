// SPDX-License-Identifier: MIT
#pragma once

/*
 * Phase 1 Cross-Driver SoC Resource Lock (ADR-002 Option A')
 *
 * Uses documented kernel-only SynchronizationEvent objects under \KernelObjects\
 * with OBJ_KERNEL_HANDLE | OBJ_OPENIF and bounded 2000 ms wait at PASSIVE_LEVEL.
 *
 * Strict Global Lock Order (never nest out of order; never hold inside spinlocks;
 * never used by uke-ufs Boot/Dump):
 *   Level 1: UKE_SOC_LOCK_QMP_W   (\KernelObjects\UkeSocLock_Qmp)   - AOSS QMP 0x0C300000
 *   Level 2: UKE_SOC_LOCK_RSC_W   (\KernelObjects\UkeSocLock_Rsc)   - APPS RSC 0x17A00000
 *   Level 3: UKE_SOC_LOCK_SMMU_W  (\KernelObjects\UkeSocLock_Smmu)  - apps_smmu 0x15000000
 *   Level 4: UKE_SOC_LOCK_CLK_W   (\KernelObjects\UkeSocLock_Clk)   - GCC APCS Votes 0x00152000
 *   Level 5: UKE_SOC_LOCK_TCSR3_W (\KernelObjects\UkeSocLock_Tcsr3) - TCSR HW Lock 3 0x01F43000
 *
 * Exit Condition: Replaced by uke-soc-arb.sys runtime arbiter in Phase 2.
 */

#define UKE_SOC_LOCK_QMP_W       L"\\KernelObjects\\UkeSocLock_Qmp"
#define UKE_SOC_LOCK_RSC_W       L"\\KernelObjects\\UkeSocLock_Rsc"
#define UKE_SOC_LOCK_SMMU_W      L"\\KernelObjects\\UkeSocLock_Smmu"
#define UKE_SOC_LOCK_CLK_W       L"\\KernelObjects\\UkeSocLock_Clk"
#define UKE_SOC_LOCK_TCSR3_W     L"\\KernelObjects\\UkeSocLock_Tcsr3"
#define UKE_SOC_LOCK_TIMEOUT_MS  2000U

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)

#ifndef _NTIFS_
NTSYSAPI NTSTATUS NTAPI ZwCreateEvent(
    _Out_ PHANDLE EventHandle,
    _In_ ACCESS_MASK DesiredAccess,
    _In_opt_ POBJECT_ATTRIBUTES ObjectAttributes,
    _In_ EVENT_TYPE EventType,
    _In_ BOOLEAN InitialState
);
#endif

typedef struct _UKE_SOC_LOCK_GUARD {
    HANDLE  Handle;
    PKEVENT Event;
    BOOLEAN Held;
} UKE_SOC_LOCK_GUARD;

static __inline BOOLEAN UkeSocLockAcquire(
    _Out_ UKE_SOC_LOCK_GUARD *Guard,
    _In_ PCWSTR LockName,
    _In_ ULONG TimeoutMs
)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    LARGE_INTEGER timeout;
    NTSTATUS st;

    Guard->Handle = NULL;
    Guard->Event  = NULL;
    Guard->Held   = FALSE;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return FALSE;
    }

    RtlInitUnicodeString(&name, LockName);
    InitializeObjectAttributes(
        &oa,
        &name,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE | OBJ_OPENIF,
        NULL,
        NULL
    );

    st = ZwCreateEvent(&Guard->Handle, EVENT_ALL_ACCESS, &oa, SynchronizationEvent, TRUE);
    if (!NT_SUCCESS(st)) {
        Guard->Handle = NULL;
        return FALSE;
    }

    st = ObReferenceObjectByHandle(
        Guard->Handle,
        EVENT_ALL_ACCESS,
        *ExEventObjectType,
        KernelMode,
        (PVOID *)&Guard->Event,
        NULL
    );
    if (!NT_SUCCESS(st)) {
        ZwClose(Guard->Handle);
        Guard->Handle = NULL;
        Guard->Event  = NULL;
        return FALSE;
    }

    timeout.QuadPart = -((LONGLONG)(TimeoutMs ? TimeoutMs : UKE_SOC_LOCK_TIMEOUT_MS) * 10000LL);
    st = KeWaitForSingleObject(Guard->Event, Executive, KernelMode, FALSE, &timeout);
    if (st == STATUS_SUCCESS) {
        Guard->Held = TRUE;
        return TRUE;
    }

    ObDereferenceObject(Guard->Event);
    ZwClose(Guard->Handle);
    Guard->Event  = NULL;
    Guard->Handle = NULL;
    return FALSE;
}

static __inline VOID UkeSocLockRelease(_Inout_ UKE_SOC_LOCK_GUARD *Guard)
{
    if (Guard->Held && Guard->Event != NULL) {
        KeSetEvent(Guard->Event, IO_NO_INCREMENT, FALSE);
        Guard->Held = FALSE;
    }
    if (Guard->Event != NULL) {
        ObDereferenceObject(Guard->Event);
        Guard->Event = NULL;
    }
    if (Guard->Handle != NULL) {
        ZwClose(Guard->Handle);
        Guard->Handle = NULL;
    }
}

#else

typedef struct _UKE_SOC_LOCK_GUARD {
    int Held;
} UKE_SOC_LOCK_GUARD;

static __inline int UkeSocLockAcquire(UKE_SOC_LOCK_GUARD *Guard, const wchar_t *LockName, unsigned long TimeoutMs)
{
    (void)LockName;
    (void)TimeoutMs;
    if (Guard != 0) {
        Guard->Held = 1;
    }
    return 1;
}

static __inline void UkeSocLockRelease(UKE_SOC_LOCK_GUARD *Guard)
{
    if (Guard != 0) {
        Guard->Held = 0;
    }
}

#endif
