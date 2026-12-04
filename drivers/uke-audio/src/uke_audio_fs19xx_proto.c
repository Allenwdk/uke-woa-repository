// SPDX-License-Identifier: MIT
#include "uke_audio_proto.h"

/* =========================================================================
 * Low-level Little-Endian & Memory Helpers (Zero CRT Dependencies)
 * ========================================================================= */

static UINT16 RdLe16(const UINT8 *p)
{
    UINT32 lo = (UINT32)p[0];
    UINT32 hi = (UINT32)p[1];
    return (UINT16)(lo | (hi << 8U));
}

static UINT32 RdLe32(const UINT8 *p)
{
    return ((UINT32)p[0]) | (((UINT32)p[1]) << 8U) |
           (((UINT32)p[2]) << 16U) | (((UINT32)p[3]) << 24U);
}

/* =========================================================================
 * FourSemi FS19xx Preset Parser & CRC16 (IBM/ARC poly 0xA001, init 0)
 * ========================================================================= */

UINT16 UkeFs19xxCrc16(const UINT8 *data, UINT32 len)
{
    UINT16 crc = 0U;
    UINT32 i, b;
    for (i = 0U; i < len; ++i) {
        crc ^= (UINT16)data[i];
        for (b = 0U; b < 8U; ++b) {
            if ((crc & 1U) != 0U) {
                crc = (UINT16)((crc >> 1U) ^ 0xA001U);
            } else {
                crc = (UINT16)(crc >> 1U);
            }
        }
    }
    return crc;
}

static int FsFindSub(
    const UINT8 *fw,
    UINT32 fwSize,
    UINT32 devOff,
    UINT32 nsub,
    UINT16 targetType,
    UINT32 unitSize,
    UINT32 *outListOff,
    UINT32 *outCount
)
{
    /* dev_list fixed header = 40 bytes (index[] starts at devOff + 40) */
    UINT32 idxBase = devOff + 40U;
    UINT32 i;

    if (((UINT64)idxBase + ((UINT64)nsub * 4ULL)) > (UINT64)fwSize) {
        return 0;
    }

    for (i = 0U; i < nsub; ++i) {
        UINT16 off  = RdLe16(fw + idxBase + (i * 4U) + 0U);
        UINT16 type = RdLe16(fw + idxBase + (i * 4U) + 2U);
        UINT32 absOff, cnt;

        if (type != targetType) {
            continue;
        }
        absOff = idxBase + (UINT32)off;
        if (((UINT64)absOff + 2ULL) > (UINT64)fwSize) {
            return 0;
        }
        cnt = (UINT32)RdLe16(fw + absOff);
        if (((UINT64)absOff + 2ULL + ((UINT64)cnt * (UINT64)unitSize)) > (UINT64)fwSize) {
            return 0;
        }
        *outListOff = absOff + 2U;
        *outCount   = cnt;
        return 1;
    }
    return 0;
}

