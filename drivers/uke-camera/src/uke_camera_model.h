/* SPDX-License-Identifier: MIT */
#pragma once

/*
 * uke_camera_model.h - hardware model for the Xiaomi Pad 7 (SM7675 / Cliffs / uke)
 * camera control-plane driver.
 *
 * Rear OV13B10 bring-up values are live-proven on Pad 7 silicon
 * (CCI_VER=0x10070000, SENS_ID=0x560D42, w0=0x420D5621, SID=0x10 on CCI0 M1 Q1).
 * This file is OS-independent pure C so it builds and tests on x64 and ARM64 KMDF.
 */

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
typedef UINT64 uke_u64;
typedef INT16  uke_i16;
typedef INT32  uke_i32;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
typedef int16_t  uke_i16;
typedef int32_t  uke_i32;
#endif

/* Fixed frame lengths of the two currently exposed Windows preview streams. */
#define UKE_CAM_REAR_PREVIEW_FRAME_LINES  3196U
#define UKE_CAM_FRONT_PREVIEW_FRAME_LINES 2608U
#define UKE_CAM_ANALOG_GAIN_MAX_Q8       0x0F80U
#define UKE_CAM_REAR_TOTAL_GAIN_MAX_Q8   0x110FU
#define UKE_CAM_EXPOSURE_MAX_WRITES      13U

typedef struct _UKE_CAM_EXPOSURE_WRITE {
    uke_u16 Address;
    uke_u8 Value;
} UKE_CAM_EXPOSURE_WRITE;

uke_u32 UkeCamBuildPreviewExposure(uke_u32 isFront, uke_u32 lines, uke_u32 gainQ8,
                                  UKE_CAM_EXPOSURE_WRITE writes[UKE_CAM_EXPOSURE_MAX_WRITES]);

/* ---- Camera subsystem register bases (uke-cliffs7-board.dts & ClockDxe_rev57) ---- */
#define UKE_CAM_CCI0_BASE             0x0AC15000U
#define UKE_CAM_CCI0_SIZE             0x00001000U
#define UKE_CAM_CCI0_IRQ_GSI          0x1CAU          /* DT SPI 0x1AA + 32 */
#define UKE_CAM_CCI1_BASE             0x0AC16000U
#define UKE_CAM_CCI1_IRQ_GSI          0x1CBU          /* DT SPI 0x1AB + 32 */

#define UKE_CAM_CCI0_HW_VER_PROVEN    0x10070000U     /* Live-verified on Pad 7 */

/*
 * CSIPHY index conflict (recorded for future streaming stage):
 * uke-sm8635-camera-sensor.dtsi qcom,cam-sensor0 declares csiphy-sd-index = <1>
 * (CSIPHY1 @ 0x0ACE6000, IRQ GSI 0x1FE) while earlier notes recorded CSIPHY0
 * (0x0ACE4000, IRQ GSI 0x1FD). Control plane does not touch CSIPHY.
 */
#define UKE_CAM_CSIPHY0_BASE          0x0ACE4000U
#define UKE_CAM_CSIPHY0_IRQ_GSI       0x1FDU          /* DT SPI 0x1DD + 32 */
#define UKE_CAM_CSIPHY1_BASE          0x0ACE6000U
#define UKE_CAM_CSIPHY1_IRQ_GSI       0x1FEU          /* DT SPI 0x1DE + 32 */
#define UKE_CAM_CSIPHY4_BASE          0x0ACEC000U
#define UKE_CAM_CSIPHY4_IRQ_GSI       0x09AU          /* DT SPI 0x07A + 32 */

#define UKE_CAM_CSID0_BASE            0x0ACB7000U
#define UKE_CAM_CSID0_IRQ_GSI         0x1CDU          /* DT SPI 0x1AD + 32 */
#define UKE_CAM_CSID1_BASE            0x0ACB9000U
#define UKE_CAM_CSID1_IRQ_GSI         0x1CEU          /* DT SPI 0x1AE + 32 */

