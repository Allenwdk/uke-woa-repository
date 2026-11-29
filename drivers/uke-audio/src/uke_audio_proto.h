// SPDX-License-Identifier: MIT
#pragma once

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include <ntddk.h>
#else
#include <stdint.h>
#ifndef UKE_BASIC_TYPES_DEFINED
#define UKE_BASIC_TYPES_DEFINED
typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int16_t  INT16;
typedef int32_t  INT32;
typedef int64_t  INT64;
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * FourSemi FS19xx Smart Speaker Amplifier (I2C9 0x0088C000, 0x34..0x37)
 * Reset GPIOs (active-low): TL=30, TR=149, BL=124, BR=123
 * ========================================================================= */

#define UKE_FS19XX_AMP_COUNT            4U
#define UKE_FS19XX_ADDR_TL              0x34U
#define UKE_FS19XX_ADDR_TR              0x35U
#define UKE_FS19XX_ADDR_BL              0x36U
#define UKE_FS19XX_ADDR_BR              0x37U

#define UKE_FS19XX_GPIO_RST_TL          30U
#define UKE_FS19XX_GPIO_RST_TR          149U
#define UKE_FS19XX_GPIO_RST_BL          124U
#define UKE_FS19XX_GPIO_RST_BR          123U

#define UKE_FS19XX_REG_STATUS           0x00U
#define UKE_FS19XX_STATUS_PLLS          (1U << 1)
#define UKE_FS19XX_REG_CHIPID           0x03U
#define UKE_FS19XX_CHIPID_FS19XX        0x29U
#define UKE_FS19XX_CHIPID_FS1958        0x17U
#define UKE_FS19XX_REG_REVID            0x04U
#define UKE_FS19XX_REG_OTPACC           0x0BU
#define UKE_FS19XX_OTPACC_KEY           0xCA91U
#define UKE_FS19XX_REG_CHIPINI          0x0EU
#define UKE_FS19XX_CHIPINI_DONE_A       0x0003U
#define UKE_FS19XX_CHIPINI_DONE_B       0x0300U
#define UKE_FS19XX_REG_PWRCTRL          0x10U
#define UKE_FS19XX_PWRCTRL_RUN          0x0000U
#define UKE_FS19XX_PWRCTRL_PWDN         0x0001U
#define UKE_FS19XX_PWRCTRL_RESET        0x0002U
#define UKE_FS19XX_REG_SYSCTRL          0x11U
#define UKE_FS19XX_SYSCTRL_ALL_ON       0x00EFU
#define UKE_FS19XX_REG_SPKCOEF          0x14U
#define UKE_FS19XX_REG_VOLCTRL          0x16U
#define UKE_FS19XX_REG_I2SCTRL          0x17U
#define UKE_FS19XX_I2SCTRL_SR_MASK      0xF000U
#define UKE_FS19XX_I2SCTRL_SR_48K       (0x9U << 12)
#define UKE_FS19XX_I2SCTRL_DOE          (1U << 11)
#define UKE_FS19XX_REG_DACCTRL          0x30U
#define UKE_FS19XX_DACCTRL_MUTE         0x0310U
#define UKE_FS19XX_DACCTRL_RUN          0x0210U
#define UKE_FS19XX_REG_TSCTRL           0x4CU
#define UKE_FS19XX_TSCTRL_TSEN          (1U << 3)
#define UKE_FS19XX_REG_PLLCTRL1         0xA1U
#define UKE_FS19XX_REG_PLLCTRL2         0xA2U
#define UKE_FS19XX_REG_PLLCTRL3         0xA3U

/* 48 kHz, 4 x 32-bit TDM slots -> BCLK = 6.144 MHz */
#define UKE_FS19XX_PLL_C1               0x0260U
#define UKE_FS19XX_PLL_C2               0x0540U
#define UKE_FS19XX_PLL_C3               0x0018U
#define UKE_FS19XX_VOL_DEFAULT          0xFFU   /* 0 dB full rated output (matches fs19xx.fsm S1:r0x16=0x03FF) */

#define UKE_FS19XX_SCENE_MUSIC          0x0001U
#define UKE_FS19XX_DSC_SPK_INFO         1U
#define UKE_FS19XX_DSC_REG_COMMON       2U
#define UKE_FS19XX_DSC_REG_SCENES       3U
#define UKE_FS19XX_OP_DELAY             1U
#define UKE_FS19XX_OP_WAIT              2U

