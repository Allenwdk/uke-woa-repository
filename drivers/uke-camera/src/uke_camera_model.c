/* SPDX-License-Identifier: MIT */
#include "uke_camera_model.h"

uke_u32 UkeCamBuildPreviewExposure(uke_u32 isFront, uke_u32 lines, uke_u32 gainQ8,
                                  UKE_CAM_EXPOSURE_WRITE writes[UKE_CAM_EXPOSURE_MAX_WRITES])
{
    uke_u32 frameLines = isFront ? UKE_CAM_FRONT_PREVIEW_FRAME_LINES : UKE_CAM_REAR_PREVIEW_FRAME_LINES;
    uke_u32 gainMax = isFront ? UKE_CAM_ANALOG_GAIN_MAX_Q8 : UKE_CAM_REAR_TOTAL_GAIN_MAX_Q8;
    uke_u32 analog, step;

    if (writes == 0 || lines == 0U || lines >= frameLines || gainQ8 < 256U || gainQ8 > gainMax) {
        return 0U;
    }
    /* Stock CamX quantizes 1-2x, 2-4x, 4-8x and 8-15.5x in separate bands. */
    step = 16U;
    if (gainQ8 > 512U) step = 32U;
    if (gainQ8 > 1024U) step = 64U;
    if (gainQ8 > 2048U) step = 128U;
    analog = gainQ8 & ~(step - 1U);
    if (analog > UKE_CAM_ANALOG_GAIN_MAX_Q8) analog = UKE_CAM_ANALOG_GAIN_MAX_Q8;

    if (isFront) {
        const uke_u32 blanking = (frameLines - 2504U) * 2U;
        const uke_u32 integration = lines * 2U;
        const UKE_CAM_EXPOSURE_WRITE sequence[] = {
            {0xFDU, 0x01U}, {0x05U, (uke_u8)(blanking >> 8U)}, {0x06U, (uke_u8)blanking},
            {0x24U, (uke_u8)(analog >> 4U)},
            {0x02U, (uke_u8)(integration >> 16U)}, {0x03U, (uke_u8)(integration >> 8U)},
            {0x04U, (uke_u8)integration}, {0x01U, 0x01U},
        };
        for (uke_u32 i = 0U; i < sizeof(sequence) / sizeof(sequence[0]); ++i) writes[i] = sequence[i];
        return sizeof(sequence) / sizeof(sequence[0]);
    }

    {
        const uke_u32 digital = gainQ8 > analog && analog == UKE_CAM_ANALOG_GAIN_MAX_Q8
                                ? (gainQ8 * 1024U) / analog : 1024U;
        const UKE_CAM_EXPOSURE_WRITE sequence[] = {
            {0x3208U, 0x00U}, {0x380EU, (uke_u8)(frameLines >> 8U)}, {0x380FU, (uke_u8)frameLines},
            {0x3500U, (uke_u8)(lines >> 16U)}, {0x3501U, (uke_u8)(lines >> 8U)}, {0x3502U, (uke_u8)lines},
            {0x3508U, (uke_u8)((analog >> 8U) & 0x0FU)}, {0x3509U, (uke_u8)(analog & 0xFEU)},
            {0x350AU, (uke_u8)((digital >> 10U) & 3U)}, {0x350BU, (uke_u8)(digital >> 2U)},
            {0x350CU, (uke_u8)((digital & 3U) << 6U)}, {0x3208U, 0x10U}, {0x3208U, 0xA0U},
        };
        for (uke_u32 i = 0U; i < sizeof(sequence) / sizeof(sequence[0]); ++i) writes[i] = sequence[i];
        return sizeof(sequence) / sizeof(sequence[0]);
    }
}

/*
 * Rear: OFILM OV13B10 "wide", CCI0 Master 1 Queue 1, 100 kHz Standard Mode @ 37.5 MHz,
 *       7-bit SID 0x10 (alt 0x36), reg 0x300A (3 bytes) -> 0x560D42 (LIVE-PROVEN!).
 * Front: AAC OV08D10, QUP1 SE0 I2C 0x20, CSIPHY4, IFE1.
 */