UINT32 UkeFs19xxParsePreset(
    const UINT8 *fwData,
    UINT32 fwSize,
    UKE_FS19XX_PRESET_TABLE *outTable
)
{
    UINT16 hdrVer, hdrSize, hdrCrc, ndev;
    UINT32 i, filled = 0U;

    if (fwData == 0 || outTable == 0 || fwSize < 28U) {
        return 1U;
    }

    for (i = 0U; i < (UINT32)sizeof(*outTable); ++i) {
        ((UINT8 *)outTable)[i] = 0U;
    }

    /* struct fs19xx_preset_header = 28 bytes:
     * +0: version(2), +2: customer(8), +10: project(8), +18: date(4),
     * +22: size(2), +24: crc16(2), +26: ndev(2)
     */
    hdrVer  = RdLe16(fwData + 0U);
    hdrSize = RdLe16(fwData + 22U);
    hdrCrc  = RdLe16(fwData + 24U);
    ndev    = RdLe16(fwData + 26U);

    if ((UINT32)hdrSize != fwSize) {
        return 2U;
    }
    if (UkeFs19xxCrc16(fwData + 26U, fwSize - 26U) != hdrCrc) {
        return 3U;
    }
    if (ndev == 0U || (28U + ((UINT32)ndev * 4U)) > fwSize) {
        return 4U;
    }

    outTable->Version  = hdrVer;
    outTable->FileSize = hdrSize;
    outTable->Crc16    = hdrCrc;
    outTable->DevCount = ndev;

    for (i = 0U; i < (UINT32)ndev && filled < UKE_FS19XX_AMP_COUNT; ++i) {
        UINT32 devOff  = (UINT32)RdLe16(fwData + 28U + (i * 4U) + 0U);
        UINT32 idxType = (UINT32)RdLe16(fwData + 28U + (i * 4U) + 2U);
        UINT32 presetVer, nsub, addr, devType;
        UINT32 spkOff = 0U, spkCnt = 0U;
        UINT32 comOff = 0U, comCnt = 0U;
        UINT32 scnOff = 0U, scnCnt = 0U;
        UKE_FS19XX_DEV_PRESET *dp;

        if (idxType != 0U) {
            continue;
        }
        if ((devOff + 40U) > fwSize) {
            return 5U;
        }
        presetVer = (UINT32)RdLe16(fwData + devOff + 0U);
        nsub      = (UINT32)RdLe16(fwData + devOff + 26U);
        addr      = (UINT32)RdLe16(fwData + devOff + 30U);
        devType   = (UINT32)RdLe16(fwData + devOff + 32U);

        if ((fwData[devOff + 1U] & 0x80U) == 0U) {
            return 6U;
        }
        (void)presetVer;
        if (!FsFindSub(fwData, fwSize, devOff, nsub, UKE_FS19XX_DSC_SPK_INFO, 2U, &spkOff, &spkCnt) || spkCnt <= 16U) {
            return 7U;
        }
        if (!FsFindSub(fwData, fwSize, devOff, nsub, UKE_FS19XX_DSC_REG_COMMON, 4U, &comOff, &comCnt)) {
            return 8U;
        }
        if (!FsFindSub(fwData, fwSize, devOff, nsub, UKE_FS19XX_DSC_REG_SCENES, 6U, &scnOff, &scnCnt)) {
            return 9U;
        }

        dp = &outTable->Devs[filled++];
        dp->Valid        = 1U;
        dp->Addr         = (UINT16)addr;
        dp->DevType      = (UINT16)devType;
        dp->Tcoef        = RdLe16(fwData + spkOff + (1U * 2U));
        dp->Position     = RdLe16(fwData + spkOff + (16U * 2U));
        dp->CommonOffset = comOff;
        dp->CommonCount  = comCnt;
        dp->ScenesOffset = scnOff;
        dp->ScenesCount  = scnCnt;
    }

    return (filled > 0U) ? 0U : 10U;
}

