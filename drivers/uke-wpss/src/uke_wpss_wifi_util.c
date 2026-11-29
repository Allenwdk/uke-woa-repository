// SPDX-License-Identifier: MIT
#include "uke_wpss_wifi_util.h"
#include "uke_wpss_dp.h"
#include "uke_wpss_wmi.h"

static void UkeWifiZeroMem(void *Dst, UINT32 Len)
{
    UINT8 *p = (UINT8 *)Dst;
    UINT32 i;
    for (i = 0U; i < Len; ++i) {
        p[i] = 0U;
    }
}

static void UkeWifiCopyMem(void *Dst, const void *Src, UINT32 Len)
{
    UINT8 *d = (UINT8 *)Dst;
    const UINT8 *s = (const UINT8 *)Src;
    UINT32 i;
    for (i = 0U; i < Len; ++i) {
        d[i] = s[i];
    }
}

static int UkeWifiEqMem(const void *A, const void *B, UINT32 Len)
{
    const UINT8 *pa = (const UINT8 *)A;
    const UINT8 *pb = (const UINT8 *)B;
    UINT32 i;
    for (i = 0U; i < Len; ++i) {
        if (pa[i] != pb[i]) {
            return 0;
        }
    }
    return 1;
}

static UINT16 UkeWifiReadLe16(const UINT8 *P)
{
    return (UINT16)((UINT16)P[0] | ((UINT16)P[1] << 8U));
}

static UINT16 UkeWifiReadBe16(const UINT8 *P)
{
    return (UINT16)(((UINT16)P[0] << 8U) | (UINT16)P[1]);
}

int UkeWifiFreqToChannelAndBand(UINT32 FreqMhz, UINT32 *OutChannel, UINT32 *OutBandId)
{
    UINT32 ch = 0U;
    UINT32 band = UKE_WIFI_BAND_ID_UNKNOWN;

    if (FreqMhz == 2484U) {
        ch = 14U;
        band = UKE_WIFI_BAND_ID_2400;
    } else if (FreqMhz >= 2412U && FreqMhz <= 2472U && ((FreqMhz - 2407U) % 5U) == 0U) {
        ch = (FreqMhz - 2407U) / 5U;
        band = UKE_WIFI_BAND_ID_2400;
    } else if (FreqMhz >= 5180U && FreqMhz <= 5885U && ((FreqMhz - 5000U) % 5U) == 0U) {
        ch = (FreqMhz - 5000U) / 5U;
        band = UKE_WIFI_BAND_ID_5000;
    } else {
        if (OutChannel != 0) {
            *OutChannel = 0U;
        }
        if (OutBandId != 0) {
            *OutBandId = UKE_WIFI_BAND_ID_UNKNOWN;
        }
        return 0;
    }

    if (OutChannel != 0) {
        *OutChannel = ch;
    }
    if (OutBandId != 0) {
        *OutBandId = band;
    }
    return 1;
}

UINT32 UkeWifiChannelToFreq(UINT32 BandId, UINT32 Channel)
{
    if (BandId == UKE_WIFI_BAND_ID_2400) {
        if (Channel >= 1U && Channel <= 13U) {
            return 2407U + Channel * 5U;
        }
        if (Channel == 14U) {
            return 2484U;
        }
        return 0U;
    }
    if (BandId == UKE_WIFI_BAND_ID_5000) {
        if (Channel >= 36U && Channel <= 177U) {
            return 5000U + Channel * 5U;
        }
        return 0U;
    }
    return 0U;
}

UINT32 UkeWifiRssiToLinkQuality(INT32 RssiDbm)
{
    if (RssiDbm <= -100) {
        return 0U;
    }
    if (RssiDbm >= -50) {
        return 100U;
    }
    return (UINT32)((RssiDbm + 100) * 2);
}

