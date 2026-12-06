/* SPDX-License-Identifier: MIT */
/*
 * uke_pen_hand.c - Android-verified Novatek THP type-3 (subtype 0x1D)
 * stylus hand-packet parser for the Xiaomi Pad 7 (uke).
 *
 * Implements the exact band projection, adjacent-band blending, peak+/-3
 * baseline subtraction, 260/200 3-channel hysteresis presence gate,
 * default_mapping_x/y barycenter, portrait->landscape rotation, and
 * M80p ring-vs-tip tilt LUT extracted from libtouchreport.so and
 * o82_nova_thp_config.ini.
 */
#include "uke_pen_hand.h"

/* Exact 40-channel portrait-X mapping (o82_nova_thp_config.ini default_mapping_x). */
static const uke_u16 g_UkePenMapX[UKE_PEN_HAND_X_CHANNELS] = {
    27U, 81U, 135U, 189U, 243U, 297U, 351U, 405U, 458U, 511U,
    564U, 617U, 670U, 723U, 776U, 829U, 882U, 935U, 988U, 1041U,
    1094U, 1147U, 1200U, 1253U, 1306U, 1359U, 1412U, 1465U, 1518U, 1571U,
    1624U, 1677U, 1731U, 1785U, 1839U, 1893U, 1947U, 2001U, 2055U, 2109U
};

/* Exact 60-channel portrait-Y mapping (o82_nova_thp_config.ini default_mapping_y). */
static const uke_u16 g_UkePenMapY[UKE_PEN_HAND_Y_CHANNELS] = {
    27U, 81U, 135U, 189U, 243U, 297U, 351U, 405U, 459U, 513U,
    566U, 619U, 672U, 725U, 778U, 831U, 884U, 937U, 990U, 1043U,
    1096U, 1149U, 1202U, 1255U, 1308U, 1361U, 1414U, 1467U, 1520U, 1573U,
    1626U, 1679U, 1732U, 1785U, 1838U, 1891U, 1944U, 1997U, 2050U, 2103U,
    2156U, 2209U, 2262U, 2315U, 2368U, 2421U, 2474U, 2527U, 2580U, 2633U,
    2687U, 2741U, 2795U, 2849U, 2903U, 2957U, 3011U, 3065U, 3119U, 3173U
};

/* Exact M80p/P81c tilt LUT (o82_nova_thp_config.ini stylus_coor_diff*10 -> stylus_angle). */
static const uke_i32 g_UkePenTiltM80p[6] = { 0, 450, 740, 960, 1140, 1260 };
static const uke_i32 g_UkePenTiltP81c[6] = { 0, 240, 420, 560, 660, 750 };
static const uke_i32 g_UkePenTiltAngle[6] = { 0, 15, 30, 45, 60, 70 };
static const uke_i32 g_UkePenTiltAngleCenti[6] = { 0, 1500, 3000, 4500, 6000, 7000 };

typedef struct _UKE_PEN_AXIS_PROJ {
    uke_i32 s3;
    uke_i32 peak;
    uke_i32 coord;
    uke_u32 peakCh;
    uke_u32 peakBand;
    uke_u8  valid;
} UKE_PEN_AXIS_PROJ;

static void UkePenHandClearBytes(void *buffer, uke_u32 length)
{
    uke_u8 *bytes = (uke_u8 *)buffer;
    uke_u32 i;

    for (i = 0U; i < length; ++i) {
        bytes[i] = 0U;
    }
}

static uke_u16 UkePenHandReadU16(const uke_u8 *p)
{
    return (uke_u16)((uke_u16)p[0] | ((uke_u16)p[1] << 8));
}

static uke_i32 UkePenHandReadS16(const uke_u8 *p)
{
    uke_u32 raw = (uke_u32)p[0] | ((uke_u32)p[1] << 8);

    return (raw & 0x8000U) ? (uke_i32)((uke_i32)raw - 65536) : (uke_i32)raw;
}

static uke_i32 UkePenHandClampTilt(uke_i32 tilt)
{
    if (tilt > UKE_PEN_TILT_MAX) {
        return UKE_PEN_TILT_MAX;
    }
    if (tilt < UKE_PEN_TILT_MIN) {
        return UKE_PEN_TILT_MIN;
    }
    return tilt;
}

static uke_i32 UkePenHandClampRange(uke_i32 val, uke_i32 limit)
{
    if (val < 0) {
        return 0;
    }
    if (val > limit) {
        return limit;
    }
    return val;
}

