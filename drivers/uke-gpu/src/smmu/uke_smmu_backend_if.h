/* SPDX-License-Identifier: MIT */
/*
 * uke_smmu_backend_if.h - Backend callback interface for uke-gpu SMMU modules.
 *
 * Isolates the hardware/mock SMMU backend contract so VA and HAL modules can
 * bind to an SMMU backend without coupling directly to internal table layout.
 */
#ifndef UKE_SMMU_BACKEND_IF_H
#define UKE_SMMU_BACKEND_IF_H

#include "uke_smmu_platform.h"

typedef struct _UKE_SMMU_DOMAIN UKE_SMMU_DOMAIN;

typedef struct _UKE_SMMU_BACKEND {
    uke_status (*WritePte)(UKE_SMMU_DOMAIN *Domain, uke_u64 Iova, uke_u64 Pa,
                           uke_u64 Pte, void *Ctx);
    uke_status (*ClearPte)(UKE_SMMU_DOMAIN *Domain, uke_u64 Iova, void *Ctx);
    uke_status (*TlbInvalidate)(UKE_SMMU_DOMAIN *Domain, uke_u64 Iova,
                                uke_u64 Length, void *Ctx);
    uke_status (*TlbSync)(UKE_SMMU_DOMAIN *Domain, void *Ctx);
    void *Ctx;
} UKE_SMMU_BACKEND;

#ifndef UKE_SMMU_HOST_TEST
/* Hardware backend (kernel only; implemented in uke_smmu_hw_backend.c). */
extern const UKE_SMMU_BACKEND UkeSmmuHwBackend;
#endif

#endif /* UKE_SMMU_BACKEND_IF_H */
