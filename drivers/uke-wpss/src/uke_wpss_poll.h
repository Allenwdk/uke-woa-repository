/* SPDX-License-Identifier: MIT */
#pragma once

/* 100 ns units. DP has no MSI; even the deepest idle tier remains timed. */
#define UKE_WPSS_POLL_IMMEDIATE 2000U
#define UKE_WPSS_POLL_ACTIVE    15000U

static inline unsigned int UkeWpssPollDelay(unsigned int *empty,
                                          int connected, int work,
                                          int activity, int outstanding,
                                          int disconnectedRetry)
{
    if (work || activity || outstanding || !connected) {
        *empty = 0U;
    }
    if (work) {
        return UKE_WPSS_POLL_IMMEDIATE;
    }
    if (!connected) {
        return disconnectedRetry ? 100000U : 0U;
    }
    if (!activity && !outstanding && *empty < 24U) {
        ++*empty;
    }
    if (*empty < 4U) {
        return UKE_WPSS_POLL_ACTIVE;
    }
    if (*empty < 12U) {
        return 40000U;
    }
    if (*empty < 24U) {
        return 100000U;
    }
    return 200000U;
}
