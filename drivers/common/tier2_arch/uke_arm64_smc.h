// SPDX-License-Identifier: MIT
#pragma once

/*
 * Tier 2 ARM64 SMCCC v1.1+ SMC invoker & D-cache PoC maintenance declarations.
 * Implemented in drivers/common/tier2_arch/uke_arm64_smc.asm.
 */

#include "../tier0_hdr/uke_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _UKE_ARM_SMC_RESULT {
    uke_u64 R0;
    uke_u64 R1;
    uke_u64 R2;
    uke_u64 R3;
    uke_u32 Retries;
    uke_u32 Reserved;
} UKE_ARM_SMC_RESULT;

void UkeArmSmcccSmc(
    uke_u64 x0,
    uke_u64 x1,
    uke_u64 x2,
    uke_u64 x3,
    uke_u64 x4,
    uke_u64 x5,
    UKE_ARM_SMC_RESULT *out
);

void UkeArmDcCivacRange(
    void      *va,
    uke_usize  len
);

#ifdef __cplusplus
}
#endif