static void UkePenHandSanitizeConfig(UKE_PEN_HAND_CONFIG *config)
{
    if (config->up_threshold <= 0) {
        config->up_threshold = UKE_PEN_HAND_UP_THRESHOLD;
    }
    if (config->enter_threshold < config->up_threshold) {
        config->enter_threshold = config->up_threshold;
    }
    if (config->ring_threshold <= 0) {
        config->ring_threshold = UKE_PEN_HAND_RING_THRESHOLD;
    }
    if (config->bary_min < 0) {
        config->bary_min = 0;
    }
    if (config->x_max == 0U) {
        config->x_max = (uke_u16)UKE_PEN_X_MAX;
    }
    if (config->y_max == 0U) {
        config->y_max = (uke_u16)UKE_PEN_Y_MAX;
    }
    config->invert_x = (config->invert_x != 0U) ? 1U : 0U;
    config->invert_y = (config->invert_y != 0U) ? 1U : 0U;
    config->tilt_invert_x = (config->tilt_invert_x != 0U) ? 1U : 0U;
    config->tilt_invert_y = (config->tilt_invert_y != 0U) ? 1U : 0U;
    config->hover_invert = (config->hover_invert != 0U) ? 1U : 0U;
}

UKE_PEN_HAND_CONFIG UkePenHandDefaultConfig(void)
{
    UKE_PEN_HAND_CONFIG config;

    UkePenHandClearBytes(&config, (uke_u32)sizeof(config));
    config.up_threshold = UKE_PEN_HAND_UP_THRESHOLD;
    config.enter_threshold = UKE_PEN_HAND_ENTER_THRESHOLD;
    config.ring_threshold = UKE_PEN_HAND_RING_THRESHOLD;
    config.bary_min = UKE_PEN_HAND_BARY_CHANNEL_MIN;
    config.x_max = (uke_u16)UKE_PEN_X_MAX;
    config.y_max = (uke_u16)UKE_PEN_Y_MAX;
    return config;
}

uke_u8 UkePenHandParseEnabled(uke_u32 panelSourceValue, uke_u32 handParseValue)
{
    if (UkePenPanelSourceFromRegistry(panelSourceValue) != UKE_PEN_PANEL_SOURCE_TOUCH) {
        return 0U;
    }
    return (handParseValue == UKE_PEN_HAND_PARSE_ENABLE) ? 1U : 0U;
}

int UkePenHandValidate(const uke_u8 *frame, uke_u32 frameLen)
{
    if (frame == 0 || frameLen < UKE_PEN_HAND_RAW_FRAME_SIZE) {
        return 0;
    }
    if (frameLen < UKE_PEN_HAND_PACKET_END) {
        return 0;
    }
    if (frame[UKE_PEN_HAND_SUBTYPE_OFFSET] != UKE_PEN_HAND_SUBTYPE) {
        return 0;
    }
    return 1;
}

static uke_i32 UkePenHandModelTilt(uke_i32 diff, const uke_i32 *thresholds)
{
    uke_i32 sign = (diff < 0) ? -1 : 1;
    uke_u32 magnitude = (diff < 0) ? 0U - (uke_u32)diff : (uke_u32)diff;
    uke_i32 ad;
    uke_u32 k;

    if (magnitude == 0U) {
        return 0;
    }
    if (magnitude >= (uke_u32)thresholds[5]) {
        return sign * g_UkePenTiltAngle[5];
    }
    ad = (uke_i32)magnitude;
    for (k = 0U; k < 5U; ++k) {
        if (ad < thresholds[k + 1U]) {
            uke_i32 d0 = thresholds[k];
            uke_i32 d1 = thresholds[k + 1U];
            uke_i32 a0 = g_UkePenTiltAngle[k];
            uke_i32 a1 = g_UkePenTiltAngle[k + 1U];
            uke_i32 span = d1 - d0;
            uke_i32 angle = a0 + (((ad - d0) * (a1 - a0) + (span / 2)) / span);
            return sign * angle;
        }
    }
    return sign * g_UkePenTiltAngle[5];
}

uke_i32 UkePenHandTiltFromDiff(uke_i32 diff)
{
    return UkePenHandModelTilt(diff, g_UkePenTiltM80p);
}

static uke_i32 UkePenHandModelTiltCenti(uke_i32 diff, const uke_i32 *thresholds)
{
    uke_i32 sign = (diff < 0) ? -1 : 1;
    uke_u32 magnitude = (diff < 0) ? 0U - (uke_u32)diff : (uke_u32)diff;
    uke_i32 ad;
    uke_u32 k;

    if (magnitude == 0U) {
        return 0;
    }
    if (magnitude >= (uke_u32)thresholds[5]) {
        return sign * g_UkePenTiltAngleCenti[5];
    }
    ad = (uke_i32)magnitude;
    for (k = 0U; k < 5U; ++k) {
        if (ad < thresholds[k + 1U]) {
            uke_i32 d0 = thresholds[k];
            uke_i32 d1 = thresholds[k + 1U];
            uke_i32 a0 = g_UkePenTiltAngleCenti[k];
            uke_i32 a1 = g_UkePenTiltAngleCenti[k + 1U];
            uke_i32 span = d1 - d0;
            uke_i32 angle = a0 + (((ad - d0) * (a1 - a0) + (span / 2)) / span);
            return sign * angle;
        }
    }
    return sign * g_UkePenTiltAngleCenti[5];
}