const UKE_CAM_SENSOR_INFO g_UkeCamRear = {
    "ov13b10-wide-ofilm",
    UKE_CAM_BUS_CCI,
    1,                          /* CCI_MASTER_1 (live-proven) */
    UKE_CAM_OV13B10_SID_PRIMARY,/* 0x10 (8-bit 0x20, live-proven) */
    UKE_CAM_OV13B10_SID_ALT,    /* 0x36 (8-bit 0x6C, fallback only on NACK) */
    2,                          /* 16-bit register address */
    0x00,
    0x00,
    0x300A,
    3,
    0x560D42,
    0x00FFFFFF,
    0,                          /* CSIPHY0 placeholder; reconcile with DTS csiphy-sd-index=<1> before streaming */
    UKE_CAM_CSIPHY0_BASE,
    UKE_CAM_CSIPHY0_IRQ_GSI,
    0,                          /* CSID0 */
    UKE_CAM_CSID0_BASE,
    UKE_CAM_CSID0_IRQ_GSI,
    0,                          /* IFE0 */
    UKE_CAM_IFE0_BASE,
    UKE_CAM_IFE0_IRQ_GSI,
    14,                         /* CAM_RESET_WIDE (GPIO14, func 0) */
    79,                         /* camera_wide_avdd_ldo (GPIO79, func 0) */
    64,                         /* CAMIF_MCLK0 (GPIO64, func 1) */
    0,
    90, 0, 180,
    4,                          /* 4 data lanes */
    560000000ULL,
    4208, 3120, 10,
    1                           /* LIVE SILICON VERIFIED on Xiaomi Pad 7 */
};

const UKE_CAM_SENSOR_INFO g_UkeCamFront = {
    "ov08d10-front-aac",
    UKE_CAM_BUS_QUP_I2C,
    0,
    UKE_CAM_OV08D10_SID_PRIMARY,/* 0x10 (OS4 odm.img 0x20 >> 1; NACK fallbacks 0x36 / 0x20) */
    UKE_CAM_OV08D10_SID_ALT1,   /* 0x36 (8-bit 0x6C alt strap) */
    1,                          /* 8-bit register address with page */
    0xFD,                       /* page register (Page 0 = 0x00) */
    0x00,
    0x0000,
    3,
    UKE_CAM_OV08D10_ID_EXPECTED,/* 0x560847 (Live-proven Pad 7 OV08D10 reg 0x00..0x02) */
    0x00FFFFFF,
    4,                          /* CSIPHY4 */
    UKE_CAM_CSIPHY4_BASE,
    UKE_CAM_CSIPHY4_IRQ_GSI,
    1,                          /* CSID1 */
    UKE_CAM_CSID1_BASE,
    UKE_CAM_CSID1_IRQ_GSI,
    1,                          /* IFE1 */
    UKE_CAM_IFE1_BASE,
    UKE_CAM_IFE1_IRQ_GSI,
    3,                          /* CAM_RESET_FRONT (GPIO3, func 0) */
    160,                        /* camera_front_avdd_ldo (GPIO160, func 0) */
    68,                         /* CAMIF_MCLK4 (GPIO68, func 1) */
    4,
    270, 0, 0,
    2,                          /* 2 data lanes */
    720000000ULL,
    3280, 2460, 10,
    1                           /* Audited from OS4 odm.img o82_aac_ov08d10_front_i.bin */
};

/*
 * 100 kHz Standard Mode from uke-cliffs7-board.dts qcom,i2c_standard_mode
 * @ 37.5 MHz CCI clock (LIVE-PROVEN on Pad 7 OV13B10).
 *   SCL_CTL   = (0xC9 << 16) | 0xAE
 *   SDA_CTL_0 = (0xCC << 16) | 0xE7
 *   SDA_CTL_1 = (0x16 << 16) | 0xA2
 *   SDA_CTL_2 = 0xE3
 *   MISC_CTL  = (0 << 8) | (6 << 4) | 3
 */