#define UKE_CAM_IFE0_BASE             0x0AC62000U
#define UKE_CAM_IFE0_SIZE             0x0000F000U
#define UKE_CAM_IFE0_IRQ_GSI          0x27AU          /* DT SPI 0x25A + 32 */
#define UKE_CAM_IFE1_BASE             0x0AC71000U
#define UKE_CAM_IFE1_IRQ_GSI          0x27CU          /* DT SPI 0x25C + 32 */

#define UKE_CAM_CPAS_BASE             0x0AC13000U
#define UKE_CAM_CAMCC_BASE            0x0ADE0000U
#define UKE_CAM_CAMCC_SIZE            0x00020000U
#define UKE_CAM_GCC_CAM_PAGE_BASE     0x00126000U     /* GCC + 0x26000 page */
#define UKE_CAM_GCC_CAM_PAGE_SIZE     0x00001000U
#define UKE_CAM_GCC_QUP1_S0_PAGE_BASE 0x0011E000U     /* GCC + 0x1E000 page (wrap1_s0 CBCR/RCG) */
#define UKE_CAM_GCC_QUP1_S0_PAGE_SIZE 0x00001000U
#define UKE_CAM_GCC_QUP1_WR_PAGE_BASE 0x00123000U     /* GCC + 0x23000 page (wrap1 AHB/core CBCRs) */
#define UKE_CAM_GCC_QUP1_WR_PAGE_SIZE 0x00001000U
#define UKE_CAM_GCC_VOTE_PAGE_BASE    0x00152000U     /* GCC + 0x52000 page (APCS vote2 @ +0x10) */
#define UKE_CAM_GCC_VOTE_PAGE_SIZE    0x00001000U
#define UKE_CAM_QUP1_SE0_BASE         0x00880000U     /* QUPv3_1 SE0 GENI I2C (HLOS 1st page) */
#define UKE_CAM_QUP1_SE0_SIZE         0x00001000U
#define UKE_CAM_APPS_SMMU_BASE        0x15000000U     /* apps_smmu (QSMMUv500, 1 MiB covers GR0/GR1/CBs) */
#define UKE_CAM_APPS_SMMU_SIZE        0x00100000U
#define UKE_CAM_QUP1_SMMU_SID         0x00000423U     /* DTS qcom,qupv3_1_geni_se iommus SID 0x423 */
#define UKE_CAM_TLMM_BASE             0x0F100000U
#define UKE_CAM_TLMM_SIZE             0x000B3000U
#define UKE_CAM_CMDDB_BASE            0x81C60000U
#define UKE_CAM_CMDDB_SIZE            0x00020000U
#define UKE_CAM_APPS_RSC_BASE         0x17A20000U
#define UKE_CAM_APPS_RSC_SIZE         0x00010000U

#define UKE_CAM_SMMU_IFE_SID          0x0800U
#define UKE_CAM_SMMU_IFE_MASK         0x0020U
#define UKE_CAM_SMMU_CDM_SID          0x1860U
#define UKE_CAM_SMMU_CRE_SID          0x18E0U
#define UKE_CAM_SMMU_ICP_SID          0x1820U

/* ---- CCI register offsets (camera-kernel cam_cci_hwreg.h & live CCI0 probe) ---- */
#define UKE_CCI_HW_VERSION            0x0000U
#define UKE_CCI_RESET_CMD             0x0004U
#define UKE_CCI_QUEUE_START           0x0008U
#define UKE_CCI_M0_SCL_CTL            0x0100U
#define UKE_CCI_M0_SDA_CTL_0          0x0104U
#define UKE_CCI_M0_SDA_CTL_1          0x0108U
#define UKE_CCI_M0_SDA_CTL_2          0x010CU
#define UKE_CCI_M0_MISC_CTL           0x0110U
#define UKE_CCI_M0_STATUS             0x0114U
#define UKE_CCI_M0_READ_DATA          0x0118U
#define UKE_CCI_M0_READ_BUF_LEVEL     0x011CU
#define UKE_CCI_M0_RD_THRESH          0x0120U
#define UKE_CCI_M0_Q0_EXEC_WORDS      0x0300U
#define UKE_CCI_M0_Q0_CUR_WORDS       0x0304U
#define UKE_CCI_M0_Q0_REPORT_STATUS   0x030CU
#define UKE_CCI_M0_Q0_LOAD_DATA       0x0310U
#define UKE_CCI_IRQ_GLOBAL_CLEAR      0x0C00U
#define UKE_CCI_IRQ_MASK_0            0x0C04U
#define UKE_CCI_IRQ_CLEAR_0           0x0C08U
#define UKE_CCI_IRQ_STATUS_0          0x0C0CU
#define UKE_CCI_IRQ_MASK_1            0x0C10U
#define UKE_CCI_IRQ_CLEAR_1           0x0C14U
#define UKE_CCI_IRQ_STATUS_1          0x0C18U
#define UKE_CCI_IRQ_MASK_0_RMSK       0x7FFF7FF7U
#define UKE_CCI_IRQ_MASK_1_RMSK       0x00DD0000U