int UkeWifiFindIeInStream(
    const UINT8 *IeStream,
    UINT32 IeStreamLen,
    UINT8 TargetId,
    const UINT8 **OutIePtr,
    UINT32 *OutIeTotalLen
)
{
    UINT32 off = 0U;

    if (OutIePtr != 0) {
        *OutIePtr = 0;
    }
    if (OutIeTotalLen != 0) {
        *OutIeTotalLen = 0U;
    }
    if (IeStream == 0 || IeStreamLen < 2U) {
        return 0;
    }

    while (off + 2U <= IeStreamLen) {
        UINT8 id = IeStream[off];
        UINT8 len = IeStream[off + 1U];
        UINT32 total = 2U + (UINT32)len;
        if (off + total > IeStreamLen) {
            break;
        }
        if (id == TargetId) {
            if (OutIePtr != 0) {
                *OutIePtr = IeStream + off;
            }
            if (OutIeTotalLen != 0) {
                *OutIeTotalLen = total;
            }
            return 1;
        }
        off += total;
    }
    return 0;
}

int UkeWifiBuildWpa2CcmpRsnIe(
    UINT8 MfpCapable,
    UINT8 *OutBuf,
    UINT32 BufCap,
    UINT32 *OutLen
)
{
    static const UINT8 kBaseRsn[22] = {
        0x30U, 0x14U,                   /* Element ID = 48 (RSN), Length = 20 */
        0x01U, 0x00U,                   /* Version = 1 */
        0x00U, 0x0FU, 0xACU, 0x04U,     /* Group Data Cipher Suite: CCMP-128 */
        0x01U, 0x00U,                   /* Pairwise Cipher Suite Count = 1 */
        0x00U, 0x0FU, 0xACU, 0x04U,     /* Pairwise Cipher Suite: CCMP-128 */
        0x01U, 0x00U,                   /* AKM Suite Count = 1 */
        0x00U, 0x0FU, 0xACU, 0x02U,     /* AKM Suite: PSK (WPA2-Personal) */
        0x00U, 0x00U                    /* RSN Capabilities */
    };

    if (OutLen != 0) {
        *OutLen = 0U;
    }
    if (OutBuf == 0 || BufCap < (UINT32)sizeof(kBaseRsn)) {
        return 0;
    }

    UkeWifiCopyMem(OutBuf, kBaseRsn, (UINT32)sizeof(kBaseRsn));
    if (MfpCapable != 0U) {
        OutBuf[20] = 0x80U;
    }
    if (OutLen != 0) {
        *OutLen = (UINT32)sizeof(kBaseRsn);
    }
    return 1;
}

UINT32 UkeWifiParseRsnSecFlags(const UINT8 *RsnIe, UINT32 RsnIeTotalLen)
{
    UINT32 flags = 0U;
    UINT32 off;
    UINT16 pwCount;
    UINT16 akmCount;
    UINT16 i;

    if (RsnIe == 0 || RsnIeTotalLen < 10U) {
        return 0U;
    }
    if (RsnIe[0] != UKE_WIFI_IE_RSN || (UINT32)RsnIe[1] + 2U > RsnIeTotalLen) {
        return 0U;
    }

    off = 8U;
    if (off + 2U > RsnIeTotalLen) {
        return flags;
    }
    pwCount = UkeWifiReadLe16(RsnIe + off);
    off += 2U;
    for (i = 0U; i < pwCount && off + 4U <= RsnIeTotalLen; ++i) {
        if (RsnIe[off] == 0x00U && RsnIe[off + 1U] == 0x0FU && RsnIe[off + 2U] == 0xACU) {
            if (RsnIe[off + 3U] == 0x04U) {
                flags |= UKE_WIFI_BSS_SEC_RSN_CCMP;
            }
        }
        off += 4U;
    }

    if (off + 2U > RsnIeTotalLen) {
        return flags;
    }
    akmCount = UkeWifiReadLe16(RsnIe + off);
    off += 2U;
    for (i = 0U; i < akmCount && off + 4U <= RsnIeTotalLen; ++i) {
        if (RsnIe[off] == 0x00U && RsnIe[off + 1U] == 0x0FU && RsnIe[off + 2U] == 0xACU) {
            if (RsnIe[off + 3U] == 0x02U || RsnIe[off + 3U] == 0x06U) {
                flags |= UKE_WIFI_BSS_SEC_RSN_PSK;
            } else if (RsnIe[off + 3U] == 0x08U) {
                flags |= UKE_WIFI_BSS_SEC_RSN_SAE;
            }
        }
        off += 4U;
    }

    if (off + 2U <= RsnIeTotalLen) {
        UINT16 rsnCap = UkeWifiReadLe16(RsnIe + off);
        if ((rsnCap & 0x0080U) != 0U) {
            flags |= UKE_WIFI_BSS_SEC_RSN_MFP_CAP;
        }
        if ((rsnCap & 0x0040U) != 0U) {
            flags |= UKE_WIFI_BSS_SEC_RSN_MFP_REQ;
        }
    }

    return flags;
}

