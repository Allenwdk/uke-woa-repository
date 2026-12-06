// SPDX-License-Identifier: MIT
#include "ktz8866_proto.h"

/* Exact 10-pair init sequence at VA 0x4adc0 in 12 DisplayDxe ("O82 I2C KTZ8866Init"). */
static const KTZ8866_REG_VAL g_UefiInitTable[KTZ8866_UEFI_INIT_PAIR_COUNT] = {
    { KTZ8866_REG_BL_LSB,  0x00U },
    { KTZ8866_REG_BL_MSB,  0x00U },
    { KTZ8866_REG_CFG0,    0x53U },
    { KTZ8866_REG_OPTION2, 0xD9U },
    { KTZ8866_REG_CFG2,    0x24U },
    { KTZ8866_REG_CFG3,    0x28U },
    { KTZ8866_REG_BL_PWR,  0x9FU },
    { KTZ8866_REG_CFG1,    0xCDU },
    { KTZ8866_REG_BL_EN,   0x7FU },
    { KTZ8866_REG_PWM_CFG, 0x32U }
};

/* Split 11-bit brightness (0..2047) into reg 0x04 [2:0] and reg 0x05 [10:3] per msm_drm.ko. */
void Ktz8866EncodeBrightness(uke_u16 rawLevel, uke_u8 *outReg04Lsb, uke_u8 *outReg05Msb)
{
    uke_u16 clamped = (rawLevel > KTZ8866_MAX_RAW_LEVEL) ? KTZ8866_MAX_RAW_LEVEL : rawLevel;

    if (outReg04Lsb != 0) {
        *outReg04Lsb = (uke_u8)(clamped & 0x07U);
    }
    if (outReg05Msb != 0) {
        *outReg05Msb = (uke_u8)((clamped >> 3) & 0xFFU);
    }
}

/* Reconstruct 11-bit brightness from reg 0x04 [2:0] and reg 0x05 [10:3]. */
uke_u16 Ktz8866DecodeBrightness(uke_u8 reg04Lsb, uke_u8 reg05Msb)
{
    return (uke_u16)(((uke_u16)reg05Msb << 3) | (uke_u16)(reg04Lsb & 0x07U));
}

/* Convert Windows percentage (0..100) to rounded 11-bit KTZ8866 DAC level (0..2047). */
uke_u16 Ktz8866PercentToRaw(uke_u8 percent)
{
    uke_u32 p = (percent > 100U) ? 100U : (uke_u32)percent;

    if (p == 0U) {
        return 0U;
    }
    if (p == 100U) {
        return KTZ8866_MAX_RAW_LEVEL;
    }
    return (uke_u16)((p * KTZ8866_MAX_RAW_LEVEL + 50U) / 100U);
}

/* Convert 11-bit KTZ8866 DAC level (0..2047) to Windows percentage (0..100). */
uke_u8 Ktz8866RawToPercent(uke_u16 rawLevel)
{
    uke_u32 lvl = (rawLevel > KTZ8866_MAX_RAW_LEVEL) ? KTZ8866_MAX_RAW_LEVEL : (uke_u32)rawLevel;
    uke_u32 pct;

    if (lvl == 0U) {
        return 0U;
    }
    pct = (lvl * 100U + (KTZ8866_MAX_RAW_LEVEL / 2U)) / KTZ8866_MAX_RAW_LEVEL;
    if (pct == 0U) {
        pct = 1U;
    }
    if (pct > 100U) {
        pct = 100U;
    }
    return (uke_u8)pct;
}

/* Compute effective KTZ8866 hardware level from saved user brightness and display power state. */
uke_u16 Ktz8866ComputeDisplayTargetLevel(uke_u16 userRawLevel, uke_u32 displayState)
{
    uke_u16 clamped = (userRawLevel > KTZ8866_MAX_RAW_LEVEL) ? KTZ8866_MAX_RAW_LEVEL : userRawLevel;

    if (displayState == KTZ8866_DISPLAY_OFF) {
        return 0U;
    }
    if (displayState == KTZ8866_DISPLAY_DIM) {
        uke_u16 dimmed;
        if (clamped == 0U) {
            return 0U;
        }
        dimmed = (uke_u16)(clamped / 3U);
        if (dimmed < KTZ8866_DIM_MIN_RAW_LEVEL) {
            dimmed = (clamped < KTZ8866_DIM_MIN_RAW_LEVEL) ? clamped : KTZ8866_DIM_MIN_RAW_LEVEL;
        }
        return dimmed;
    }
    return clamped;
}

/* Fill supported brightness percentages [0..100] for IOCTL_VIDEO_QUERY_SUPPORTED_BRIGHTNESS. */
int Ktz8866BuildSupportedLevels(uke_u8 *outBuf, uke_u32 bufCap, uke_u32 *outCount)
{
    uke_u32 i;

    if (outCount != 0) {
        *outCount = KTZ8866_SUPPORTED_LEVEL_COUNT;
    }
    if (outBuf == 0 || bufCap < KTZ8866_SUPPORTED_LEVEL_COUNT) {
        return 0;
    }
    for (i = 0U; i < KTZ8866_SUPPORTED_LEVEL_COUNT; ++i) {
        outBuf[i] = (uke_u8)i;
    }
    return 1;
}

/* Update reg 0x08 BL_EN bit 6 (0x7F on / 0x3F off) per msm_drm.ko ktz_update_status. */
void Ktz8866ComputeEnableReg08(uke_u8 curReg08, int enable, uke_u8 *outReg08)
{
    uke_u8 base = (curReg08 != 0U) ? (uke_u8)(curReg08 & ~KTZ8866_BL_EN_MASK) : KTZ8866_BL_EN_OFF;

    if (outReg08 != 0) {
        *outReg08 = (enable != 0) ? (uke_u8)(base | KTZ8866_BL_EN_MASK) : base;
    }
}

/* Update reg 0x09 power bits [2:0] (0x9F on / 0x98 off) per 12 DisplayDxe. */
void Ktz8866ComputePowerReg09(uke_u8 curReg09, int enable, uke_u8 *outReg09)
{
    uke_u8 base = (curReg09 != 0U) ? (uke_u8)(curReg09 & ~KTZ8866_BL_PWR_MASK) : KTZ8866_BL_PWR_OFF;

    if (outReg09 != 0) {
        *outReg09 = (enable != 0) ? (uke_u8)(base | KTZ8866_BL_PWR_MASK) : base;
    }
}

/* Return read-only pointer to the 10-entry DisplayDxe UEFI init table. */
const KTZ8866_REG_VAL *Ktz8866GetUefiInitTable(uke_u32 *outCount)
{
    if (outCount != 0) {
        *outCount = KTZ8866_UEFI_INIT_PAIR_COUNT;
    }
    return g_UefiInitTable;
}