uke_i32 UkePenHandTiltCentiFromDiff(uke_i32 diff, uke_u8 model)
{
    const uke_i32 *thresholds = (model == UKE_PEN_MODEL_P81C)
        ? g_UkePenTiltP81c : g_UkePenTiltM80p;
    return UkePenHandModelTiltCenti(diff, thresholds);
}

static uke_u32 UkePenHandCalibrateMeasuredEdge(
    uke_u32 coordinate,
    uke_u32 axisMax,
    uke_u32 panelPixels,
    uke_u32 nearInset,
    uke_u32 farInset)
{
    uke_u32 farSide = (coordinate > (axisMax / 2U)) ? 1U : 0U;
    uke_u32 distance = (farSide != 0U) ? (axisMax - coordinate) : coordinate;
    uke_u32 limit = (96U * axisMax) / panelPixels;
    uke_u32 inset = (farSide != 0U) ? farInset : nearInset;
    uke_u32 adjusted;

    if (distance >= limit || limit <= inset) {
        return coordinate;
    }
    adjusted = (distance <= inset) ? 0U : (((distance - inset) * limit) / (limit - inset));
    return (farSide != 0U) ? (axisMax - adjusted) : adjusted;
}

static uke_u32 UkePenHandCalibrateGenericEdge(
    uke_u32 coordinate,
    uke_u32 axisMax,
    uke_u32 panelPixels)
{
    uke_u32 nearLim = (48U * axisMax) / panelPixels;
    uke_u32 limit = (96U * axisMax) / panelPixels;
    uke_u32 target = (nearLim * 2U) / 5U;
    uke_u32 farSide = (coordinate > (axisMax / 2U)) ? 1U : 0U;
    uke_u32 distance = (farSide != 0U) ? (axisMax - coordinate) : coordinate;
    uke_u32 adjusted;

    if (distance >= limit || nearLim == 0U || limit <= nearLim) {
        return coordinate;
    }
    if (distance <= nearLim) {
        adjusted = (distance * target) / nearLim;
    } else {
        adjusted = target + (((distance - nearLim) * (limit - target)) / (limit - nearLim));
    }
    return (farSide != 0U) ? (axisMax - adjusted) : adjusted;
}

static uke_u32 UkePenHandBlendCornerAxis(
    uke_u32 coordinate,
    uke_u32 corrected,
    uke_u32 perpendicular,
    uke_u32 perpMax,
    uke_u32 perpPixels)
{
    uke_u32 nearLim = (48U * perpMax) / perpPixels;
    uke_u32 limit = (96U * perpMax) / perpPixels;
    uke_u32 distance = (perpendicular > (perpMax / 2U))
        ? (perpMax - perpendicular) : perpendicular;
    uke_u32 span;

    if (distance >= limit || limit <= nearLim) {
        return coordinate;
    }
    if (distance <= nearLim) {
        return corrected;
    }
    span = limit - nearLim;
    return ((coordinate * (distance - nearLim)) + (corrected * (limit - distance))) / span;
}

void UkePenHandCalibratePanelPoint(
    uke_u16 x,
    uke_u16 y,
    uke_u16 xMax,
    uke_u16 yMax,
    uke_u8 panelType,
    uke_u16 *outX,
    uke_u16 *outY)
{
    uke_u32 corrX = x;
    uke_u32 corrY = y;

    if (outX == 0 || outY == 0) {
        return;
    }
    if (panelType == UKE_PEN_PANEL_CALIB_NONE || xMax == 0U || yMax == 0U) {
        *outX = x;
        *outY = y;
        return;
    }
    if (panelType == UKE_PEN_PANEL_CALIB_CSOT) {
        /* Measured CSOT straight-edge insets from NativeFocusPenPro/UkePenStroke.h
         * scaled from 32767 to (xMax, yMax): {253, 280} on X, {490, 536} on Y. */
        uke_u32 leftInset = (253U * (uke_u32)xMax) / 32767U;
        uke_u32 rightInset = (280U * (uke_u32)xMax) / 32767U;
        uke_u32 topInset = (490U * (uke_u32)yMax) / 32767U;
        uke_u32 botInset = (536U * (uke_u32)yMax) / 32767U;
        corrX = UkePenHandCalibrateMeasuredEdge(x, xMax, 3200U, leftInset, rightInset);
        corrY = UkePenHandCalibrateMeasuredEdge(y, yMax, 2136U, topInset, botInset);
    } else {
        corrX = UkePenHandCalibrateGenericEdge(x, xMax, 3200U);
        corrY = UkePenHandCalibrateGenericEdge(y, yMax, 2136U);
    }
    *outX = (uke_u16)UkePenHandBlendCornerAxis(x, corrX, y, yMax, 2136U);
    *outY = (uke_u16)UkePenHandBlendCornerAxis(y, corrY, x, xMax, 3200U);
}