#define UKE_CCI_RESET_ALL_RMSK        0x0F73F3F7U
#define UKE_CCI_M0_RESET_RMSK         0x000003F1U
#define UKE_CCI_M1_RESET_RMSK         0x0003F001U
#define UKE_CCI_RD_THRESH_VAL         0x00000030U

#define UKE_CCI_IRQ_M0_RD_DONE        0x00000001U
#define UKE_CCI_IRQ_M0_Q0_REPORT      0x00000010U
#define UKE_CCI_IRQ_M0_Q0_NACK        0x08000000U
#define UKE_CCI_IRQ_M1_RD_DONE        0x00001000U
#define UKE_CCI_IRQ_M1_Q0_REPORT      0x00010000U
#define UKE_CCI_IRQ_M1_Q1_REPORT      0x00100000U
#define UKE_CCI_IRQ_M1_Q0_NACK        0x20000000U
#define UKE_CCI_IRQ_M1_Q1_NACK        0x40000000U
#define UKE_CCI_IRQ_M0_ERROR          0x18000EE6U
#define UKE_CCI_IRQ_M1_ERROR          0x60EE6000U
#define UKE_CCI_IRQ_RST_DONE_ACK      0x01000000U

#define UKE_CCI_MASTER_COUNT          2U
#define UKE_CCI_QUEUES_PER_MASTER     2U
#define UKE_CCI_READ_QUEUE_DEFAULT    1U              /* Proven live: Master 1 Queue 1 */

typedef enum {
    UKE_CCI_REG_SCL_CTL = 0,
    UKE_CCI_REG_SDA_CTL_0,
    UKE_CCI_REG_SDA_CTL_1,
    UKE_CCI_REG_SDA_CTL_2,
    UKE_CCI_REG_MISC_CTL,
    UKE_CCI_REG_STATUS,
    UKE_CCI_REG_READ_DATA,
    UKE_CCI_REG_READ_BUF_LEVEL,
    UKE_CCI_REG_RD_THRESH,
    UKE_CCI_REG_QUEUE_EXEC_WORDS,
    UKE_CCI_REG_QUEUE_LOAD_DATA,
    UKE_CCI_REG_QUEUE_REPORT_STATUS
} UKE_CCI_REG;

/* All helpers return 0 for an invalid master, queue or register. */
uke_u32 UkeCamCciRegOffset(uke_u8 master, uke_u8 queue, UKE_CCI_REG reg);
uke_u32 UkeCamCciQueueStartBit(uke_u8 master, uke_u8 queue);
uke_u32 UkeCamCciReportIrq(uke_u8 master, uke_u8 queue);
uke_u32 UkeCamCciRdDoneIrq(uke_u8 master);
uke_u32 UkeCamCciErrorIrq(uke_u8 master);
uke_u32 UkeCamCciNackIrq(uke_u8 master, uke_u8 queue);
uke_u32 UkeCamCciResetMask(uke_u8 master);