const UKE_CCI_TIMING g_UkeCciStdTiming = {
    0xE3, 0xA2, 0x16, 0xE7, 0xCC, 0xAE, 0xC9, 3, 6, 0
};

/* qcom,i2c_fast_mode (400 kHz) from uke-cliffs7-board.dts (CCI clock 37.5 MHz). */
const UKE_CCI_TIMING g_UkeCciFastTiming = {
    0x3E, 0x23, 0x16, 0x28, 0x28, 0x38, 0x26, 3, 6, 0
};

/*
 * Live-proven 5-rail RPMh VRM sequence for rear OV13B10.
 * CRITICAL SHARED-RAIL INVARIANT:
 *   - smpb2 (R3): SHARED with UFS / WiFi / BT -> Dedicated = 0 -> NEVER vote EN=0!
 *   - bobb1 (R5): SHARED with BOB3.3V / TDDI / Audio Codec -> Dedicated = 0 -> NEVER vote EN=0!
 */
const UKE_CAM_VRM_RAIL_SPEC g_UkeCamRearVrmRails[UKE_CAM_REAR_RAIL_COUNT] = {
    { "R1", "ldob20", "cam_vio",       0x00042600U, 1800U, UKE_PMIC5_LDO_MODE_NPM,    1U },
    { "R2", "ldoe6",  "cam_vdig",      0x00041500U, 1200U, UKE_PMIC5_LDO_MODE_NPM,    1U },
    { "R3", "smpb2",  "cam_v_custom1", 0x00040100U, 1256U, UKE_PMIC5_FTSMPS_MODE_NPM, 0U },
    { "R4", "ldob14", "cam_vaf",       0x00042100U, 2800U, UKE_PMIC5_LDO_MODE_NPM,    1U },
    { "R5", "bobb1",  "cam_bob",       0x00040300U, 3296U, UKE_PMIC5_BOB_MODE_AUTO,   0U }
};

/*
 * Audited 4-rail RPMh VRM sequence for front OV08D10 (qcom,cam-sensor1).
 * CRITICAL SHARED/PROXY-RAIL INVARIANT:
 *   - R1 ldob20 (0x42600): DEDICATED VIO -> Dedicated = 1 -> safe to unwind EN=0
 *   - R2 ldoc3  (0x41200/CmdDb dynamic): DTS qcom,proxy-consumer-enable -> Dedicated = 0 -> NEVER EN=0!
 *   - R3 smpb2  (0x40100): SHARED UFS/WiFi/BT -> Dedicated = 0 -> NEVER EN=0!
 *   - R4 bobb1  (0x40300): SHARED BOB3.3V/TDDI/Codec -> Dedicated = 0 -> NEVER EN=0!
 */
const UKE_CAM_VRM_RAIL_SPEC g_UkeCamFrontVrmRails[UKE_CAM_FRONT_RAIL_COUNT] = {
    { "R1", "ldob20", "cam_vio",       0x00042600U, 1800U, UKE_PMIC5_LDO_MODE_NPM,    1U },
    { "R2", "ldoc3",  "cam_vdig",      0x00041200U, 1200U, UKE_PMIC5_LDO_MODE_NPM,    0U },
    { "R3", "smpb2",  "cam_v_custom1", 0x00040100U, 1256U, UKE_PMIC5_FTSMPS_MODE_NPM, 0U },
    { "R4", "bobb1",  "cam_bob",       0x00040300U, 3296U, UKE_PMIC5_BOB_MODE_AUTO,   0U }
};