/* Novatek vendor-81 sub-channel slope estimator (libtouchreport.so 0xa7194).
 * Eliminates the 40x60 electrode grid snapping caused by hard >100 barycenter
 * cutoffs on narrow stylus tip peaks.  slopeWeight is in [0..16]:
 *   8 = contact (0xa7214 default; lowest grid chi2=2.1 / jitter=0.123 on Pad 7)
 *   2 = hover   (0xa778c near-hover; grid chi2=2.0 / jitter=0.364 on Pad 7) */
static uke_i32 UkePenHandSlopeCoord(
    const uke_i32 *vec,
    uke_u32 nCh,
    uke_u32 pk,
    const uke_u16 *map,
    uke_i32 maxCoord,
    uke_i32 slopeWeight,
    uke_i32 edgeSlope)
{
    const uke_i32 pitch = 534;     /* 53.4 * 10 super-resolution pitch */
    uke_i32 v0 = vec[pk];
    uke_i32 baseCoord = (uke_i32)map[pk] * 10;

    if (pk >= 1U && pk + 1U < nCh) {
        uke_i32 vL = vec[pk - 1U];
        uke_i32 vR = vec[pk + 1U];
        uke_i32 diff = vL - vR;
        uke_i32 sOut;
        uke_i32 sIn;
        uke_i64 numD;
        uke_i64 denom;
        uke_i32 off = 0;

        if (diff > 0) {
            if (pk >= 2U) {
                sOut = vec[pk - 2U] - vL;
            } else {
                uke_i32 est = (v0 != 0) ? (uke_i32)(((uke_i64)vR * (uke_i64)vL) / (uke_i64)v0) : 0;
                if (est > vL && est != 0) {
                    est = (uke_i32)(((uke_i64)vL * (uke_i64)vL) / (uke_i64)est);
                }
                sOut = est - vL;
            }
            sIn = vR - v0;
        } else {
            if (pk + 2U < nCh) {
                sOut = vec[pk + 2U] - vR;
            } else {
                uke_i32 est = (v0 != 0) ? (uke_i32)(((uke_i64)vR * (uke_i64)vL) / (uke_i64)v0) : 0;
                if (est > vR && est != 0) {
                    est = (uke_i32)(((uke_i64)vR * (uke_i64)vR) / (uke_i64)est);
                }
                sOut = est - vR;
            }
            sIn = vL - v0;
        }

        numD = ((uke_i64)sIn * (uke_i64)slopeWeight) +
               ((uke_i64)sOut * (uke_i64)(16 - slopeWeight));
        denom = (numD < 0) ? ((numD + 7LL) >> 3) : (numD >> 3);
        if (denom != 0) {
            uke_i64 rawOff = ((uke_i64)diff * (uke_i64)pitch) / denom;
            uke_i32 half = pitch / 2;
            if (rawOff < -(uke_i64)half) {
                off = -half;
            } else if (rawOff > (uke_i64)half) {
                off = half;
            } else {
                off = (uke_i32)rawOff;
            }
        }
        return UkePenHandClampRange(baseCoord + off, maxCoord);
    }

    /* Edge-channel extrapolation (0xa7398 for pk==0, 0xa7318 for pk==nCh-1). */
    if (nCh >= 2U && (pk == 0U || pk + 1U == nCh)) {
        uke_i32 vAdj = (pk == 0U) ? vec[1] : vec[nCh - 2U];
        if (vAdj < 0) {
            vAdj = -vAdj;
        }
        if (vAdj == 0) {
            vAdj = 1;
        }
        {
            uke_i64 term = ((uke_i64)(pitch * edgeSlope) * (uke_i64)(v0 - vAdj)) / (uke_i64)vAdj;
            uke_i32 off = (uke_i32)(term / 100LL);
            if (off > pitch) {
                off = pitch;
            }
            if (off < 0) {
                off = 0;
            }
            if (pk == 0U) {
                return UkePenHandClampRange(baseCoord + (pitch / 2) - off, maxCoord);
            }
            return UkePenHandClampRange(baseCoord - (pitch / 2) + off, maxCoord);
        }
    }

    return UkePenHandClampRange(baseCoord, maxCoord);
}

