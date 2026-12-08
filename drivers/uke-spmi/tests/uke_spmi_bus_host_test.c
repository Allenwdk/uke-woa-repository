// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uke_spmi_hw.h"
#include "uke_spmi_irq.h"

static int g_Asserts = 0;

#define ASSERT_EQ_U32(actual, expected)                                         \
    do {                                                                        \
        uke_u32 a_ = (uke_u32)(actual);                                         \
        uke_u32 e_ = (uke_u32)(expected);                                       \
        g_Asserts++;                                                            \
        if (a_ != e_) {                                                         \
            fprintf(stderr, "FAIL %s:%d: 0x%08X != 0x%08X\n",                   \
                    __FILE__, __LINE__, a_, e_);                                \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

typedef struct _MOCK_BUS_HW {
    uke_u32 CoreVersion;
    uke_u32 CoreFeatures;
    uke_u32 CoreMap[UKE_SPMI_HW_MAX_APIDS];
    uke_u32 CnfgOwner[UKE_SPMI_MAX_EE][UKE_SPMI_HW_MAX_APIDS];
    uke_u8  DevRegs[UKE_SPMI_HW_MAX_APIDS][256];
    uke_u32 LastCmd;
} MOCK_BUS_HW;

static uke_u32 MockRead32(void *rawCtx, UKE_SPMI_REGION region, uke_u32 offset)
{
    MOCK_BUS_HW *hw = (MOCK_BUS_HW *)rawCtx;
    if (region == UkeSpmiRegionCore) {
        if (offset == UKE_SPMI_CORE_VERSION_REG) return hw->CoreVersion;
        if (offset == UKE_SPMI_CORE_FEATURES_REG) return hw->CoreFeatures;
        if (offset >= UKE_SPMI_CORE_APID_MAP_OFF) {
            uke_u32 apid = (offset - UKE_SPMI_CORE_APID_MAP_OFF) / 4U;
            return (apid < UKE_SPMI_HW_MAX_APIDS) ? hw->CoreMap[apid] : 0U;
        }
    } else if (region == UkeSpmiRegionCnfg) {
        uke_u32 ee = offset / UKE_SPMI_CNFG_EE_STRIDE;
        uke_u32 apid = (offset % UKE_SPMI_CNFG_EE_STRIDE) / 4U;
        if (ee < UKE_SPMI_MAX_EE && apid < UKE_SPMI_HW_MAX_APIDS) {
            return hw->CnfgOwner[ee][apid];
        }
    } else if (region == UkeSpmiRegionObsrvr) {
        uke_u32 reg = offset & 0x1FU;
        uke_u32 apid = (offset % UKE_SPMI_V7_OBSRVR_EE_STRIDE) / UKE_SPMI_V7_OBSRVR_APID_STRIDE;
        if (reg == UKE_SPMI_REG_STATUS) return UKE_SPMI_STATUS_DONE;
        if (reg == UKE_SPMI_REG_RDATA0) {
            uke_u8 off = (uke_u8)((hw->LastCmd >> 4U) & 0xFFU);
            return (uke_u32)hw->DevRegs[apid][off] |
                   ((uke_u32)hw->DevRegs[apid][(uke_u8)(off + 1U)] << 8U) |
                   ((uke_u32)hw->DevRegs[apid][(uke_u8)(off + 2U)] << 16U) |
                   ((uke_u32)hw->DevRegs[apid][(uke_u8)(off + 3U)] << 24U);
        }
    }
    return 0U;
}

static void MockWrite32(void *rawCtx, UKE_SPMI_REGION region, uke_u32 offset, uke_u32 value)
{
    MOCK_BUS_HW *hw = (MOCK_BUS_HW *)rawCtx;
    if (region == UkeSpmiRegionObsrvr && (offset & 0x1FU) == UKE_SPMI_REG_CMD) {
        hw->LastCmd = value;
    }
}

static void MockDelayUs(void *rawCtx, uke_u32 us)
{
    (void)rawCtx;
    (void)us;
}

int main(void)
{
    MOCK_BUS_HW hw;
    UKE_SPMI_BUS bus;
    UKE_SPMI_BUS_OPS ops = { MockRead32, MockWrite32, MockDelayUs };
    uke_u32 apid = 0U;
    uke_u8 owner = 0xFFU;
    uke_u8 buf[4] = { 0 };

    memset(&hw, 0, sizeof(hw));
    hw.CoreVersion = 0x70010000U;
    hw.CoreFeatures = 800U;
    /* Populate PON (0, 0x13), RTC (0, 0x61), VolUp (1, 0x8D), BCL (7, 0x47) */
    hw.CoreMap[476] = 0x01001300U; hw.CnfgOwner[0][476] = 0U; hw.DevRegs[476][0x10] = 0x10U;
    hw.CoreMap[120] = 0x00006100U; hw.CnfgOwner[0][120] = 0U;
    hw.DevRegs[120][0x46] = 0x80U;
    hw.DevRegs[120][0x48] = 0xA9U; hw.DevRegs[120][0x49] = 0x3DU; hw.DevRegs[120][0x4A] = 0x2EU; hw.DevRegs[120][0x4B] = 0x02U;
    hw.CoreMap[503] = 0x00018D00U; hw.CnfgOwner[0][503] = 0U; hw.DevRegs[503][0x10] = 0x01U;
    hw.CoreMap[600] = 0x00074700U; hw.CnfgOwner[0][600] = 1U;
    hw.DevRegs[600][0x01] = 0x05U; hw.DevRegs[600][0x76] = 0x42U; hw.DevRegs[600][0x77] = 0x4EU;
    /* Duplicate PPID regression (SM7675 PM7550BA DCDC 0x0727): primary APID 441 owned by ADSP (3),
     * shadow/secondary APID 597 reads 0 in bus-0 CNFG and MUST NOT override primary ownership. */
    hw.CoreMap[441] = 0x00072700U; hw.CnfgOwner[0][441] = 3U;
    hw.CoreMap[597] = 0x00072700U; hw.CnfgOwner[0][597] = 0U;

    ASSERT_EQ_U32(
        UkeSpmiBusInit(&bus, 0U, UKE_SPMI_UEFI_MAX_APIDS, UKE_SPMI_SPAN_CORE, UKE_SPMI_SPAN_CNFG, UKE_SPMI_SPAN_OBSRVR_EE, 0U, &ops, &hw),
        UKE_SPMI_OK
    );
    ASSERT_EQ_U32(UkeSpmiScanApids(&bus), UKE_SPMI_OK);

    ASSERT_EQ_U32(UkeSpmiFindApid(&bus, 0U, 0x13U, &apid, &owner), UKE_SPMI_OK);
    ASSERT_EQ_U32(apid, 476U);
    ASSERT_EQ_U32(UkeSpmiFindApid(&bus, 0U, 0x61U, &apid, &owner), UKE_SPMI_OK);
    ASSERT_EQ_U32(apid, 120U);
    ASSERT_EQ_U32(UkeSpmiFindApid(&bus, 7U, 0x47U, &apid, &owner), UKE_SPMI_OK);
    ASSERT_EQ_U32(apid, 600U);
    ASSERT_EQ_U32(owner, 1U);

    ASSERT_EQ_U32(UkeSpmiReadBytes(&bus, 0U, 0x61U, 0x48U, buf, 4U), UKE_SPMI_OK);
    ASSERT_EQ_U32(buf[0], 0xA9U);
    ASSERT_EQ_U32(buf[3], 0x02U);

    ASSERT_EQ_U32(UkeSpmiReadBytes(&bus, 7U, 0x47U, 0x76U, buf, 2U), UKE_SPMI_OK);
    ASSERT_EQ_U32(buf[0], 0x42U);
    ASSERT_EQ_U32(buf[1], 0x4EU);

    /* Primary non-HLOS APID 441 must win over shadow APID 597, and writes must be denied. */
    ASSERT_EQ_U32(UkeSpmiFindApid(&bus, 7U, 0x27U, &apid, &owner), UKE_SPMI_OK);
    ASSERT_EQ_U32(apid, 441U);
    ASSERT_EQ_U32(owner, 3U);
    buf[0] = 0x01U;
    ASSERT_EQ_U32(UkeSpmiWriteBytes(&bus, 7U, 0x27U, 0x53U, buf, 1U), UKE_SPMI_ERR_NOT_OWNER);

    {
        unsigned int empty = 0;
        unsigned int pon = 1U << (476U % 32U);
        unsigned int gpio = 1U << (503U % 32U);
        ASSERT_EQ_U32(UkeSpmiIrqOwnerOffset(0, 476), 56U);
        ASSERT_EQ_U32(UkeSpmiIrqOwnerOffset(0, 503), 60U);
        ASSERT_EQ_U32(UkeSpmiIrqOwnerOffset(3, 476), 0x3038U);
        ASSERT_EQ_U32(UkeSpmiIrqAuthorized(0, 0, UKE_SPMI_APID_IRQ_OWNER | 0x1300U, 476, 476), 1);
        ASSERT_EQ_U32(UkeSpmiIrqAuthorized(0, 3, UKE_SPMI_APID_IRQ_OWNER | 0x1300U, 476, 476), 0);
        ASSERT_EQ_U32(UkeSpmiIrqAuthorized(0, 0, 0x1300U, 476, 476), 0);
        ASSERT_EQ_U32(UkeSpmiIrqAuthorized(0, 0, 0xFFFFFFFFU, 476, 476), 0);
        ASSERT_EQ_U32(UkeSpmiIrqAuthorized(0, 0, UKE_SPMI_APID_IRQ_OWNER, 477, 476), 0);
        ASSERT_EQ_U32(UkeSpmiIrqPending(476, pon, 0xA0U, 0xC0U), 0x80U);
        ASSERT_EQ_U32(UkeSpmiIrqPending(503, gpio, 0x03U, 0x01U), 0x01U);
        ASSERT_EQ_U32(UkeSpmiIrqPending(476, pon >> 1, 0x80U, 0xC0U), 0);
        ASSERT_EQ_U32(UkeSpmiIrqPending(476, pon, 0xFFFFFFFFU, 0xC0U), 0);
        ASSERT_EQ_U32(UkeSpmiIrqStorm(&empty, 0), 0);
        ASSERT_EQ_U32(UkeSpmiIrqStorm(&empty, 0), 0);
        ASSERT_EQ_U32(UkeSpmiIrqStorm(&empty, 1), 0);
        ASSERT_EQ_U32(empty, 0);
        for (unsigned int entry = 1; entry <= UKE_SPMI_IRQ_STORM_LIMIT; ++entry) {
            ASSERT_EQ_U32(UkeSpmiIrqStorm(&empty, 0), entry == UKE_SPMI_IRQ_STORM_LIMIT);
        }
    }
    printf("UKE_SPMI_BUS_HOST_TEST=PASS (%d assertions passed)\n", g_Asserts);
    return 0;
}