uke_u32 UkeCamCciRegOffset(uke_u8 master, uke_u8 queue, UKE_CCI_REG reg)
{
    uke_u32 m;

    if (master >= UKE_CCI_MASTER_COUNT || queue >= UKE_CCI_QUEUES_PER_MASTER) {
        return 0;
    }
    m = (uke_u32)master;
    switch (reg) {
    case UKE_CCI_REG_SCL_CTL:
        return UKE_CCI_M0_SCL_CTL + m * 0x100U;
    case UKE_CCI_REG_SDA_CTL_0:
        return UKE_CCI_M0_SDA_CTL_0 + m * 0x100U;
    case UKE_CCI_REG_SDA_CTL_1:
        return UKE_CCI_M0_SDA_CTL_1 + m * 0x100U;
    case UKE_CCI_REG_SDA_CTL_2:
        return UKE_CCI_M0_SDA_CTL_2 + m * 0x100U;
    case UKE_CCI_REG_MISC_CTL:
        return UKE_CCI_M0_MISC_CTL + m * 0x100U;
    case UKE_CCI_REG_STATUS:
        return UKE_CCI_M0_STATUS + m * 0x100U;
    case UKE_CCI_REG_READ_DATA:
        return UKE_CCI_M0_READ_DATA + m * 0x100U;
    case UKE_CCI_REG_READ_BUF_LEVEL:
        return UKE_CCI_M0_READ_BUF_LEVEL + m * 0x100U;
    case UKE_CCI_REG_RD_THRESH:
        return UKE_CCI_M0_RD_THRESH + m * 0x100U;
    case UKE_CCI_REG_QUEUE_EXEC_WORDS:
        return UKE_CCI_M0_Q0_EXEC_WORDS + m * 0x200U + (uke_u32)queue * 0x100U;
    case UKE_CCI_REG_QUEUE_LOAD_DATA:
        return UKE_CCI_M0_Q0_LOAD_DATA + m * 0x200U + (uke_u32)queue * 0x100U;
    case UKE_CCI_REG_QUEUE_REPORT_STATUS:
        return UKE_CCI_M0_Q0_REPORT_STATUS + m * 0x200U + (uke_u32)queue * 0x100U;
    }
    return 0;
}

uke_u32 UkeCamCciQueueStartBit(uke_u8 master, uke_u8 queue)
{
    if (master >= UKE_CCI_MASTER_COUNT || queue >= UKE_CCI_QUEUES_PER_MASTER) {
        return 0;
    }
    return 1U << ((uke_u32)master * 2U + (uke_u32)queue);
}

uke_u32 UkeCamCciReportIrq(uke_u8 master, uke_u8 queue)
{
    /* M0Q0=0x10, M0Q1=0x100, M1Q0=0x10000, M1Q1=0x100000. */
    if (master >= UKE_CCI_MASTER_COUNT || queue >= UKE_CCI_QUEUES_PER_MASTER) {
        return 0;
    }
    return 1U << (4U + 12U * (uke_u32)master + 4U * (uke_u32)queue);
}

uke_u32 UkeCamCciRdDoneIrq(uke_u8 master)
{
    if (master == 0U) {
        return UKE_CCI_IRQ_M0_RD_DONE;
    }
    if (master == 1U) {
        return UKE_CCI_IRQ_M1_RD_DONE;
    }
    return 0;
}

uke_u32 UkeCamCciErrorIrq(uke_u8 master)
{
    if (master == 0U) {
        return UKE_CCI_IRQ_M0_ERROR;
    }
    if (master == 1U) {
        return UKE_CCI_IRQ_M1_ERROR;
    }
    return 0;
}

uke_u32 UkeCamCciNackIrq(uke_u8 master, uke_u8 queue)
{
    /* M0Q0=0x08000000, M0Q1=0x10000000, M1Q0=0x20000000, M1Q1=0x40000000. */
    if (master >= UKE_CCI_MASTER_COUNT || queue >= UKE_CCI_QUEUES_PER_MASTER) {
        return 0;
    }
    return 1U << (27U + 2U * (uke_u32)master + (uke_u32)queue);
}

uke_u32 UkeCamCciResetMask(uke_u8 master)
{
    if (master == 0U) {
        return UKE_CCI_M0_RESET_RMSK;
    }
    if (master == 1U) {
        return UKE_CCI_M1_RESET_RMSK;
    }
    return 0;
}

static uke_u32 UkeCamPackBytes(const uke_u8 *bytes, uke_u32 count)
{
    uke_u32 word = 0;
    uke_u32 i;
    for (i = 0; i < count && i < 4; ++i) {
        word |= (uke_u32)bytes[i] << (8 * i);
    }
    return word;
}

