/* SPDX-License-Identifier: MIT */
/*
 * uke_alloc_platform.h - Stage 7-C2: platform wrapper for Allocation core.
 */
#ifndef UKE_ALLOC_PLATFORM_H
#define UKE_ALLOC_PLATFORM_H

#include "../../uke_gpu_platform.h"

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_ALLOC_LOG(fmt, ...) do { printf("[UKEALLOC] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_ALLOC_LOG0(fmt)     do { printf("[UKEALLOC] " fmt "\n"); } while (0)
#else
#define UKE_ALLOC_LOG(fmt, ...) DbgPrint("UKEALLOC: " fmt "\n", __VA_ARGS__)
#define UKE_ALLOC_LOG0(fmt)     DbgPrint("UKEALLOC: " fmt "\n")
#endif

#endif /* UKE_ALLOC_PLATFORM_H */
