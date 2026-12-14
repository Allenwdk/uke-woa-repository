// SPDX-License-Identifier: MIT
#pragma once

#include "uke_qup_uart_hw.h"
#include "../../common/tier3_km/uke_km_arb_client.h"

/* Both the debug port and the Bluetooth transport use the GPLL0 main
 * and even outputs. Do not select either until the arbiter grants it. */
static inline NTSTATUS UkeUartVoteSource(
    _In_ const UKE_ARB_CLIENT_SESSION *Arb,
    _In_ uke_u32 CfgRcgr,
    _Inout_ BOOLEAN *Gpll0Voted
)
{
    const uke_u32 source = (CfgRcgr >> 8U) & 0x7U;
    NTSTATUS status;

    if (source == 0U) return STATUS_SUCCESS;
    if (source != 1U && source != 6U) return STATUS_NOT_SUPPORTED;

    status = UkeArbClkVoteByGccOffset(Arb, UKE_GCC_APCS_PLL_ENA_VOTE, UKE_GCC_GPLL0_VOTE_BIT, TRUE);
    if (!NT_SUCCESS(status)) return status;
    *Gpll0Voted = TRUE;
    KeStallExecutionProcessor(50U);
    return STATUS_SUCCESS;
}
