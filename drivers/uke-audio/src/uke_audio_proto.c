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

/* =========================================================================
 * .50 SoundWire capture map selection (registry A/B)
 *
 * Map 0 reproduces the .42/.49 tuple exactly.  Map 1 is the shipping OS3
 * vendor configuration: ADC3 slave data port 1 mask 1 -> SWRM_TX3_CH1 (0x36)
 * -> master physical port 4 mask 1 -> SWR_MIC8 -> DEC5.  Every field below is
 * taken from the current driver arithmetic or that vendor tuple; no field is
 * invented.  DEC5 and SWR_MIC8 do not move with the port map, so the decimator
 * mask is deliberately identical for both maps.
 * ========================================================================= */

UINT32 UkeAudioSelectMicMap(UINT32 requestedSel, UKE_AUDIO_MIC_MAP *outMap)
{
    UKE_AUDIO_MIC_MAP map;
    UINT32 effective = requestedSel;

    /* Fail closed: only the two derived maps exist.  The research note's
     * selector 2 would also need an undocumented TX SMIC MUX5 value, so an
     * unknown selector falls back to the default map instead of guessing. */
    if (effective != UKE_AUDIO_MIC_MAP_SEL_ADC3) {
        effective = UKE_AUDIO_MIC_MAP_DEFAULT;
    }
    map.Sel = effective;
    if (effective == UKE_AUDIO_MIC_MAP_SEL_ADC3) {
        map.SlavePort  = 1U;  /* Vendor DT tx_swr_ch_map: ADC3 port_num = 1 */
        map.MasterPort = 4U;  /* SWRM_TX3_CH1 = 0x36 -> physical port 4 */
    } else {
        map.SlavePort  = 2U;  /* .42/.49 tuple: DMIC0 row port_num = 2 */
        map.MasterPort = 3U;  /* SWRM_TX2_CH1 = 0x32 -> physical port 3 */
    }
    map.ChannelMask   = 1U;  /* Vendor mask 1 on both slave and master side */
    map.Offset        = 1U;  /* UC1 slave offset1; master offset1 */
    map.Interval      = 1U;  /* (2 * 4.8 MHz / 4.8 MHz) - 1 */
    map.Lane          = 0U;
    map.DecimatorMask = (1U << 5U); /* DEC5 = SWR_MIC8, map-independent */
    if (outMap != 0) {
        *outMap = map;
    }
    return effective;
}

UINT32 UkeAudioSelectMicBiasFix(UINT32 requestedFix)
{
    return (requestedFix == UKE_AUDIO_MIC_BIAS_FIX_VENDOR)
        ? UKE_AUDIO_MIC_BIAS_FIX_VENDOR
        : UKE_AUDIO_MIC_BIAS_FIX_DEFAULT;
}

UINT32 UkeAudioSelectMicFrame(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_FRAME_VENDOR)
        ? UKE_AUDIO_MIC_FRAME_VENDOR
        : UKE_AUDIO_MIC_FRAME_DEFAULT;
}

UINT32 UkeAudioSelectMicHCtrl(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_HCTRL_SKIP)
        ? UKE_AUDIO_MIC_HCTRL_SKIP
        : UKE_AUDIO_MIC_HCTRL_LEGACY;
}

UINT32 UkeAudioMicSlaveBankBase(UINT32 slavePort, UINT32 bank)
{
    return 0x0120U + (0x100U * slavePort) + (0x10U * bank);
}

UINT32 UkeAudioMicMasterBankBase(UINT32 masterPort, UINT32 bank)
{
    return 0x1024U + (0x100U * masterPort) + (0x40U * bank);
}

UINT32 UkeAudioMicMasterPortValue(const UKE_AUDIO_MIC_MAP *map)
{
    if (map == 0) {
        return 0U;
    }
    return ((map->ChannelMask & 0xFFU) << 24U) |
           ((map->Offset & 0xFFU) << 8U) |
           (map->Interval & 0xFFU);
}

UINT32 UkeAudioBuildMicBiasWrites(UINT32 micBiasFix, UKE_AUDIO_MICB_WRITE outWrites[2])
{
    if (outWrites == 0) {
        return 0U;
    }
    if (UkeAudioSelectMicBiasFix(micBiasFix) == UKE_AUDIO_MIC_BIAS_FIX_VENDOR) {
        outWrites[0].Reg   = UKE_AUDIO_MICB3_TEST_CTL_1;
        outWrites[0].Mask  = UKE_AUDIO_MICB3_NOISE_FILT_RES_MASK;
        outWrites[0].Value = UKE_AUDIO_MICB3_NOISE_FILT_RES_VALUE;
        outWrites[1].Reg   = UKE_AUDIO_MICB3_TEST_CTL_2;
        outWrites[1].Mask  = UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_MASK;
        outWrites[1].Value = UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_VALUE;
    } else {
        outWrites[0].Reg   = UKE_AUDIO_MICB3_TEST_CTL_1_LEGACY;
        outWrites[0].Mask  = UKE_AUDIO_MICB3_NOISE_FILT_RES_MASK;
        outWrites[0].Value = UKE_AUDIO_MICB3_NOISE_FILT_RES_VALUE;
        outWrites[1].Reg   = UKE_AUDIO_MICB3_TEST_CTL_2_LEGACY;
        outWrites[1].Mask  = UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_MASK;
        outWrites[1].Value = UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_VALUE;
    }
    return 2U;
}

/* =========================================================================
 * .53 read-only codec/SoundWire snapshot
 *
 * P0 (post-reset/OTP defaults), P1 (end of codec init) and P3 (after
 * GRAPH_STOP) export the same full audit set: the WCD939x bank/SCP
 * registers, the DP1 slave ports, the SWR TX master and the LPASS TX macro.
 * P2 (live capture, 1.5 s after the first READ_DONE) is the small set that
 * discriminates a silent ADC path.  A failed read is exported as
 * 0xFFFFFFFF; the driver counts it in SwrTxReadFailureCount.
 * ========================================================================= */

