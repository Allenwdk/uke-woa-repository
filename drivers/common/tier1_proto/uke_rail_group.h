// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

/* Caller serializes a fixed group of client votes. Zero is the only
 * successful transport result (STATUS_TIMEOUT is positive). */
typedef int32_t (*UKE_RAIL_VOTE)(void *context, uint32_t index, uint32_t enable);

static inline int32_t UkeRailDrop(void *context, UKE_RAIL_VOTE vote, uint32_t count,
                                uint32_t *held, uint32_t release)
{
    int32_t first = 0;
    while (count) {
        uint32_t bit = 1U << --count;
        if (*held & release & bit) {
            int32_t status = vote(context, count, 0U);
            if (status == 0) {
                *held &= ~bit;
            } else if (first == 0) {
                first = status;
            }
        }
    }
    return first;
}

static inline int32_t UkeRailAcquire(void *context, UKE_RAIL_VOTE vote, uint32_t count, uint32_t *held)
{
    uint32_t original = *held;
    for (uint32_t i = 0U; i < count; ++i) {
        uint32_t bit = 1U << i;
        if (!(*held & bit)) {
            int32_t status = vote(context, i, 1U);
            if (status != 0) {
                int32_t cleanup = UkeRailDrop(context, vote, i, held, ~original);
                return cleanup != 0 ? cleanup : status;
            }
            *held |= bit;
        }
    }
    return 0;
}
