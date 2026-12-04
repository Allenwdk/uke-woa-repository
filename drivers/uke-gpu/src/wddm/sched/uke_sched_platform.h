/* SPDX-License-Identifier: MIT */
/*
 * uke_sched_platform.h - Stage 7-C3: platform wrapper for Fence/Submit core.
 */
#ifndef UKE_SCHED_PLATFORM_H
#define UKE_SCHED_PLATFORM_H

#include "../../uke_gpu_platform.h"

#define UKE_SCHED_ZERO(p, s) UKE_ZERO((p), (s))

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_SCHED_LOG(fmt, ...) do { printf("[UKESCHED] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_SCHED_LOG0(fmt)     do { printf("[UKESCHED] " fmt "\n"); } while (0)
#else
#define UKE_SCHED_LOG(fmt, ...) DbgPrint("UKESCHED: " fmt "\n", __VA_ARGS__)
#define UKE_SCHED_LOG0(fmt)     DbgPrint("UKESCHED: " fmt "\n")
#endif

#endif /* UKE_SCHED_PLATFORM_H */
