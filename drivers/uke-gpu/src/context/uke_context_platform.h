/* SPDX-License-Identifier: MIT */
/*
 * uke_context_platform.h - Stage 7-C1: platform wrapper for per-context state.
 */
#ifndef UKE_CONTEXT_PLATFORM_H
#define UKE_CONTEXT_PLATFORM_H

#include "../uke_gpu_platform.h"

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_CTX_LOG(fmt, ...) do { printf("[UKECTX] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_CTX_LOG0(fmt)     do { printf("[UKECTX] " fmt "\n"); } while (0)
#else
#define UKE_CTX_LOG(fmt, ...) DbgPrint("UKECTX: " fmt "\n", __VA_ARGS__)
#define UKE_CTX_LOG0(fmt)     DbgPrint("UKECTX: " fmt "\n")
#endif

typedef UKE_GPU_LOCK UKE_CONTEXT_LOCK;
#define UKE_CONTEXT_LOCK_INIT(l) UKE_GPU_LOCK_INIT(l)

#endif /* UKE_CONTEXT_PLATFORM_H */