typedef struct _UKE_FS19XX_REG_UNIT {
    UINT16 Ctrl;
    UINT16 Value;
} UKE_FS19XX_REG_UNIT;

typedef struct _UKE_FS19XX_SCENE_UNIT {
    UINT16 Scene;
    UINT16 Ctrl;
    UINT16 Value;
} UKE_FS19XX_SCENE_UNIT;

typedef struct _UKE_FS19XX_DEV_PRESET {
    UINT16 Valid;
    UINT16 Addr;
    UINT16 DevType;
    UINT16 Tcoef;
    UINT16 Position;
    UINT32 CommonOffset;
    UINT32 CommonCount;
    UINT32 ScenesOffset;
    UINT32 ScenesCount;
} UKE_FS19XX_DEV_PRESET;

typedef struct _UKE_FS19XX_PRESET_TABLE {
    UINT16 Version;
    UINT16 FileSize;
    UINT16 Crc16;
    UINT16 DevCount;
    UKE_FS19XX_DEV_PRESET Devs[UKE_FS19XX_AMP_COUNT];
} UKE_FS19XX_PRESET_TABLE;

/* =========================================================================
 * WCD939x SoundWire capture map (A1b .50 registry A/B)
 *
 * Default selector 0 reproduces the .42/.49 tuple exactly: slave data port 2,
 * master physical port 3, mask 1 (the vendor DT's DMIC0 row). Selector 1 is
 * the shipping OS3 vendor tuple for ADC3: slave data port 1, mask 1 ->
 * SWRM_TX3_CH1 (channel type 0x36) -> master physical port 4, mask 1 ->
 * SWR_MIC8 -> DEC5.  The LPASS decimator (DEC5) and TX SMIC MUX5 (SWR_MIC8)
 * are identical for both maps, so they are intentionally map-independent.
 * ========================================================================= */

#define UKE_AUDIO_MIC_MAP_SEL_LEGACY    0U
#define UKE_AUDIO_MIC_MAP_SEL_ADC3      1U
#define UKE_AUDIO_MIC_MAP_DEFAULT       UKE_AUDIO_MIC_MAP_SEL_LEGACY

#define UKE_AUDIO_MIC_BIAS_FIX_LEGACY   0U
#define UKE_AUDIO_MIC_BIAS_FIX_VENDOR   1U
#define UKE_AUDIO_MIC_BIAS_FIX_DEFAULT  UKE_AUDIO_MIC_BIAS_FIX_LEGACY

/* .51 frame-shape A/B: 0 = current 50x16 / SSP 3, 1 = vendor 4.8 MHz 50x2 / SSP 24. */
#define UKE_AUDIO_MIC_FRAME_DEFAULT     0U
#define UKE_AUDIO_MIC_FRAME_VENDOR      1U

/* .52 master horizontal-control A/B: 0 = legacy HCTRL 0xF0/BC3 0 writes,
 * 1 = leave HCTRL/BC3 at their reset values (vendor TX leaves them 0xFF). */
#define UKE_AUDIO_MIC_HCTRL_LEGACY      0U
#define UKE_AUDIO_MIC_HCTRL_SKIP        1U

/* WCD939x MICB3 TEST_CTL register map (installed wcd939x_dlkm.ko and the
 * pinned-tree sibling wcd938x.h:102-113 agree).  The .42/.49 driver wrote the
 * two legacy (off-by-one) addresses; the vendor sequence writes TEST_CTL_1
 * noise filter 0xE0/0xE0 and TEST_CTL_2 IBIAS_LDO_DRIVER 0x07/0x01. */
#define UKE_AUDIO_MICB3_TEST_CTL_1              0x3071U
#define UKE_AUDIO_MICB3_TEST_CTL_2              0x3072U
#define UKE_AUDIO_MICB3_TEST_CTL_3              0x3073U
#define UKE_AUDIO_MICB3_TEST_CTL_1_LEGACY       0x3072U
#define UKE_AUDIO_MICB3_TEST_CTL_2_LEGACY       0x3073U
#define UKE_AUDIO_MICB3_NOISE_FILT_RES_MASK     0xE0U
#define UKE_AUDIO_MICB3_NOISE_FILT_RES_VALUE    0xE0U
#define UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_MASK   0x07U
#define UKE_AUDIO_MICB3_IBIAS_LDO_DRIVER_VALUE  0x01U

