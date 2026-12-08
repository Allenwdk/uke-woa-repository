/* SPDX-License-Identifier: MIT */
#pragma once

#define UKE_SPMI_BUTTON_IRQ_VERSION 1U
#define UKE_SPMI_BUTTON_IRQ_POWER  1U
#define UKE_SPMI_BUTTON_IRQ_VOLUP  2U
#define UKE_SPMI_BUTTON_IRQ_LOST   4U
#define UKE_SPMI_BUTTON_PON_APID 476U
#define UKE_SPMI_BUTTON_GPIO_APID 503U

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>

/* Separate interface on the buttons PDO; the bus v1 and v2 layouts are unchanged. */
DEFINE_GUID(GUID_UKE_SPMI_BUTTON_IRQ_INTERFACE,
    0x7a4c8d14U, 0x5f31U, 0x4e9bU, 0x92U, 0xb4U, 0x55U, 0x4bU, 0x45U, 0x53U, 0x50U, 0x4dU);

/* PASSIVE_LEVEL. Notify may queue work; it must not call back into the bus. */
typedef VOID (*PFN_UKE_SPMI_IRQ_NOTIFY)(_In_ PVOID Context, _In_ ULONG Events);
typedef struct _UKE_SPMI_BUTTON_IRQ_INTERFACE {
    INTERFACE Header;
    NTSTATUS (*Subscribe)(PVOID Context, PFN_UKE_SPMI_IRQ_NOTIFY Notify, PVOID Client);
    VOID (*Unsubscribe)(PVOID Context, PVOID Client);
} UKE_SPMI_BUTTON_IRQ_INTERFACE;
#endif

static inline int UkeSpmiButtonIrqUsable(int hasInterface, unsigned int powerApid,
                                        unsigned int volApid, unsigned int powerOwner,
                                        unsigned int volOwner)
{
    return hasInterface && powerApid == UKE_SPMI_BUTTON_PON_APID &&
           volApid == UKE_SPMI_BUTTON_GPIO_APID && powerOwner == 0U && volOwner == 0U;
}