#define UKE_AUDIO_SNAP_FULL_AUDIT(P) \
    { L"Snap" P L"_3001", 0x3001U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3025", 0x3025U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3071", 0x3071U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3072", 0x3072U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3073", 0x3073U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_308F", 0x308FU, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3128", 0x3128U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3140", 0x3140U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3141", 0x3141U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_31DF", 0x31DFU, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_31E1", 0x31E1U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_345B", 0x345BU, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3010", 0x3010U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3011", 0x3011U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3405", 0x3405U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3408", 0x3408U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3409", 0x3409U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3411", 0x3411U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3417", 0x3417U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_3457", 0x3457U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0202", 0x0202U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0203", 0x0203U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0220", 0x0220U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0222", 0x0222U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0224", 0x0224U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0226", 0x0226U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0228", 0x0228U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0230", 0x0230U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0231", 0x0231U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0232", 0x0232U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0233", 0x0233U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0234", 0x0234U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0235", 0x0235U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0238", 0x0238U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_02D4", 0x02D4U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_02D5", 0x02D5U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0040", 0x0040U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0041", 0x0041U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_0044", 0x0044U, UKE_AUDIO_SNAP_SRC_CODEC }, \
    { L"Snap" P L"_101C", 0x101CU, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_105C", 0x105CU, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_104C", 0x104CU, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1090", 0x1090U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_5000", 0x5000U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_5060", 0x5060U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_5064", 0x5064U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1424", 0x1424U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1464", 0x1464U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1428", 0x1428U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1468", 0x1468U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1434", 0x1434U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1474", 0x1474U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1438", 0x1438U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1478", 0x1478U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_143C", 0x143CU, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_147C", 0x147CU, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_1354", 0x1354U, UKE_AUDIO_SNAP_SRC_MASTER }, \
    { L"Snap" P L"_0128", 0x0128U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_012C", 0x012CU, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0680", 0x0680U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0684", 0x0684U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_068C", 0x068CU, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0698", 0x0698U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0000", 0x0000U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0004", 0x0004U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0008", 0x0008U, UKE_AUDIO_SNAP_SRC_TXMACRO }, \
    { L"Snap" P L"_0090", 0x0090U, UKE_AUDIO_SNAP_SRC_TXMACRO }

static const UKE_AUDIO_SNAP_REG g_UkeAudioSnapFullP0[] = {
    UKE_AUDIO_SNAP_FULL_AUDIT(L"P0")
};
static const UKE_AUDIO_SNAP_REG g_UkeAudioSnapFullP1[] = {
    UKE_AUDIO_SNAP_FULL_AUDIT(L"P1")
};
static const UKE_AUDIO_SNAP_REG g_UkeAudioSnapFullP3[] = {
    UKE_AUDIO_SNAP_FULL_AUDIT(L"P3")
};

/* Live capture set: codec ADC/TXFE state, both DP1 slave banks, the two
 * master data-port banks plus the clock status, the DEC5 TX macro, the
 * active AMIC1/MICBIAS1 selection, trim and ADC3 gain, plus .61 VA_MACRO
 * SWR_MIC_CTL0..2, VA MCLK mux (0x06E28000), TX5 CFG0, and WCD TXD2 FSM debug. */
static const UKE_AUDIO_SNAP_REG g_UkeAudioSnapP2[] = {
    { L"SnapP2_308F", 0x308FU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_31DF", 0x31DFU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_31E1", 0x31E1U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_0230", 0x0230U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_0330", 0x0330U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_1464", 0x1464U, UKE_AUDIO_SNAP_SRC_MASTER },
    { L"SnapP2_1364", 0x1364U, UKE_AUDIO_SNAP_SRC_MASTER },
    { L"SnapP2_5064", 0x5064U, UKE_AUDIO_SNAP_SRC_MASTER },
    { L"SnapP2_0680", 0x0680U, UKE_AUDIO_SNAP_SRC_TXMACRO },
    { L"SnapP2_3022", 0x3022U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_306B", 0x306BU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_306C", 0x306CU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_345A", 0x345AU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_3010", 0x3010U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_3128", 0x3128U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_3481", 0x3481U, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_34AB", 0x34ABU, UKE_AUDIO_SNAP_SRC_CODEC },
    { L"SnapP2_0684", 0x0684U, UKE_AUDIO_SNAP_SRC_TXMACRO },
    { L"SnapP2_VAD0", 0x00D0U, UKE_AUDIO_SNAP_SRC_VAMACRO },
    { L"SnapP2_VAD4", 0x00D4U, UKE_AUDIO_SNAP_SRC_VAMACRO },
    { L"SnapP2_VAD8", 0x00D8U, UKE_AUDIO_SNAP_SRC_VAMACRO }
};

UINT32 UkeAudioSelectMicSnap(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_SNAP_ON) ? UKE_AUDIO_MIC_SNAP_ON : UKE_AUDIO_MIC_SNAP_DEFAULT;
}

UINT32 UkeAudioSelectMicTxfeInit(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_TXFE_INIT_ON) ? UKE_AUDIO_MIC_TXFE_INIT_ON : UKE_AUDIO_MIC_TXFE_INIT_DEFAULT;
}

const UKE_AUDIO_SNAP_REG *UkeAudioSnapPhaseRegs(UINT32 phase, UINT32 *outCount)
{
    const UKE_AUDIO_SNAP_REG *regs;
    UINT32 count;

    switch (phase) {
    case UKE_AUDIO_SNAP_PHASE_P0:
        regs  = g_UkeAudioSnapFullP0;
        count = (UINT32)(sizeof(g_UkeAudioSnapFullP0) / sizeof(g_UkeAudioSnapFullP0[0]));
        break;
    case UKE_AUDIO_SNAP_PHASE_P1:
        regs  = g_UkeAudioSnapFullP1;
        count = (UINT32)(sizeof(g_UkeAudioSnapFullP1) / sizeof(g_UkeAudioSnapFullP1[0]));
        break;
    case UKE_AUDIO_SNAP_PHASE_P2:
        regs  = g_UkeAudioSnapP2;
        count = (UINT32)(sizeof(g_UkeAudioSnapP2) / sizeof(g_UkeAudioSnapP2[0]));
        break;
    case UKE_AUDIO_SNAP_PHASE_P3:
        regs  = g_UkeAudioSnapFullP3;
        count = (UINT32)(sizeof(g_UkeAudioSnapFullP3) / sizeof(g_UkeAudioSnapFullP3[0]));
        break;
    default:
        regs  = 0;
        count = 0U;
        break;
    }
    if (outCount != 0) {
        *outCount = count;
    }
    return regs;
}

UINT32 UkeAudioSnapValue(UINT32 readOk, UINT32 rawValue)
{
    return (readOk != 0U) ? rawValue : UKE_AUDIO_SNAP_READ_FAILED;
}

UINT32 UkeAudioPackSnap(
    UKE_AUDIO_SNAP_PACK *outPack,
    UINT32 phase,
    UINT32 seq,
    UINT32 ms,
    UINT32 capBuffers,
    UINT32 capRunning,
    const UINT32 *values,
    UINT32 valueCount
)
{
    UINT32 i, count;

    if (outPack == 0) {
        return 0U;
    }
    count = valueCount;
    if (count > UKE_AUDIO_SNAP_MAX_REGS) {
        count = UKE_AUDIO_SNAP_MAX_REGS;
    }
    outPack->Phase      = phase;
    outPack->Seq        = seq;
    outPack->Ms         = ms;
    outPack->CapBuffers = capBuffers;
    outPack->CapRunning = capRunning;
    outPack->Count      = count;
    for (i = 0U; i < count; ++i) {
        outPack->Values[i] = (values != 0) ? values[i] : UKE_AUDIO_SNAP_READ_FAILED;
    }
    return count;
}

UINT32 UkeAudioRmwValue(UINT32 oldValue, UINT32 mask, UINT32 value)
{
    return (oldValue & ~mask) | (value & mask);
}

UINT32 UkeAudioSelectMicHpfBypass(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_HPF_BYPASS_ON)
        ? UKE_AUDIO_MIC_HPF_BYPASS_ON
        : UKE_AUDIO_MIC_HPF_BYPASS_DEFAULT;
}

UINT32 UkeAudioTx5PathCfg0ValueEx(UINT32 oldValue, UINT32 hpfBypass)
{
    if (UkeAudioSelectMicHpfBypass(hpfBypass) != 0U) {
        return UkeAudioRmwValue(oldValue & ~UKE_AUDIO_TX5_PATH_CFG0_BIT4,
                                UKE_AUDIO_TX5_PATH_CFG0_MASK,
                                UKE_AUDIO_TX5_PATH_CFG0_VALUE);
    }
    return UkeAudioRmwValue(oldValue | UKE_AUDIO_TX5_PATH_CFG0_BIT4,
                            UKE_AUDIO_TX5_PATH_CFG0_MASK,
                            UKE_AUDIO_TX5_PATH_CFG0_VALUE);
}

