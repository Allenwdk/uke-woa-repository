// SPDX-License-Identifier: MIT
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include "uke_wpss_power.h"
#include "../../common/tier1_proto/uke_rpmh_agg.h"

extern int g_AssertCount;

#define CHECK(cond, msg) do { \
    g_AssertCount++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg)); \
        exit(1); \
    } \
} while (0)

typedef struct _UKE_TEST_ARBITER {
    UKE_RPMH_AGG Agg;
    UINT32 Client;
    UINT32 FailAddress;
    UINT32 FailRelease;
    UINT32 ReleaseCalls;
} UKE_TEST_ARBITER;

void UkeTestAttachArbiter(UKE_POWER_CTX *power, UKE_TEST_ARBITER *arb);
void UkeTestPowerLifecycle(UKE_POWER_CTX *power);
