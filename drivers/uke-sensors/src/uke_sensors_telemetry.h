// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

#define UKE_SENSOR_TELEMETRY_MS 2000U

/* A single publisher owns the cadence. State changes may interrupt the wait. */
static inline int UkeSensorTelemetryDue(uint64_t *nextCheckMs, uint64_t nowMs, int urgent)
{
    if (!urgent && nowMs < *nextCheckMs) {
        return 0;
    }
    *nextCheckMs = nowMs + UKE_SENSOR_TELEMETRY_MS;
    return 1;
}

/* The auto-reset event covers arrivals between unlocking and waiting. */
static inline int UkeSensorTelemetrySignal(int dirty, int urgentPending, int urgent)
{
    return !dirty || (urgent && !urgentPending);
}

static inline uint32_t UkeSensorTelemetryWait(int dirty, uint64_t nowMs, uint64_t nextCheckMs)
{
    if (!dirty) return UINT32_MAX;
    return nowMs < nextCheckMs ? (uint32_t)(nextCheckMs - nowMs) : 0U;
}