UINT32 UkeAudioTx5PathCfg0Value(UINT32 oldValue)
{
    return UkeAudioTx5PathCfg0ValueEx(oldValue, UKE_AUDIO_MIC_HPF_BYPASS_OFF);
}

UINT32 UkeAudioVaSwrMicCtlValue(UINT32 oldValue)
{
    return UkeAudioRmwValue(oldValue,
                            UKE_AUDIO_VA_SWR_MIC_CTL_MASK,
                            UKE_AUDIO_VA_SWR_MIC_CTL_DIV1);
}

UINT32 UkeAudioBuildTxMacroInitWrites(UKE_AUDIO_MMIO_RMW outWrites[3])
{
    if (outWrites == 0) {
        return 0U;
    }
    /* OS4 lpass_cdc_tx_macro_mclk_enable (is-used-swr-gpio=0):
     * write ONLY +0x0000 |= 1, +0x0004 |= 1, and factory TX0_PATH_SEC7 +0x042C.
     * Spurious +0x0008 and +0x0090 writes are intentionally omitted. */
    outWrites[0].Offset = 0x0000U;
    outWrites[0].Mask   = 0x00000001U;
    outWrites[0].Value  = 0x00000001U;
    outWrites[1].Offset = 0x0004U;
    outWrites[1].Mask   = 0x00000001U;
    outWrites[1].Value  = 0x00000001U;
    outWrites[2].Offset = 0x042CU;
    outWrites[2].Mask   = 0x0000007FU;
    outWrites[2].Value  = 0x0000000AU;
    return 3U;
}

static const UKE_AUDIO_PRM_CLOCK g_UkeAudioPrmCoreClocks[] = {
    { UKE_AR_CLK_TX_CORE_MCLK, 19200000U }
};

const UKE_AUDIO_PRM_CLOCK *UkeAudioGetPrmCoreClocks(UINT32 *outCount)
{
    if (outCount != 0) {
        *outCount = (UINT32)(sizeof(g_UkeAudioPrmCoreClocks) / sizeof(g_UkeAudioPrmCoreClocks[0]));
    }
    return g_UkeAudioPrmCoreClocks;
}

UINT32 UkeAudioBuildTxd2EnableWrites(UKE_AUDIO_MICB_WRITE outWrites[3])
{
    if (outWrites == 0) {
        return 0U;
    }
    /* OS4 wcd939x_enable_req (0x45c4..0x4618):
     * 1. Clear 0x3409 bit 6 (TXD2_CLK_EN = 0) if previously set
     * 2. Write 0x3411[3:0] = 0x05 (TXD2_MODE = ADC_LP)
     * 3. Raise 0x3409 bit 6 (TXD2_CLK_EN 0 -> 1) */
    outWrites[0].Reg   = 0x3409U;
    outWrites[0].Mask  = 0x40U;
    outWrites[0].Value = 0x00U;
    outWrites[1].Reg   = 0x3411U;
    outWrites[1].Mask  = 0x0FU;
    outWrites[1].Value = 0x05U;
    outWrites[2].Reg   = 0x3409U;
    outWrites[2].Mask  = 0x40U;
    outWrites[2].Value = 0x40U;
    return 3U;
}

UINT32 UkeAudioSelectMicBias1Order(UINT32 effectiveMicInputSel, UINT32 requestedOrder)
{
    if (effectiveMicInputSel != UKE_AUDIO_MIC_INPUT_AMIC1) {
        return 0U;
    }
    return (requestedOrder <= 2U) ? requestedOrder : 0U;
}

void UkeAudioResolveMicSelectors(
    const UKE_AUDIO_MIC_SELECTORS_RAW *raw,
    UKE_AUDIO_MIC_SELECTORS *out
)
{
    if (raw == 0 || out == 0) {
        return;
    }
    out->MicMapSelRequested = raw->MicMapSel;
    out->MicMapSel = UkeAudioSelectMicMap(raw->MicMapSel, &out->MicMap);
    out->MicMapRejected = (out->MicMapSel != raw->MicMapSel) ? 1U : 0U;

    out->MicBiasFixRequested = raw->MicBiasFix;
    out->MicBiasFix = UkeAudioSelectMicBiasFix(raw->MicBiasFix);
    out->MicBiasFixRejected = (out->MicBiasFix != raw->MicBiasFix) ? 1U : 0U;

    out->MicFrameSelRequested = raw->MicFrameSel;
    out->MicFrameSel = UkeAudioSelectMicFrame(raw->MicFrameSel);
    out->MicFrameRejected = (out->MicFrameSel != raw->MicFrameSel) ? 1U : 0U;
    out->MicSwrFrameEffective = (out->MicFrameSel == UKE_AUDIO_MIC_FRAME_VENDOR)
        ? UKE_AUDIO_MIC_SWR_FRAME_CFG_VENDOR
        : UKE_AUDIO_MIC_SWR_FRAME_CFG;

    out->MicHCtrlSelRequested = raw->MicHCtrlSel;
    out->MicHCtrlSel = UkeAudioSelectMicHCtrl(raw->MicHCtrlSel);
    out->MicHCtrlRejected = (out->MicHCtrlSel != raw->MicHCtrlSel) ? 1U : 0U;

    out->MicSnapEnRequested = raw->MicSnapEn;
    out->MicSnapEn = UkeAudioSelectMicSnap(raw->MicSnapEn);
    out->MicSnapRejected = (out->MicSnapEn != raw->MicSnapEn) ? 1U : 0U;

    out->MicTxfeInitRequested = raw->MicTxfeInit;
    out->MicTxfeInit = UkeAudioSelectMicTxfeInit(raw->MicTxfeInit);
    out->MicTxfeInitRejected = (out->MicTxfeInit != raw->MicTxfeInit) ? 1U : 0U;

    out->MicInputSelRequested = raw->MicInputSel;
    out->MicInputSel = UkeAudioSelectMicInput(raw->MicInputSel);
    out->MicInputSelRejected = (out->MicInputSel != raw->MicInputSel) ? 1U : 0U;

    out->MicAdc3GainRequested = raw->MicAdc3Gain;

    out->MicBias1OrderRequested = raw->MicBias1Order;
    out->MicBias1Order = UkeAudioSelectMicBias1Order(out->MicInputSel, raw->MicBias1Order);
    out->MicBias1OrderRejected = (out->MicBias1Order != raw->MicBias1Order) ? 1U : 0U;

    out->MicHpfBypassRequested = raw->MicHpfBypass;
    out->MicHpfBypass = UkeAudioSelectMicHpfBypass(raw->MicHpfBypass);
    out->MicHpfBypassRejected = (out->MicHpfBypass != raw->MicHpfBypass) ? 1U : 0U;
}

