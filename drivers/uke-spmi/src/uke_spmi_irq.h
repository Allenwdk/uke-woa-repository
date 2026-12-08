/* SPDX-License-Identifier: MIT */
#pragma once

/* Linux spmi-pmic-arb.c v7 ops, corroborated by local Qualcomm ARM64
 * spmi-pmic-arb.ko (pmic_arb_{owner_acc_status,acc_enable,irq_status,irq_clear}_v7).
 * OWNER_ACC_STATUS is in intr; the remaining offsets are within a 4 KiB
 * APID page in chnls. ACC_ENABLE is the APID's interrupt propagation gate.
 */
#define UKE_SPMI_IRQ_GSI          0x201U
#define UKE_SPMI_APID_IRQ_OWNER   (1U << 24)
#define UKE_SPMI_IRQ_ACC_ENABLE   0x100U
#define UKE_SPMI_IRQ_STATUS       0x104U
#define UKE_SPMI_IRQ_CLEAR        0x108U
#define UKE_SPMI_IRQ_STORM_LIMIT  4U

/* PMIC peripheral IRQ bank as used by qpnpint_irq_{ack,mask,unmask,set_type}.
 * The qualified PON and GPIO6 runtime status register is INT_RT_STS (+0x10).
 */
#define UKE_SPMI_PMIC_INT_SET_TYPE 0x11U
#define UKE_SPMI_PMIC_INT_LATCHED_CLR 0x14U
#define UKE_SPMI_PMIC_INT_EN_SET 0x15U
#define UKE_SPMI_PMIC_INT_EN_CLR 0x16U

static inline unsigned int UkeSpmiIrqOwnerOffset(unsigned int ee, unsigned int apid)
{
    return ee * 0x1000U + (apid / 32U) * 4U;
}

static inline int UkeSpmiIrqAuthorized(unsigned int ee, unsigned int owner, unsigned int mapEntry,
                                      unsigned int actualApid, unsigned int expectedApid)
{
    return ee == 0U && owner == ee && mapEntry != 0xFFFFFFFFU &&
           (mapEntry & UKE_SPMI_APID_IRQ_OWNER) != 0U && actualApid == expectedApid;
}

static inline unsigned int UkeSpmiIrqPending(unsigned int apid, unsigned int ownerStatus,
                                            unsigned int irqStatus, unsigned int mask)
{
    if (ownerStatus == 0xFFFFFFFFU || irqStatus == 0xFFFFFFFFU ||
        (ownerStatus & (1U << (apid % 32U))) == 0U) {
        return 0U;
    }
    return irqStatus & mask;
}

static inline int UkeSpmiIrqStorm(unsigned int *empty, unsigned int pending)
{
    *empty = pending != 0U ? 0U : *empty + 1U;
    return *empty >= UKE_SPMI_IRQ_STORM_LIMIT;
}