/* Compute baseline-subtracted 3-ch sum and coordinate from a projected 1D
 * channel vector vec[0..nCh-1].  When slopeWeight >= 0, uses the Android
 * vendor-81 slope estimator (0xa7194) for smooth sub-channel interpolation;
 * otherwise uses the weighted barycenter (used for Ring A3/A4). */
static void UkePenHandFinishAxis(
    uke_i32 *vec,
    uke_u32 nCh,
    uke_u32 rawPk,
    const uke_u16 *map,
    uke_i32 maxCoord,
    uke_i32 baryMin,
    uke_i32 slopeWeight,
    uke_i32 edgeSlope,
    UKE_PEN_AXIS_PROJ *out)
{
    uke_i64 bgSum = 0;
    uke_u32 bgCount = 0U;
    uke_i32 bg;
    uke_u32 i;
    uke_u32 pk = 0U;
    uke_i32 s3;
    uke_u32 lo;
    uke_u32 hi;
    uke_i64 sumW = 0;
    uke_i64 sumCW = 0;

    UkePenHandClearBytes(out, (uke_u32)sizeof(*out));

    /* Baseline: mean of channels strictly outside peak +/- 3. */
    for (i = 0U; i < nCh; ++i) {
        uke_u32 dist = (i >= rawPk) ? (i - rawPk) : (rawPk - i);
        if (dist > 3U) {
            bgSum += (uke_i64)vec[i];
            bgCount++;
        }
    }
    bg = (bgCount > 0U) ? (uke_i32)(bgSum / (uke_i64)bgCount) : 0;

    for (i = 0U; i < nCh; ++i) {
        vec[i] -= bg;
        if (i == 0U || vec[i] > vec[pk]) {
            pk = i;
        }
    }

    out->peak = (vec[pk] > 0) ? vec[pk] : 0;
    s3 = out->peak;
    if (pk > 0U && vec[pk - 1U] > 0) {
        s3 += vec[pk - 1U];
    }
    if (pk + 1U < nCh && vec[pk + 1U] > 0) {
        s3 += vec[pk + 1U];
    }
    out->s3 = s3;

    if (s3 <= 0) {
        return;
    }

    if (slopeWeight >= 0) {
        out->coord = UkePenHandSlopeCoord(vec, nCh, pk, map, maxCoord, slopeWeight, edgeSlope);
        out->peakCh = pk;
        out->valid = 1U;
        return;
    }

    lo = (pk >= 2U) ? (pk - 2U) : 0U;
    hi = (pk + 2U < nCh) ? (pk + 2U) : (nCh - 1U);
    for (i = lo; i <= hi; ++i) {
        if (vec[i] > baryMin) {
            sumW += (uke_i64)vec[i];
            sumCW += (uke_i64)vec[i] * (uke_i64)map[i] * 10LL;
        }
    }
    if (sumW == 0) {
        for (i = lo; i <= hi; ++i) {
            if (vec[i] > 0) {
                sumW += (uke_i64)vec[i];
                sumCW += (uke_i64)vec[i] * (uke_i64)map[i] * 10LL;
            }
        }
    }
    if (sumW <= 0) {
        return;
    }

    out->coord = UkePenHandClampRange(
        (uke_i32)((sumCW + (sumW / 2LL)) / sumW), maxCoord);
    out->peakCh = pk;
    out->valid = 1U;
}

/* Project a 40x12 matrix (A1 tip X or A3 ring X): 40 portrait-X rows x 12 coarse Y-bands.
 * For ring (tipRef != 0): if |ring_pk_ch - tip_pk_ch| > 2, force tipRef->peakBand (0xaa060). */