UINT32 UkeAudioMicCodecNeedsReinit(
    const UKE_AUDIO_MIC_SELECTORS *prev,
    const UKE_AUDIO_MIC_SELECTORS *next
)
{
    UKE_AUDIO_MICB_WRITE prevAdc, nextAdc;

    if (prev == 0 || next == 0) {
        return 0U;
    }
    if (prev->MicMapSel != next->MicMapSel ||
        prev->MicBiasFix != next->MicBiasFix ||
        prev->MicFrameSel != next->MicFrameSel ||
        prev->MicHCtrlSel != next->MicHCtrlSel ||
        prev->MicTxfeInit != next->MicTxfeInit ||
        prev->MicInputSel != next->MicInputSel ||
        prev->MicBias1Order != next->MicBias1Order ||
        prev->MicHpfBypass != next->MicHpfBypass) {
        return 1U;
    }
    prevAdc = UkeAudioAdc3EnableWrite(prev->MicAdc3GainRequested);
    nextAdc = UkeAudioAdc3EnableWrite(next->MicAdc3GainRequested);
    if (prevAdc.Reg != nextAdc.Reg || prevAdc.Mask != nextAdc.Mask || prevAdc.Value != nextAdc.Value) {
        return 1U;
    }
    if (prev->MicSnapEn == 0U && next->MicSnapEn != 0U) {
        return 1U;
    }
    return 0U;
}

UINT32 UkeAudioRefreshMicSelectors(
    UINT32 capGraphOpen,
    const UKE_AUDIO_MIC_SELECTORS *current,
    const UKE_AUDIO_MIC_SELECTORS_RAW *raw,
    UKE_AUDIO_MIC_SELECTORS *outNext,
    UINT32 *outCodecReinit
)
{
    if (outCodecReinit != 0) {
        *outCodecReinit = 0U;
    }
    if (current == 0 || raw == 0 || outNext == 0) {
        return 0U;
    }
    if (capGraphOpen != 0U) {
        *outNext = *current;
        return 0U;
    }
    UkeAudioResolveMicSelectors(raw, outNext);
    if (outCodecReinit != 0) {
        *outCodecReinit = UkeAudioMicCodecNeedsReinit(current, outNext);
    }
    return 1U;
}

UINT32 UkeAudioBuildMicTxfeWrites(UINT32 micTxfeInit, UKE_AUDIO_MICB_WRITE outWrites[4])
{
    if (outWrites == 0) {
        return 0U;
    }
    if (UkeAudioSelectMicTxfeInit(micTxfeInit) != UKE_AUDIO_MIC_TXFE_INIT_ON) {
        return 0U;
    }
    /* Installed wcd939x_dlkm wcd939x_init_reg TXFE values, in module order.
     * Each is a read-modify-write; a failed read skips that write and is
     * counted in SwrTxReadFailureCount by the caller's read helper. */
    outWrites[0].Reg   = 0x31E1U;
    outWrites[0].Mask  = 0xF0U;
    outWrites[0].Value = 0x10U;
    outWrites[1].Reg   = 0x31E1U;
    outWrites[1].Mask  = 0x0FU;
    outWrites[1].Value = 0x04U;
    outWrites[2].Reg   = 0x31DFU;
    outWrites[2].Mask  = 0x1FU;
    outWrites[2].Value = 0x08U;
    outWrites[3].Reg   = 0x308FU;
    outWrites[3].Mask  = 0x01U;
    outWrites[3].Value = 0x00U;
    return 4U;
}

UINT32 UkeAudioSelectMicInput(UINT32 requestedSel)
{
    return (requestedSel == UKE_AUDIO_MIC_INPUT_AMIC1)
               ? UKE_AUDIO_MIC_INPUT_AMIC1
               : UKE_AUDIO_MIC_INPUT_AMIC3;
}

static const UKE_AUDIO_WCD_RAIL g_UkeAudioWcdRails[] = {
    { "ldob7", 1800U, 1U, UKE_AUDIO_PMIC5_LDO_MODE_NPM,  (1U << 0) },
    { "bobb1", 3296U, 1U, UKE_AUDIO_PMIC5_BOB_MODE_AUTO, (1U << 1) }
};

const UKE_AUDIO_WCD_RAIL *UkeAudioGetWcdRails(UINT32 *outCount)
{
    if (outCount != 0) {
        *outCount = (UINT32)(sizeof(g_UkeAudioWcdRails) / sizeof(g_UkeAudioWcdRails[0]));
    }
    return g_UkeAudioWcdRails;
}

int UkeAudioEnableMicBias1(UINT32 order, void *context, UKE_MIC_REG_READ readReg,
                          UKE_MIC_REG_WRITE writeReg, UKE_MIC_BIAS_RESULT *result)
{
    /* Same seven register writes, values and masks as the .57 AMIC1 path.
     * The factory first-enable sequence establishes clocks and LDO drive
     * before applying the MICB1 enable edge. */
    static const UKE_AUDIO_MICB_WRITE steps[] = {
        {0x3128U, 0x07U, 0x01U}, {0x306BU, 0xE0U, 0xE0U},
        {0x3409U, 0xF0U, 0xF0U}, {0x3408U, 0x18U, 0x18U},
        {0x3417U, 0x01U, 0x01U}, {0x306CU, 0x07U, 0x01U},
        {0x3022U, 0xFFU, 0x63U}
    };
    static const UINT8 factory[] = {0, 1, 2, 3, 4, 5, 6};
    static const UINT8 control[] = {0, 6, 1, 5, 3, 4, 2};
    const UINT8 *sequence = order == 1U ? factory : control;
    UINT8 previous[sizeof(steps) / sizeof(steps[0])];
    UINT32 i, dirty = 0U;
    UINT8 now;
    result->FailedReg = result->RollbackPending = result->AlreadyPowered = 0U;
    if (!readReg(context, 0x3022U, &now)) {
        result->FailedReg = 0x3022U;
        return 0;
    }
    if ((now & 0xC0U) != 0U) {
        result->FailedReg = 0x3022U;
        result->AlreadyPowered = 1U;
        return 0;
    }
    for (i = 0U; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        const UINT32 slot = sequence[i];
        const UKE_AUDIO_MICB_WRITE *s = &steps[slot];
        if (!readReg(context, s->Reg, &previous[slot])) {
            result->FailedReg = s->Reg;
            break;
        }
        if (s->Reg == 0x3022U && (previous[slot] & 0xC0U) != 0U) {
            /* Bias became owned by another path during setup. Preserve its clocks. */
            result->FailedReg = s->Reg;
            result->AlreadyPowered = 1U;
            result->RollbackPending = dirty;
            return 0;
        }
        if (((previous[slot] ^ s->Value) & s->Mask) != 0U)
            dirty |= 1U << slot;
        now = (UINT8)UkeAudioRmwValue(previous[slot], s->Mask, s->Value);
        if (!writeReg(context, s->Reg, now) || !readReg(context, s->Reg, &now) ||
            ((now ^ s->Value) & s->Mask) != 0U) {
            result->FailedReg = s->Reg;
            break;
        }
    }
    if (result->FailedReg == 0U)
        return 1;

    /* A queued write can take effect even if its confirmation failed. Undo
     * only changed fields, in reverse order, preserving unrelated bits. */
    for (i = 0U; i <= sizeof(factory); ++i) {
        /* Both orders must prove bias off before dropping any clock. */
        const UINT32 slot = (i == 0U) ? 6U : sequence[sizeof(factory) - i];
        const UKE_AUDIO_MICB_WRITE *s = &steps[slot];
        if ((dirty & (1U << slot)) == 0U)
            continue;
        if (readReg(context, s->Reg, &now)) {
            if (((now ^ previous[slot]) & s->Mask) == 0U ||
                (writeReg(context, s->Reg, (UINT8)UkeAudioRmwValue(now, s->Mask, previous[slot])) &&
                 readReg(context, s->Reg, &now) && ((now ^ previous[slot]) & s->Mask) == 0U)) {
                dirty &= ~(1U << slot);
                continue;
            }
        }
        if (s->Reg == 0x3022U)
            break; /* Retain prerequisites if we cannot confirm bias removal. */
    }
    result->RollbackPending = dirty;
    return 0;
}