/* ---- CCI command opcodes (cam_cci_dev.h enum cam_cci_i2c_cmd_type) ---- */
#define UKE_CCI_CMD_SET_PARAM         1U
#define UKE_CCI_CMD_WAIT              2U
#define UKE_CCI_CMD_LOCK              6U
#define UKE_CCI_CMD_UNLOCK            7U
#define UKE_CCI_CMD_WRITE             9U
#define UKE_CCI_CMD_READ              10U
#define UKE_CCI_CMD_WRITE_DIS_P       11U

typedef struct _UKE_CCI_TIMING {
    uke_u16 Tbuf;
    uke_u16 ThdSta;
    uke_u16 ThdDat;
    uke_u16 TsuSta;
    uke_u16 TsuSto;
    uke_u16 Tlow;
    uke_u16 Thigh;
    uke_u8  Tsp;
    uke_u8  TrdHld;
    uke_u8  SclStretchEn;
} UKE_CCI_TIMING;

/* 100 kHz Standard Mode (live-proven @ 37.5 MHz CCI0 clk) & 400 kHz Fast Mode */
extern const UKE_CCI_TIMING g_UkeCciStdTiming;
extern const UKE_CCI_TIMING g_UkeCciFastTiming;

/* ---- Proven PMIC5 VRM rails & MMCX ARC floor ---- */
#define UKE_PMIC5_LDO_MODE_NPM        7U
#define UKE_PMIC5_FTSMPS_MODE_NPM     7U
#define UKE_PMIC5_BOB_MODE_AUTO       2U
#define UKE_ARC_VLVL_NOM              0x0100U         /* Display-safe MMCX/MXC floor */

#define UKE_CAM_REAR_RAIL_COUNT       5U
#define UKE_CAM_FRONT_RAIL_COUNT      4U
#define UKE_CAM_OV13B10_SID_PRIMARY   0x10U
#define UKE_CAM_OV13B10_SID_ALT       0x36U
#define UKE_CAM_OV08D10_SID_PRIMARY   0x10U           /* OS4 odm.img 0x20 >> 1 = 0x10 */
#define UKE_CAM_OV08D10_SID_ALT1      0x36U           /* 8-bit 0x6C alt strap (NACK fallback) */
#define UKE_CAM_OV08D10_SID_ALT2      0x20U           /* DTS reg=<0x20> (NACK fallback) */
#define UKE_CAM_OV08D10_ID_EXPECTED   0x00560847U     /* Live-proven Pad 7 silicon: reg 0x00..0x02 = 56 08 47 (id4=0x56084700) */

typedef struct _UKE_CAM_VRM_RAIL_SPEC {
    const char *Tag;
    const char *CmdDbName;
    const char *SupplyName;
    uke_u32     ExpectedAddr;
    uke_u32     Millivolts;
    uke_u32     Pmic5Mode;
    uke_u8      Dedicated;      /* 1 = safe to vote EN=0 on unwind; 0 = SHARED/PROXY -> NEVER EN=0! */
} UKE_CAM_VRM_RAIL_SPEC;

extern const UKE_CAM_VRM_RAIL_SPEC g_UkeCamRearVrmRails[UKE_CAM_REAR_RAIL_COUNT];
extern const UKE_CAM_VRM_RAIL_SPEC g_UkeCamFrontVrmRails[UKE_CAM_FRONT_RAIL_COUNT];

/* ---- Sensor identity ---- */
typedef enum {
    UKE_CAM_BUS_CCI = 0,
    UKE_CAM_BUS_QUP_I2C = 1
} UKE_CAM_BUS;

