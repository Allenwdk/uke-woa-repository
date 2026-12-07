// SPDX-License-Identifier: MIT
#include "uke_ssc_proto.h"
#include <string.h>

/* =========================================================================
 * Bounded Wire Buffer Helpers
 * ========================================================================= */

typedef struct _PB_WRITER {
    uint8_t *Buf;
    uint32_t Len;
    uint32_t Cap;
    int      Bad;
} PB_WRITER;

typedef struct _PB_READER {
    const uint8_t *Data;
    uint32_t       Rem;
} PB_READER;

typedef struct _PB_FIELD {
    uint32_t       Num;
    uint32_t       WireType;
    uint64_t       IntVal;
    const uint8_t *Bytes;
    uint32_t       BytesLen;
} PB_FIELD;

static uint16_t RdLe16(const uint8_t *p)
{
    return (uint16_t)(((uint32_t)p[0]) | (((uint32_t)p[1]) << 8U));
}

static uint32_t RdLe32(const uint8_t *p)
{
    return ((uint32_t)p[0]) | (((uint32_t)p[1]) << 8U) |
           (((uint32_t)p[2]) << 16U) | (((uint32_t)p[3]) << 24U);
}

static uint64_t RdLe64(const uint8_t *p)
{
    return (uint64_t)RdLe32(p) | (((uint64_t)RdLe32(p + 4U)) << 32U);
}

static void WrU8(PB_WRITER *w, uint8_t v)
{
    if (w->Len + 1U > w->Cap) {
        w->Bad = 1;
        return;
    }
    w->Buf[w->Len++] = v;
}

static void WrLe16(PB_WRITER *w, uint16_t v)
{
    WrU8(w, (uint8_t)(v & 0xFFU));
    WrU8(w, (uint8_t)((v >> 8U) & 0xFFU));
}

static void WrLe32(PB_WRITER *w, uint32_t v)
{
    WrU8(w, (uint8_t)(v & 0xFFU));
    WrU8(w, (uint8_t)((v >> 8U) & 0xFFU));
    WrU8(w, (uint8_t)((v >> 16U) & 0xFFU));
    WrU8(w, (uint8_t)((v >> 24U) & 0xFFU));
}

static void WrLe64(PB_WRITER *w, uint64_t v)
{
    WrLe32(w, (uint32_t)(v & 0xFFFFFFFFULL));
    WrLe32(w, (uint32_t)((v >> 32U) & 0xFFFFFFFFULL));
}

static void WrVarint(PB_WRITER *w, uint64_t v)
{
    do {
        uint8_t b = (uint8_t)(v & 0x7FU);
        v >>= 7U;
        if (v != 0ULL) {
            b |= 0x80U;
        }
        WrU8(w, b);
    } while (v != 0ULL && !w->Bad);
}

static void WrBytesField(PB_WRITER *w, uint32_t fieldNum, const uint8_t *data, uint32_t len)
{
    WrVarint(w, ((uint64_t)fieldNum << 3U) | 2ULL);
    WrVarint(w, len);
    if (w->Bad || (w->Len + len) > w->Cap) {
        w->Bad = 1;
        return;
    }
    if (len > 0U) {
        memcpy(w->Buf + w->Len, data, len);
        w->Len += len;
    }
}

static int RdVarint(PB_READER *r, uint64_t *out)
{
    uint64_t v = 0ULL;
    uint32_t i;

    for (i = 0U; i < 10U; ++i) {
        uint8_t b;
        if (r->Rem == 0U) {
            return 0;
        }
        b = *r->Data++;
        r->Rem--;
        if (i == 9U && b > 1U) {
            return 0;
        }
        v |= ((uint64_t)(b & 0x7FU)) << (7U * i);
        if ((b & 0x80U) == 0U) {
            *out = v;
            return 1;
        }
    }
    return 0;
}