typedef struct _UKE_AUDIO_MIC_MAP {
    UINT32 Sel;             /* Effective selector: 0 or 1 */
    UINT32 SlavePort;       /* WCD939x slave data-port block index */
    UINT32 MasterPort;      /* SoundWire master physical port */
    UINT32 ChannelMask;     /* Slave channel enable and master channel mask */
    UINT32 Offset;          /* SWR offset1 (UC1 port 1/2 = 1) */
    UINT32 Interval;        /* SWR interval (1) */
    UINT32 Lane;            /* Master lane (0) */
    UINT32 DecimatorMask;   /* LPASS TX decimator mask: DEC5 = bit 5 (both maps) */
} UKE_AUDIO_MIC_MAP;

typedef struct _UKE_AUDIO_MICB_WRITE {
    UINT16 Reg;
    UINT8  Mask;
    UINT8  Value;
} UKE_AUDIO_MICB_WRITE;

/* =========================================================================
 * AudioReach GPR Packet Definitions (Xiaomi Pad 7 / SM7675 uke)
 * Speakers: SECONDARY_TDM_RX_0 on LPAIF_VA (type=3, idx=0, lane=2, 4x32-bit @ 48 kHz)
 * Mics:     TX_CODEC_DMA_TX_3 on LPAIF_RXTX (type=1, idx=4, 1/2/4-ch @ 48 kHz)
 * ========================================================================= */

#define UKE_AR_APM_IID                  1U
#define UKE_AR_PRM_IID                  2U
#define UKE_AR_MAX_PKT                  512U

#define UKE_AR_OP_GRAPH_OPEN            0x01001000U
#define UKE_AR_OP_GRAPH_PREPARE         0x01001001U
#define UKE_AR_OP_GRAPH_START           0x01001002U
#define UKE_AR_OP_GRAPH_STOP            0x01001003U
#define UKE_AR_OP_GRAPH_CLOSE           0x01001004U
#define UKE_AR_OP_SET_CFG               0x01001006U
#define UKE_AR_OP_MEM_MAP               0x0100100CU
#define UKE_AR_OP_MEM_UNMAP             0x0100100DU
#define UKE_AR_OP_PRM_REQUEST           0x0100100FU
#define UKE_AR_OP_PRM_RELEASE           0x01001010U
#define UKE_AR_OP_MEM_MAP_DONE          0x02001001U
#define UKE_AR_OP_PRM_REQUEST_DONE      0x02001002U
#define UKE_AR_OP_PRM_RELEASE_DONE      0x02001003U
#define UKE_AR_OP_BASIC_RESULT          0x02001005U
#define UKE_AR_OP_WRITE                 0x0400100AU
#define UKE_AR_OP_READ                  0x0400100BU
#define UKE_AR_OP_WRITE_DONE            0x05001004U
#define UKE_AR_OP_READ_DONE             0x05001005U

#define UKE_AR_MOD_WR_SHMEM             0x07001000U
#define UKE_AR_MOD_RD_SHMEM             0x07001001U
#define UKE_AR_MOD_PCM_CNV              0x07001003U
#define UKE_AR_MOD_PCM_ENC              0x07001004U
#define UKE_AR_MOD_PCM_DEC              0x07001005U
#define UKE_AR_MOD_TDM_SINK             0x0700100EU
#define UKE_AR_MOD_MFC                  0x07001015U
#define UKE_AR_MOD_CODEC_DMA_SRC        0x07001024U

/* Subgraph & Module Instance IDs matching POCO-Pad-X1.conf & POCO-Pad-X1-Microphone-Capture.conf */
#define UKE_AR_SG_SPK_STREAM            0x4011U
#define UKE_AR_SG_SPK_DEVICE            0x4012U
#define UKE_AR_CONT_SPK_STREAM          0x5011U
#define UKE_AR_CONT_SPK_DEVICE          0x5012U
#define UKE_AR_IID_SPK_SHMEM            0x6011U
#define UKE_AR_IID_SPK_DEC              0x6012U
#define UKE_AR_IID_SPK_CNV              0x6013U
#define UKE_AR_IID_SPK_TDM              0x6111U

