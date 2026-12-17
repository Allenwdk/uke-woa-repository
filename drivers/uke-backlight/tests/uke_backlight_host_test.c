// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ktz8866_proto.h"

int main(void)
{
    uke_u8 reg04 = 0U;
    uke_u8 reg05 = 0U;
    uke_u8 levels[KTZ8866_SUPPORTED_LEVEL_COUNT];
    uke_u32 count = 0U;
    uke_u8 r08 = 0U;
    uke_u8 r09 = 0U;
    const KTZ8866_REG_VAL *initTbl;
    uke_u32 p;

    /* 1. Verify exact DisplayDxe initial brightness decode/encode (0x04=0x06, 0x05=0xAD -> 0x56E) */
    assert(Ktz8866DecodeBrightness(0x06U, 0xADU) == KTZ8866_UEFI_INIT_LEVEL);
    assert(KTZ8866_UEFI_INIT_LEVEL == 1390U);
    Ktz8866EncodeBrightness(KTZ8866_UEFI_INIT_LEVEL, &reg04, &reg05);
    assert(reg04 == 0x06U && reg05 == 0xADU);

    /* 2. Boundary & clamp checks on 11-bit (0..2047) encoder/decoder */
    Ktz8866EncodeBrightness(0U, &reg04, &reg05);
    assert(reg04 == 0x00U && reg05 == 0x00U);
    assert(Ktz8866DecodeBrightness(reg04, reg05) == 0U);

    Ktz8866EncodeBrightness(KTZ8866_MAX_RAW_LEVEL, &reg04, &reg05);
    assert(reg04 == 0x07U && reg05 == 0xFFU);
    assert(Ktz8866DecodeBrightness(reg04, reg05) == 2047U);

    Ktz8866EncodeBrightness(4095U, &reg04, &reg05);
    assert(reg04 == 0x07U && reg05 == 0xFFU);

    /* 3. Verify 0..100% <-> 0..2047 exact integer roundtrip across all 101 levels */
    assert(Ktz8866PercentToRaw(0U) == 0U);
    assert(Ktz8866PercentToRaw(100U) == 2047U);
    assert(Ktz8866PercentToRaw(255U) == 2047U);
    assert(Ktz8866RawToPercent(0U) == 0U);
    assert(Ktz8866RawToPercent(1U) == 1U);
    assert(Ktz8866RawToPercent(2047U) == 100U);
    assert(Ktz8866RawToPercent(KTZ8866_UEFI_INIT_LEVEL) == 68U);
    for (p = 0U; p <= 100U; ++p) {
        uke_u16 raw = Ktz8866PercentToRaw((uke_u8)p);
        assert(raw <= KTZ8866_MAX_RAW_LEVEL);
        assert(Ktz8866RawToPercent(raw) == (uke_u8)p);
    }

    /* 4. Supported brightness levels array (IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS) */
    assert(Ktz8866BuildSupportedLevels(levels, sizeof(levels) - 1U, &count) == 0);
    assert(count == 101U);
    assert(Ktz8866BuildSupportedLevels(levels, sizeof(levels), &count) == 1);
    assert(count == 101U && levels[0] == 0U && levels[50] == 50U && levels[100] == 100U);

    /* 5. Reg 0x08 (BL_EN bit 6) & Reg 0x09 (BL_PWR bits [2:0]) manipulation */
    Ktz8866ComputeEnableReg08(0x7FU, 0, &r08);
    assert(r08 == 0x3FU);
    Ktz8866ComputeEnableReg08(r08, 1, &r08);
    assert(r08 == 0x7FU);
    Ktz8866ComputeEnableReg08(0x00U, 1, &r08);
    assert(r08 == 0x7FU);

    Ktz8866ComputePowerReg09(0x9FU, 0, &r09);
    assert(r09 == 0x98U);
    Ktz8866ComputePowerReg09(r09, 1, &r09);
    assert(r09 == 0x9FU);
    Ktz8866ComputePowerReg09(0x00U, 0, &r09);
    assert(r09 == 0x98U);

    /* 6. Verify 12 DisplayDxe VA 0x4adc0 10-pair init table */
    initTbl = Ktz8866GetUefiInitTable(&count);
    assert(initTbl != NULL && count == 10U);
    assert(initTbl[0].Reg == 0x04U && initTbl[0].Val == 0x00U);
    assert(initTbl[2].Reg == 0x02U && initTbl[2].Val == 0x53U);
    assert(initTbl[3].Reg == 0x15U && initTbl[3].Val == 0xD9U);
    assert(initTbl[6].Reg == 0x09U && initTbl[6].Val == 0x9FU);
    assert(initTbl[8].Reg == 0x08U && initTbl[8].Val == 0x7FU);
    assert(initTbl[9].Reg == 0x0CU && initTbl[9].Val == 0x32U);

    /* 7. Display power state gating (GUID_CONSOLE_DISPLAY_STATE Off / On / Dimmed) */
    assert(Ktz8866ComputeDisplayTargetLevel(1453U, KTZ8866_DISPLAY_OFF) == 0U);
    assert(Ktz8866ComputeDisplayTargetLevel(1453U, KTZ8866_DISPLAY_ON) == 1453U);
    assert(Ktz8866ComputeDisplayTargetLevel(1453U, KTZ8866_DISPLAY_DIM) == 484U);
    assert(Ktz8866ComputeDisplayTargetLevel(200U, KTZ8866_DISPLAY_DIM) == KTZ8866_DIM_MIN_RAW_LEVEL);
    assert(Ktz8866ComputeDisplayTargetLevel(60U, KTZ8866_DISPLAY_DIM) == 60U);
    assert(Ktz8866ComputeDisplayTargetLevel(0U, KTZ8866_DISPLAY_DIM) == 0U);
    assert(Ktz8866ComputeDisplayTargetLevel(4095U, KTZ8866_DISPLAY_ON) == KTZ8866_MAX_RAW_LEVEL);
    assert(Ktz8866ComputeDisplayTargetLevel(1390U, 99U) == 1390U);

    assert(!Ktz8866MayGateBias(0, 1, 0, 0));
    assert(!Ktz8866MayGateBias(1, 0, 0, 0));
    assert(!Ktz8866MayGateBias(1, 1, 1, 0));
    assert(!Ktz8866MayGateBias(1, 1, 0, 2));
    assert(Ktz8866MayGateBias(1, 1, 0, 0));
    printf("UKE_BACKLIGHT_HOST_TEST=PASS (45 assertion blocks, 101 roundtrip levels passed)\n");
    return 0;
}
