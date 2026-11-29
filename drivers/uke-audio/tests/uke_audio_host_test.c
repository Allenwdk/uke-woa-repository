// SPDX-License-Identifier: MIT
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "uke_audio_proto.h"

static int gPass = 0, gFail = 0;
#define CHECK(c, m) do { if (c) gPass++; else { gFail++; fprintf(stderr, "FAIL [%d]: %s\n", __LINE__, m); } } while (0)

static double MeasureDspSineDb(double freqHz, UINT32 volumePct, int leftOnly, double *outRightRatioDb)
{
    UKE_AUDIO_DSP_STATE dsp;
    static INT16 inBuf[9600 * 2];
    static INT16 outBuf[9600 * 4];
    const double fs = 48000.0;
    const double pi2 = 6.28318530717958647692;
    const double amp = 4000.0; /* well below soft-knee limiter threshold */
    UINT32 i, start = 4800U, n = 4800U;
    double reL = 0.0, imL = 0.0, reR = 0.0, imR = 0.0;
    double magL, magR;

    for (i = 0U; i < 9600U; ++i) {
        double v = amp * sin((pi2 * freqHz * (double)i) / fs);
        inBuf[i * 2U + 0U] = (INT16)(v >= 0.0 ? (v + 0.5) : (v - 0.5));
        inBuf[i * 2U + 1U] = leftOnly ? 0 : inBuf[i * 2U + 0U];
    }
    UkeAudioDspReset(&dsp);
    dsp.VolumePct = volumePct;
    UkeAudioStereoToQuadDspS16(inBuf, outBuf, 9600U, &dsp);

    for (i = 0U; i < n; ++i) {
        /* Sum TL + BL and TR + BR coherent axis response */
        double sL = 0.5 * ((double)outBuf[(start + i) * 4U + 2U] + (double)outBuf[(start + i) * 4U + 3U]);
        double sR = 0.5 * ((double)outBuf[(start + i) * 4U + 0U] + (double)outBuf[(start + i) * 4U + 1U]);
        double ph = (pi2 * freqHz * (double)i) / fs;
        reL += sL * cos(ph);
        imL += sL * sin(ph);
        reR += sR * cos(ph);
        imR += sR * sin(ph);
    }
    magL = sqrt((reL * reL) + (imL * imL)) / ((double)n * 0.5);
    magR = sqrt((reR * reR) + (imR * imR)) / ((double)n * 0.5);
    if (outRightRatioDb != NULL) {
        *outRightRatioDb = 20.0 * log10((magR + 1e-6) / (magL + 1e-6));
    }
    return 20.0 * log10((magL + 1e-6) / amp);
}

static void CheckQuadraticVirtualBassPurity(void)
{
    UKE_AUDIO_DSP_STATE dsp;
    static INT16 inBuf[9600 * 2];
    static INT16 outBuf[9600 * 4];
    const double fs = 48000.0;
    const double pi2 = 6.28318530717958647692;
    UINT32 i, h;
    double p75 = 0.0, p150 = 0.0, hiHarmMax = 0.0;

    for (i = 0U; i < 9600U; ++i) {
        /* 80 Hz = exact 8.0 cycles in 4800 frames (zero DFT window leakage) */
        INT16 s = (INT16)(8000.0 * sin((pi2 * 80.0 * (double)i) / fs));
        inBuf[i * 2U + 0U] = s;
        inBuf[i * 2U + 1U] = s;
    }
    UkeAudioDspReset(&dsp);
    dsp.VolumePct = 80U;
    UkeAudioStereoToQuadDspS16(inBuf, outBuf, 9600U, &dsp);

    for (h = 1U; h <= 20U; ++h) {
        double re = 0.0, im = 0.0, mag;
        double f = 80.0 * (double)h;
        for (i = 0U; i < 4800U; ++i) {
            double s = 0.5 * ((double)outBuf[(4800U + i) * 4U + 2U] + (double)outBuf[(4800U + i) * 4U + 3U]);
            double ph = (pi2 * f * (double)i) / fs;
            re += s * cos(ph);
            im += s * sin(ph);
        }
        mag = sqrt((re * re) + (im * im)) / 2400.0;
        if (h == 1U) p75 = mag;
        if (h == 2U) p150 = mag;
        if (h >= 7U && mag > hiHarmMax) hiHarmMax = mag; /* >= 560 Hz grit check */
    }
    {
        double upperThdDb = 20.0 * log10((hiHarmMax + 1e-6) / (p150 + 1e-6));
        double harm2RatioDb = 20.0 * log10((p150 + 1e-6) / (p75 + 1e-6));
        printf("Vbass 80Hz: H2/H1=%+.1f dB, upper>=560Hz/H2=%.1f dB\n", harm2RatioDb, upperThdDb);
        CHECK(p150 > 400.0 && upperThdDb < -40.0,
              "Quadratic virtual bass produces clean 2nd harmonic with <-40 dB upper spill");
    }
}

