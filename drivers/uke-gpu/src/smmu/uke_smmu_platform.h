/* SPDX-License-Identifier: MIT */
/*
 * uke_smmu_platform.h - Stage 7 SMMU extension: platform wrapper.
 */
#ifndef UKE_SMMU_PLATFORM_H
#define UKE_SMMU_PLATFORM_H

#include "../uke_gpu_platform.h"

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_SMMU_LOG(fmt, ...) do { printf("[UKESMMU] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_SMMU_LOG0(fmt)     do { printf("[UKESMMU] " fmt "\n"); } while (0)
#define UKE_SMMU_LOGS(msg)     do { printf("[UKESMMU] %s\n", (msg)); } while (0)
#else
#define UKE_SMMU_LOG(fmt, ...) DbgPrint("UKESMMU: " fmt "\n", __VA_ARGS__)
#define UKE_SMMU_LOG0(fmt)     DbgPrint("UKESMMU: " fmt "\n")
#define UKE_SMMU_LOGS(msg)     DbgPrint("UKESMMU: %s\n", (msg))
#endif

typedef UKE_GPU_LOCK UKE_SMMU_LOCK;
#define UKE_SMMU_LOCK_INIT(l) UKE_GPU_LOCK_INIT(l)

#endif /* UKE_SMMU_PLATFORM_H */