static int RdNextField(PB_READER *r, PB_FIELD *f)
{
    uint64_t key = 0ULL, sz = 0ULL;

    if (r->Rem == 0U) {
        return 0;
    }
    if (!RdVarint(r, &key) || key < 8ULL || key > 0xFFFFFFFFULL) {
        return -1;
    }
    memset(f, 0, sizeof(*f));
    f->Num      = (uint32_t)(key >> 3U);
    f->WireType = (uint32_t)(key & 7ULL);

    if (f->WireType == 0U) {
        if (!RdVarint(r, &f->IntVal)) {
            return -1;
        }
        return 1;
    }
    if (f->WireType == 2U) {
        if (!RdVarint(r, &sz) || sz > (uint64_t)r->Rem) {
            return -1;
        }
        f->Bytes    = r->Data;
        f->BytesLen = (uint32_t)sz;
        r->Data += (uint32_t)sz;
        r->Rem  -= (uint32_t)sz;
        return 1;
    }
    if (f->WireType == 1U || f->WireType == 5U) {
        uint32_t n = (f->WireType == 1U) ? 8U : 4U;
        if (r->Rem < n) {
            return -1;
        }
        f->Bytes    = r->Data;
        f->BytesLen = n;
        f->IntVal   = (n == 8U) ? RdLe64(r->Data) : (uint64_t)RdLe32(r->Data);
        r->Data += n;
        r->Rem  -= n;
        return 1;
    }
    return -1;
}

static int IsFiniteF32(uint32_t bits)
{
    return (bits & 0x7F800000U) != 0x7F800000U;
}

static float BitsToF32(uint32_t bits)
{
    float v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

static uint32_t F32ToBits(float v)
{
    uint32_t b = 0U;
    memcpy(&b, &v, sizeof(b));
    return b;
}

/* =========================================================================
 * Protobuf Client Request Encoders (sns_client_request_msg)
 * ========================================================================= */

static uint32_t EncodeClientRequest(
    UKE_SSC_SUID suid,
    uint32_t msgId,
    uint8_t deliveryType,
    const uint8_t *stdPayload,
    uint32_t stdPayloadLen,
    uint8_t *out,
    uint32_t cap
)
{
    uint8_t uidBuf[18];
    uint8_t suspBuf[4];
    uint8_t stdBuf[128];
    PB_WRITER wu, ws, wc;

    wu.Buf = uidBuf; wu.Len = 0U; wu.Cap = (uint32_t)sizeof(uidBuf); wu.Bad = 0;
    WrU8(&wu, 0x09U); WrLe64(&wu, suid.Low);
    WrU8(&wu, 0x11U); WrLe64(&wu, suid.High);

    /* suspend_config: client_proc_type=1 (APSS), delivery_type=0 (WAKEUP) or 1 (NO_WAKEUP) */
    suspBuf[0] = 0x08U; suspBuf[1] = 0x01U;
    suspBuf[2] = 0x10U; suspBuf[3] = deliveryType;

    ws.Buf = stdBuf; ws.Len = 0U; ws.Cap = (uint32_t)sizeof(stdBuf); ws.Bad = 0;
    if (stdPayload != NULL && stdPayloadLen > 0U) {
        WrBytesField(&ws, 2U, stdPayload, stdPayloadLen);
    }

    wc.Buf = out; wc.Len = 0U; wc.Cap = cap; wc.Bad = 0;
    WrBytesField(&wc, 1U, wu.Buf, wu.Len);
    WrU8(&wc, 0x15U); WrLe32(&wc, msgId);
    WrBytesField(&wc, 3U, suspBuf, (uint32_t)sizeof(suspBuf));
    WrBytesField(&wc, 4U, ws.Buf, ws.Len);

    return (wu.Bad || ws.Bad || wc.Bad) ? 0U : wc.Len;
}

uint32_t UkeSscEncodeLookupReq(const char *dataType, uint8_t *out, uint32_t cap)
{
    UKE_SSC_SUID lookupSuid = { UKE_SSC_SUID_LOOKUP_LO, UKE_SSC_SUID_LOOKUP_HI };
    uint8_t pl[96];
    PB_WRITER wp;
    size_t n;

    if (dataType == NULL || out == NULL) {
        return 0U;
    }
    n = strlen(dataType);
    if (n == 0U || n > 64U) {
        return 0U;
    }

    wp.Buf = pl; wp.Len = 0U; wp.Cap = (uint32_t)sizeof(pl); wp.Bad = 0;
    WrBytesField(&wp, 1U, (const uint8_t *)dataType, (uint32_t)n);
    /* register_updates = true (field 2 varint 1), default_only = false (field 3 varint 0) */
    WrU8(&wp, 0x10U); WrU8(&wp, 0x01U);
    WrU8(&wp, 0x18U); WrU8(&wp, 0x00U);
    if (wp.Bad) {
        return 0U;
    }
    return EncodeClientRequest(lookupSuid, UKE_SSC_PB_MSG_SUID_REQ, 0U, wp.Buf, wp.Len, out, cap);
}

uint32_t UkeSscEncodeAttrReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap)
{
    return EncodeClientRequest(suid, UKE_SSC_PB_MSG_ATTR_REQ, 0U, NULL, 0U, out, cap);
}