#define UKE_AR_SG_MIC_STREAM            0x4021U
#define UKE_AR_SG_MIC_DEVICE            0x4022U
#define UKE_AR_CONT_MIC_STREAM          0x5021U
#define UKE_AR_CONT_MIC_DEVICE          0x5022U
#define UKE_AR_IID_MIC_DMA              0x6211U
#define UKE_AR_IID_MIC_MFC              0x6201U
#define UKE_AR_IID_MIC_CNV              0x6202U
#define UKE_AR_IID_MIC_ENC              0x6203U
#define UKE_AR_IID_MIC_SHMEM            0x6204U

/* PRM Clocks & HW Votes (SM7675 LPASS) */
#define UKE_AR_CLK_VA_CORE_MCLK         0x307U
#define UKE_AR_CLK_TX_CORE_MCLK         0x30CU
#define UKE_AR_HW_MACRO                 1U
#define UKE_AR_HW_DCODEC                2U

typedef struct _UKE_AR_ANSWER {
    UINT32 Opcode;
    UINT32 Token;
    UINT32 SrcPort;
    UINT32 ResultOpcode;
    UINT32 Status;
    UINT32 Handle;
    UINT64 Address;
    UINT32 DataBytes;
    UINT32 TimestampLow;
} UKE_AR_ANSWER;

/* =========================================================================
 * Public Pure-C API
 * ========================================================================= */

UINT16 UkeFs19xxCrc16(const UINT8 *data, UINT32 len);

UINT32 UkeFs19xxParsePreset(
    const UINT8 *fwData,
    UINT32 fwSize,
    UKE_FS19XX_PRESET_TABLE *outTable
);

/* Scale Windows volume [0..100] -> FS19xx register value [0..UKE_FS19XX_VOL_DEFAULT] */
UINT16 UkeFs19xxScaleVolumeReg(UINT32 percent, UINT32 muted);

#define UKE_AUDIO_DSP_EQ_STAGES         8U
#define UKE_AUDIO_DSP_XTC_RING          16U
#define UKE_AUDIO_DSP_XTC_DELAY_40CM    7U      /* 145.8 us @ 48 kHz -> 30-50 cm perpendicular center sweet spot */

typedef struct _UKE_AUDIO_DSP_STATE {
    INT64  EqZ1[UKE_AUDIO_DSP_EQ_STAGES][2];    /* 8-band acoustic EQ [stage][L/R] */
    INT64  EqZ2[UKE_AUDIO_DSP_EQ_STAGES][2];
    INT64  XtcHpZ1[2];                          /* 420 Hz HPF for band-limited RACE crosstalk cancellation */
    INT64  XtcHpZ2[2];
    INT64  XtcLpZ1[2];                          /* 3400 Hz LPF for band-limited RACE crosstalk cancellation */
    INT64  XtcLpZ2[2];
    INT64  VbassLpZ1[2];                        /* 150 Hz LPF for psychoacoustic harmonic bass extension */
    INT64  VbassLpZ2[2];
    INT64  VbassEnvQ16L;                        /* Smooth slow-release peak envelope (Q16) for harmonic purity */
    INT64  VbassEnvQ16R;
    INT32  VbassDcQ8L;                          /* 1-pole DC blocker (Q8 precision) for harmonic bass */
    INT32  VbassDcQ8R;
    INT32  VbassLp2Q8L;                         /* ~450 Hz 1-pole LPF (Q8 precision) suppressing upper harmonics */
    INT32  VbassLp2Q8R;
    INT32  XtcRingL[UKE_AUDIO_DSP_XTC_RING];    /* Recursive RACE delay line (L) */
    INT32  XtcRingR[UKE_AUDIO_DSP_XTC_RING];    /* Recursive RACE delay line (R) */
    UINT32 XtcPos;
    INT32  VertLpL;                             /* Top/Bottom vertical focus 1-pole crossover state */
    INT32  VertLpR;
    UINT32 FadeStep;                            /* 0..128 click-free 2.67 ms startup fade-in */
    UINT32 VolumePct;                           /* 0..100 for dynamic Fletcher-Munson loudness contour */
} UKE_AUDIO_DSP_STATE;

void UkeAudioDspReset(UKE_AUDIO_DSP_STATE *state);