uke_u32 UkeCamCciSetParam(uke_u8 addr7, uke_u8 retries)
{
    return UKE_CCI_CMD_SET_PARAM |
           ((uke_u32)addr7 << 4) |
           ((uke_u32)retries << 16);
}

uke_u32 UkeCamCciWriteWord(uke_u8 addrBytes, uke_u16 reg, uke_u32 value, uke_u8 valueBytes)
{
    uke_u8 bytes[6];
    uke_u32 i;
    uke_u32 n = 0;

    bytes[n++] = UKE_CCI_CMD_WRITE;
    if (addrBytes == 2) {
        bytes[n++] = (uke_u8)(reg >> 8);
        bytes[n++] = (uke_u8)(reg & 0xFF);
    } else {
        bytes[n++] = (uke_u8)(reg & 0xFF);
    }
    for (i = 0; i < valueBytes && i < 3; ++i) {
        bytes[n++] = (uke_u8)((value >> (8 * (valueBytes - 1 - i))) & 0xFF);
    }
    return UkeCamPackBytes(bytes, n);
}

uke_u32 UkeCamCciReadAddrWord(uke_u8 addrBytes, uke_u16 reg)
{
    uke_u32 word = UKE_CCI_CMD_WRITE_DIS_P | ((uke_u32)addrBytes << 4);
    if (addrBytes == 2) {
        word |= ((uke_u32)(reg >> 8) & 0xFF) << 8;
        word |= ((uke_u32)(reg & 0xFF)) << 16;
    } else {
        word |= ((uke_u32)(reg & 0xFF)) << 8;
    }
    return word;
}

uke_u32 UkeCamCciReadWord(uke_u8 bytes)
{
    return UKE_CCI_CMD_READ | ((uke_u32)bytes << 4);
}

static int UkeCamSeqPush(UKE_CCI_SEQ *seq, uke_u32 word)
{
    if (seq == 0 || seq->Count >= (uke_u8)(sizeof(seq->Words) / sizeof(seq->Words[0]))) {
        return 0;
    }
    seq->Words[seq->Count++] = word;
    return 1;
}

static int UkeCamBuildSequence(uke_u8 addr7, uke_u8 addrBytes,
                               int isRead, uke_u16 reg, uke_u32 value,
                               uke_u8 valueBytes, uke_u8 readBytes,
                               UKE_CCI_SEQ *out)
{
    if (out == 0 || (addrBytes != 1 && addrBytes != 2) ||
        (isRead && (readBytes == 0 || readBytes > 8))) {
        return 0;
    }
    out->Count = 0;
    if (!UkeCamSeqPush(out, UKE_CCI_CMD_LOCK)) {
        return 0;
    }
    if (!UkeCamSeqPush(out, UkeCamCciSetParam(addr7, 1))) {
        return 0;
    }
    if (isRead) {
        if (!UkeCamSeqPush(out, UkeCamCciReadAddrWord(addrBytes, reg))) {
            return 0;
        }
        if (!UkeCamSeqPush(out, UkeCamCciReadWord(readBytes))) {
            return 0;
        }
    } else {
        if (!UkeCamSeqPush(out, UkeCamCciWriteWord(addrBytes, reg, value, valueBytes))) {
            return 0;
        }
    }
    if (!UkeCamSeqPush(out, UKE_CCI_CMD_UNLOCK)) {
        return 0;
    }
    return 1;
}

int UkeCamBuildWrite16(const UKE_CAM_SENSOR_INFO *s, uke_u16 reg, uke_u8 value, UKE_CCI_SEQ *out)
{
    if (s == 0 || s->AddrBytes != 2) {
        return 0;
    }
    return UkeCamBuildSequence(s->Addr7, 2, 0, reg, value, 1, 0, out);
}

