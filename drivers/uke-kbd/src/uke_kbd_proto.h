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

#define UKE_KBD_I2C_READ_LEN        68U
#define UKE_KBD_I2C_READ_CMD_BYTE   0x4CU
#define UKE_KBD_HID_DESC_LEN        532U
#define UKE_KBD_VID                 0x15D9U
#define UKE_KBD_PID                 0x00A3U

#define UKE_KBD_REPORT_ID_KBD       0x05U
#define UKE_KBD_REPORT_ID_MOUSE     0x02U
#define UKE_KBD_REPORT_ID_TP        0x19U
#define UKE_KBD_REPORT_ID_TP_MODE   0x1BU
#define UKE_KBD_REPORT_ID_TP_SEL    0x1CU
#define UKE_KBD_REPORT_ID_TP_CAPS   0x1DU
#define UKE_KBD_REPORT_ID_TP_HQA    0x1EU
#define UKE_KBD_REPORT_ID_CONS      0x06U

#define UKE_KBD_REPORT_LEN_KBD      9U
#define UKE_KBD_REPORT_LEN_MOUSE    8U
#define UKE_KBD_REPORT_LEN_TP       21U
#define UKE_KBD_REPORT_LEN_TP_PTP   23U
#define UKE_KBD_REPORT_LEN_CONS     3U
#define UKE_KBD_TP_CAPS_FEAT_LEN    2U
#define UKE_KBD_TP_HQA_FEAT_LEN     257U
#define UKE_KBD_TP_FEATURE_LEN      258U
#define UKE_KBD_TP_MODE_FEAT_LEN    2U
#define UKE_KBD_MAX_REPORT_LEN      258U

#define UKE_KBD_TP_INPUT_MODE_MOUSE 0x00U
#define UKE_KBD_TP_INPUT_MODE_PTP   0x03U

#define UKE_KBD_CAPS_LED_CMD        0x2EU
#define UKE_KBD_CAPS_LED_ON         0xFDU
#define UKE_KBD_CAPS_LED_OFF        0xFCU

#define UKE_KBD_I2C_FRAME_HDR_LEN   3U
#define UKE_KBD_I2C_CMD_WRITE_LEN   67U

/* Nanosic 803 ROM bootloader over I2C 0x4C (command prefix 0x5C) */
#define UKE_KBD_BOOT_I2C_PREFIX     0x5CU
#define UKE_KBD_BOOT_CMD_READ_ID    0x04U
#define UKE_KBD_BOOT_CMD_STATUS     0x05U
#define UKE_KBD_BOOT_CMD_HEADER     0x06U
#define UKE_KBD_BOOT_CMD_DATA       0x07U
#define UKE_KBD_BOOT_CMD_FINISH     0x08U
#define UKE_KBD_BOOT_CMD_START      0x09U
#define UKE_KBD_BOOT_EXPECTED_ID    0xC8U

#define UKE_KBD_FW_SLICE_OFFSET     0x7FC0U
#define UKE_KBD_FW_HDR_LEN          64U
#define UKE_KBD_BOOT_HDR_PAYLOAD    65U
#define UKE_KBD_BOOT_HDR_I2C_LEN    66U
#define UKE_KBD_BOOT_DATA_MAX_CHUNK 503U
#define UKE_KBD_BOOT_DATA_PAYLOAD   512U
#define UKE_KBD_BOOT_DATA_I2C_LEN   513U

#define UKE_KBD_WIRE_LEN_KBD        9U
#define UKE_KBD_WIRE_LEN_MOUSE      8U
#define UKE_KBD_WIRE_LEN_TP         21U
#define UKE_KBD_WIRE_LEN_CONS       5U
#define UKE_KBD_WIRE_LEN_V16        16U
#define UKE_KBD_WIRE_LEN_V32        32U

#define UKE_KBD_PKT_VENDOR_16       0x22U
#define UKE_KBD_PKT_VENDOR_32       0x23U
#define UKE_KBD_PKT_VENDOR_64_1     0x24U
#define UKE_KBD_PKT_VENDOR_64_2     0x26U

extern const uke_u8 g_UkeKbdHidDescriptor[UKE_KBD_HID_DESC_LEN];

typedef struct _UKE_KBD_PARSED_REPORT {
    uke_u8  ReportId;
    uke_u32 ReportLength;
    uke_u8  Data[UKE_KBD_TP_FEATURE_LEN];
} UKE_KBD_PARSED_REPORT;

typedef struct _UKE_KBD_VENDOR_INFO {
    uke_u8  HasPogoStatus;
    uke_u8  PogoRawStatus;
    uke_u8  Connected;
    uke_u8  PogoOk;
    uke_u8  Power;
    uke_u8  ScreenActive;
    uke_u8  HasHallStatus;
    uke_u8  HallNear;
    uke_u8  HasFwVersion;
    uke_u32 FwVersionHdr;
    uke_u8  HasKbdVersion;
    uke_u16 KbdVersion;
    uke_u16 TpVersion;
    uke_u8  HasLedAck;
    uke_u8  LedAckVal;
} UKE_KBD_VENDOR_INFO;

