// SPDX-License-Identifier: MIT
#pragma once

/*
 * Xiaomi Pad 7 (SM7675 / xiaomi-uke) QCA6750 WiFiCx Portable Utility Layer:
 *   - Frequency <-> IEEE 802.11 Channel & WDI Band ID mapping (2.4 GHz & 5 GHz)
 *   - RSSI (dBm) -> WDI LinkQuality (0..100)
 *   - 802.11 Management frame body stripping (24 B MAC header removal for WDI TLVs)
 *   - 802.11 IE search + WPA2-PSK (RSN) IE builder/extractor
 *   - BSS entry cache (up to 64 APs, storing raw Beacon & ProbeResp bodies)
 *   - RX Ethernet II staging ring (128 x 2048 B) between DP REO RX and NetAdapterCx
 *   - TX encryption / privacy exemption decision (EAPOL 0x888E + WDI exemption action)
 *
 * Pure C11 (/std:c11 /W4 /WX), zero kernel/CRT dependencies, unit-tested on x64 host.
 */

#include "uke_wpss_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_WIFI_BAND_ID_UNKNOWN                0U
#define UKE_WIFI_BAND_ID_2400                   1U /* matches WDI_BAND_ID_2400 */
#define UKE_WIFI_BAND_ID_5000                   2U /* matches WDI_BAND_ID_5000 */

#define UKE_WIFI_EXEMPT_NO_EXEMPTION            0U /* WDI_EXEMPT_NO_EXEMPTION */
#define UKE_WIFI_EXEMPT_ALWAYS                  1U /* WDI_EXEMPT_ALWAYS */
#define UKE_WIFI_EXEMPT_ON_KEY_UNAVAILABLE      2U /* WDI_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE */

#define UKE_WIFI_MGMT_HDR_LEN                   24U
#define UKE_WIFI_BEACON_FIXED_LEN               12U
#define UKE_WIFI_ASSOC_REQ_FIXED_LEN            4U
#define UKE_WIFI_ASSOC_RESP_FIXED_LEN           6U

#define UKE_WIFI_IE_SSID                        0U
#define UKE_WIFI_IE_RSN                         48U /* 0x30 */

#define UKE_WIFI_BSS_MAX_ENTRIES                64U
#define UKE_WIFI_BSS_MAX_BODY_BYTES             1024U

#define UKE_WIFI_RX_RING_SLOTS                  512U /* power of 2 for high-throughput Wi-Fi 6 bursts */
#define UKE_WIFI_RX_RING_MASK                   (UKE_WIFI_RX_RING_SLOTS - 1U)
#define UKE_WIFI_RX_MAX_FRAME_BYTES             2048U

/* Security flags detected from AP Beacon/ProbeResp */
#define UKE_WIFI_BSS_SEC_PRIVACY                0x01U
#define UKE_WIFI_BSS_SEC_RSN_CCMP               0x02U
#define UKE_WIFI_BSS_SEC_RSN_PSK                0x04U
#define UKE_WIFI_BSS_SEC_RSN_SAE                0x08U
#define UKE_WIFI_BSS_SEC_RSN_MFP_CAP            0x10U
#define UKE_WIFI_BSS_SEC_RSN_MFP_REQ            0x20U

typedef struct _UKE_WIFI_BSS_ENTRY {
    UINT8  Valid;
    UINT8  Bssid[6];
    UINT8  SsidLen;
    UINT8  Ssid[32];
    UINT32 FreqMhz;
    UINT32 Channel;
    UINT32 BandId;
    INT32  RssiDbm;
    UINT32 LinkQuality;
    UINT32 SecFlags;
    UINT64 LastSeenUs;
    UINT16 BeaconBodyLen;
    UINT16 ProbeRespBodyLen;
    UINT8  BeaconBody[UKE_WIFI_BSS_MAX_BODY_BYTES];
    UINT8  ProbeRespBody[UKE_WIFI_BSS_MAX_BODY_BYTES];
} UKE_WIFI_BSS_ENTRY;

typedef struct _UKE_WIFI_BSS_CACHE {
    UINT32             Count;
    UKE_WIFI_BSS_ENTRY Entries[UKE_WIFI_BSS_MAX_ENTRIES];
} UKE_WIFI_BSS_CACHE;

