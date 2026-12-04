// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 0 unified status codes for freestanding UKE protocol & arbiter modules.
 * Zero OS / WDK / CRT dependencies.
 */

#include "uke_types.h"

typedef enum _UKE_STATUS {
    UKE_STATUS_OK                 = 0,
    UKE_STATUS_INVALID_PARAM      = 1,
    UKE_STATUS_NOT_FOUND          = 2,
    UKE_STATUS_ALREADY_EXISTS     = 3,
    UKE_STATUS_NO_RESOURCES       = 4,
    UKE_STATUS_BUSY               = 5,
    UKE_STATUS_TIMEOUT            = 6,
    UKE_STATUS_NOT_SUPPORTED      = 7,
    UKE_STATUS_ACCESS_DENIED      = 8,
    UKE_STATUS_INCOMPATIBLE       = 9,
    UKE_STATUS_QUARANTINED        = 10,
    UKE_STATUS_HW_FAULT           = 11,
    UKE_STATUS_OUT_OF_RANGE       = 12,
    UKE_STATUS_NOT_READY          = 13,
    UKE_STATUS_INTERNAL_ERROR     = 14
} UKE_STATUS;

static inline uke_bool UkeStatusOk(UKE_STATUS st)
{
    return (st == UKE_STATUS_OK) ? UKE_TRUE : UKE_FALSE;
}