void UkeWifiBssCacheReset(UKE_WIFI_BSS_CACHE *Cache)
{
    if (Cache == 0) {
        return;
    }
    UkeWifiZeroMem(Cache, (UINT32)sizeof(*Cache));
}

int UkeWifiBssCacheUpsertFromMgmtRx(
    UKE_WIFI_BSS_CACHE *Cache,
    const UINT8 *MgmtFrame,
    UINT32 FrameLen,
    UINT32 FreqMhz,
    INT32 RssiDbm,
    UINT64 NowUs
)
{
    UINT16 fc;
    UINT8 frameType;
    UINT8 subtype;
    const UINT8 *bssid;
    const UINT8 *body;
    UINT32 bodyLen;
    UINT32 ch = 0U;
    UINT32 band = UKE_WIFI_BAND_ID_UNKNOWN;
    UINT32 idx = UKE_WIFI_BSS_MAX_ENTRIES;
    UINT32 i;
    UKE_WIFI_BSS_ENTRY *entry;
    const UINT8 *iePtr = 0;
    UINT32 ieLen = 0U;
    UINT16 capInfo;

    if (Cache == 0 || MgmtFrame == 0 || FrameLen < (UKE_WIFI_MGMT_HDR_LEN + UKE_WIFI_BEACON_FIXED_LEN)) {
        return 0;
    }

    fc = UkeWifiReadLe16(MgmtFrame);
    frameType = (UINT8)((fc >> 2U) & 0x03U);
    subtype = (UINT8)((fc >> 4U) & 0x0FU);
    if (frameType != 0U || (subtype != 8U && subtype != 5U)) {
        return 0;
    }

    if (!UkeWifiFreqToChannelAndBand(FreqMhz, &ch, &band)) {
        return 0;
    }

    bssid = MgmtFrame + 16U;
    body = MgmtFrame + UKE_WIFI_MGMT_HDR_LEN;
    bodyLen = FrameLen - UKE_WIFI_MGMT_HDR_LEN;
    if (bodyLen > UKE_WIFI_BSS_MAX_BODY_BYTES) {
        /* Trim strictly on an 802.11 IE boundary so wificx.sys never receives a malformed truncated IE */
        UINT32 off = UKE_WIFI_BEACON_FIXED_LEN;
        while (off + 2U <= UKE_WIFI_BSS_MAX_BODY_BYTES && off + 2U <= bodyLen) {
            UINT32 ieTotal = 2U + (UINT32)body[off + 1U];
            if (off + ieTotal > UKE_WIFI_BSS_MAX_BODY_BYTES || off + ieTotal > bodyLen) {
                break;
            }
            off += ieTotal;
        }
        bodyLen = off;
    }

    for (i = 0U; i < Cache->Count && i < UKE_WIFI_BSS_MAX_ENTRIES; ++i) {
        if (Cache->Entries[i].Valid != 0U && UkeWifiEqMem(Cache->Entries[i].Bssid, bssid, 6U)) {
            idx = i;
            break;
        }
    }

    if (idx == UKE_WIFI_BSS_MAX_ENTRIES) {
        if (Cache->Count < UKE_WIFI_BSS_MAX_ENTRIES) {
            idx = Cache->Count++;
        } else {
            UINT32 evict = 0U;
            for (i = 1U; i < UKE_WIFI_BSS_MAX_ENTRIES; ++i) {
                if (Cache->Entries[i].RssiDbm < Cache->Entries[evict].RssiDbm) {
                    evict = i;
                }
            }
            idx = evict;
        }
        UkeWifiZeroMem(&Cache->Entries[idx], (UINT32)sizeof(Cache->Entries[idx]));
        Cache->Entries[idx].Valid = 1U;
        UkeWifiCopyMem(Cache->Entries[idx].Bssid, bssid, 6U);
    }

    entry = &Cache->Entries[idx];
    entry->FreqMhz = FreqMhz;
    entry->Channel = ch;
    entry->BandId = band;
    entry->RssiDbm = RssiDbm;
    entry->LinkQuality = UkeWifiRssiToLinkQuality(RssiDbm);
    entry->LastSeenUs = NowUs;

    if (subtype == 8U) {
        UkeWifiCopyMem(entry->BeaconBody, body, bodyLen);
        entry->BeaconBodyLen = (UINT16)bodyLen;
    } else {
        UkeWifiCopyMem(entry->ProbeRespBody, body, bodyLen);
        entry->ProbeRespBodyLen = (UINT16)bodyLen;
    }

    capInfo = UkeWifiReadLe16(body + 10U);
    if ((capInfo & 0x0010U) != 0U) {
        entry->SecFlags |= UKE_WIFI_BSS_SEC_PRIVACY;
    }

    if (bodyLen > UKE_WIFI_BEACON_FIXED_LEN) {
        const UINT8 *ies = body + UKE_WIFI_BEACON_FIXED_LEN;
        UINT32 iesLen = bodyLen - UKE_WIFI_BEACON_FIXED_LEN;
        if (UkeWifiFindIeInStream(ies, iesLen, UKE_WIFI_IE_SSID, &iePtr, &ieLen)) {
            UINT32 slen = ieLen - 2U;
            if (slen > 0U && slen <= 32U) {
                UkeWifiCopyMem(entry->Ssid, iePtr + 2U, slen);
                entry->SsidLen = (UINT8)slen;
            }
        }
        if (UkeWifiFindIeInStream(ies, iesLen, UKE_WIFI_IE_RSN, &iePtr, &ieLen)) {
            entry->SecFlags |= UkeWifiParseRsnSecFlags(iePtr, ieLen);
        }
    }

    return 1;
}