typedef struct _UKE_WIFI_RX_SLOT {
    UINT16 FrameLen;
    UINT16 Reserved;
    UINT8  Frame[UKE_WIFI_RX_MAX_FRAME_BYTES];
} UKE_WIFI_RX_SLOT;

typedef struct _UKE_WIFI_RX_RING {
    UINT32           Head;     /* next slot to pop */
    UINT32           Tail;     /* next slot to push */
    UINT32           PushCount;
    UINT32           PopCount;
    UINT32           DropCount;
    UKE_WIFI_RX_SLOT Slots[UKE_WIFI_RX_RING_SLOTS];
} UKE_WIFI_RX_RING;

/* Frequency / Channel / Band / Signal conversions */
int    UkeWifiFreqToChannelAndBand(UINT32 FreqMhz, UINT32 *OutChannel, UINT32 *OutBandId);
UINT32 UkeWifiChannelToFreq(UINT32 BandId, UINT32 Channel);
UINT32 UkeWifiRssiToLinkQuality(INT32 RssiDbm);

/* 802.11 IE parsing & WPA2-PSK RSN IE builder */
int UkeWifiFindIeInStream(
    const UINT8 *IeStream,
    UINT32 IeStreamLen,
    UINT8 TargetId,
    const UINT8 **OutIePtr,
    UINT32 *OutIeTotalLen
);

int UkeWifiBuildWpa2CcmpRsnIe(
    UINT8 MfpCapable,
    UINT8 *OutBuf,
    UINT32 BufCap,
    UINT32 *OutLen
);

UINT32 UkeWifiParseRsnSecFlags(const UINT8 *RsnIe, UINT32 RsnIeTotalLen);

/* BSS cache operations */
void UkeWifiBssCacheReset(UKE_WIFI_BSS_CACHE *Cache);

int UkeWifiBssCacheUpsertFromMgmtRx(
    UKE_WIFI_BSS_CACHE *Cache,
    const UINT8 *MgmtFrame,
    UINT32 FrameLen,
    UINT32 FreqMhz,
    INT32 RssiDbm,
    UINT64 NowUs
);

const UKE_WIFI_BSS_ENTRY *UkeWifiBssCacheFindBest(
    const UKE_WIFI_BSS_CACHE *Cache,
    const UINT8 *Ssid,
    UINT32 SsidLen,
    const UINT8 (*AllowedBssids)[6],
    UINT32 AllowedCount
);

/* RX Ethernet II staging ring */
void   UkeWifiRxRingReset(UKE_WIFI_RX_RING *Ring);
UINT32 UkeWifiRxRingCount(const UKE_WIFI_RX_RING *Ring);
int    UkeWifiRxRingPush(UKE_WIFI_RX_RING *Ring, const UINT8 *EthFrame, UINT32 FrameLen);
int    UkeWifiRxRingPop(UKE_WIFI_RX_RING *Ring, UINT8 *OutBuf, UINT32 BufCap, UINT32 *OutLen);

/* Native 802.11 + LLC/SNAP <-> 802.3 Ethernet II datapath translation (required by WiFiCx / nwifi.sys) */
int UkeWifiEthTo80211Data(
    const UINT8 *EthFrame,
    UINT32 EthLen,
    const UINT8 Bssid[6],
    UINT16 SeqNum,
    UINT8 *Out80211,
    UINT32 OutCap,
    UINT32 *OutLen
);

int UkeWifi80211DataToEth(
    const UINT8 *Frame80211,
    UINT32 FrameLen,
    UINT8 *OutEth,
    UINT32 OutCap,
    UINT32 *OutLen
);

/* TX cipher / exemption selection (returns UKE_DP_TX_ENC_* hardware value) */
UINT8 UkeWifiSelectTxEncryptType(
    const UINT8 *EthFrame,
    UINT32 EthLen,
    UINT8 PtkInstalled,
    UINT8 InstalledHwEncryptType,
    UINT8 WdiExemptionAction
);

/* Map WDI cipher algorithm enum to WMI cipher & HW TCL encrypt_type */
UINT32 UkeWifiWdiCipherToWmi(UINT32 WdiCipherAlgo);
UINT8  UkeWifiWdiCipherToHwEncType(UINT32 WdiCipherAlgo);

#ifdef __cplusplus
}
#endif