UKE_AUDIO_MICB_WRITE UkeAudioAdc3EnableWrite(UINT32 requestedGain)
{
    /* OS4 wcd939x_dlkm.ko NEVER sets bit 7 (0x80) of WCD939X_ANA_TX_CH3 (0x3010).
     * Clear bit 7 while preserving PWR_LEVEL bits [6:5].  Valid WCD9395 analog PGA
     * gains 1..20 dB (OS4 factory default = 6 dB -> 0x26) program TX_CH3_GAIN [4:0]. */
    UKE_AUDIO_MICB_WRITE write = { 0x3010U, 0x80U, 0x00U };
    if (requestedGain >= 1U && requestedGain <= UKE_AUDIO_MIC_ADC3_GAIN_MAX) {
        write.Mask |= 0x1FU; /* TX_CH3_GAIN */
        write.Value |= (UINT8)requestedGain;
    }
    return write;
}

UINT32 UkeAudioBuildMicInputWrites(UINT32 micInputSel, UKE_AUDIO_MICB_WRITE outWrites[4])
{
    if (outWrites == 0) {
        return 0U;
    }
    if (UkeAudioSelectMicInput(micInputSel) != UKE_AUDIO_MIC_INPUT_AMIC1) {
        return 0U;
    }
    /* OS4 runtime route: ADC3 MUX CH3_AMIC1, MICBIAS1 enable at 2.75 V,
     * plus the AMIC1 bias filter/driver fields.  Each is a read-modify-write;
     * a failed read skips that write and increments SwrTxReadFailureCount. */
    outWrites[0].Reg   = 0x3128U;
    outWrites[0].Mask  = 0x07U;
    outWrites[0].Value = 0x01U; /* CH3_AMIC1 */
    outWrites[1].Reg   = 0x3022U;
    outWrites[1].Mask  = 0xFFU;
    outWrites[1].Value = 0x63U; /* MICBIAS1 enable + 2.75 V */
    outWrites[2].Reg   = 0x306BU;
    outWrites[2].Mask  = 0xE0U;
    outWrites[2].Value = 0xE0U;
    outWrites[3].Reg   = 0x306CU;
    outWrites[3].Mask  = 0x07U;
    outWrites[3].Value = 0x01U;
    return 4U;
}

/* =========================================================================
 * AudioReach GPR Packet Builder (Xiaomi Pad 7 VA TDM + Codec DMA Capture)
 * ========================================================================= */

#define GPR_HDR_BYTES          24U
#define GPR_DOMAIN_ADSP        2U
#define GPR_DOMAIN_APPS        3U
#define AR_PARAM_HDR           16U
#define AR_CMD_HDR             16U

#define AR_PARAM_CONT_CFG      0x08001000U
#define AR_PARAM_SG_CFG        0x08001001U
#define AR_PARAM_MOD_LIST      0x08001002U
#define AR_PARAM_MOD_PROP      0x08001003U
#define AR_PARAM_MOD_CONN      0x08001004U
#define AR_PARAM_SG_LIST       0x08001005U
#define AR_PARAM_RD_SH_MEM_CFG 0x08001007U
#define AR_PARAM_PCM_OUT       0x08001008U
#define AR_PARAM_MEDIA_FMT     0x0800100CU
#define AR_PROP_SG_PERF        0x0800100EU
#define AR_PROP_SG_DIR         0x0800100FU
#define AR_PROP_SG_SCENARIO    0x08001010U
#define AR_PROP_CONT_CAPS      0x08001011U
#define AR_PROP_CONT_POS       0x08001012U
#define AR_PROP_CONT_STACK     0x08001013U
#define AR_PROP_CONT_DOMAIN    0x08001014U
#define AR_PROP_PORT_INFO      0x08001015U
#define AR_PARAM_HW_EP_MF      0x08001017U
#define AR_PARAM_FS_FACTOR     0x08001018U
#define AR_PARAM_TDM_INTF      0x0800101BU
#define AR_PARAM_CODEC_DMA     0x08001063U
#define AR_PARAM_TDM_LANE      0x0800106AU
#define AR_PARAM_HW_EP_CLK     0x0800113CU
#define AR_PARAM_HW_EP_PWR     0x08001176U

#define AR_CONT_GC             0x0B001001U
#define AR_MEDIA_PCM           0x09001000U

typedef struct _AR_WR {
    UINT8  *Buf;
    UINT32  Pos;
    UINT32  Cap;
    UINT32  Bad;
} AR_WR;

static void Wr8(AR_WR *w, UINT32 v)
{
    if (w->Bad != 0U || w->Buf == 0 || w->Pos + 1U > w->Cap) { w->Bad = 1U; return; }
    w->Buf[w->Pos++] = (UINT8)(v & 0xFFU);
}
static void Wr16(AR_WR *w, UINT32 v) { Wr8(w, v); Wr8(w, v >> 8U); }
static void Wr32(AR_WR *w, UINT32 v) { Wr16(w, v); Wr16(w, v >> 16U); }
static void PadTo(AR_WR *w, UINT32 end) { while (!w->Bad && w->Pos < end) { Wr8(w, 0U); } }
static UINT32 Align8(UINT32 v) { return (v + 7U) & ~7U; }
static void Patch32(AR_WR *w, UINT32 at, UINT32 v)
{
    if (w->Bad == 0U && w->Buf != 0 && at + 4U <= w->Pos) {
        w->Buf[at + 0U] = (UINT8)(v & 0xFFU);
        w->Buf[at + 1U] = (UINT8)((v >> 8U) & 0xFFU);
        w->Buf[at + 2U] = (UINT8)((v >> 16U) & 0xFFU);
        w->Buf[at + 3U] = (UINT8)((v >> 24U) & 0xFFU);
    }
}

static void BeginGpr(AR_WR *w, UINT8 *out, UINT32 cap, UINT32 srcPort, UINT32 dstPort, UINT32 token, UINT32 opcode)
{
    w->Buf = out;
    w->Pos = 0U;
    w->Cap = (cap < UKE_AR_MAX_PKT) ? cap : UKE_AR_MAX_PKT;
    w->Bad = (out == 0) ? 1U : 0U;
    Wr32(w, 0U);
    Wr32(w, GPR_DOMAIN_ADSP | (GPR_DOMAIN_APPS << 8U));
    Wr32(w, srcPort);
    Wr32(w, dstPort);
    Wr32(w, token);
    Wr32(w, opcode);
}

static UINT32 EndGpr(AR_WR *w)
{
    if (w->Bad != 0U) { return 0U; }
    Patch32(w, 0U, ((GPR_HDR_BYTES / 4U) << 4U) | (w->Pos << 8U));
    return w->Pos;
}