uint32_t UkeSscEncodeStreamReq(UKE_SSC_SUID suid, float rateHz, uint8_t *out, uint32_t cap)
{
    uint32_t bits = F32ToBits(rateHz);
    uint8_t pl[8];
    PB_WRITER wp;

    if (!IsFiniteF32(bits) || rateHz <= 0.0f) {
        return 0U;
    }
    wp.Buf = pl; wp.Len = 0U; wp.Cap = (uint32_t)sizeof(pl); wp.Bad = 0;
    WrU8(&wp, 0x0DU); /* field 1, fixed32 (float sample_rate) */
    WrLe32(&wp, bits);
    return EncodeClientRequest(suid, UKE_SSC_PB_MSG_STD_STREAM_REQ, 1U, wp.Buf, wp.Len, out, cap);
}

uint32_t UkeSscEncodeOnChangeReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap)
{
    return EncodeClientRequest(suid, UKE_SSC_PB_MSG_STD_ONCHANGE_REQ, 1U, NULL, 0U, out, cap);
}

uint32_t UkeSscEncodeDisableReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap)
{
    return EncodeClientRequest(suid, UKE_SSC_PB_MSG_DISABLE_REQ, 1U, NULL, 0U, out, cap);
}

/* =========================================================================
 * QMI Service 400 Framing (Control 0x20, Report Small 0x21 / Large 0x22)
 * ========================================================================= */

uint32_t UkeSscWrapQmiReq(
    uint16_t txnId,
    const uint8_t *pbReq,
    uint32_t pbLen,
    uint32_t requestLarge,
    uint8_t *out,
    uint32_t cap
)
{
    PB_WRITER w;
    uint32_t tlv1PayloadLen, totalTlvLen;

    if (pbReq == NULL || pbLen == 0U || pbLen > 4000U || out == NULL) {
        return 0U;
    }

    tlv1PayloadLen = 2U + pbLen;
    totalTlvLen    = 3U + tlv1PayloadLen + (requestLarge ? 4U : 0U);
    if ((7U + totalTlvLen) > cap) {
        return 0U;
    }

    w.Buf = out; w.Len = 0U; w.Cap = cap; w.Bad = 0;
    /* QMI header (7 bytes): type(1), txn(2), msg_id(2), tlv_len(2) */
    WrU8(&w, UKE_SSC_QMI_TYPE_REQ);
    WrLe16(&w, txnId);
    WrLe16(&w, UKE_SSC_QMI_MSG_REQ);
    WrLe16(&w, (uint16_t)totalTlvLen);

    /* Mandatory TLV 0x01: 2-byte length + protobuf bytes */
    WrU8(&w, 0x01U);
    WrLe16(&w, (uint16_t)tlv1PayloadLen);
    WrLe16(&w, (uint16_t)pbLen);
    memcpy(w.Buf + w.Len, pbReq, pbLen);
    w.Len += pbLen;

    /* Optional TLV 0x10: report_type = LARGE (1) */
    if (requestLarge) {
        WrU8(&w, 0x10U);
        WrLe16(&w, 1U);
        WrU8(&w, UKE_SSC_REPORT_TYPE_LARGE);
    }

    return w.Bad ? 0U : w.Len;
}

