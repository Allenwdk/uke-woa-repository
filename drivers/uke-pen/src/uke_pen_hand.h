/* SPDX-License-Identifier: MIT */
#pragma once

/*
 * uke_pen_hand.h - Android-verified Novatek THP type-3 "stylus hand packet"
 * (subtype 0x1D) parser for the Xiaomi Pad 7 (uke) active pen.
 *
 * Ground truth: libtouchreport.so + o82_nova_thp_config.ini (RE 2026-12-03,
 * verified against 661 real Pad 7 0x1D hand frames and 3,043 Android frames).
 *
 * Layout inside the 5432-byte THP raw frame F (all offsets relative to F):
 *
 *   F + 0x138        u8    THP subtype (0x1D = stylus hand packet)
 *   F + 0x140        ...   hand packet P, 0xF38 bytes
 *   F + 0x144 (P+04) u16LE hardware tip marker (0x0000 = hover, 0x0010 = contact)
 *   F + 0x150 (P+10) u8    stylus_in_hover (1 = hover, 0 = tip contact)
 *   F + 0x164 (P+24) s16LE A1  40x12  TIP X  (40 rows x 12 coarse Y-bands, 960 B)
 *   F + 0x524        s16LE A2   8x60  TIP Y  ( 8 coarse X-bands x 60 cols, 960 B)
 *   F + 0x8E4        s16LE A3  40x12  RING X (40 rows x 12 coarse Y-bands, 960 B)
 *   F + 0xCA4        s16LE A4   8x60  RING Y ( 8 coarse X-bands x 60 cols, 960 B)
 *
 * Coordinate mapping (portrait sensor -> Windows landscape digitizer):
 *   tipPortX in 0..21359 (40ch default_mapping_x * 10)
 *   tipPortY in 0..31999 (60ch default_mapping_y * 10)
 *   winX     = tipPortY
 *   winY     = 21359 - tipPortX
 *
 * Tilt mapping (M80p piecewise-linear LUT, portrait -> Windows landscape):
 *   diffX    = ringPortX - tipPortX, diffY = ringPortY - tipPortY
 *   winTiltX = clamp(tiltPortY, -60, +60)
 *   winTiltY = clamp(-tiltPortX, -60, +60)
 *
 * Pure integer C with no OS dependencies or floating point: builds identically
 * in the ARM64 kernel driver and x64 host tests.
 */

#include "uke_pen_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* THP raw frame geometry (libtouchreport.so + o82_nova_thp_config.ini). */
#define UKE_PEN_HAND_RAW_FRAME_SIZE   5432U
#define UKE_PEN_HAND_SUBTYPE_OFFSET   0x138U
#define UKE_PEN_HAND_SUBTYPE          0x1DU   /* UKE_TOUCH_PEN_SUBTYPE_HAND */
#define UKE_PEN_HAND_PACKET_OFFSET    0x140U
#define UKE_PEN_HAND_PACKET_SIZE      0xF38U
#define UKE_PEN_HAND_PACKET_END \
    (UKE_PEN_HAND_PACKET_OFFSET + UKE_PEN_HAND_PACKET_SIZE)   /* 0x1078 */
#define UKE_PEN_HAND_HEADER_SIZE      0x24U
#define UKE_PEN_HAND_MARKER_OFFSET \
    (UKE_PEN_HAND_PACKET_OFFSET + 0x04U)                      /* 0x144 */
#define UKE_PEN_HAND_HOVER_OFFSET \
    (UKE_PEN_HAND_PACKET_OFFSET + 0x10U)                      /* 0x150 */
#define UKE_PEN_HAND_ARRAYS_OFFSET \
    (UKE_PEN_HAND_PACKET_OFFSET + UKE_PEN_HAND_HEADER_SIZE)   /* 0x164 */

#define UKE_PEN_HAND_MARKER_HOVER     0x0000U
#define UKE_PEN_HAND_MARKER_CONTACT   0x0010U

/* Verified matrix dimensions (o82_nova_thp_config.ini lines 421-424). */
#define UKE_PEN_HAND_X_CHANNELS       40U     /* stylus_num_row1 */
#define UKE_PEN_HAND_X_BANDS          12U     /* stylus_num_col1 */
#define UKE_PEN_HAND_Y_BANDS          8U      /* stylus_num_row2 */
#define UKE_PEN_HAND_Y_CHANNELS       60U     /* stylus_num_col2 */