static int UkeWifiIsBroadcastMac(const UINT8 Mac[6])
{
    UINT32 i;
    for (i = 0U; i < 6U; ++i) {
        if (Mac[i] != 0xFFU) {
            return 0;
        }
    }
    return 1;
}

static int UkeWifiIsZeroMac(const UINT8 Mac[6])
{
    UINT32 i;
    for (i = 0U; i < 6U; ++i) {
        if (Mac[i] != 0x00U) {
            return 0;
        }
    }
    return 1;
}

const UKE_WIFI_BSS_ENTRY *UkeWifiBssCacheFindBest(
    const UKE_WIFI_BSS_CACHE *Cache,
    const UINT8 *Ssid,
    UINT32 SsidLen,
    const UINT8 (*AllowedBssids)[6],
    UINT32 AllowedCount
)
{
    const UKE_WIFI_BSS_ENTRY *best = 0;
    UINT32 i;
    UINT32 j;
    int hasSpecificAllowed = 0;

    if (Cache == 0) {
        return 0;
    }

    if (AllowedBssids != 0 && AllowedCount > 0U) {
        for (j = 0U; j < AllowedCount; ++j) {
            if (!UkeWifiIsBroadcastMac(AllowedBssids[j]) && !UkeWifiIsZeroMac(AllowedBssids[j])) {
                hasSpecificAllowed = 1;
                break;
            }
        }
    }

    for (i = 0U; i < Cache->Count && i < UKE_WIFI_BSS_MAX_ENTRIES; ++i) {
        const UKE_WIFI_BSS_ENTRY *e = &Cache->Entries[i];
        if (e->Valid == 0U) {
            continue;
        }
        if (Ssid != 0 && SsidLen > 0U) {
            if ((UINT32)e->SsidLen != SsidLen || !UkeWifiEqMem(e->Ssid, Ssid, SsidLen)) {
                continue;
            }
        }
        if (hasSpecificAllowed) {
            int allowed = 0;
            for (j = 0U; j < AllowedCount; ++j) {
                if (UkeWifiEqMem(e->Bssid, AllowedBssids[j], 6U)) {
                    allowed = 1;
                    break;
                }
            }
            if (!allowed) {
                continue;
            }
        }
        {
            /* Prefer 5 GHz over 2.4 GHz on dual-band APs when 5 GHz signal is strong (>= -72 dBm) */
            INT32 eScore = e->RssiDbm + ((e->BandId == UKE_WIFI_BAND_ID_5000 && e->RssiDbm >= -72) ? 15 : 0);
            INT32 bestScore = (best != 0)
                ? (best->RssiDbm + ((best->BandId == UKE_WIFI_BAND_ID_5000 && best->RssiDbm >= -72) ? 15 : 0))
                : -9999;
            if (best == 0 || eScore > bestScore) {
                best = e;
            }
        }
    }
    return best;
}

