// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
#endif

/* KTZ8866 dual-DSI backlight controller constants (verified from 12 DisplayDxe & msm_drm.ko) */
#define KTZ8866_I2C_ADDR_7BIT               0x11U
#define KTZ8866_I2C_FREQ_HZ                 400000U
#define KTZ8866_MAX_BUSES                   2U

#define KTZ8866_MAX_RAW_LEVEL               2047U   /* 11-bit DAC (msm_drm.ko: cmp w19, #0x7ff) */
#define KTZ8866_UEFI_INIT_LEVEL             0x056EU /* 12 DisplayDxe: reg04=0x06, reg05=0xAD */
#define KTZ8866_SUPPORTED_LEVEL_COUNT       101U    /* 0..100 percent inclusive */

#define KTZ8866_REG_CFG0                    0x02U
#define KTZ8866_REG_CFG1                    0x03U
#define KTZ8866_REG_BL_LSB                  0x04U   /* Brightness bits [2:0] */
#define KTZ8866_REG_BL_MSB                  0x05U   /* Brightness bits [10:3] */
#define KTZ8866_REG_BL_EN                   0x08U   /* Bit 6 (0x40) BL_EN + LED strings [5:0] */
#define KTZ8866_REG_BL_PWR                  0x09U   /* Bits [2:0]: DisplayDxe 0x9F on / 0x98 off */
#define KTZ8866_REG_PWM_CFG                 0x0CU
#define KTZ8866_REG_CFG2                    0x0DU
#define KTZ8866_REG_CFG3                    0x0EU
#define KTZ8866_REG_OPTION2                 0x15U

#define KTZ8866_PROBE_REG_FIRST             0x02U
#define KTZ8866_PROBE_REG_LAST              0x15U
#define KTZ8866_PROBE_REG_COUNT             (KTZ8866_PROBE_REG_LAST - KTZ8866_PROBE_REG_FIRST + 1U)

#define KTZ8866_BL_EN_MASK                  0x40U
#define KTZ8866_BL_EN_ON                    0x7FU
#define KTZ8866_BL_EN_OFF                   0x3FU

#define KTZ8866_BL_PWR_MASK                 0x07U
#define KTZ8866_BL_PWR_ON                   0x9FU
#define KTZ8866_BL_PWR_OFF                  0x98U

#define KTZ8866_UEFI_INIT_PAIR_COUNT        10U

/* Windows GUID_CONSOLE_DISPLAY_STATE values (PowerMonitorOff/On/Dim) */
#define KTZ8866_DISPLAY_OFF                 0U
#define KTZ8866_DISPLAY_ON                  1U
#define KTZ8866_DISPLAY_DIM                 2U
#define KTZ8866_DIM_MIN_RAW_LEVEL           102U    /* ~5% floor when dimming non-zero brightness */

typedef struct _KTZ8866_REG_VAL {
    uke_u8 Reg;
    uke_u8 Val;
} KTZ8866_REG_VAL;

void Ktz8866EncodeBrightness(uke_u16 rawLevel, uke_u8 *outReg04Lsb, uke_u8 *outReg05Msb);
uke_u16 Ktz8866DecodeBrightness(uke_u8 reg04Lsb, uke_u8 reg05Msb);
uke_u16 Ktz8866PercentToRaw(uke_u8 percent);
uke_u8 Ktz8866RawToPercent(uke_u16 rawLevel);
uke_u16 Ktz8866ComputeDisplayTargetLevel(uke_u16 userRawLevel, uke_u32 displayState);
int Ktz8866BuildSupportedLevels(uke_u8 *outBuf, uke_u32 bufCap, uke_u32 *outCount);
void Ktz8866ComputeEnableReg08(uke_u8 curReg08, int enable, uke_u8 *outReg08);
void Ktz8866ComputePowerReg09(uke_u8 curReg09, int enable, uke_u8 *outReg09);
const KTZ8866_REG_VAL *Ktz8866GetUefiInitTable(uke_u32 *outCount);

/* A dim, an unapplied Off request and a system sleep transition are not
 * evidence that the panel can tolerate removing its bias supply. */
static inline int Ktz8866MayGateBias(int enabled, int runtimeD3, uke_u32 applied, uke_u32 pending)
{
    return enabled && runtimeD3 && applied == KTZ8866_DISPLAY_OFF && pending == KTZ8866_DISPLAY_OFF;
}