int UkeCamBuildRead16(const UKE_CAM_SENSOR_INFO *s, uke_u16 reg, uke_u8 bytes, UKE_CCI_SEQ *out)
{
    if (s == 0 || s->AddrBytes != 2) {
        return 0;
    }
    return UkeCamBuildSequence(s->Addr7, 2, 1, reg, 0, 0, bytes, out);
}

int UkeCamBuildRead16WithSid(uke_u8 addr7, uke_u16 reg, uke_u8 bytes, UKE_CCI_SEQ *out)
{
    return UkeCamBuildSequence(addr7, 2, 1, reg, 0, 0, bytes, out);
}

int UkeCamBuildWrite8(const UKE_CAM_SENSOR_INFO *s, uke_u8 reg, uke_u8 value, UKE_CCI_SEQ *out)
{
    if (s == 0 || s->AddrBytes != 1) {
        return 0;
    }
    return UkeCamBuildSequence(s->Addr7, 1, 0, reg, value, 1, 0, out);
}

int UkeCamBuildRead8(const UKE_CAM_SENSOR_INFO *s, uke_u8 reg, uke_u8 bytes, UKE_CCI_SEQ *out)
{
    if (s == 0 || s->AddrBytes != 1) {
        return 0;
    }
    return UkeCamBuildSequence(s->Addr7, 1, 1, reg, 0, 0, bytes, out);
}

int UkeCamBuildIdRead(const UKE_CAM_SENSOR_INFO *s, UKE_CCI_SEQ *out)
{
    if (s == 0 || out == 0) {
        return 0;
    }
    if (s->PageReg != 0) {
        return UkeCamBuildRead8(s, (uke_u8)s->IdReg, s->IdLen, out);
    }
    if (s->AddrBytes == 2) {
        return UkeCamBuildRead16(s, s->IdReg, s->IdLen, out);
    }
    return UkeCamBuildRead8(s, (uke_u8)s->IdReg, s->IdLen, out);
}

void UkeCamUnpackCciRead3(uke_u32 word0, uke_u8 *outSidEcho, uke_u8 outBytes[3])
{
    if (outSidEcho != 0) {
        *outSidEcho = (uke_u8)(word0 & 0xFFU);
    }
    if (outBytes != 0) {
        outBytes[0] = (uke_u8)((word0 >> 8)  & 0xFFU);
        outBytes[1] = (uke_u8)((word0 >> 16) & 0xFFU);
        outBytes[2] = (uke_u8)((word0 >> 24) & 0xFFU);
    }
}

uke_u32 UkeCamIdValue(const uke_u8 *id, uke_u8 len)
{
    uke_u32 value = 0;
    uke_u8 i;
    if (id == 0) {
        return 0;
    }
    for (i = 0; i < len && i < 4; ++i) {
        value = (value << 8) | id[i];
    }
    return value;
}

int UkeCamCheckChipId(const UKE_CAM_SENSOR_INFO *s, const uke_u8 *id, uke_u8 len)
{
    uke_u32 value;
    if (s == 0 || id == 0 || len < s->IdLen) {
        return 0;
    }
    value = UkeCamIdValue(id, s->IdLen);
    return ((value & s->IdMask) == (s->IdExpected & s->IdMask)) ? 1 : 0;
}

/*
 * Live-proven rear OV13B10 bring-up stage order:
 *   5 RPMh VRM rails (2 ms settle) -> GPIO79 VANA HIGH (1 ms ramp)
 *   -> MMCX/MXC NOM floor (0x100, NEVER dropped) -> GCC/CAMCC clocks + MCLK0/CCI0 pinmux (2 ms)
 *   -> GPIO14 RESET HIGH (10 ms settle) -> CCI0 M1 Q1 READ_ID (0x300A -> 0x560D42).
 */