void UkeWifiRxRingReset(UKE_WIFI_RX_RING *Ring)
{
    if (Ring == 0) {
        return;
    }
    Ring->Head = 0U;
    Ring->Tail = 0U;
    Ring->PushCount = 0U;
    Ring->PopCount = 0U;
    Ring->DropCount = 0U;
}

UINT32 UkeWifiRxRingCount(const UKE_WIFI_RX_RING *Ring)
{
    if (Ring == 0) {
        return 0U;
    }
    return (Ring->Tail - Ring->Head) & UKE_WIFI_RX_RING_MASK;
}

int UkeWifiRxRingPush(UKE_WIFI_RX_RING *Ring, const UINT8 *EthFrame, UINT32 FrameLen)
{
    UINT32 nextTail;

    if (Ring == 0 || EthFrame == 0 || FrameLen < 14U || FrameLen > UKE_WIFI_RX_MAX_FRAME_BYTES) {
        return 0;
    }
    nextTail = (Ring->Tail + 1U) & UKE_WIFI_RX_RING_MASK;
    if (nextTail == Ring->Head) {
        Ring->DropCount++;
        return 0;
    }
    UkeWifiCopyMem(Ring->Slots[Ring->Tail].Frame, EthFrame, FrameLen);
    Ring->Slots[Ring->Tail].FrameLen = (UINT16)FrameLen;
    Ring->Slots[Ring->Tail].Reserved = 0U;
    Ring->Tail = nextTail;
    Ring->PushCount++;
    return 1;
}

int UkeWifiRxRingPop(UKE_WIFI_RX_RING *Ring, UINT8 *OutBuf, UINT32 BufCap, UINT32 *OutLen)
{
    UINT32 flen;

    if (OutLen != 0) {
        *OutLen = 0U;
    }
    if (Ring == 0 || OutBuf == 0) {
        return 0;
    }
    if (Ring->Head == Ring->Tail) {
        return 0;
    }
    flen = (UINT32)Ring->Slots[Ring->Head].FrameLen;
    if (flen > BufCap) {
        Ring->Head = (Ring->Head + 1U) & UKE_WIFI_RX_RING_MASK;
        Ring->DropCount++;
        return 0;
    }
    UkeWifiCopyMem(OutBuf, Ring->Slots[Ring->Head].Frame, flen);
    Ring->Head = (Ring->Head + 1U) & UKE_WIFI_RX_RING_MASK;
    Ring->PopCount++;
    if (OutLen != 0) {
        *OutLen = flen;
    }
    return 1;
}

