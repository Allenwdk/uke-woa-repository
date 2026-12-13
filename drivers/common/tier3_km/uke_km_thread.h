// SPDX-License-Identifier: MIT
#pragma once

#include <ntifs.h>

/* The owner serializes start and join. Keep the kernel handle returned by
 * PsCreateSystemThread so there is no fallible lookup after launch. */
_IRQL_requires_(PASSIVE_LEVEL)
static inline NTSTATUS UkeStartSystemThread(
    _Inout_ PHANDLE Thread,
    _In_ PKSTART_ROUTINE Routine,
    _In_ PVOID Context
)
{
    OBJECT_ATTRIBUTES attrs;
    HANDLE handle;
    NTSTATUS status;

    NT_ASSERT(*Thread == NULL);
    InitializeObjectAttributes(&attrs, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    status = PsCreateSystemThread(&handle, SYNCHRONIZE, &attrs, NULL, NULL, Routine, Context);
    if (NT_SUCCESS(status)) {
        *Thread = handle;
    }
    return status;
}

/* The worker has already been signalled. Only termination transfers
 * ownership of its context back to the caller. */
_IRQL_requires_(PASSIVE_LEVEL)
static inline VOID UkeJoinSystemThread(_Inout_ PHANDLE Thread)
{
    if (*Thread == NULL) return;
    NT_VERIFY(ZwWaitForSingleObject(*Thread, FALSE, NULL) == STATUS_SUCCESS);
    NT_VERIFY(NT_SUCCESS(ZwClose(*Thread)));
    *Thread = NULL;
}