int UkeSscParseQmiRsp(const uint8_t *pkt, uint32_t pktLen, UKE_SSC_QMI_RSP *outRsp)
{
    uint32_t at = 7U;
    uint16_t msgId, tlvTotal;
    int hasResult = 0;

    if (pkt == NULL || outRsp == NULL || pktLen < 7U) {
        return 0;
    }
    memset(outRsp, 0, sizeof(*outRsp));
    if (pkt[0] != UKE_SSC_QMI_TYPE_RSP) {
        return 0;
    }
    outRsp->TxnId = RdLe16(pkt + 1U);
    msgId         = RdLe16(pkt + 3U);
    tlvTotal      = RdLe16(pkt + 5U);
    if (msgId != UKE_SSC_QMI_MSG_REQ || (7U + (uint32_t)tlvTotal) != pktLen) {
        return 0;
    }

    while (at < pktLen) {
        uint8_t t;
        uint16_t l;
        if ((pktLen - at) < 3U) {
            return 0;
        }
        t = pkt[at];
        l = RdLe16(pkt + at + 1U);
        at += 3U;
        if ((uint32_t)l > (pktLen - at)) {
            return 0;
        }
        if (t == 0x02U && l == 4U) {
            outRsp->ResultCode = RdLe16(pkt + at);
            outRsp->ErrorCode  = RdLe16(pkt + at + 2U);
            hasResult = 1;
        } else if (t == 0x10U && l == 8U) {
            outRsp->HasClientId = 1U;
            outRsp->ClientId    = RdLe64(pkt + at);
        } else if (t == 0x11U && l == 4U) {
            outRsp->HasSscErr = 1U;
            outRsp->SscErr    = RdLe32(pkt + at);
        }
        at += (uint32_t)l;
    }

    return hasResult;
}

int UkeSscParseQmiInd(const uint8_t *pkt, uint32_t pktLen, UKE_SSC_QMI_IND *outInd)
{
    uint32_t at = 7U;
    uint16_t msgId, tlvTotal;
    int hasClient = 0, hasPayload = 0;

    if (pkt == NULL || outInd == NULL || pktLen < 7U) {
        return 0;
    }
    memset(outInd, 0, sizeof(*outInd));
    if (pkt[0] != UKE_SSC_QMI_TYPE_IND) {
        return 0;
    }
    outInd->TxnId = RdLe16(pkt + 1U);
    msgId         = RdLe16(pkt + 3U);
    tlvTotal      = RdLe16(pkt + 5U);
    outInd->MsgId = msgId;
    if ((msgId != UKE_SSC_QMI_MSG_IND_SMALL && msgId != UKE_SSC_QMI_MSG_IND_LARGE) ||
        (7U + (uint32_t)tlvTotal) != pktLen) {
        return 0;
    }

    while (at < pktLen) {
        uint8_t t;
        uint16_t l;
        if ((pktLen - at) < 3U) {
            return 0;
        }
        t = pkt[at];
        l = RdLe16(pkt + at + 1U);
        at += 3U;
        if ((uint32_t)l > (pktLen - at)) {
            return 0;
        }
        if (t == 0x01U && l == 8U) {
            outInd->ClientId = RdLe64(pkt + at);
            hasClient = 1;
        } else if (t == 0x02U && l >= 2U) {
            uint16_t innerLen = RdLe16(pkt + at);
            if ((uint32_t)innerLen + 2U != (uint32_t)l) {
                return 0;
            }
            outInd->PbPayload    = pkt + at + 2U;
            outInd->PbPayloadLen = innerLen;
            hasPayload = 1;
        }
        at += (uint32_t)l;
    }

    return (hasClient && hasPayload) ? 1 : 0;
}

/* =========================================================================
 * Protobuf Event Decoders (sns_client_event_msg, suid, sample, attr)
 * ========================================================================= */

static int DecodeSuid(const uint8_t *pb, uint32_t len, UKE_SSC_SUID *out)
{
    PB_READER r = { pb, len };
    PB_FIELD f;
    uint32_t seen = 0U;
    int rc;

    out->Low = 0ULL;
    out->High = 0ULL;
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num == 1U && f.WireType == 1U) {
            out->Low = f.IntVal;
            seen |= 1U;
        } else if (f.Num == 2U && f.WireType == 1U) {
            out->High = f.IntVal;
            seen |= 2U;
        }
    }
    return (rc == 0 && seen == 3U) ? 1 : 0;
}

static int DecodeOneEvent(const uint8_t *pb, uint32_t len, UKE_SSC_EVENT_ITEM *out)
{
    PB_READER r = { pb, len };
    PB_FIELD f;
    uint32_t seen = 0U;
    int rc;

    memset(out, 0, sizeof(*out));
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num == 1U && f.WireType == 5U) {
            out->MsgId = (uint32_t)f.IntVal;
            seen |= 1U;
        } else if (f.Num == 2U && f.WireType == 1U) {
            out->Ticks = f.IntVal;
            seen |= 2U;
        } else if (f.Num == 3U && f.WireType == 2U) {
            out->Payload    = f.Bytes;
            out->PayloadLen = f.BytesLen;
            seen |= 4U;
        }
    }
    return (rc == 0 && (seen & 1U) != 0U) ? 1 : 0;
}