static const UKE_CAM_POWER_STAGE g_UkeCamPowerStages[] = {
    { UKE_CAM_STEP_IDLE,          UKE_CAM_POWER_NONE,      0,               0,                      0U,       0U,       0U,                        0U, -1, 0U     },
    { UKE_CAM_STEP_RAIL_VIO,      UKE_CAM_POWER_PMIC_RAIL, "cam_vio",       "ldob20",               1800000U, 1800000U, UKE_PMIC5_LDO_MODE_NPM,    1U, -1, 0U     },
    { UKE_CAM_STEP_RAIL_VDIG,     UKE_CAM_POWER_PMIC_RAIL, "cam_vdig",      "ldoe6",                1200000U, 1200000U, UKE_PMIC5_LDO_MODE_NPM,    1U, -1, 0U     },
    { UKE_CAM_STEP_RAIL_V_CUSTOM1,UKE_CAM_POWER_PMIC_RAIL, "cam_v_custom1", "smpb2",                1256000U, 1256000U, UKE_PMIC5_FTSMPS_MODE_NPM, 0U, -1, 0U     },
    { UKE_CAM_STEP_RAIL_VAF,      UKE_CAM_POWER_PMIC_RAIL, "cam_vaf",       "ldob14",               2800000U, 2800000U, UKE_PMIC5_LDO_MODE_NPM,    1U, -1, 0U     },
    { UKE_CAM_STEP_RAIL_BOB,      UKE_CAM_POWER_PMIC_RAIL, "cam_bob",       "bobb1",                3296000U, 3296000U, UKE_PMIC5_BOB_MODE_AUTO,   0U, -1, 2000U  },
    { UKE_CAM_STEP_RAIL_VANA,     UKE_CAM_POWER_GPIO_LDO,  "cam_vana",      "camera_wide_avdd_ldo", 2800000U, 2800000U, 0U,                        1U, 79, 1000U  },
    { UKE_CAM_STEP_MMCX_FLOOR,    UKE_CAM_POWER_ARC_FLOOR, "mmcx",          "mmcx.lvl",             0U,       0U,       UKE_ARC_VLVL_NOM,          0U, -1, 0U     },
    { UKE_CAM_STEP_MCLK,          UKE_CAM_POWER_CLOCK,     "cam_clk",       "cam_cc_mclk0_clk",     0U,       0U,       0U,                        1U, 64, 2000U  },
    { UKE_CAM_STEP_RESET_RELEASE, UKE_CAM_POWER_RESET,     "cam_reset",     "CAM_RESET_WIDE",       0U,       0U,       0U,                        1U, 14, 10000U },
    { UKE_CAM_STEP_PROBE,         UKE_CAM_POWER_NONE,      0,               0,                      0U,       0U,       0U,                        0U, -1, 0U     },
    { UKE_CAM_STEP_READY,         UKE_CAM_POWER_NONE,      0,               0,                      0U,       0U,       0U,                        0U, -1, 0U     },
    { UKE_CAM_STEP_ERROR,         UKE_CAM_POWER_NONE,      0,               0,                      0U,       0U,       0U,                        0U, -1, 0U     }
};

const UKE_CAM_POWER_STAGE *UkeCamPowerStage(UKE_CAM_STEP step)
{
    uke_u32 i;

    for (i = 0; i < (uke_u32)(sizeof(g_UkeCamPowerStages) /
                              sizeof(g_UkeCamPowerStages[0])); ++i) {
        if (g_UkeCamPowerStages[i].Step == step) {
            return &g_UkeCamPowerStages[i];
        }
    }
    return 0;
}