/* Stereo (2ch S16_LE) -> Quad (4ch S16_LE) upmix + clean-room 4-speaker acoustic DSP */
void UkeAudioStereoToQuadDspS16(
    const INT16 *srcStereo,
    INT16 *dstQuad,
    UINT32 frames,
    UKE_AUDIO_DSP_STATE *state
);

void UkeAudioRampToSilenceS16(INT16 *dstQuad, UINT32 frames, const INT16 lastQuad[4]);

void UkeAudioStereoToQuadS16(
    const INT16 *srcStereo,
    INT16 *dstQuad,
    UINT32 frames
);

/* Raw capture-chunk diagnostics: zero/non-zero counts, min/max, first two pairs. */
typedef struct _UKE_AUDIO_PCM_STATS {
    UINT32 Samples;
    UINT32 ZeroSamples;
    UINT32 NonZeroSamples;
    INT32  MinSample;
    INT32  MaxSample;
    UINT32 FirstPair;   /* sample[0] low 16, sample[1] high 16 */
    UINT32 SecondPair;  /* sample[2] low 16, sample[3] high 16 */
} UKE_AUDIO_PCM_STATS;

void UkeAudioAnalyzePcmChunk(
    const INT16 *samples,
    UINT32 count,
    UKE_AUDIO_PCM_STATS *stats
);

/* .50 capture-map selection.  Unknown selectors are rejected: the effective
 * selector falls back to the default (0) and the map is the .42/.49 tuple.
 * The return value is the effective selector; outMap may be NULL. */
UINT32 UkeAudioSelectMicMap(UINT32 requestedSel, UKE_AUDIO_MIC_MAP *outMap);

/* Effective MicBiasFix selector: 1 only for the vendor value, else 0. */
UINT32 UkeAudioSelectMicBiasFix(UINT32 requestedFix);

/* Effective MicFrameSel selector: 1 only for the vendor value, else 0. */
UINT32 UkeAudioSelectMicFrame(UINT32 requestedSel);

/* Effective MicHCtrlSel selector: 1 only for the skip value, else 0. */
UINT32 UkeAudioSelectMicHCtrl(UINT32 requestedSel);

/* Register arithmetic shared by the driver and the host test. */
UINT32 UkeAudioMicSlaveBankBase(UINT32 slavePort, UINT32 bank);   /* 0x0120 + 0x100*port + 0x10*bank */
UINT32 UkeAudioMicMasterBankBase(UINT32 masterPort, UINT32 bank); /* 0x1024 + 0x100*port + 0x40*bank */
UINT32 UkeAudioMicMasterPortValue(const UKE_AUDIO_MIC_MAP *map);  /* (mask<<24)|(offset<<8)|interval */

/* Fill the two MICB3 TEST_CTL updates for the selected bias fix; returns count. */
UINT32 UkeAudioBuildMicBiasWrites(UINT32 micBiasFix, UKE_AUDIO_MICB_WRITE outWrites[2]);

/* AudioReach GPR builders (returns encoded packet length or 0 on error) */
UINT32 UkeArOpenSpeakerDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token);
UINT32 UkeArConfigSpeakerDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels);
UINT32 UkeArOpenPlaybackStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token);
UINT32 UkeArConfigPlaybackStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels);
UINT32 UkeArConfigPlaybackShmem(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels);

UINT32 UkeArOpenMicDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token);
UINT32 UkeArConfigMicDevice(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels, UINT32 chMask);
UINT32 UkeArOpenCaptureStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token);
UINT32 UkeArConfigCaptureStream(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 rate, UINT16 bits, UINT16 channels);

UINT32 UkeArGraphCmd(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 opcode, UINT32 sgId);
UINT32 UkeArMemMap(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 bytes);
UINT32 UkeArMemUnmap(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 handle);
UINT32 UkeArWriteBuf(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 handle, UINT32 bytes);
UINT32 UkeArReadBuf(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT64 physAddr, UINT32 handle, UINT32 bytes);
UINT32 UkeArPrmClock(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 clockId, UINT32 hz);
UINT32 UkeArPrmVote(UINT8 *out, UINT32 cap, UINT32 port, UINT32 token, UINT32 block, UINT32 enable);
int    UkeArParseAnswer(const UINT8 *inBuf, UINT32 inLen, UKE_AR_ANSWER *outAns);

#ifdef __cplusplus
}
#endif