typedef struct _UKE_CAM_SENSOR_INFO {
    const char *Name;
    UKE_CAM_BUS Bus;
    uke_u8  CciMaster;          /* 0/1 for CCI */
    uke_u8  Addr7;              /* primary 7-bit I2C address */
    uke_u8  AltAddr7;           /* optional fallback 7-bit SID on NACK (0 = none) */
    uke_u8  AddrBytes;          /* register address width: 2 or 1 */
    uke_u8  PageReg;            /* 8-bit page register or 0 */
    uke_u8  PageValue;          /* page used for chip id */
    uke_u16 IdReg;
    uke_u8  IdLen;
    uke_u32 IdExpected;
    uke_u32 IdMask;
    uke_u8  CsiphyIndex;
    uke_u32 CsiphyBase;
    uke_u32 CsiphyIrq;
    uke_u8  CsidIndex;
    uke_u32 CsidBase;
    uke_u32 CsidIrq;
    uke_u8  IfeIndex;
    uke_u32 IfeBase;
    uke_u32 IfeIrq;
    uke_u16 ResetGpio;
    uke_u16 AvddGpio;
    uke_u16 MclkGpio;
    uke_u8  MclkIndex;
    uke_i16 Roll;
    uke_i16 Pitch;
    uke_i16 Yaw;
    uke_u8  Lanes;
    uke_u64 LinkFreqHz;
    uke_u16 Width;
    uke_u16 Height;
    uke_u8  BitDepth;
    uke_u8  IdVerified;         /* 1 = live silicon verified */
} UKE_CAM_SENSOR_INFO;

extern const UKE_CAM_SENSOR_INFO g_UkeCamRear;
extern const UKE_CAM_SENSOR_INFO g_UkeCamFront;

/* ---- CCI command encoding ---- */
typedef struct _UKE_CCI_SEQ {
    uke_u32 Words[8];
    uke_u8  Count;
} UKE_CCI_SEQ;

uke_u32 UkeCamCciSetParam(uke_u8 addr7, uke_u8 retries);
uke_u32 UkeCamCciWriteWord(uke_u8 addrBytes, uke_u16 reg, uke_u32 value, uke_u8 valueBytes);
uke_u32 UkeCamCciReadAddrWord(uke_u8 addrBytes, uke_u16 reg);
uke_u32 UkeCamCciReadWord(uke_u8 bytes);
int UkeCamBuildWrite16(const UKE_CAM_SENSOR_INFO *s, uke_u16 reg, uke_u8 value, UKE_CCI_SEQ *out);
int UkeCamBuildRead16(const UKE_CAM_SENSOR_INFO *s, uke_u16 reg, uke_u8 bytes, UKE_CCI_SEQ *out);
int UkeCamBuildRead16WithSid(uke_u8 addr7, uke_u16 reg, uke_u8 bytes, UKE_CCI_SEQ *out);
int UkeCamBuildWrite8(const UKE_CAM_SENSOR_INFO *s, uke_u8 reg, uke_u8 value, UKE_CCI_SEQ *out);
int UkeCamBuildRead8(const UKE_CAM_SENSOR_INFO *s, uke_u8 reg, uke_u8 bytes, UKE_CCI_SEQ *out);
int UkeCamBuildIdRead(const UKE_CAM_SENSOR_INFO *s, UKE_CCI_SEQ *out);

/* Unpack CCI READ_DATA word0 (byte 0 = SID echo, bytes 1..3 = big-endian sensor ID bytes). */
void UkeCamUnpackCciRead3(uke_u32 word0, uke_u8 *outSidEcho, uke_u8 outBytes[3]);

/* Returns 1 when the read ID matches the descriptor (mask applied). */
int UkeCamCheckChipId(const UKE_CAM_SENSOR_INFO *s, const uke_u8 *id, uke_u8 len);
uke_u32 UkeCamIdValue(const uke_u8 *id, uke_u8 len);

/* ---- Power/clock sequencing model ---- */
typedef enum {
    UKE_CAM_STEP_IDLE = 0,
    UKE_CAM_STEP_RAIL_VIO,         /* ldob20 1800 mV mode 7 (dedicated) */
    UKE_CAM_STEP_RAIL_VDIG,        /* ldoe6  1200 mV mode 7 (dedicated) */
    UKE_CAM_STEP_RAIL_V_CUSTOM1,   /* smpb2  1256 mV mode 7 (SHARED - never EN=0) */
    UKE_CAM_STEP_RAIL_VAF,         /* ldob14 2800 mV mode 7 (dedicated) */
    UKE_CAM_STEP_RAIL_BOB,         /* bobb1  3296 mV mode 2 (SHARED - never EN=0) */
    UKE_CAM_STEP_RAIL_VANA,        /* GPIO79 camera_wide_avdd_ldo 2.8V active-high */
    UKE_CAM_STEP_MMCX_FLOOR,       /* mmcx.lvl + mxc.lvl >= NOM (0x100) before GDSC */
    UKE_CAM_STEP_MCLK,             /* GCC AHB -> GDSC -> PLL0 -> CPAS/CCI/MCLK0 clocks + pinmux */
    UKE_CAM_STEP_RESET_RELEASE,    /* GPIO14 RESET HIGH + 10 ms settle */
    UKE_CAM_STEP_PROBE,            /* CCI0 M1 Q1 READ_ID (0x300A -> 0x560D42) */
    UKE_CAM_STEP_READY,
    UKE_CAM_STEP_ERROR
} UKE_CAM_STEP;