int UkeKbdValidateFrameHeader(const uke_u8 *rawBuf, uke_u32 rawLen);
int UkeKbdParseI2cFrameNext(
    const uke_u8 *rawBuf,
    uke_u32 rawLen,
    uke_u32 *ioOffset,
    UKE_KBD_PARSED_REPORT *outReport,
    UKE_KBD_VENDOR_INFO *ioVendorInfo
);
void UkeKbdBuildVersionQueryCmd(uke_u8 *outBuf, uke_u32 outBufCap);
int UkeKbdBuildHostCmd1(
    uke_u8 *outBuf,
    uke_u32 outBufCap,
    uke_u8 dst,
    uke_u8 target,
    uke_u8 cmd,
    uke_u8 val
);

int UkeKbdParseI2cPacket(
    const uke_u8 *rawBuf,
    uke_u32 rawLen,
    UKE_KBD_PARSED_REPORT *outReport
);

typedef struct _UKE_KBD_TP_MOUSE_STATE {
    uke_u8  Active;
    uke_u8  TrackedId;
    uke_u8  PrevContactCount;
    uke_u8  PrevButtons;
    uke_u16 PrevX;
    uke_u16 PrevY;
    uke_u16 PrevY2;
    int     RemX;
    int     RemY;
    int     RemScroll;
    uke_u32 TapStartMs;
    uke_u32 TapTotalDist;
    uke_u8  TapMaxFingers;
    uke_u8  TapEligible;
} UKE_KBD_TP_MOUSE_STATE;

int UkeKbdBuildFeatureReport(
    uke_u8 reportId,
    uke_u8 tpInputMode,
    uke_u8 tpSelectiveFlags,
    uke_u8 *outBuf,
    uke_u32 outBufCap,
    uke_u32 *outBytesWritten
);

int UkeKbdBuildPtpReport(
    const uke_u8 *rawTp21,
    uke_u16 scanTime100us,
    uke_u8 *outBuf,
    uke_u32 outBufCap
);

int UkeKbdSynthMouseFromTp(
    UKE_KBD_TP_MOUSE_STATE *state,
    const uke_u8 *rawTp21,
    uke_u32 nowMs,
    uke_u8 *outMouse8,
    uke_u8 *outTapClickMask
);

typedef struct _UKE_KBD_FN_STATE {
    uke_u8  FnDown;
    uke_u8  PrevSpaceAction;
    uke_u8  CapsKeyDown;
} UKE_KBD_FN_STATE;

#define UKE_KBD_HID_KEY_FN          0x71U
#define UKE_KBD_HID_KEY_BACKSPACE   0x2AU
#define UKE_KBD_HID_KEY_SPACE       0x2CU
#define UKE_KBD_HID_KEY_CAPSLOCK    0x39U
#define UKE_KBD_HID_KEY_HOME        0x4AU
#define UKE_KBD_HID_KEY_PAGEUP      0x4BU
#define UKE_KBD_HID_KEY_DELETE      0x4CU
#define UKE_KBD_HID_KEY_END         0x4DU
#define UKE_KBD_HID_KEY_PAGEDOWN    0x4EU
#define UKE_KBD_HID_KEY_RIGHT       0x4FU
#define UKE_KBD_HID_KEY_LEFT        0x50U
#define UKE_KBD_HID_KEY_DOWN        0x51U
#define UKE_KBD_HID_KEY_UP          0x52U

uke_u8 UkeKbdStepBacklightLevel(uke_u8 curLevel, int dir);

int UkeKbdFilterKeyReport(
    UKE_KBD_FN_STATE *state,
    uke_u8 *kbdRep9,
    uke_u8 *outCycleBacklight,
    uke_u8 *outCapsReleased
);

int UkeKbdParseLedOutputReport(
    uke_u8 reportId,
    const uke_u8 *buf,
    uke_u32 len,
    uke_u8 *outCapsOn
);

uke_u32 UkeKbdComputeBootChecksum32(const uke_u8 *buf, uke_u32 len);

int UkeKbdValidateFwImage(
    const uke_u8 *fileBuf,
    uke_u32 fileLen,
    const uke_u8 **outSlice,
    uke_u32 *outBinLen
);

int UkeKbdBuildBootHeaderPkt(
    const uke_u8 *imgSlice,
    uke_u32 binLen,
    uke_u8 *outI2cBuf,
    uke_u32 outBufCap
);

int UkeKbdBuildBootDataPkt(
    const uke_u8 *binData,
    uke_u32 binLen,
    uke_u32 offset,
    uke_u8 *outI2cBuf,
    uke_u32 outBufCap,
    uke_u32 *outChunkLen
);