UKE_CAM_STEP UkeCamPowerNext(UKE_CAM_POWER_STATE *state)
{
    const UKE_CAM_POWER_STAGE *stage;

    if (state == 0) {
        return UKE_CAM_STEP_ERROR;
    }
    state->DelayMs = 0;
    state->DelayUs = 0;
    switch (state->Step) {
    case UKE_CAM_STEP_IDLE:
        state->Step = UKE_CAM_STEP_RAIL_VIO;
        break;
    case UKE_CAM_STEP_RAIL_VIO:
        state->Step = UKE_CAM_STEP_RAIL_VDIG;
        break;
    case UKE_CAM_STEP_RAIL_VDIG:
        state->Step = UKE_CAM_STEP_RAIL_V_CUSTOM1;
        break;
    case UKE_CAM_STEP_RAIL_V_CUSTOM1:
        state->Step = UKE_CAM_STEP_RAIL_VAF;
        break;
    case UKE_CAM_STEP_RAIL_VAF:
        state->Step = UKE_CAM_STEP_RAIL_BOB;
        break;
    case UKE_CAM_STEP_RAIL_BOB:
        state->Step = UKE_CAM_STEP_RAIL_VANA;
        state->DelayMs = 2;    /* 2 ms settle after 5 RPMh rails */
        break;
    case UKE_CAM_STEP_RAIL_VANA:
        state->Step = UKE_CAM_STEP_MMCX_FLOOR;
        state->RailsEnabled = 1;
        state->DelayMs = 1;    /* 1 ms VANA ramp (>= 100 us DTS) */
        break;
    case UKE_CAM_STEP_MMCX_FLOOR:
        if (!state->RailsEnabled) {
            state->Step = UKE_CAM_STEP_ERROR;
            state->Error = 1;
            break;
        }
        state->Step = UKE_CAM_STEP_MCLK;
        state->MmCxPinned = 1;
        break;
    case UKE_CAM_STEP_MCLK:
        if (!state->RailsEnabled || !state->MmCxPinned) {
            state->Step = UKE_CAM_STEP_ERROR;
            state->Error = 1;
            break;
        }
        state->Step = UKE_CAM_STEP_RESET_RELEASE;
        state->ClockEnabled = 1;
        state->DelayMs = 2;    /* 2 ms MCLK settle */
        break;
    case UKE_CAM_STEP_RESET_RELEASE:
        state->Step = UKE_CAM_STEP_PROBE;
        state->ResetReleased = 1;
        state->DelayMs = 10;   /* 10 ms after RESET deassert (OV13B10 >= 5 ms) */
        break;
    case UKE_CAM_STEP_PROBE:
        if (!state->RailsEnabled || !state->MmCxPinned ||
            !state->ClockEnabled || !state->ResetReleased) {
            state->Step = UKE_CAM_STEP_ERROR;
            state->Error = 1;
            break;
        }
        state->Step = UKE_CAM_STEP_READY;
        break;
    case UKE_CAM_STEP_READY:
    case UKE_CAM_STEP_ERROR:
        break;
    default:
        state->Step = UKE_CAM_STEP_ERROR;
        state->Error = 1;
        break;
    }
    stage = UkeCamPowerStage(state->Step);
    state->DelayUs = (stage != 0) ? stage->RampUs : 0U;
    return state->Step;
}

static uke_u32 UkeCamAlign(uke_u32 value, uke_u32 alignment)
{
    return (value + alignment - 1U) & ~(alignment - 1U);
}

int UkeCamComputeFrame(uke_u16 width, uke_u16 height, uke_u8 bitDepth,
                       uke_u8 lanes, UKE_CAM_FRAME *out)
{
    uke_u32 stride;
    if (out == 0 || width == 0 || height == 0 ||
        (bitDepth != 8 && bitDepth != 10 && bitDepth != 12) ||
        (lanes != 1 && lanes != 2 && lanes != 4)) {
        return 0;
    }
    stride = ((uke_u32)width * bitDepth + 7U) / 8U;
    out->Width = width;
    out->Height = height;
    out->BitDepth = bitDepth;
    out->Lanes = lanes;
    out->RawStride = UkeCamAlign(stride, 16U);
    out->RawBytes = out->RawStride * height;
    out->Nv12Stride = UkeCamAlign(width, 16U);
    out->Nv12Bytes = out->Nv12Stride * height * 3U / 2U;
    return 1;
}

int UkeCamSidAllowed(uke_u32 sid, uke_u32 mask)
{
    if (sid == UKE_CAM_SMMU_IFE_SID && mask == UKE_CAM_SMMU_IFE_MASK) {
        return 1;
    }
    if (mask != 0U) {
        return 0;
    }
    return (sid == UKE_CAM_SMMU_CDM_SID ||
            sid == UKE_CAM_SMMU_CRE_SID ||
            sid == UKE_CAM_SMMU_ICP_SID) ? 1 : 0;
}