static void UkePenHandProjectX(
    const uke_u8 *frame,
    uke_u32 base,
    uke_i32 baryMin,
    uke_i32 slopeWeight,
    uke_i32 edgeSlope,
    const UKE_PEN_AXIS_PROJ *tipRef,
    UKE_PEN_AXIS_PROJ *out)
{
    uke_i32 vec[UKE_PEN_HAND_X_CHANNELS];
    uke_u32 r, b;
    uke_u32 pkR = 0U, pkB = 0U;
    uke_i32 maxVal = UkePenHandReadS16(frame + base);
    int hasAdj = 0;
    uke_u32 adjB = 0U;
    uke_i32 adjPeak = -32769;

    for (r = 0U; r < UKE_PEN_HAND_X_CHANNELS; ++r) {
        for (b = 0U; b < UKE_PEN_HAND_X_BANDS; ++b) {
            uke_i32 v = UkePenHandReadS16(
                frame + base + ((r * UKE_PEN_HAND_X_BANDS + b) * 2U));
            if (v > maxVal) {
                maxVal = v;
                pkR = r;
                pkB = b;
            }
        }
    }

    if (tipRef != 0) {
        uke_u32 chDist = (pkR >= tipRef->peakCh) ? (pkR - tipRef->peakCh) : (tipRef->peakCh - pkR);
        if (chDist > 2U) {
            pkB = tipRef->peakBand;
            pkR = 0U;
            maxVal = UkePenHandReadS16(frame + base + (pkB * 2U));
            for (r = 1U; r < UKE_PEN_HAND_X_CHANNELS; ++r) {
                uke_i32 v = UkePenHandReadS16(
                    frame + base + ((r * UKE_PEN_HAND_X_BANDS + pkB) * 2U));
                if (v > maxVal) {
                    maxVal = v;
                    pkR = r;
                }
            }
        }
    }

    for (r = 0U; r < UKE_PEN_HAND_X_CHANNELS; ++r) {
        vec[r] = UkePenHandReadS16(
            frame + base + ((r * UKE_PEN_HAND_X_BANDS + pkB) * 2U));
    }

    if (pkB > 0U) {
        adjB = pkB - 1U;
        adjPeak = UkePenHandReadS16(
            frame + base + ((pkR * UKE_PEN_HAND_X_BANDS + adjB) * 2U));
        hasAdj = 1;
    }
    if (pkB + 1U < UKE_PEN_HAND_X_BANDS) {
        uke_u32 rightB = pkB + 1U;
        uke_i32 rightVal = UkePenHandReadS16(
            frame + base + ((pkR * UKE_PEN_HAND_X_BANDS + rightB) * 2U));
        if (!hasAdj || rightVal > adjPeak) {
            adjB = rightB;
            adjPeak = rightVal;
            hasAdj = 1;
        }
    }

    if (hasAdj && maxVal > 0 && adjPeak > (maxVal / 3)) {
        for (r = 0U; r < UKE_PEN_HAND_X_CHANNELS; ++r) {
            uke_i32 adjVal = UkePenHandReadS16(
                frame + base + ((r * UKE_PEN_HAND_X_BANDS + adjB) * 2U));
            uke_i32 add = adjVal - (vec[r] / 3);
            if (add > 0) {
                vec[r] += add;
            }
        }
    }

    UkePenHandFinishAxis(vec, UKE_PEN_HAND_X_CHANNELS, pkR,
                         g_UkePenMapX, (uke_i32)UKE_PEN_Y_MAX, baryMin, slopeWeight, edgeSlope, out);
    out->peakBand = pkB;
}

/* Project an 8x60 matrix (A2 tip Y or A4 ring Y): 8 coarse X-bands x 60 portrait-Y cols. */
static void UkePenHandProjectY(
    const uke_u8 *frame,
    uke_u32 base,
    uke_i32 baryMin,
    uke_i32 slopeWeight,
    uke_i32 edgeSlope,
    const UKE_PEN_AXIS_PROJ *tipRef,
    UKE_PEN_AXIS_PROJ *out)
{
    uke_i32 vec[UKE_PEN_HAND_Y_CHANNELS];
    uke_u32 b, c;
    uke_u32 pkB = 0U, pkC = 0U;
    uke_i32 maxVal = UkePenHandReadS16(frame + base);
    int hasAdj = 0;
    uke_u32 adjB = 0U;
    uke_i32 adjPeak = -32769;

    for (b = 0U; b < UKE_PEN_HAND_Y_BANDS; ++b) {
        for (c = 0U; c < UKE_PEN_HAND_Y_CHANNELS; ++c) {
            uke_i32 v = UkePenHandReadS16(
                frame + base + ((b * UKE_PEN_HAND_Y_CHANNELS + c) * 2U));
            if (v > maxVal) {
                maxVal = v;
                pkB = b;
                pkC = c;
            }
        }
    }

    if (tipRef != 0) {
        uke_u32 chDist = (pkC >= tipRef->peakCh) ? (pkC - tipRef->peakCh) : (tipRef->peakCh - pkC);
        if (chDist > 2U) {
            pkB = tipRef->peakBand;
            pkC = 0U;
            maxVal = UkePenHandReadS16(
                frame + base + ((pkB * UKE_PEN_HAND_Y_CHANNELS) * 2U));
            for (c = 1U; c < UKE_PEN_HAND_Y_CHANNELS; ++c) {
                uke_i32 v = UkePenHandReadS16(
                    frame + base + ((pkB * UKE_PEN_HAND_Y_CHANNELS + c) * 2U));
                if (v > maxVal) {
                    maxVal = v;
                    pkC = c;
                }
            }
        }
    }

    for (c = 0U; c < UKE_PEN_HAND_Y_CHANNELS; ++c) {
        vec[c] = UkePenHandReadS16(
            frame + base + ((pkB * UKE_PEN_HAND_Y_CHANNELS + c) * 2U));
    }

    if (pkB > 0U) {
        adjB = pkB - 1U;
        adjPeak = UkePenHandReadS16(
            frame + base + ((adjB * UKE_PEN_HAND_Y_CHANNELS + pkC) * 2U));
        hasAdj = 1;
    }
    if (pkB + 1U < UKE_PEN_HAND_Y_BANDS) {
        uke_u32 rightB = pkB + 1U;
        uke_i32 rightVal = UkePenHandReadS16(
            frame + base + ((rightB * UKE_PEN_HAND_Y_CHANNELS + pkC) * 2U));
        if (!hasAdj || rightVal > adjPeak) {
            adjB = rightB;
            adjPeak = rightVal;
            hasAdj = 1;
        }
    }

    if (hasAdj && maxVal > 0 && adjPeak > (maxVal / 3)) {
        for (c = 0U; c < UKE_PEN_HAND_Y_CHANNELS; ++c) {
            uke_i32 adjVal = UkePenHandReadS16(
                frame + base + ((adjB * UKE_PEN_HAND_Y_CHANNELS + c) * 2U));
            uke_i32 add = adjVal - (vec[c] / 3);
            if (add > 0) {
                vec[c] += add;
            }
        }
    }

    UkePenHandFinishAxis(vec, UKE_PEN_HAND_Y_CHANNELS, pkC,
                         g_UkePenMapY, (uke_i32)UKE_PEN_X_MAX, baryMin, slopeWeight, edgeSlope, out);
    out->peakBand = pkB;
}