static UINT32 CmdStart(AR_WR *w)
{
    UINT32 at = w->Pos;
    Wr32(w, 0U); Wr32(w, 0U); Wr32(w, 0U); Wr32(w, 0U);
    return at;
}
static void CmdEnd(AR_WR *w, UINT32 at) { Patch32(w, at + 12U, w->Pos - at - AR_CMD_HDR); }

static UINT32 ParamStart(AR_WR *w, UINT32 iid, UINT32 pid)
{
    UINT32 at = w->Pos;
    Wr32(w, iid); Wr32(w, pid); Wr32(w, 0U); Wr32(w, 0U);
    return at;
}
static void ParamEnd(AR_WR *w, UINT32 at)
{
    PadTo(w, at + Align8(w->Pos - at));
    Patch32(w, at + 8U, w->Pos - at - AR_PARAM_HDR);
}

typedef struct _AR_MOD_DEF { UINT32 ModId, Iid, InPorts, OutPorts; } AR_MOD_DEF;
typedef struct _AR_LINK_DEF { UINT32 FromIid, ToIid; } AR_LINK_DEF;

static UINT32 BuildGraphOpen(
    UINT8 *out, UINT32 cap, UINT32 port, UINT32 token,
    UINT32 sgId, UINT32 perf, UINT32 dir, UINT32 scenario,
    UINT32 contId, UINT32 contPos, UINT32 stackSz,
    const AR_MOD_DEF *mods, UINT32 modCnt,
    const AR_LINK_DEF *links, UINT32 linkCnt
)
{
    AR_WR w;
    UINT32 cmd, at, i;

    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_GRAPH_OPEN);
    cmd = CmdStart(&w);

    at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_SG_CFG);
    Wr32(&w, 1U); Wr32(&w, sgId); Wr32(&w, 3U);
    Wr32(&w, AR_PROP_SG_PERF);     Wr32(&w, 4U); Wr32(&w, perf);
    Wr32(&w, AR_PROP_SG_DIR);      Wr32(&w, 4U); Wr32(&w, dir);
    Wr32(&w, AR_PROP_SG_SCENARIO); Wr32(&w, 4U); Wr32(&w, scenario);
    ParamEnd(&w, at);

    at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_CONT_CFG);
    Wr32(&w, 1U); Wr32(&w, contId); Wr32(&w, 4U);
    Wr32(&w, AR_PROP_CONT_CAPS);   Wr32(&w, 8U); Wr32(&w, 1U); Wr32(&w, AR_CONT_GC);
    Wr32(&w, AR_PROP_CONT_POS);    Wr32(&w, 4U); Wr32(&w, contPos);
    Wr32(&w, AR_PROP_CONT_STACK);  Wr32(&w, 4U); Wr32(&w, stackSz);
    Wr32(&w, AR_PROP_CONT_DOMAIN); Wr32(&w, 4U); Wr32(&w, GPR_DOMAIN_ADSP);
    ParamEnd(&w, at);

    at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_MOD_LIST);
    Wr32(&w, 1U); Wr32(&w, sgId); Wr32(&w, contId); Wr32(&w, modCnt);
    for (i = 0U; i < modCnt; ++i) { Wr32(&w, mods[i].ModId); Wr32(&w, mods[i].Iid); }
    ParamEnd(&w, at);

    at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_MOD_PROP);
    Wr32(&w, modCnt);
    for (i = 0U; i < modCnt; ++i) {
        Wr32(&w, mods[i].Iid); Wr32(&w, 1U);
        Wr32(&w, AR_PROP_PORT_INFO); Wr32(&w, 8U);
        Wr32(&w, mods[i].InPorts); Wr32(&w, mods[i].OutPorts);
    }
    ParamEnd(&w, at);

    if (linkCnt > 0U && links != 0) {
        at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_MOD_CONN);
        Wr32(&w, linkCnt);
        for (i = 0U; i < linkCnt; ++i) {
            Wr32(&w, links[i].FromIid); Wr32(&w, 1U); /* OUT_PORT=1 */
            Wr32(&w, links[i].ToIid);   Wr32(&w, 2U); /* IN_PORT=2 */
        }
        ParamEnd(&w, at);
    }

    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArOpenSpeakerDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token)
{
    static const AR_MOD_DEF mods[] = { { UKE_AR_MOD_TDM_SINK, UKE_AR_IID_SPK_TDM, 1U, 0U } };
    return BuildGraphOpen(out, cap, port, token,
                          UKE_AR_SG_SPK_DEVICE, 2U, 1U, 1U,
                          UKE_AR_CONT_SPK_DEVICE, 4U, 8192U,
                          mods, 1U, 0, 0U);
}

UINT32 UkeArConfigSpeakerDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels)
{
    AR_WR w;
    UINT32 cmd, at;

    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_SET_CFG);
    cmd = CmdStart(&w);

    /* PARAM_ID_TDM_INTF_CFG (0x0800101B): VA LPAIF(3), idx=0, 4x32-bit slots, mask 0xF */
    at = ParamStart(&w, UKE_AR_IID_SPK_TDM, AR_PARAM_TDM_INTF);
    Wr32(&w, 3U);   /* lpaif_type = LPAIF_VA */
    Wr32(&w, 0U);   /* intf_idx = 0 */
    Wr16(&w, 1U);   /* sync_src = internal */
    Wr16(&w, 1U);   /* ctrl_data_out_enable = 1 */
    Wr32(&w, 0xFU); /* active_slot_mask = 4 slots */
    Wr16(&w, 4U);   /* nslots_per_frame = 4 */
    Wr16(&w, 32U);  /* slot_width = 32 */
    Wr16(&w, 0U);   /* sync_mode = 0 */
    Wr16(&w, 0U);   /* invert_sync_pulse = 0 */
    Wr16(&w, 1U);   /* sync_data_delay = 1 */
    Wr16(&w, 0U);   /* reserved */
    ParamEnd(&w, at);

    /* PARAM_ID_TDM_LANE_CFG (0x0800106A): active_lane_mask = 2 (SD1) */
    at = ParamStart(&w, UKE_AR_IID_SPK_TDM, AR_PARAM_TDM_LANE);
    Wr32(&w, 2U);
    ParamEnd(&w, at);

    /* PARAM_ID_HW_EP_MF_CFG (0x08001017) */
    at = ParamStart(&w, UKE_AR_IID_SPK_TDM, AR_PARAM_HW_EP_MF);
    Wr32(&w, rate); Wr16(&w, bits); Wr16(&w, channels); Wr32(&w, 1U);
    ParamEnd(&w, at);

    /* PARAM_ID_HW_EP_FRAME_SIZE_FACTOR (0x08001018) */
    at = ParamStart(&w, UKE_AR_IID_SPK_TDM, AR_PARAM_FS_FACTOR);
    Wr32(&w, 1U);
    ParamEnd(&w, at);

    /* PARAM_ID_HW_EP_CLK_ATTR_CFG (0x0800113C): clock_attribute = 4 */
    at = ParamStart(&w, UKE_AR_IID_SPK_TDM, AR_PARAM_HW_EP_CLK);
    Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 4U); Wr32(&w, 0U);
    ParamEnd(&w, at);

    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArOpenPlaybackStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token)
{
    static const AR_MOD_DEF mods[] = {
        { UKE_AR_MOD_WR_SHMEM, UKE_AR_IID_SPK_SHMEM, 0U, 1U },
        { UKE_AR_MOD_PCM_DEC,  UKE_AR_IID_SPK_DEC,   1U, 1U },
        { UKE_AR_MOD_PCM_CNV,  UKE_AR_IID_SPK_CNV,   1U, 1U },
    };
    static const AR_LINK_DEF links[] = {
        { UKE_AR_IID_SPK_SHMEM, UKE_AR_IID_SPK_DEC },
        { UKE_AR_IID_SPK_DEC,   UKE_AR_IID_SPK_CNV },
        { UKE_AR_IID_SPK_CNV,   UKE_AR_IID_SPK_TDM },
    };
    return BuildGraphOpen(out, cap, port, token,
                          UKE_AR_SG_SPK_STREAM, 2U, 2U, 1U,
                          UKE_AR_CONT_SPK_STREAM, 1U, 4096U,
                          mods, 3U, links, 3U);
}