int UkeSscDecodeEvents(const uint8_t *pb, uint32_t pbLen, UKE_SSC_EVENT_LIST *outList)
{
    PB_READER r = { pb, pbLen };
    PB_FIELD f;
    int hasSuid = 0, rc;

    if (pb == NULL || outList == NULL) {
        return 0;
    }
    memset(outList, 0, sizeof(*outList));
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num == 1U && f.WireType == 2U) {
            if (!DecodeSuid(f.Bytes, f.BytesLen, &outList->Suid)) {
                return 0;
            }
            hasSuid = 1;
        } else if (f.Num == 2U && f.WireType == 2U) {
            if (outList->Count < UKE_SSC_MAX_EVENTS) {
                if (!DecodeOneEvent(f.Bytes, f.BytesLen, &outList->Events[outList->Count])) {
                    return 0;
                }
                outList->Count++;
            }
        }
    }
    return (rc == 0 && hasSuid && outList->Count > 0U) ? 1 : 0;
}

int UkeSscDecodeSuidEvent(const uint8_t *pb, uint32_t pbLen, UKE_SSC_SUID_LIST *outList)
{
    PB_READER r = { pb, pbLen };
    PB_FIELD f;
    int hasDt = 0, rc;

    if (pb == NULL || outList == NULL) {
        return 0;
    }
    memset(outList, 0, sizeof(*outList));
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num == 1U && f.WireType == 2U) {
            uint32_t n = f.BytesLen;
            if (n > 0U && f.Bytes[n - 1U] == 0U) {
                n--;
            }
            if (n >= sizeof(outList->DataType)) {
                n = (uint32_t)sizeof(outList->DataType) - 1U;
            }
            memcpy(outList->DataType, f.Bytes, n);
            outList->DataType[n] = '\0';
            hasDt = 1;
        } else if (f.Num == 2U && f.WireType == 2U) {
            if (outList->Count < UKE_SSC_MAX_SUIDS) {
                if (DecodeSuid(f.Bytes, f.BytesLen, &outList->Suids[outList->Count])) {
                    outList->Count++;
                }
            }
        }
    }
    return (rc == 0 && hasDt) ? 1 : 0;
}

int UkeSscPickUnboundSuid(const UKE_SSC_SUID_LIST *list, const UKE_SSC_SUID *bound, uint32_t boundCount, UKE_SSC_SUID *suid)
{
    uint32_t candidate;
    for (candidate = 0U; candidate < list->Count; ++candidate) {
        uint32_t i;
        const UKE_SSC_SUID *id = &list->Suids[candidate];
        for (i = 0U; i < boundCount; ++i) {
            if (id->Low == bound[i].Low && id->High == bound[i].High) {
                break;
            }
        }
        if (i == boundCount) {
            *suid = *id;
            return 1;
        }
    }
    return 0;
}

int UkeSscDecodeStdSample(const uint8_t *pb, uint32_t pbLen, UKE_SSC_SAMPLE *outSample)
{
    PB_READER r = { pb, pbLen };
    PB_FIELD f;
    int rc;

    if (pb == NULL || outSample == NULL) {
        return 0;
    }
    memset(outSample, 0, sizeof(*outSample));
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num == 1U) {
            if (f.WireType == 5U) {
                uint32_t bits = (uint32_t)f.IntVal;
                if (!IsFiniteF32(bits)) {
                    return 0;
                }
                if (outSample->Count < UKE_SSC_MAX_VALUES) {
                    outSample->Values[outSample->Count++] = BitsToF32(bits);
                }
            } else if (f.WireType == 2U && (f.BytesLen % 4U) == 0U) {
                uint32_t off;
                for (off = 0U; off < f.BytesLen && outSample->Count < UKE_SSC_MAX_VALUES; off += 4U) {
                    uint32_t bits = RdLe32(f.Bytes + off);
                    if (!IsFiniteF32(bits)) {
                        return 0;
                    }
                    outSample->Values[outSample->Count++] = BitsToF32(bits);
                }
            } else {
                return 0;
            }
        } else if (f.Num == 2U && f.WireType == 0U) {
            outSample->Status = (uint32_t)f.IntVal;
        }
    }
    return (rc == 0 && outSample->Count > 0U) ? 1 : 0;
}