int UkeWifiEthTo80211Data(
    const UINT8 *EthFrame,
    UINT32 EthLen,
    const UINT8 Bssid[6],
    UINT16 SeqNum,
    UINT8 *Out80211,
    UINT32 OutCap,
    UINT32 *OutLen
)
{
    UINT32 payloadLen;
    UINT32 totalLen;
    UINT16 ethType;
    UINT16 seqCtrl;

    if (OutLen != 0) {
        *OutLen = 0U;
    }
    if (EthFrame == 0 || Bssid == 0 || Out80211 == 0 || EthLen < 14U) {
        return 0;
    }

    payloadLen = EthLen - 14U;
    totalLen = 24U + 8U + payloadLen; /* 24B 802.11 Data hdr + 8B LLC/SNAP + payload */
    if (totalLen > OutCap) {
        return 0;
    }

    ethType = UkeWifiReadBe16(EthFrame + 12U);
    seqCtrl = (UINT16)((SeqNum & 0x0FFFU) << 4U);

    /* 802.11 MAC Header: Data (Type=2, Subtype=0), FromDS=1, ToDS=0, Protected=0 */
    Out80211[0]  = 0x08U;
    Out80211[1]  = 0x02U;
    Out80211[2]  = 0x00U; /* Duration */
    Out80211[3]  = 0x00U;
    UkeWifiCopyMem(Out80211 + 4U,  EthFrame + 0U, 6U); /* Addr1 = DA */
    UkeWifiCopyMem(Out80211 + 10U, Bssid,         6U); /* Addr2 = BSSID (verified by nwifi ExtSTAReceiveDataPacket) */
    UkeWifiCopyMem(Out80211 + 16U, EthFrame + 6U, 6U); /* Addr3 = SA */
    Out80211[22] = (UINT8)(seqCtrl & 0xFFU);
    Out80211[23] = (UINT8)((seqCtrl >> 8U) & 0xFFU);

    /* 8-byte LLC/SNAP header (RFC 1042 OUI 00:00:00, or 802.1H Bridge Tunnel 00:00:F8 for 0x80F3/0x8137) */
    Out80211[24] = 0xAAU;
    Out80211[25] = 0xAAU;
    Out80211[26] = 0x03U;
    Out80211[27] = 0x00U;
    Out80211[28] = 0x00U;
    Out80211[29] = (ethType == 0x80F3U || ethType == 0x8137U) ? 0xF8U : 0x00U;
    Out80211[30] = EthFrame[12];
    Out80211[31] = EthFrame[13];

    if (payloadLen > 0U) {
        UkeWifiCopyMem(Out80211 + 32U, EthFrame + 14U, payloadLen);
    }

    if (OutLen != 0) {
        *OutLen = totalLen;
    }
    return 1;
}

int UkeWifi80211DataToEth(
    const UINT8 *Frame80211,
    UINT32 FrameLen,
    UINT8 *OutEth,
    UINT32 OutCap,
    UINT32 *OutLen
)
{
    UINT8 fc0;
    UINT8 fc1;
    UINT8 version;
    UINT8 frameType;
    UINT8 subtype;
    UINT8 ds;
    UINT32 hdrLen = 24U;
    const UINT8 *da;
    const UINT8 *sa;
    const UINT8 *llc;
    UINT32 payloadLen;
    UINT32 ethLen;

    if (OutLen != 0) {
        *OutLen = 0U;
    }
    if (Frame80211 == 0 || OutEth == 0 || FrameLen < 32U) {
        return 0;
    }

    fc0 = Frame80211[0];
    fc1 = Frame80211[1];
    version   = (UINT8)(fc0 & 0x03U);
    frameType = (UINT8)((fc0 >> 2U) & 0x03U);
    subtype   = (UINT8)((fc0 >> 4U) & 0x0FU);
    ds        = (UINT8)(fc1 & 0x03U);

    /* Require valid 802.11 Data frame (Version=0, Type=2) and non-Null subtype (bit 2 == 0) */
    if (version != 0U || frameType != 2U || (subtype & 0x04U) != 0U) {
        return 0;
    }

    if (ds == 0x03U) {
        hdrLen += 6U; /* 4-address WDS header */
    }
    if ((subtype & 0x08U) != 0U) {
        hdrLen += 2U; /* QoS Control */
    }
    if ((fc1 & 0x80U) != 0U) {
        hdrLen += 4U; /* Order / HT Control */
    }

    if (hdrLen + 8U > FrameLen) {
        return 0;
    }

    llc = Frame80211 + hdrLen;
    if (llc[0] != 0xAAU || llc[1] != 0xAAU || llc[2] != 0x03U) {
        return 0;
    }

    if (ds == 0x01U) {
        /* ToDS=1, FromDS=0 (standard STA TX): Addr1=BSSID, Addr2=SA, Addr3=DA */
        da = Frame80211 + 16U;
        sa = Frame80211 + 10U;
    } else if (ds == 0x00U) {
        /* ToDS=0, FromDS=0 (IBSS): Addr1=DA, Addr2=SA, Addr3=BSSID */
        da = Frame80211 + 4U;
        sa = Frame80211 + 10U;
    } else if (ds == 0x02U) {
        /* ToDS=0, FromDS=1 (AP -> STA): Addr1=DA, Addr2=BSSID, Addr3=SA */
        da = Frame80211 + 4U;
        sa = Frame80211 + 16U;
    } else {
        /* ToDS=1, FromDS=1 (WDS): Addr3=DA, Addr4=SA */
        da = Frame80211 + 16U;
        sa = Frame80211 + 24U;
    }

    payloadLen = FrameLen - (hdrLen + 8U);
    ethLen = 14U + payloadLen;
    if (ethLen > OutCap) {
        return 0;
    }

    UkeWifiCopyMem(OutEth + 0U, da, 6U);
    UkeWifiCopyMem(OutEth + 6U, sa, 6U);
    OutEth[12] = llc[6];
    OutEth[13] = llc[7];
    if (payloadLen > 0U) {
        UkeWifiCopyMem(OutEth + 14U, llc + 8U, payloadLen);
    }

    if (OutLen != 0) {
        *OutLen = ethLen;
    }
    return 1;
}

