/* SPDX-License-Identifier: MIT */
/*
 * uke_va_platform.h - Stage 7-B: platform wrapper for the GPU VA module.
 */
#ifndef UKE_VA_PLATFORM_H
#define UKE_VA_PLATFORM_H

#include "../uke_gpu_platform.h"

#define UKE_VA_ZERO(p, s) UKE_ZERO((p), (s))

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_VA_LOG(fmt, ...) do { printf("[UKEVA] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_VA_LOG0(fmt)     do { printf("[UKEVA] " fmt "\n"); } while (0)
#define UKE_VA_LOGS(msg)     do { printf("[UKEVA] %s\n", (msg)); } while (0)
#else
#define UKE_VA_LOG(fmt, ...) DbgPrint("UKEVA: " fmt "\n", __VA_ARGS__)
#define UKE_VA_LOG0(fmt)     DbgPrint("UKEVA: " fmt "\n")
#define UKE_VA_LOGS(msg)     DbgPrint("UKEVA: %s\n", (msg))
#endif

typedef UKE_GPU_LOCK      UKE_VA_LOCK;
typedef UKE_GPU_LOCK_IRQL UKE_VA_LOCK_IRQL;
#define UKE_VA_LOCK_INIT(l)          UKE_GPU_LOCK_INIT(l)
#define UKE_VA_LOCK_ACQUIRE(l, irql) UKE_GPU_LOCK_ACQUIRE((l), (irql))
#define UKE_VA_LOCK_RELEASE(l, irql) UKE_GPU_LOCK_RELEASE((l), (irql))

#endif /* UKE_VA_PLATFORM_H */