static void CheckPcmChunkStats(void)
{
    UKE_AUDIO_PCM_STATS st;
    const INT16 zeros[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    const INT16 constant[8] = { 0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234, 0x1234 };
    const INT16 pattern[4] = { -32768, 32767, 0, 1 };

    UkeAudioAnalyzePcmChunk(zeros, 8U, &st);
    CHECK(st.Samples == 8U && st.ZeroSamples == 8U && st.NonZeroSamples == 0U,
          "PCM stats: all-zero chunk counts 8 zeros");
    CHECK(st.MinSample == 0 && st.MaxSample == 0 && st.FirstPair == 0U && st.SecondPair == 0U,
          "PCM stats: all-zero chunk has zero range/pairs");

    UkeAudioAnalyzePcmChunk(constant, 8U, &st);
    CHECK(st.ZeroSamples == 0U && st.NonZeroSamples == 8U,
          "PCM stats: constant chunk counts 8 non-zeros");
    CHECK(st.MinSample == 0x1234 && st.MaxSample == 0x1234,
          "PCM stats: constant chunk min=max=0x1234");
    CHECK(st.FirstPair == 0x12341234U && st.SecondPair == 0x12341234U,
          "PCM stats: constant chunk packs pairs");

    UkeAudioAnalyzePcmChunk(pattern, 4U, &st);
    CHECK(st.MinSample == -32768 && st.MaxSample == 32767,
          "PCM stats: pattern min/max");
    CHECK(st.FirstPair == 0x7FFF8000U && st.SecondPair == 0x00010000U,
          "PCM stats: pattern first/second pairs");

    UkeAudioAnalyzePcmChunk(NULL, 0U, &st);
    CHECK(st.Samples == 0U && st.ZeroSamples == 0U && st.NonZeroSamples == 0U,
          "PCM stats: null/empty chunk is safe");
}

static void CheckMicMapSelection(void)
{
    UKE_AUDIO_MIC_MAP m;
    UINT32 sel;

    CHECK(UKE_AUDIO_MIC_MAP_DEFAULT == UKE_AUDIO_MIC_MAP_SEL_LEGACY,
          "MicMapSel default is 0 (legacy .42/.49 behavior)");
    CHECK(UKE_AUDIO_MIC_BIAS_FIX_DEFAULT == UKE_AUDIO_MIC_BIAS_FIX_LEGACY,
          "MicBiasFix default is 0 (legacy .42/.49 MICB registers)");

    /* MicMapSel=0: the exact .42/.49 DMIC0 tuple and register values. */
    memset(&m, 0xAA, sizeof(m));
    sel = UkeAudioSelectMicMap(UKE_AUDIO_MIC_MAP_SEL_LEGACY, &m);
    CHECK(sel == 0U && m.Sel == 0U, "MicMapSel=0 selects map 0");
    CHECK(m.SlavePort == 2U && m.MasterPort == 3U && m.ChannelMask == 1U,
          "Map 0 ports/mask = slave 2 / master 3 / mask 1 (DMIC0 tuple)");
    CHECK(m.Offset == 1U && m.Interval == 1U && m.Lane == 0U,
          "Map 0 offset/interval/lane = 1/1/0");
    CHECK(m.DecimatorMask == (1U << 5U), "Map 0 decimator mask = DEC5 (0x20), map-independent");
    CHECK(UkeAudioMicSlaveBankBase(m.SlavePort, 0U) == 0x0320U &&
          UkeAudioMicSlaveBankBase(m.SlavePort, 1U) == 0x0330U,
          "Map 0 slave DP2 bank bases 0x0320/0x0330");
    CHECK(UkeAudioMicMasterBankBase(m.MasterPort, 0U) == 0x1324U &&
          UkeAudioMicMasterBankBase(m.MasterPort, 1U) == 0x1364U,
          "Map 0 master port 3 bank bases 0x1324/0x1364");
    CHECK(UkeAudioMicMasterPortValue(&m) == 0x01000101U,
          "Map 0 master port value (mask<<24 | offset<<8 | interval) = 0x01000101");

    /* MicMapSel=1: vendor ADC3 tuple, same lane/offset/interval and DEC5. */
    memset(&m, 0xAA, sizeof(m));
    sel = UkeAudioSelectMicMap(UKE_AUDIO_MIC_MAP_SEL_ADC3, &m);
    CHECK(sel == 1U && m.Sel == 1U, "MicMapSel=1 selects map 1");
    CHECK(m.SlavePort == 1U && m.MasterPort == 4U && m.ChannelMask == 1U,
          "Map 1 ports/mask = slave 1 / master 4 / mask 1 (ADC3 vendor tuple)");
    CHECK(m.Offset == 1U && m.Interval == 1U && m.Lane == 0U,
          "Map 1 keeps the same UC1 offset/interval/lane 1/1/0");
    CHECK(m.DecimatorMask == (1U << 5U), "Map 1 decimator mask stays DEC5 (SWR_MIC8 unchanged)");
    CHECK(UkeAudioMicSlaveBankBase(m.SlavePort, 0U) == 0x0220U &&
          UkeAudioMicSlaveBankBase(m.SlavePort, 1U) == 0x0230U,
          "Map 1 slave DP1 bank bases 0x0220/0x0230");
    CHECK(UkeAudioMicMasterBankBase(m.MasterPort, 0U) == 0x1424U &&
          UkeAudioMicMasterBankBase(m.MasterPort, 1U) == 0x1464U,
          "Map 1 master port 4 bank bases 0x1424/0x1464");
    CHECK(UkeAudioMicMasterPortValue(&m) == 0x01000101U,
          "Map 1 master port value is 0x01000101 (same mask/offset/interval)");

    /* Cross-check the A/B discriminating offsets against the research table. */
    CHECK(UkeAudioMicMasterBankBase(3U, 1U) == 0x1364U &&
          UkeAudioMicMasterBankBase(4U, 1U) == 0x1464U &&
          UkeAudioMicSlaveBankBase(1U, 1U) == 0x0230U &&
          UkeAudioMicSlaveBankBase(2U, 1U) == 0x0330U,
          "A/B audit offsets P3/P4/SlaveP1/SlaveP2 match the research table");

    /* Unknown selectors fail closed to map 0, never to a guessed map. */
    sel = UkeAudioSelectMicMap(2U, &m);
    CHECK(sel == 0U && m.SlavePort == 2U && m.MasterPort == 3U,
          "MicMapSel=2 is rejected and falls back to the legacy map");
    sel = UkeAudioSelectMicMap(0xFFFFFFFFU, &m);
    CHECK(sel == 0U && m.SlavePort == 2U && m.MasterPort == 3U,
          "MicMapSel=0xFFFFFFFF is rejected and falls back to the legacy map");
    CHECK(UkeAudioSelectMicMap(UKE_AUDIO_MIC_MAP_SEL_ADC3, NULL) == 1U,
          "MicMapSel=1 is valid with a NULL out map");
    CHECK(UkeAudioMicMasterPortValue(NULL) == 0U, "Master port value with NULL map is 0");
}

static void CheckMicBiasWrites(void)
{
    UKE_AUDIO_MICB_WRITE w[2];

    CHECK(UkeAudioSelectMicBiasFix(0U) == 0U && UkeAudioSelectMicBiasFix(1U) == 1U,
          "MicBiasFix effective selector accepts only 0 and 1");
    CHECK(UkeAudioSelectMicBiasFix(2U) == 0U && UkeAudioSelectMicBiasFix(0xFFFFFFFFU) == 0U,
          "MicBiasFix unknown values fall back to legacy");

    memset(w, 0xAA, sizeof(w));
    CHECK(UkeAudioBuildMicBiasWrites(UKE_AUDIO_MIC_BIAS_FIX_LEGACY, w) == 2U,
          "Legacy MicBiasFix builds two MICB3 writes");
    CHECK(w[0].Reg == 0x3072U && w[0].Mask == 0xE0U && w[0].Value == 0xE0U,
          "Legacy write 0 = 0x3072 noise filter 0xE0/0xE0 (unchanged from .42/.49)");
    CHECK(w[1].Reg == 0x3073U && w[1].Mask == 0x07U && w[1].Value == 0x01U,
          "Legacy write 1 = 0x3073 IBIAS mask 0x07 value 0x01 (unchanged from .42/.49)");

    memset(w, 0xAA, sizeof(w));
    CHECK(UkeAudioBuildMicBiasWrites(UKE_AUDIO_MIC_BIAS_FIX_VENDOR, w) == 2U,
          "Vendor MicBiasFix builds two MICB3 writes");
    CHECK(w[0].Reg == 0x3071U && w[0].Mask == 0xE0U && w[0].Value == 0xE0U,
          "Vendor write 0 = 0x3071 TEST_CTL_1 noise filter 0xE0/0xE0");
    CHECK(w[1].Reg == 0x3072U && w[1].Mask == 0x07U && w[1].Value == 0x01U,
          "Vendor write 1 = 0x3072 TEST_CTL_2 IBIAS_LDO_DRIVER mask 0x07 value 0x01");

    memset(w, 0xAA, sizeof(w));
    CHECK(UkeAudioBuildMicBiasWrites(9U, w) == 2U &&
          w[0].Reg == 0x3072U && w[1].Reg == 0x3073U,
          "Unknown MicBiasFix builds the legacy writes, not a guessed vendor pair");
    CHECK(UkeAudioBuildMicBiasWrites(UKE_AUDIO_MIC_BIAS_FIX_VENDOR, NULL) == 0U,
          "MicBiasFix builder with NULL output is safe");
}

static void CheckMicFrameSelection(void)
{
    CHECK(UkeAudioSelectMicFrame(0U) == 0U && UkeAudioSelectMicFrame(1U) == 1U,
          "MicFrameSel effective selector accepts only 0 and 1");
    CHECK(UkeAudioSelectMicFrame(2U) == 0U && UkeAudioSelectMicFrame(0xFFFFFFFFU) == 0U,
          "MicFrameSel unknown values fall back to the default frame");
    CHECK(UkeAudioSelectMicHCtrl(0U) == 0U && UkeAudioSelectMicHCtrl(1U) == 1U,
          "MicHCtrlSel effective selector accepts only 0 and 1");
    CHECK(UkeAudioSelectMicHCtrl(2U) == 0U && UkeAudioSelectMicHCtrl(0xFFFFFFFFU) == 0U,
          "MicHCtrlSel unknown values fall back to the legacy write");
}

int main(void)
{
    FILE *f = fopen("../../firmware/fs19xx.fsm", "rb");
    UINT8 *fw = NULL;
    long sz = 0;
    UKE_FS19XX_PRESET_TABLE tbl;
    UINT8 pkt[512];
    UINT32 n;

    CheckPcmChunkStats();
    CheckMicMapSelection();
    CheckMicBiasWrites();
    CheckMicFrameSelection();

    if (f == NULL) {
        printf("SKIP real fs19xx.fsm: place it at ../../firmware/fs19xx.fsm to run the stock-preset checks\n");
    }
    if (f) {
        fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        fw = (UINT8 *)malloc((size_t)sz);
        CHECK(fw != NULL && fread(fw, 1, (size_t)sz, f) == (size_t)sz, "Read real fs19xx.fsm");
        fclose(f);
    }
    if (fw) {
        UINT32 rc = UkeFs19xxParsePreset(fw, (UINT32)sz, &tbl);
        printf("UkeFs19xxParsePreset rc=%u ndev=%u sz=%ld b44=%02x %02x b28=%02x %02x\n", rc, tbl.DevCount, sz, fw[44], fw[45], fw[28], fw[29]);
        CHECK(rc == 0U, "Parse & CRC16-verify real stock fs19xx.fsm");
        CHECK(tbl.DevCount == 4U, "fs19xx.fsm contains 4 Smart PA entries");
        {
            UINT32 mask = 0U, k;
            for (k = 0U; k < UKE_FS19XX_AMP_COUNT; ++k) {
                if (tbl.Devs[k].Valid && tbl.Devs[k].Addr >= 0x34U && tbl.Devs[k].Addr <= 0x37U) {
                    mask |= (1U << (tbl.Devs[k].Addr - 0x34U));
                }
            }
            CHECK(mask == 0xFU, "All 4 Smart PA addresses 0x34..0x37 present");
        }
        CHECK(tbl.Devs[0].CommonCount == 51U && tbl.Devs[0].ScenesCount == 150U, "Amp 0 has 51 common & 150 scene units");
        printf("fs19xx.fsm verified: ndev=%u addrs=0x%02X,0x%02X,0x%02X,0x%02X common=%u scenes=%u\n",
               tbl.DevCount, tbl.Devs[0].Addr, tbl.Devs[1].Addr, tbl.Devs[2].Addr, tbl.Devs[3].Addr,
               tbl.Devs[0].CommonCount, tbl.Devs[0].ScenesCount);
        free(fw);
    }

    CHECK(UkeFs19xxScaleVolumeReg(0, 0) == 0x00C0U, "Vol 0% -> 0x00C0");
    CHECK(UkeFs19xxScaleVolumeReg(100, 1) == 0x00C0U, "Muted -> 0x00C0");
    CHECK(UkeFs19xxScaleVolumeReg(100, 0) == 0xFFC0U, "Vol 100% -> 0xFFC0 (0 dB full rated output)");

    {
        const INT16 lastQuad[4] = { 30000, -30000, 16000, -16000 };
        INT16 quiet[480U * 4U];
        UkeAudioRampToSilenceS16(quiet, 480U, lastQuad);
        CHECK(quiet[0] == 29765 && quiet[1] == -29765 && quiet[2] == 15875 && quiet[3] == -15875,
              "Pause starts from the final queued speaker samples without a full-scale step");
        CHECK(quiet[126U * 4U] == 234 && quiet[127U * 4U] == 0 && quiet[479U * 4U + 3U] == 0,
              "Pause fades to exact silence within 128 frames and keeps the remaining DMA frames silent");
    }

    {
        INT16 st[4] = { 100, -200, 300, -400 };
        INT16 qd[8] = { 0 };
        UkeAudioStereoToQuadS16(st, qd, 2U);
        /* Slot order verified from fs19xx.fsm: [0=TR(R), 1=BR(R), 2=TL(L), 3=BL(L)] with 1.22x M/S width */
        CHECK(qd[0] == qd[1] && qd[2] == qd[3] && qd[2] > qd[0], "Stereo->Quad frame 0 [R,R,L,L] stereo separation");
        CHECK(qd[4] == qd[5] && qd[6] == qd[7] && qd[6] > qd[4], "Stereo->Quad frame 1 [R,R,L,L] stereo separation");
    }
    {
        UKE_AUDIO_DSP_STATE dsp;
        INT16 inHot[512];
        INT16 outHot[1024];
        UINT32 k;
        for (k = 0U; k < 256U; ++k) {
            inHot[k * 2U + 0U] = (k & 1U) ? 28000 : -28000;
            inHot[k * 2U + 1U] = (k & 1U) ? -28000 : 28000;
        }
        UkeAudioDspReset(&dsp);
        dsp.VolumePct = 50U;
        UkeAudioStereoToQuadDspS16(inHot, outHot, 256U, &dsp);
        /* Verify click-free fade-in starts at 0, settles cleanly, and Top != Bot vertical tilt is active */
        CHECK(outHot[0] == 0 && outHot[2] == 0, "Click-free startup fade-in begins at zero");
        CHECK(dsp.FadeStep == 128U, "Startup fade-in reaches unity by frame 128");
        CHECK(outHot[255U * 4U + 2U] != 0 && outHot[255U * 4U + 0U] != 0,
              "8-band EQ + RACE 40cm XTC + vertical focus produces active bounded output");
        CHECK(outHot[255U * 4U + 0U] != outHot[255U * 4U + 1U] ||
              outHot[255U * 4U + 2U] != outHot[255U * 4U + 3U],
              "Top/Bottom vertical focus differentiates TL/TR from BL/BR");

        /* Verify ZERO low-frequency limit-cycle noise on silence after impulse (Q16 internal biquad) */
        {
            static INT16 zeroIn[4096];
            static INT16 zeroOut[8192];
            UINT32 m;
            INT32 tailPeak = 0;
            memset(zeroIn, 0, sizeof(zeroIn));
            UkeAudioStereoToQuadDspS16(zeroIn, zeroOut, 2048U, &dsp);
            for (m = 1800U * 4U; m < 2048U * 4U; ++m) {
                INT32 v = (zeroOut[m] >= 0) ? (INT32)zeroOut[m] : -(INT32)zeroOut[m];
                if (v > tailPeak) tailPeak = v;
            }
            CHECK(tailPeak <= 2, "Zero low-frequency limit-cycle noise in Q16 biquad tail");
        }
    }

    /* Full audiophile acoustic sweep, RACE XTC, dynamic loudness & virtual-bass THD audit */
    {
        double db47   = MeasureDspSineDb(47.0,    95U, 0, NULL);
        double db150  = MeasureDspSineDb(150.0,   95U, 0, NULL);
        double db520  = MeasureDspSineDb(520.0,   95U, 0, NULL);
        double db1300 = MeasureDspSineDb(1300.0,  95U, 0, NULL);
        double db3840 = MeasureDspSineDb(3840.0,  95U, 0, NULL);
        double db7125 = MeasureDspSineDb(7125.0,  95U, 0, NULL);
        double db138k = MeasureDspSineDb(13875.0, 95U, 0, NULL);
        double db150Lo = MeasureDspSineDb(150.0,  50U, 0, NULL);
        double xtcRatioDb = 0.0;
        (void)MeasureDspSineDb(1200.0, 95U, 1, &xtcRatioDb);

        printf("Sweep(95%%): 47=%.1fdB 150=%.1fdB 520=%.1fdB 1.3k=%.1fdB 3.84k=%.1fdB 7.1k=%.1fdB 13.9k=%.1fdB | 150Hz@50%%=%.1fdB | XTC_R/L@1.2k=%.1fdB\n",
               db47, db150, db520, db1300, db3840, db7125, db138k, db150Lo, xtcRatioDb);
        CHECK(db47 < -10.0,  "8-band EQ protects <50 Hz excursion mud");
        CHECK(db150 > 2.5,   "8-band EQ lifts 150 Hz low-end punch");
        CHECK(db520 < -3.0,  "8-band EQ attenuates 520 Hz cavity boxiness");
        CHECK(db1300 > 0.0,  "8-band EQ keeps 1.3 kHz vocal presence clear");
        CHECK(db3840 < -6.0, "8-band EQ tames 3.84 kHz micro-speaker glare");
        CHECK(db7125 > 1.5 && db138k > 3.0, "8-band EQ restores 7-14 kHz flagship air");
        CHECK(db150Lo > db150 + 0.5, "Fletcher-Munson contour lifts low bass at 50% volume");
        CHECK(xtcRatioDb < -4.0 && xtcRatioDb > -14.0, "RACE XTC feeds active near-field cancellation into contralateral side");
        CheckQuadraticVirtualBassPurity();
    }

    n = UkeArOpenSpeakerDevice(pkt, sizeof(pkt), 0x2001U, 1U);
    CHECK(n > 100U && n <= 512U, "UkeArOpenSpeakerDevice (TDM_SINK 0x0700100E)");
    n = UkeArConfigSpeakerDevice(pkt, sizeof(pkt), 0x2001U, 2U, 48000U, 16U, 4U);
    CHECK(n > 120U && n <= 512U, "UkeArConfigSpeakerDevice (VA TDM 4x32-bit)");
    n = UkeArOpenPlaybackStream(pkt, sizeof(pkt), 0x2001U, 3U);
    CHECK(n > 150U && n <= 512U, "UkeArOpenPlaybackStream");
    n = UkeArConfigPlaybackStream(pkt, sizeof(pkt), 0x2001U, 4U, 48000U, 16U, 4U);
    CHECK(n > 60U && n <= 512U, "UkeArConfigPlaybackStream");
    n = UkeArConfigPlaybackShmem(pkt, sizeof(pkt), 0x2001U, 5U, 48000U, 16U, 4U);
    CHECK(n > 60U && n <= 512U, "UkeArConfigPlaybackShmem");
    n = UkeArOpenMicDevice(pkt, sizeof(pkt), 0x2002U, 6U);
    CHECK(n > 100U && n <= 512U, "UkeArOpenMicDevice");
    n = UkeArConfigMicDevice(pkt, sizeof(pkt), 0x2002U, 7U, 48000U, 16U, 2U, 0x3U);
    CHECK(n > 80U && n <= 512U, "UkeArConfigMicDevice");
    n = UkeArOpenCaptureStream(pkt, sizeof(pkt), 0x2002U, 8U);
    CHECK(n > 150U && n <= 512U, "UkeArOpenCaptureStream");
    n = UkeArConfigCaptureStream(pkt, sizeof(pkt), 0x2002U, 9U, 48000U, 16U, 1U);
    {
        const UINT8 readConfig[] = { 7, 0x10, 0, 8, 8, 0, 0, 0, 0, 0, 0, 0,
                                     0, 0, 0, 0, 0, 0, 0, 0 };
        CHECK(n >= sizeof(readConfig) && memcmp(pkt + n - sizeof(readConfig), readConfig, sizeof(readConfig)) == 0,
              "Capture graph fills read buffers with PCM frames and disables metadata");
    }
    n = UkeArPrmVote(pkt, sizeof(pkt), 0x2001U, 9U, UKE_AR_HW_MACRO, 1U);
    CHECK(n > 40U && n <= 512U, "UkeArPrmVote(HW_MACRO, 1)");
    n = UkeArPrmClock(pkt, sizeof(pkt), 0x2001U, 10U, UKE_AR_CLK_VA_CORE_MCLK, 19200000U);
    CHECK(n > 40U && n <= 512U, "UkeArPrmClock(VA_CORE_MCLK, 19.2MHz)");

    {
        const UINT8 readDone[] = {
            0x60, 0x50, 0, 0,                   /* 80-byte GPR packet, 24-byte header */
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0x05, 0x10, 0, 0x05,                /* READ_DONE V2 */
            0, 0, 0, 0,                         /* status */
            0x78, 0x56, 0x34, 0x12, 1, 0, 0, 0, /* address */
            2, 0, 0, 0,                         /* mapping handle */
            0xC0, 0, 0, 0,                      /* 192 PCM bytes seen before buffer-fill configuration */
            0xD8, 0xEC, 0xD9, 0x04,             /* timer low word, not a PCM offset */
            0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0
        };
        UKE_AR_ANSWER answer;
        CHECK(UkeArParseAnswer(readDone, sizeof(readDone), &answer) == 4 &&
              answer.Status == 0 && answer.DataBytes == 192 && answer.Handle == 2 &&
              answer.TimestampLow == 0x04D9ECD8U && answer.Address == 0x112345678ULL,
              "SPF READ_DONE V2 starts PCM at the supplied address and the next word is its timestamp");
    }

    if (gFail == 0) {
        printf("UKE_AUDIO_HOST_TEST=PASS (%d assertions passed)\n", gPass);
        return 0;
    }
    fprintf(stderr, "UKE_AUDIO_HOST_TEST=FAIL (%d passed, %d failed)\n", gPass, gFail);
    return 1;
}