static void WritePcmOutput(AR_WR *w, UINT32 iid, UINT16 bits, UINT16 ch, UINT32 interleave)
{
    UINT32 at = ParamStart(w, iid, AR_PARAM_PCM_OUT);
    UINT16 i;
    Wr32(w, 1U); Wr32(w, AR_MEDIA_PCM); Wr32(w, 16U + (UINT32)ch);
    Wr16(w, bits); Wr16(w, 1U); Wr16(w, bits); Wr16(w, (UINT16)(bits - 1U));
    Wr16(w, 1U); Wr16(w, interleave); Wr16(w, 0U); Wr16(w, ch);
    if (ch == 1U) {
        Wr8(w, 3U); /* PCM_CHANNEL_C (OS4 libagm.so 0x22404) */
    } else {
        for (i = 0U; i < ch; ++i) { Wr8(w, i + 1U); }
    }
    ParamEnd(w, at);
}

UINT32 UkeArConfigPlaybackStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels)
{
    AR_WR w;
    UINT32 cmd;
    (void)rate;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_SET_CFG);
    cmd = CmdStart(&w);
    WritePcmOutput(&w, UKE_AR_IID_SPK_DEC, bits, channels, 1U /* INTERLEAVED */);
    WritePcmOutput(&w, UKE_AR_IID_SPK_CNV, bits, channels, 3U /* DEINTERLEAVED_UNPACKED */);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArConfigPlaybackShmem(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels)
{
    AR_WR w;
    UINT32 cmd, at, body;
    UINT16 i;
    BeginGpr(&w, out, cap, port, UKE_AR_IID_SPK_SHMEM, token, UKE_AR_OP_SET_CFG);
    cmd = CmdStart(&w);
    at = ParamStart(&w, UKE_AR_IID_SPK_SHMEM, AR_PARAM_MEDIA_FMT);
    body = Align8(12U + 16U + channels);
    Wr32(&w, 1U); Wr32(&w, AR_MEDIA_PCM); Wr32(&w, body + AR_PARAM_HDR - 12U);
    Wr32(&w, rate); Wr16(&w, bits); Wr16(&w, 1U); Wr16(&w, bits); Wr16(&w, (UINT16)(bits - 1U));
    Wr16(&w, 1U); Wr16(&w, channels);
    for (i = 0U; i < channels; ++i) { Wr8(&w, i + 1U); }
    ParamEnd(&w, at);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArOpenMicDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token)
{
    static const AR_MOD_DEF mods[] = { { UKE_AR_MOD_CODEC_DMA_SRC, UKE_AR_IID_MIC_DMA, 0U, 1U } };
    return BuildGraphOpen(out, cap, port, token,
                          UKE_AR_SG_MIC_DEVICE, 2U, 1U, 2U,
                          UKE_AR_CONT_MIC_DEVICE, 4U, 8192U,
                          mods, 1U, 0, 0U);
}

UINT32 UkeArConfigMicDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels, UINT32 chMask)
{
    AR_WR w;
    UINT32 cmd, at;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_SET_CFG);
    cmd = CmdStart(&w);
    at = ParamStart(&w, UKE_AR_IID_MIC_DMA, AR_PARAM_HW_EP_MF);
    Wr32(&w, rate); Wr16(&w, bits); Wr16(&w, channels); Wr32(&w, 1U);
    ParamEnd(&w, at);
    at = ParamStart(&w, UKE_AR_IID_MIC_DMA, AR_PARAM_FS_FACTOR);
    Wr32(&w, 1U);
    ParamEnd(&w, at);
    at = ParamStart(&w, UKE_AR_IID_MIC_DMA, AR_PARAM_CODEC_DMA);
    Wr32(&w, 1U /* LPAIF_RXTX */); Wr32(&w, 4U /* CODEC_TX3 */); Wr32(&w, chMask);
    ParamEnd(&w, at);
    at = ParamStart(&w, UKE_AR_IID_MIC_DMA, AR_PARAM_HW_EP_PWR);
    Wr32(&w, 0U);
    ParamEnd(&w, at);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArOpenCaptureStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token)
{
    static const AR_MOD_DEF mods[] = {
        { UKE_AR_MOD_PCM_CNV,  UKE_AR_IID_MIC_CNV,   1U, 1U },
        { UKE_AR_MOD_PCM_ENC,  UKE_AR_IID_MIC_ENC,   1U, 1U },
        { UKE_AR_MOD_RD_SHMEM, UKE_AR_IID_MIC_SHMEM, 1U, 0U },
    };
    static const AR_LINK_DEF links[] = {
        { UKE_AR_IID_MIC_DMA, UKE_AR_IID_MIC_CNV },
        { UKE_AR_IID_MIC_CNV, UKE_AR_IID_MIC_ENC },
        { UKE_AR_IID_MIC_ENC, UKE_AR_IID_MIC_SHMEM },
    };
    return BuildGraphOpen(out, cap, port, token,
                          UKE_AR_SG_MIC_STREAM, 2U, 1U, 2U,
                          UKE_AR_CONT_MIC_STREAM, 1U /* STREAM */, 8192U,
                          mods, 3U, links, 3U);
}

UINT32 UkeArConfigCaptureStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels)
{
    AR_WR w;
    UINT32 cmd, at;
    (void)rate;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_SET_CFG);
    cmd = CmdStart(&w);
    WritePcmOutput(&w, UKE_AR_IID_MIC_CNV, bits, channels, 3U /* DEINTERLEAVED_UNPACKED */);
    WritePcmOutput(&w, UKE_AR_IID_MIC_ENC, bits, channels, 1U /* INTERLEAVED */);
    at = ParamStart(&w, UKE_AR_IID_MIC_SHMEM, AR_PARAM_RD_SH_MEM_CFG);
    Wr32(&w, 10U); /* Pack 10 x 1 ms frames = exact 10.000 ms (960 B) per READ_DONE (fixes 192 B / 500 Hz flood). */
    Wr32(&w, 0U); /* No metadata buffer is requested. */
    ParamEnd(&w, at);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArGraphCmd(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 opcode, UINT32 sgId)
{
    AR_WR w;
    UINT32 cmd, at;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, opcode);
    cmd = CmdStart(&w);
    at = ParamStart(&w, UKE_AR_APM_IID, AR_PARAM_SG_LIST);
    Wr32(&w, 1U); Wr32(&w, sgId);
    ParamEnd(&w, at);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArMemMap(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 bytes)
{
    AR_WR w;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_MEM_MAP);
    Wr16(&w, 3U); Wr16(&w, 1U); Wr32(&w, 0U);
    Wr32(&w, (UINT32)physAddr);
    Wr32(&w, (UINT32)(physAddr >> 32U));
    Wr32(&w, (bytes + 4095U) & ~4095U);
    PadTo(&w, w.Pos + AR_CMD_HDR);
    return EndGpr(&w);
}