UINT8 UkeWifiSelectTxEncryptType(
    const UINT8 *EthFrame,
    UINT32 EthLen,
    UINT8 PtkInstalled,
    UINT8 InstalledHwEncryptType,
    UINT8 WdiExemptionAction
)
{
    UINT16 ethType = 0U;

    if (EthFrame != 0 && EthLen >= 14U) {
        ethType = UkeWifiReadBe16(EthFrame + 12U);
    }

    if (PtkInstalled == 0U || InstalledHwEncryptType == UKE_DP_TX_ENC_NO_CIPHER) {
        return UKE_DP_TX_ENC_NO_CIPHER;
    }

    if (WdiExemptionAction == UKE_WIFI_EXEMPT_ALWAYS) {
        return UKE_DP_TX_ENC_NO_CIPHER;
    }

    (void)ethType;
    return InstalledHwEncryptType;
}

UINT32 UkeWifiWdiCipherToWmi(UINT32 WdiCipherAlgo)
{
    switch (WdiCipherAlgo) {
    case 0x00U: /* WDI_CIPHER_ALGO_NONE */
        return UKE_WMI_CIPHER_NONE;
    case 0x02U: /* WDI_CIPHER_ALGO_TKIP */
        return UKE_WMI_CIPHER_TKIP;
    case 0x04U: /* WDI_CIPHER_ALGO_CCMP */
        return UKE_WMI_CIPHER_AES_CCM;
    case 0x06U: /* WDI_CIPHER_ALGO_BIP */
        return UKE_WMI_CIPHER_AES_CMAC;
    case 0x08U: /* WDI_CIPHER_ALGO_GCMP */
        return UKE_WMI_CIPHER_AES_GCM;
    default:
        return UKE_WMI_CIPHER_NONE;
    }
}

UINT8 UkeWifiWdiCipherToHwEncType(UINT32 WdiCipherAlgo)
{
    switch (WdiCipherAlgo) {
    case 0x02U: /* WDI_CIPHER_ALGO_TKIP */
        return UKE_DP_TX_ENC_TKIP_WITH_MIC;
    case 0x04U: /* WDI_CIPHER_ALGO_CCMP */
        return UKE_DP_TX_ENC_AES_CCMP_128;
    case 0x08U: /* WDI_CIPHER_ALGO_GCMP */
        return UKE_DP_TX_ENC_AES_GCMP_128;
    default:
        return UKE_DP_TX_ENC_NO_CIPHER;
    }
}
