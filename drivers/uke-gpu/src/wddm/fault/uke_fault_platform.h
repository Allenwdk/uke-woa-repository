/* SPDX-License-Identifier: MIT */
/* uke_fault_platform.h - Stage 7-C4: platform wrapper for Fault/TDR core. */
#ifndef UKE_FAULT_PLATFORM_H
#define UKE_FAULT_PLATFORM_H

#include "../../uke_gpu_platform.h"

#define UKE_FAULT_ZERO(p, s) UKE_ZERO((p), (s))

#ifdef UKE_GPU_PLATFORM_HOST
#define UKE_FAULT_LOG(fmt, ...) do { printf("[UKEFAULT] " fmt "\n", __VA_ARGS__); } while (0)
#define UKE_FAULT_LOG0(fmt)     do { printf("[UKEFAULT] " fmt "\n"); } while (0)
#else
#define UKE_FAULT_LOG(fmt, ...) DbgPrint("UKEFAULT: " fmt "\n", __VA_ARGS__)
#define UKE_FAULT_LOG0(fmt)     DbgPrint("UKEFAULT: " fmt "\n")
#endif

#endif /* UKE_FAULT_PLATFORM_H */