typedef enum {
    UKE_CAM_POWER_NONE = 0,
    UKE_CAM_POWER_PMIC_RAIL,       /* RPMh/PMIC5 VRM regulator */
    UKE_CAM_POWER_GPIO_LDO,        /* TLMM-GPIO-gated fixed LDO */
    UKE_CAM_POWER_ARC_FLOOR,       /* RPMh ARC rail voltage floor (never dropped) */
    UKE_CAM_POWER_CLOCK,
    UKE_CAM_POWER_RESET
} UKE_CAM_POWER_KIND;

typedef struct _UKE_CAM_POWER_STAGE {
    UKE_CAM_STEP       Step;
    UKE_CAM_POWER_KIND Kind;
    const char        *Supply;       /* DT regulator-names entry, or 0 */
    const char        *Regulator;    /* CmdDb resource name or GPIO LDO name, or 0 */
    uke_u32            MinUv;
    uke_u32            MaxUv;
    uke_u32            Pmic5Mode;    /* 7=NPM, 2=AUTO, 0=N/A */
    uke_u8             Dedicated;    /* 1=dedicated (safe to EN=0), 0=shared/floor (never drop) */
    uke_i16            Gpio;         /* controlling GPIO, -1 = none */
    uke_u32            RampUs;       /* enable ramp / settle delay in us */
} UKE_CAM_POWER_STAGE;

const UKE_CAM_POWER_STAGE *UkeCamPowerStage(UKE_CAM_STEP step);

typedef enum {
    UKE_CAM_OK = 0,
    UKE_CAM_ERR_ARGUMENT = -1,
    UKE_CAM_ERR_NOT_POWERED = -2,
    UKE_CAM_ERR_BAD_SEQUENCE = -3,
    UKE_CAM_ERR_ID_MISMATCH = -4,
    UKE_CAM_ERR_RAIL_DENIED = -5,
    UKE_CAM_ERR_CLOCK_DENIED = -6,
    UKE_CAM_ERR_CCI_TIMEOUT = -7,
    UKE_CAM_ERR_CCI_NACK = -8
} UKE_CAM_RESULT;

typedef struct _UKE_CAM_POWER_STATE {
    UKE_CAM_STEP Step;
    uke_u8       RailsEnabled;
    uke_u8       MmCxPinned;
    uke_u8       ClockEnabled;
    uke_u8       ResetReleased;
    uke_u32      DelayMs;
    uke_u32      DelayUs;
    uke_u8       Error;
} UKE_CAM_POWER_STATE;

UKE_CAM_STEP UkeCamPowerNext(UKE_CAM_POWER_STATE *state);

/* ---- Frame geometry ---- */
typedef struct _UKE_CAM_FRAME {
    uke_u16 Width;
    uke_u16 Height;
    uke_u8  BitDepth;
    uke_u8  Lanes;
    uke_u32 RawStride;
    uke_u32 RawBytes;
    uke_u32 Nv12Stride;
    uke_u32 Nv12Bytes;
} UKE_CAM_FRAME;

int UkeCamComputeFrame(uke_u16 width, uke_u16 height, uke_u8 bitDepth,
                       uke_u8 lanes, UKE_CAM_FRAME *out);

int UkeCamSidAllowed(uke_u32 sid, uke_u32 mask);