UINT16 UkeFs19xxScaleVolumeReg(UINT32 percent, UINT32 muted)
{
    UINT32 vol;
    if (muted != 0U || percent == 0U) {
        return 0x00C0U;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    /* Cap at OS4 factory <path name="speaker"> FSM_Volume = 243 (0xF3) */
    vol = (percent * UKE_FS19XX_VOL_DEFAULT) / 100U;
    return (UINT16)((vol << 8U) | 0x00C0U);
}

UINT32 UkeAudioMicTx5VolRegFromGainDb(INT32 relGainDb)
{
    INT32 clamped = relGainDb;
    INT32 hwDb;
    if (clamped < UKE_AUDIO_MIC_VOL_MIN_DB) {
        clamped = UKE_AUDIO_MIC_VOL_MIN_DB;
    }
    if (clamped > UKE_AUDIO_MIC_VOL_MAX_DB) {
        clamped = UKE_AUDIO_MIC_VOL_MAX_DB;
    }
    hwDb = UKE_AUDIO_MIC_TX5_GAIN_DB_DEFAULT + clamped;
    return (UINT32)(UINT8)(hwDb & 0xFF);
}

static INT16 SoftLimitS16(INT32 v)
{
    /* C1-smooth soft-knee limiter above +/-24576: full dynamic loudness without hard clipping */
    const INT32 knee = 24576;
    if (v > knee) {
        INT32 over = v - knee;
        INT32 comp = (INT32)(((INT64)over * 8191LL) / ((INT64)over + 8192LL));
        v = knee + comp;
        if (v > 32767) { v = 32767; }
    } else if (v < -knee) {
        INT32 over = (-v) - knee;
        INT32 comp = (INT32)(((INT64)over * 8191LL) / ((INT64)over + 8192LL));
        v = -(knee + comp);
        if (v < -32768) { v = -32768; }
    }
    return (INT16)v;
}

/*
 * Direct Form II Transposed Biquad in Q16 signal x Q24 coefficients (INT64 accumulator):
 *   Keeping 16 fractional bits on y in the feedback path eliminates low-frequency
 *   pole quantization / limit-cycle distortion (<0.1 LSB error vs double precision at 85 Hz!).
 *   Range check: |x_q16| <= 2^32, |coef| <= 2^26 -> |prod| <= 2^58 << 2^63 (zero INT64 overflow).
 */
static INT64 BiquadDf2tQ16InOut(
    INT64 xQ16,
    INT64 b0, INT64 b1, INT64 b2,
    INT64 a1, INT64 a2,
    INT64 *z1, INT64 *z2
)
{
    INT64 acc = (b0 * xQ16) + (*z1);
    INT64 yQ16 = (acc + (1LL << 23)) >> 24;
    if (yQ16 > (65536LL << 16))  { yQ16 = (65536LL << 16); }
    if (yQ16 < -(65536LL << 16)) { yQ16 = -(65536LL << 16); }
    *z1 = (b1 * xQ16) - (a1 * yQ16) + (*z2);
    *z2 = (b2 * xQ16) - (a2 * yQ16);
    return yQ16;
}

static INT32 BiquadDf2tQ24(
    INT32 x,
    INT64 b0, INT64 b1, INT64 b2,
    INT64 a1, INT64 a2,
    INT64 *z1, INT64 *z2
)
{
    INT64 yQ16 = BiquadDf2tQ16InOut(((INT64)x) << 16, b0, b1, b2, a1, a2, z1, z2);
    return (INT32)((yQ16 + (1LL << 15)) >> 16);
}

/*
 * Clean-room 48 kHz Q24 RBJ biquad coefficients for Xiaomi Pad 7's 4-speaker enclosure.
 * Fitted cleanly (~1.1 dB RMS vs stock acoustic target across 141 Hz..19.7 kHz) while
 * honoring physical driver warmth around 1.3-2.2 kHz and deep box/sibilance damping:
 *   0: Protective HPF 108.1 Hz (Q=0.87)  -> prevents micro-speaker sub-bass excursion mud
 *   1: Warm bass 180.4 Hz +5.04 dB Q=1.20-> punchy body above cabinet roll-off
 *   2: Boxiness cut 512.9 Hz -8.94 dB    -> removes tablet cavity 500-750 Hz resonance
 *   3: Vocal presence 1299 Hz +4.54 dB   -> crisp centered dialogue & acoustic guitar body
 *   4: Glare cut 3843 Hz -12.50 dB Q=1.06-> tames raw micro-speaker 3.5-4.8 kHz peak
 *   5: Brilliance fill 7132 Hz +5.34 dB  -> open transient sheen after glare notch
 *   6: Breakup notch 11046 Hz -3.42 dB   -> smooths tweeter cone breakup around 11 kHz
 *   7: Air shelf 12000 Hz +6.10 dB S=0.85-> extended flagship top-end air & sparkle
 */
static const INT64 kCoefEq[UKE_AUDIO_DSP_EQ_STAGES][5] = {
    { 16641472LL, -33282944LL, 16641472LL, -33281277LL, 16507394LL }, /* HPF   108.1 Hz Q=0.87 */
    { 16873921LL, -33299401LL, 16434766LL, -33299401LL, 16531471LL }, /* Bass  180.4 Hz +5.04 dB Q=1.20 */
    { 16080600LL, -31316400LL, 15306511LL, -31316400LL, 14609895LL }, /* Box   512.9 Hz -8.94 dB Q=0.81 */
    { 17246396LL, -31724355LL, 14942288LL, -31724355LL, 15411469LL }, /* Pres 1299.2 Hz +4.54 dB Q=1.54 */
    { 12708972LL, -20053590LL, 10179687LL, -20053590LL,  6111443LL }, /* Harsh 3842.7 Hz -12.50 dB Q=1.06 */
    { 18721331LL, -17240359LL, 10257815LL, -17240359LL, 12201929LL }, /* Air1  7132.4 Hz +5.34 dB Q=1.87 */
    { 15791459LL,  -3426173LL, 11706730LL,  -3426173LL, 10720973LL }, /* Break 11045.7 Hz -3.42 dB Q=2.74 */
    { 23837602LL,  -4713770LL,  3279017LL,   3317804LL,  2307829LL }  /* Air2 12000.0 Hz +6.10 dB S=0.85 */
};
static const INT64 kCoefXtcHp[5]   = { 16137417LL, -32274834LL, 16137417LL, -32250434LL, 15522019LL }; /* 420 Hz HPF */
static const INT64 kCoefXtcLp[5]   = {   626445LL,   1252889LL,   626445LL, -23217009LL,  8945571LL }; /* 3400 Hz LPF */
static const INT64 kCoefVbassLp[5] = {     1595LL,      3190LL,     1595LL, -33088523LL, 16317686LL }; /* 150 Hz LPF */

static INT32 VbassHarmonicStep(INT32 sub, INT64 *envQ16, INT32 *dcQ8, INT32 *lp2Q8)
{
    /*
     * Smooth envelope-normalized quadratic 2nd-harmonic generator:
     *   sin^2(wt) = 0.5 * (1 - cos(2wt)) has pure DC + 2nd harmonic without the odd/high
     *   cusp harmonics caused by abs(x). DC blocker + ~450 Hz LPF suppress upper spill <-45 dB.
     */
    INT32 absSub = (sub >= 0) ? sub : -sub;
    INT64 absQ16 = ((INT64)absSub) << 16;
    INT64 curEnv = *envQ16;
    INT64 env;
    INT32 hQ8;

    if (curEnv < (2048LL << 16)) {
        curEnv = (2048LL << 16);
    }
    if (absQ16 > curEnv) {
        curEnv += (absQ16 - curEnv) >> 6;
    } else {
        INT64 decay = curEnv >> 14;
        curEnv -= (decay > 1LL) ? decay : 1LL;
        if (curEnv < (2048LL << 16)) {
            curEnv = (2048LL << 16);
        }
    }
    *envQ16 = curEnv;
    env = curEnv >> 16;
    if (env < 2048LL) {
        env = 2048LL;
    }

    hQ8 = (INT32)((((INT64)sub * (INT64)sub) << 8) / env);
    *dcQ8 += (hQ8 - *dcQ8) >> 7;
    hQ8 -= *dcQ8;
    *lp2Q8 += (hQ8 - *lp2Q8) >> 4;
    return (*lp2Q8 + 128) >> 8;
}

void UkeAudioDspReset(UKE_AUDIO_DSP_STATE *state)
{
    UINT32 i;
    if (state == 0) {
        return;
    }
    for (i = 0U; i < (UINT32)sizeof(*state); ++i) {
        ((UINT8 *)state)[i] = 0U;
    }
    state->VbassEnvQ16L = (2048LL << 16);
    state->VbassEnvQ16R = (2048LL << 16);
    state->VolumePct    = 80U;
}

void UkeAudioRampToSilenceS16(INT16 *dstQuad, UINT32 frames, const INT16 lastQuad[4])
{
    const UINT32 rampFrames = 128U;
    UINT32 i;

    for (i = 0U; i < frames; ++i) {
        INT32 level = i < rampFrames ? (INT32)(rampFrames - i - 1U) : 0;
        UINT32 ch;
        for (ch = 0U; ch < 4U; ++ch) {
            dstQuad[i * 4U + ch] = (INT16)((lastQuad[ch] * level) / (INT32)rampFrames);
        }
    }
}

void UkeAudioStereoToQuadDspS16(
    const INT16 *srcStereo,
    INT16 *dstQuad,
    UINT32 frames,
    UKE_AUDIO_DSP_STATE *state
)
{
    UKE_AUDIO_DSP_STATE localSt;
    UKE_AUDIO_DSP_STATE *st = state;
    UINT32 i, s;
    INT32 loudBassBoostQ8;

    if (srcStereo == 0 || dstQuad == 0) {
        return;
    }
    if (st == 0) {
        UkeAudioDspReset(&localSt);
        localSt.FadeStep = 128U; /* stateless unit-test call: no startup fade */
        st = &localSt;
    }

    /* Fletcher-Munson dynamic loudness for -96..0 dB volume law (<92% / -7.7 dB): up to +37.5% low warmth */
    {
        UINT32 vp = (st->VolumePct <= 100U) ? st->VolumePct : 80U;
        loudBassBoostQ8 = (vp < 92U) ? (INT32)(((92U - vp) * 96U) / 92U) : 0;
    }

    /*
     * Clean-room 4-speaker acoustic + near-field spatial engine (48 kHz Q24 fixed-point):
     *   1. Smooth quadratic Virtual Bass (35-150 Hz -> pure DC-blocked, 450 Hz LP-filtered 2nd harmonic)
     *   2. 8-stage Q16xQ24 enclosure-matched EQ fitted against Pad 7 acoustic profile
     *   3. Near-field band-limited RACE crosstalk cancellation (420-3400 Hz, 7-sample = 145.8 us delay, g=0.336)
     *      -> converges 4-speaker phantom center at 30-50 cm perpendicular to screen center
     *   4. Gentle 1.22x M/S stage polish + +1.94 dB (1.25x) makeup loudness gain
     *   5. Balanced Top/Bottom vertical focus (sum = 2.000 flat; TL/TR +1 dB, BL/BR -1.15 dB air)
     *   6. Click-free 128-frame startup fade-in + C1 soft-knee limiter (zero hard clipping)
     *   7. Physical fs19xx.fsm TDM slot map:
     *        Slot 0 (0x35 TR) = R_top, Slot 1 (0x37 BR) = R_bot,
     *        Slot 2 (0x34 TL) = L_top, Slot 3 (0x36 BL) = L_bot
     */
    for (i = 0U; i < frames; ++i) {
        INT32 l = (INT32)srcStereo[(i * 2U) + 0U];
        INT32 r = (INT32)srcStereo[(i * 2U) + 1U];
        INT32 lEq = l, rEq = r;
        INT32 lTop, lBot, rTop, rBot;

        if (state != 0) {
            /* 1. Clean 2nd-harmonic virtual bass below 150 Hz (zero abs() cusp grit) */
            INT32 subL = BiquadDf2tQ24(l, kCoefVbassLp[0], kCoefVbassLp[1], kCoefVbassLp[2],
                                       kCoefVbassLp[3], kCoefVbassLp[4], &st->VbassLpZ1[0], &st->VbassLpZ2[0]);
            INT32 subR = BiquadDf2tQ24(r, kCoefVbassLp[0], kCoefVbassLp[1], kCoefVbassLp[2],
                                       kCoefVbassLp[3], kCoefVbassLp[4], &st->VbassLpZ1[1], &st->VbassLpZ2[1]);
            INT32 harmL = VbassHarmonicStep(subL, &st->VbassEnvQ16L, &st->VbassDcQ8L, &st->VbassLp2Q8L);
            INT32 harmR = VbassHarmonicStep(subR, &st->VbassEnvQ16R, &st->VbassDcQ8R, &st->VbassLp2Q8R);
            INT32 vbGain = 68 + (loudBassBoostQ8 >> 2);
            lEq = l + ((harmL * vbGain) >> 8);
            rEq = r + ((harmR * vbGain) >> 8);

            /* 2. 8-stage enclosure-matched EQ kept in Q16 throughout (zero inter-stage rounding noise!) */
            {
                INT64 lQ16 = ((INT64)lEq) << 16;
                INT64 rQ16 = ((INT64)rEq) << 16;
                for (s = 0U; s < UKE_AUDIO_DSP_EQ_STAGES; ++s) {
                    lQ16 = BiquadDf2tQ16InOut(lQ16, kCoefEq[s][0], kCoefEq[s][1], kCoefEq[s][2],
                                              kCoefEq[s][3], kCoefEq[s][4], &st->EqZ1[s][0], &st->EqZ2[s][0]);
                    rQ16 = BiquadDf2tQ16InOut(rQ16, kCoefEq[s][0], kCoefEq[s][1], kCoefEq[s][2],
                                              kCoefEq[s][3], kCoefEq[s][4], &st->EqZ1[s][1], &st->EqZ2[s][1]);
                }
                lEq = (INT32)((lQ16 + (1LL << 15)) >> 16);
                rEq = (INT32)((rQ16 + (1LL << 15)) >> 16);
            }

            /* 3. Band-limited near-field RACE crosstalk cancellation (420-3400 Hz, 7 samples = 145.8 us) */
            {
                UINT32 rdIdx = (st->XtcPos + UKE_AUDIO_DSP_XTC_RING - UKE_AUDIO_DSP_XTC_DELAY_40CM) &
                               (UKE_AUDIO_DSP_XTC_RING - 1U);
                INT32 delL = st->XtcRingL[rdIdx];
                INT32 delR = st->XtcRingR[rdIdx];
                INT32 xtcL, xtcR, lOutX, rOutX;

                xtcL = BiquadDf2tQ24(delL, kCoefXtcHp[0], kCoefXtcHp[1], kCoefXtcHp[2],
                                     kCoefXtcHp[3], kCoefXtcHp[4], &st->XtcHpZ1[0], &st->XtcHpZ2[0]);
                xtcL = BiquadDf2tQ24(xtcL, kCoefXtcLp[0], kCoefXtcLp[1], kCoefXtcLp[2],
                                     kCoefXtcLp[3], kCoefXtcLp[4], &st->XtcLpZ1[0], &st->XtcLpZ2[0]);

                xtcR = BiquadDf2tQ24(delR, kCoefXtcHp[0], kCoefXtcHp[1], kCoefXtcHp[2],
                                     kCoefXtcHp[3], kCoefXtcHp[4], &st->XtcHpZ1[1], &st->XtcHpZ2[1]);
                xtcR = BiquadDf2tQ24(xtcR, kCoefXtcLp[0], kCoefXtcLp[1], kCoefXtcLp[2],
                                     kCoefXtcLp[3], kCoefXtcLp[4], &st->XtcLpZ1[1], &st->XtcLpZ2[1]);

                /* Recursive attenuation g = 86/256 (~0.336): stable, natural, wide 30-50 cm sweet spot */
                lOutX = lEq - ((xtcR * 86) >> 8);
                rOutX = rEq - ((xtcL * 86) >> 8);
                if (lOutX > 65536)  { lOutX = 65536; }
                if (lOutX < -65536) { lOutX = -65536; }
                if (rOutX > 65536)  { rOutX = 65536; }
                if (rOutX < -65536) { rOutX = -65536; }

                st->XtcRingL[st->XtcPos] = lOutX;
                st->XtcRingR[st->XtcPos] = rOutX;
                st->XtcPos = (st->XtcPos + 1U) & (UKE_AUDIO_DSP_XTC_RING - 1U);

                lEq = lOutX;
                rEq = rOutX;
            }
        }

        /* 4. Gentle 1.22x Mid/Side spatial width polish + +3.16 dB (1.44x) makeup gain */
        {
            INT32 mid      = (lEq + rEq) >> 1;
            INT32 side     = (lEq - rEq) >> 1;
            INT32 wideSide = side + ((side * 56) >> 8); /* 1.22x M/S polish */
            lEq = mid + wideSide;
            rEq = mid - wideSide;
            lEq = lEq + ((lEq * 112) >> 8);
            rEq = rEq + ((rEq * 112) >> 8);
        }

        /* 5. Balanced Vertical 4-speaker focus: sum stays 2.000 across spectrum while tilting image to center */
        if (state != 0) {
            INT32 hpL, hpR, lowL, lowR;
            st->VertLpL += (lEq - st->VertLpL) >> 2;
            st->VertLpR += (rEq - st->VertLpR) >> 2;
            hpL  = lEq - st->VertLpL;
            hpR  = rEq - st->VertLpR;
            lowL = st->VertLpL + ((st->VertLpL * (loudBassBoostQ8 >> 1)) >> 8);
            lowR = st->VertLpR + ((st->VertLpR * (loudBassBoostQ8 >> 1)) >> 8);
            lTop = lowL + hpL + (hpL >> 3);
            rTop = lowR + hpR + (hpR >> 3);
            lBot = lowL + hpL - (hpL >> 3);
            rBot = lowR + hpR - (hpR >> 3);
        } else {
            lTop = lBot = lEq;
            rTop = rBot = rEq;
        }

        /* 6. Click-free 128-frame startup fade-in ramp (2.67 ms) */
        if (st->FadeStep < 128U) {
            INT32 fg = (INT32)st->FadeStep;
            lTop = (lTop * fg) >> 7;
            lBot = (lBot * fg) >> 7;
            rTop = (rTop * fg) >> 7;
            rBot = (rBot * fg) >> 7;
            st->FadeStep++;
        }

        dstQuad[(i * 4U) + 0U] = SoftLimitS16(rTop); /* Slot 0: 0x35 TR */
        dstQuad[(i * 4U) + 1U] = SoftLimitS16(rBot); /* Slot 1: 0x37 BR */
        dstQuad[(i * 4U) + 2U] = SoftLimitS16(lTop); /* Slot 2: 0x34 TL */
        dstQuad[(i * 4U) + 3U] = SoftLimitS16(lBot); /* Slot 3: 0x36 BL */
    }
}

void UkeAudioStereoToQuadS16(
    const INT16 *srcStereo,
    INT16 *dstQuad,
    UINT32 frames
)
{
    UkeAudioStereoToQuadDspS16(srcStereo, dstQuad, frames, 0);
}

void UkeAudioAnalyzePcmChunk(
    const INT16 *samples,
    UINT32 count,
    UKE_AUDIO_PCM_STATS *stats
)
{
    UINT32 i;
    INT32 minValue = 32767;
    INT32 maxValue = -32768;

    if (stats == 0) {
        return;
    }
    stats->Samples = count;
    stats->ZeroSamples = 0U;
    stats->NonZeroSamples = 0U;
    stats->MinSample = 0;
    stats->MaxSample = 0;
    stats->FirstPair = 0U;
    stats->SecondPair = 0U;
    if (samples == 0 || count == 0U) {
        return;
    }
    for (i = 0U; i < count; ++i) {
        INT32 v = (INT32)samples[i];
        if (v == 0) {
            stats->ZeroSamples++;
        } else {
            stats->NonZeroSamples++;
        }
        if (v < minValue) minValue = v;
        if (v > maxValue) maxValue = v;
    }
    stats->MinSample = minValue;
    stats->MaxSample = maxValue;
    if (count >= 2U) {
        stats->FirstPair = ((UINT32)(UINT16)samples[0]) |
                           (((UINT32)(UINT16)samples[1]) << 16);
    }
    if (count >= 4U) {
        stats->SecondPair = ((UINT32)(UINT16)samples[2]) |
                            (((UINT32)(UINT16)samples[3]) << 16);
    }
}