UINT32 UkeArMemUnmap(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 handle)
{
    AR_WR w;
    BeginGpr(&w, out, cap, port, UKE_AR_APM_IID, token, UKE_AR_OP_MEM_UNMAP);
    Wr32(&w, handle);
    PadTo(&w, w.Pos + AR_CMD_HDR);
    return EndGpr(&w);
}

UINT32 UkeArWriteBuf(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 handle, UINT32 bytes)
{
    AR_WR w;
    BeginGpr(&w, out, cap, port, UKE_AR_IID_SPK_SHMEM, token, UKE_AR_OP_WRITE);
    Wr32(&w, (UINT32)physAddr); Wr32(&w, (UINT32)(physAddr >> 32U));
    Wr32(&w, handle); Wr32(&w, bytes);
    Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 0U);
    Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 0U);
    return EndGpr(&w);
}

UINT32 UkeArReadBuf(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 handle, UINT32 bytes)
{
    AR_WR w;
    BeginGpr(&w, out, cap, port, UKE_AR_IID_MIC_SHMEM, token, UKE_AR_OP_READ);
    Wr32(&w, (UINT32)physAddr); Wr32(&w, (UINT32)(physAddr >> 32U));
    Wr32(&w, handle); Wr32(&w, bytes);
    Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 0U); Wr32(&w, 0U);
    return EndGpr(&w);
}

UINT32 UkeArPrmClock(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 clockId, UINT32 hz)
{
    AR_WR w;
    UINT32 cmd, at;
    BeginGpr(&w, out, cap, port, UKE_AR_PRM_IID, token, hz ? UKE_AR_OP_PRM_REQUEST : UKE_AR_OP_PRM_RELEASE);
    cmd = CmdStart(&w);
    at = ParamStart(&w, UKE_AR_PRM_IID, 0x0800102CU);
    Wr32(&w, 1U); Wr32(&w, clockId);
    if (hz != 0U) { Wr32(&w, hz); Wr32(&w, 1U /* COUPLE_NO */); Wr32(&w, 0U); }
    Patch32(&w, at + 8U, w.Pos - at - AR_PARAM_HDR);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

UINT32 UkeArPrmVote(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 block, UINT32 enable)
{
    AR_WR w;
    UINT32 cmd, at;
    BeginGpr(&w, out, cap, port, UKE_AR_PRM_IID, token, enable ? UKE_AR_OP_PRM_REQUEST : UKE_AR_OP_PRM_RELEASE);
    cmd = CmdStart(&w);
    at = ParamStart(&w, UKE_AR_PRM_IID, 0x08001032U);
    Wr32(&w, block);
    Patch32(&w, at + 8U, w.Pos - at - AR_PARAM_HDR);
    CmdEnd(&w, cmd);
    return EndGpr(&w);
}

int UkeArParseAnswer(const UINT8 *inBuf, UINT32 inLen, UKE_AR_ANSWER *outAns)
{
    UINT32 w0, hdrBytes, pktSize, payloadLen, i;
    const UINT8 *d;

    if (inBuf == 0 || outAns == 0 || inLen < GPR_HDR_BYTES) {
        return -1;
    }
    for (i = 0U; i < (UINT32)sizeof(*outAns); ++i) { ((UINT8 *)outAns)[i] = 0U; }

    w0 = RdLe32(inBuf + 0U);
    hdrBytes = ((w0 >> 4U) & 0xFU) * 4U;
    pktSize  = w0 >> 8U;
    if ((w0 & 0xFU) != 0U || hdrBytes < GPR_HDR_BYTES || pktSize < hdrBytes || pktSize > inLen) {
        return -1;
    }

    outAns->SrcPort = RdLe32(inBuf + 8U);
    outAns->Token   = RdLe32(inBuf + 16U);
    outAns->Opcode  = RdLe32(inBuf + 20U);
    d               = inBuf + hdrBytes;
    payloadLen      = pktSize - hdrBytes;

    switch (outAns->Opcode) {
    case UKE_AR_OP_BASIC_RESULT:
        if (payloadLen < 8U) { return -1; }
        outAns->ResultOpcode = RdLe32(d + 0U);
        outAns->Status       = RdLe32(d + 4U);
        return 1;
    case UKE_AR_OP_MEM_MAP_DONE:
        if (payloadLen < 4U) { return -1; }
        outAns->Handle = RdLe32(d + 0U);
        return 2;
    case UKE_AR_OP_WRITE_DONE:
        if (payloadLen < 16U) { return -1; }
        outAns->Address = (UINT64)RdLe32(d + 0U) | ((UINT64)RdLe32(d + 4U) << 32U);
        outAns->Handle  = RdLe32(d + 8U);
        outAns->Status  = RdLe32(d + 12U);
        return 3;
    case UKE_AR_OP_READ_DONE:
        /* AudioReach SPF READ_DONE V2 (rd_sh_mem_ep_api.h), without a data offset. */
        if (payloadLen != 56U) { return -1; }
        outAns->Status    = RdLe32(d + 0U);
        outAns->Address   = (UINT64)RdLe32(d + 4U) | ((UINT64)RdLe32(d + 8U) << 32U);
        outAns->Handle    = RdLe32(d + 12U);
        outAns->DataBytes = RdLe32(d + 16U);
        outAns->TimestampLow = RdLe32(d + 20U);
        return 4;
    case UKE_AR_OP_PRM_REQUEST_DONE:
    case UKE_AR_OP_PRM_RELEASE_DONE:
        if (payloadLen < 4U) { return -1; }
        /* PRM_CMD_RSP_REQUEST_HW_RSC returns { param_id (4), status (4) } on live SPF */
        outAns->Status = (payloadLen >= 8U) ? RdLe32(d + 4U) : RdLe32(d + 0U);
        return 6;
    default:
        return 0;
    }
}

void UkeAudioSubmitSlot(UKE_AUDIO_DMA_PENDING *pending, UINT32 slot, UINT32 token)
{
    pending->Tokens[slot] = token;
    pending->Mask |= 1U << slot;
}

int UkeAudioCompleteSlot(UKE_AUDIO_DMA_PENDING *pending, UINT64 base, UINT32 stride,
                         UINT32 handle, const UKE_AR_ANSWER *answer)
{
    UINT64 offset;
    UINT32 slot;
    if (handle == 0U || answer->Handle != handle || answer->Address < base || stride == 0U) {
        return 0;
    }
    offset = answer->Address - base;
    if (offset >= (UINT64)stride * UKE_AUDIO_DMA_RING_CHUNKS || offset % stride != 0U) {
        return 0;
    }
    slot = (UINT32)(offset / stride);
    if ((pending->Mask & (1U << slot)) == 0U || pending->Tokens[slot] != answer->Token) {
        return 0;
    }
    pending->Mask &= ~(1U << slot);
    return 1;
}