#define UKE_PEN_HAND_A1_ROWS          UKE_PEN_HAND_X_CHANNELS
#define UKE_PEN_HAND_A1_COLS          UKE_PEN_HAND_X_BANDS
#define UKE_PEN_HAND_A2_ROWS          UKE_PEN_HAND_Y_BANDS
#define UKE_PEN_HAND_A2_COLS          UKE_PEN_HAND_Y_CHANNELS
#define UKE_PEN_HAND_A3_ROWS          UKE_PEN_HAND_X_CHANNELS
#define UKE_PEN_HAND_A3_COLS          UKE_PEN_HAND_X_BANDS
#define UKE_PEN_HAND_A4_ROWS          UKE_PEN_HAND_Y_BANDS
#define UKE_PEN_HAND_A4_COLS          UKE_PEN_HAND_Y_CHANNELS

#define UKE_PEN_HAND_MATRIX_SAMPLES   480U     /* 40*12 == 8*60 */
#define UKE_PEN_HAND_MATRIX_BYTES     960U     /* 480 * sizeof(s16) */

#define UKE_PEN_HAND_A1_OFFSET        UKE_PEN_HAND_ARRAYS_OFFSET  /* 0x164 */
#define UKE_PEN_HAND_A2_OFFSET \
    (UKE_PEN_HAND_A1_OFFSET + UKE_PEN_HAND_MATRIX_BYTES)          /* 0x524 */
#define UKE_PEN_HAND_A3_OFFSET \
    (UKE_PEN_HAND_A2_OFFSET + UKE_PEN_HAND_MATRIX_BYTES)          /* 0x8E4 */
#define UKE_PEN_HAND_A4_OFFSET \
    (UKE_PEN_HAND_A3_OFFSET + UKE_PEN_HAND_MATRIX_BYTES)          /* 0xCA4 */
#define UKE_PEN_HAND_ARRAYS_END \
    (UKE_PEN_HAND_A4_OFFSET + UKE_PEN_HAND_MATRIX_BYTES)          /* 0x1064 */

/* Verified Android stylus thresholds (o82_nova_thp_config.ini + libtouchreport.so). */
#define UKE_PEN_HAND_UP_THRESHOLD          200   /* stylus_up_threshold (stay) */
#define UKE_PEN_HAND_ENTER_THRESHOLD       260   /* 1.3x hysteresis (enter) */
#define UKE_PEN_HAND_RING_THRESHOLD        200   /* stylus_ring_threshold */
#define UKE_PEN_HAND_BARY_CHANNEL_MIN      100   /* v[i] > 100 in [pk-2..pk+2] */

/* Confidence is reported in 0..1000 (permille). */
#define UKE_PEN_HAND_CONFIDENCE_MAX        1000U
#define UKE_PEN_HAND_DEFAULT_CONF_FULL_S3  4000U

/* Registry switch: only explicit 1/1 enables hand parsing. */
#define UKE_PEN_HAND_PARSE_DEFAULT         0U
#define UKE_PEN_HAND_PARSE_ENABLE          1U

/* Panel edge/corner calibration modes (NativeFocusPenPro UkePenStroke.h). */
#define UKE_PEN_PANEL_CALIB_NONE           0U
#define UKE_PEN_PANEL_CALIB_CSOT           1U
#define UKE_PEN_PANEL_CALIB_TIANMA         2U

typedef struct _UKE_PEN_HAND_CONFIG {
    uke_i32 up_threshold;        /* stay-present 3-ch sum threshold (default 200) */
    uke_i32 enter_threshold;     /* enter-present 3-ch sum threshold (default 260) */
    uke_i32 ring_threshold;      /* ring presence 3-ch sum threshold (default 200) */
    uke_i32 bary_min;            /* barycenter window channel floor (default 100) */
    uke_u16 x_max;               /* landscape X max (default 31999) */
    uke_u16 y_max;               /* landscape Y max (default 21359) */
    uke_u8  invert_x;            /* optional post-map X mirror (default 0) */
    uke_u8  invert_y;            /* optional post-map Y mirror (default 0) */
    uke_u8  tilt_invert_x;       /* optional tilt X negation (default 0) */
    uke_u8  tilt_invert_y;       /* optional tilt Y negation (default 0) */
    uke_u8  hover_invert;        /* optional hover polarity invert (default 0) */
    uke_u8  model;               /* acknowledged panel mode; default is legacy M80p */
    uke_u8  panel_type;          /* UKE_PEN_PANEL_CALIB_* (0=none, 1=CSOT, 2=Tianma) */
    uke_u8  reserved;
} UKE_PEN_HAND_CONFIG;