int UkeSscDecodeAttrEvent(const uint8_t *pb, uint32_t pbLen, UKE_SSC_ATTRS *outAttrs)
{
    PB_READER r = { pb, pbLen };
    PB_FIELD f;
    int rc;

    if (pb == NULL || outAttrs == NULL) {
        return 0;
    }
    memset(outAttrs, 0, sizeof(*outAttrs));
    while ((rc = RdNextField(&r, &f)) > 0) {
        if (f.Num != 1U || f.WireType != 2U) {
            continue;
        }
        /* attribute message: field 1=attr_id(varint), field 2=value(msg) */
        {
            PB_READER ra = { f.Bytes, f.BytesLen };
            PB_FIELD fa;
            uint32_t attrId = 0xFFFFFFFFU;
            const uint8_t *valBytes = NULL;
            uint32_t valLen = 0U;
            while (RdNextField(&ra, &fa) > 0) {
                if (fa.Num == 1U && fa.WireType == 0U) {
                    attrId = (uint32_t)fa.IntVal;
                } else if (fa.Num == 2U && fa.WireType == 2U) {
                    valBytes = fa.Bytes;
                    valLen   = fa.BytesLen;
                }
            }
            if (valBytes != NULL && valLen > 0U) {
                PB_READER rv = { valBytes, valLen };
                PB_FIELD fv;
                if (RdNextField(&rv, &fv) > 0 && fv.Num == 1U && fv.WireType == 2U) {
                    PB_READER rp = { fv.Bytes, fv.BytesLen };
                    PB_FIELD fp;
                    if (RdNextField(&rp, &fp) > 0) {
                        if (attrId == 0U && fp.Num == 2U && fp.WireType == 2U) {
                            uint32_t n = fp.BytesLen;
                            if (n > 0U && fp.Bytes[n - 1U] == 0U) n--;
                            if (n >= sizeof(outAttrs->Name)) n = (uint32_t)sizeof(outAttrs->Name) - 1U;
                            memcpy(outAttrs->Name, fp.Bytes, n);
                            outAttrs->Name[n] = '\0';
                        } else if (attrId == 2U && fp.Num == 2U && fp.WireType == 2U) {
                            uint32_t n = fp.BytesLen;
                            if (n > 0U && fp.Bytes[n - 1U] == 0U) n--;
                            if (n >= sizeof(outAttrs->DataType)) n = (uint32_t)sizeof(outAttrs->DataType) - 1U;
                            memcpy(outAttrs->DataType, fp.Bytes, n);
                            outAttrs->DataType[n] = '\0';
                        } else if (attrId == 3U && fp.Num == 5U && fp.WireType == 0U) {
                            outAttrs->Available = (uint32_t)fp.IntVal;
                        } else if (attrId == 16U && fp.Num == 4U && fp.WireType == 1U) {
                            outAttrs->StreamType = (uint32_t)fp.IntVal;
                        }
                    }
                }
            }
        }
    }
    return (rc == 0) ? 1 : 0;
}

void UkeSscAccelMs2ToGs(const float inMs2[3], float outGs[3])
{
    const float invG = 1.0f / 9.80665f;
    float ax = inMs2[0] * invG;
    float ay = inMs2[1] * invG;
    float az = inMs2[2] * invG;
    /* Remap Xiaomi Pad 7 Android SSC portrait proper-acceleration (+X=top, +Y=left, +Z=out)
     * to Windows SensorsCx landscape gravity (+X=right, +Y=top, +Z=out, -g down). */
    outGs[0] =  ay;
    outGs[1] = -ax;
    outGs[2] = -az;
}

void UkeSscGyroRadToDeg(const float inRad[3], float outDeg[3])
{
    const float r2d = 57.2957795f;
    float gx = inRad[0] * r2d;
    float gy = inRad[1] * r2d;
    float gz = inRad[2] * r2d;
    /* Right-handed rotation from SSC portrait (+X=top, +Y=left, +Z=out) to
     * Windows landscape (+X=right, +Y=top, +Z=out). */
    outDeg[0] = -gy;
    outDeg[1] =  gx;
    outDeg[2] =  gz;
}