int UkePenHandParseEx(
    const uke_u8 *frame,
    uke_u32 frameLen,
    const UKE_PEN_HAND_CONFIG *config,
    uke_u8 prevPresent,
    UKE_PEN_HAND_RESULT *result)
{
    UKE_PEN_HAND_CONFIG localConfig;
    UKE_PEN_AXIS_PROJ tipX, tipY, ringX, ringY;
    uke_i32 gate;
    uke_u8 hoverByte;
    uke_i32 minS3;
    uke_u64 conf;
    uke_u32 winX, winY;

    if (result == 0) {
        return 0;
    }
    UkePenHandClearBytes(result, (uke_u32)sizeof(*result));

    if (!UkePenHandValidate(frame, frameLen)) {
        return 0;
    }

    localConfig = (config != 0) ? *config : UkePenHandDefaultConfig();
    UkePenHandSanitizeConfig(&localConfig);

    result->marker = UkePenHandReadU16(frame + UKE_PEN_HAND_MARKER_OFFSET);
    hoverByte = frame[UKE_PEN_HAND_HOVER_OFFSET];
    result->hover = (uke_u8)(((hoverByte != 0U) !=
                              (localConfig.hover_invert != 0U)) ? 1U : 0U);
    result->pressure = 0U;

    {
        const int isPro = localConfig.model == UKE_PEN_MODEL_P81C;
        const uke_i32 tipSlopeWeight = (result->hover != 0U) ? 2 : (isPro ? 7 : 8);
        const uke_i32 edgeSlope = isPro ? 7 : 6;
        UkePenHandProjectX(frame, UKE_PEN_HAND_A1_OFFSET, localConfig.bary_min, tipSlopeWeight, edgeSlope, 0, &tipX);
        UkePenHandProjectY(frame, UKE_PEN_HAND_A2_OFFSET, localConfig.bary_min, tipSlopeWeight, edgeSlope, 0, &tipY);
    }

    result->x_s3 = tipX.s3;
    result->y_s3 = tipY.s3;
    result->peak = (tipX.peak >= tipY.peak) ? tipX.peak : tipY.peak;

    gate = (prevPresent != 0U) ? localConfig.up_threshold : localConfig.enter_threshold;
    if (!tipX.valid || !tipY.valid || tipX.s3 < gate || tipY.s3 < gate) {
        return 1; /* well-formed 0x1D frame, pen absent / below presence gate */
    }

    result->valid = 1U;
    /* Exact Android contact truth: header hover==0 is contact, hover!=0 is hover. */
    result->tip = (result->hover == 0U) ? 1U : 0U;

    /* Portrait sensor -> Windows landscape digitizer:
     *   winX = tipPortY (0..31999)
     *   winY = 21359 - tipPortX (0..21359) */
    winX = (uke_u32)tipY.coord;
    winY = (uke_u32)((uke_i32)UKE_PEN_Y_MAX - tipX.coord);

    if (localConfig.x_max != (uke_u16)UKE_PEN_X_MAX) {
        winX = (uke_u32)(((uke_u64)winX * (uke_u64)localConfig.x_max) /
                         (uke_u64)UKE_PEN_X_MAX);
    }
    if (localConfig.y_max != (uke_u16)UKE_PEN_Y_MAX) {
        winY = (uke_u32)(((uke_u64)winY * (uke_u64)localConfig.y_max) /
                         (uke_u64)UKE_PEN_Y_MAX);
    }
    if (winX > localConfig.x_max) {
        winX = localConfig.x_max;
    }
    if (winY > localConfig.y_max) {
        winY = localConfig.y_max;
    }
    if (localConfig.invert_x != 0U) {
        winX = (uke_u32)localConfig.x_max - winX;
    }
    if (localConfig.invert_y != 0U) {
        winY = (uke_u32)localConfig.y_max - winY;
    }
    {
        uke_u16 calX = (uke_u16)winX;
        uke_u16 calY = (uke_u16)winY;
        UkePenHandCalibratePanelPoint(
            (uke_u16)winX, (uke_u16)winY,
            localConfig.x_max, localConfig.y_max,
            localConfig.panel_type, &calX, &calY);
        result->x = calX;
        result->y = calY;
    }

    minS3 = (tipX.s3 <= tipY.s3) ? tipX.s3 : tipY.s3;
    conf = ((uke_u64)minS3 * (uke_u64)UKE_PEN_HAND_CONFIDENCE_MAX) /
           (uke_u64)UKE_PEN_HAND_DEFAULT_CONF_FULL_S3;
    if (conf > (uke_u64)UKE_PEN_HAND_CONFIDENCE_MAX) {
        conf = (uke_u64)UKE_PEN_HAND_CONFIDENCE_MAX;
    }
    result->confidence = (uke_u16)conf;

    /* Ring A3/A4 -> model tilt LUT -> landscape rotation (winTiltX=tiltPortY, winTiltY=-tiltPortX). */
    UkePenHandProjectX(frame, UKE_PEN_HAND_A3_OFFSET, localConfig.bary_min, -1, 0, &tipX, &ringX);
    UkePenHandProjectY(frame, UKE_PEN_HAND_A4_OFFSET, localConfig.bary_min, -1, 0, &tipY, &ringY);
    if (ringX.valid && ringY.valid &&
        ringX.s3 >= localConfig.ring_threshold &&
        ringY.s3 >= localConfig.ring_threshold) {
        const uke_i32 *thresholds = (localConfig.model == UKE_PEN_MODEL_P81C)
            ? g_UkePenTiltP81c : g_UkePenTiltM80p;
        uke_i32 tiltPortX = UkePenHandModelTilt(ringX.coord - tipX.coord, thresholds);
        uke_i32 tiltPortY = UkePenHandModelTilt(ringY.coord - tipY.coord, thresholds);
        uke_i32 tiltPortXCenti = UkePenHandModelTiltCenti(ringX.coord - tipX.coord, thresholds);
        uke_i32 tiltPortYCenti = UkePenHandModelTiltCenti(ringY.coord - tipY.coord, thresholds);
        uke_i32 winTiltX = tiltPortY;
        uke_i32 winTiltY = -tiltPortX;
        uke_i32 winTiltXCenti = tiltPortYCenti;
        uke_i32 winTiltYCenti = -tiltPortXCenti;

        if (localConfig.tilt_invert_x != 0U) {
            winTiltX = -winTiltX;
            winTiltXCenti = -winTiltXCenti;
        }
        if (localConfig.tilt_invert_y != 0U) {
            winTiltY = -winTiltY;
            winTiltYCenti = -winTiltYCenti;
        }
        result->ring_valid = 1U;
        result->tilt_x = UkePenHandClampTilt(winTiltX);
        result->tilt_y = UkePenHandClampTilt(winTiltY);
        if (winTiltXCenti > UKE_PEN_TILT_CENTI_MAX) {
            winTiltXCenti = UKE_PEN_TILT_CENTI_MAX;
        } else if (winTiltXCenti < UKE_PEN_TILT_CENTI_MIN) {
            winTiltXCenti = UKE_PEN_TILT_CENTI_MIN;
        }
        if (winTiltYCenti > UKE_PEN_TILT_CENTI_MAX) {
            winTiltYCenti = UKE_PEN_TILT_CENTI_MAX;
        } else if (winTiltYCenti < UKE_PEN_TILT_CENTI_MIN) {
            winTiltYCenti = UKE_PEN_TILT_CENTI_MIN;
        }
        result->tilt_x_centi = winTiltXCenti;
        result->tilt_y_centi = winTiltYCenti;
    }

    return 1;
}

int UkePenHandParse(
    const uke_u8 *frame,
    uke_u32 frameLen,
    const UKE_PEN_HAND_CONFIG *config,
    UKE_PEN_HAND_RESULT *result)
{
    return UkePenHandParseEx(frame, frameLen, config, 0U, result);
}