typedef struct _UKE_PEN_HAND_RESULT {
    uke_u8  valid;      /* 1 when tip passed presence gate (A1 & A2 3-ch sum) */
    uke_u8  tip;        /* 1 when valid && hover == 0 (Android contact truth) */
    uke_u8  hover;      /* 1 when packet+0x10 stylus_in_hover != 0 */
    uke_u8  ring_valid; /* 1 when A3 & A4 ring passed ring_threshold */

    uke_u16 x;          /* Windows landscape X (0..31999) */
    uke_u16 y;          /* Windows landscape Y (0..21359) */
    uke_u16 pressure;   /* always 0 here: BLE Report 5 provides pressure */
    uke_u16 confidence; /* 0..1000 diagnostic confidence from min(x_s3, y_s3) */
    uke_u16 marker;     /* packet+0x04 u16 LE (0x0000 hover, 0x0010 contact) */
    uke_u16 reserved;

    uke_i32 tilt_x;       /* Windows landscape X tilt in whole degrees (-60..+60) */
    uke_i32 tilt_y;       /* Windows landscape Y tilt in whole degrees (-60..+60) */
    uke_i32 peak;         /* largest baseline-subtracted tip peak */
    uke_i32 x_s3;         /* tip portrait-X (A1) 3-channel sum */
    uke_i32 y_s3;         /* tip portrait-Y (A2) 3-channel sum */
    uke_i32 tilt_x_centi; /* Windows landscape X tilt in 0.01 degrees (-7000..+7000) */
    uke_i32 tilt_y_centi; /* Windows landscape Y tilt in 0.01 degrees (-7000..+7000) */
} UKE_PEN_HAND_RESULT;

/* Android-verified default configuration for Xiaomi Pad 7 (uke) M80p. */
UKE_PEN_HAND_CONFIG UkePenHandDefaultConfig(void);

/* Registry gating: enabled only when PenPanelSource == 1 && PenHandParse == 1. */
uke_u8 UkePenHandParseEnabled(uke_u32 panelSourceValue, uke_u32 handParseValue);

/* Returns 1 when frame carries a complete 5432B subtype-0x1D hand packet. */
int UkePenHandValidate(const uke_u8 *frame, uke_u32 frameLen);

/* Piecewise-linear M80p tilt LUT (signed portrait coordinate diff -> degrees). */
uke_i32 UkePenHandTiltFromDiff(uke_i32 diff);

/* Centi-degree tilt LUT (signed portrait coordinate diff -> 0.01 degrees). */
uke_i32 UkePenHandTiltCentiFromDiff(uke_i32 diff, uke_u8 model);

/* NativeFocusPenPro CSOT/Tianma edge & corner calibration helpers. */
void UkePenHandCalibratePanelPoint(
    uke_u16 x,
    uke_u16 y,
    uke_u16 xMax,
    uke_u16 yMax,
    uke_u8 panelType,
    uke_u16 *outX,
    uke_u16 *outY
);

/* Stateful parse with presence hysteresis (prevPresent = 0/1 from prior hand frame). */
int UkePenHandParseEx(
    const uke_u8 *frame,
    uke_u32 frameLen,
    const UKE_PEN_HAND_CONFIG *config,
    uke_u8 prevPresent,
    UKE_PEN_HAND_RESULT *result);

/* Stateless parse (uses enter_threshold = 260). */
int UkePenHandParse(
    const uke_u8 *frame,
    uke_u32 frameLen,
    const UKE_PEN_HAND_CONFIG *config,
    UKE_PEN_HAND_RESULT *result);

#ifdef __cplusplus
}
#endif
