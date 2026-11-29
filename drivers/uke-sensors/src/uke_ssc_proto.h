// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_SSC_QMI_SERVICE_ID          400U
#define UKE_SSC_QMI_MSG_REQ             0x0020U
#define UKE_SSC_QMI_MSG_IND_SMALL       0x0021U
#define UKE_SSC_QMI_MSG_IND_LARGE       0x0022U
#define UKE_SSC_QMI_TYPE_REQ            0x00U
#define UKE_SSC_QMI_TYPE_RSP            0x02U
#define UKE_SSC_QMI_TYPE_IND            0x04U
#define UKE_SSC_REPORT_TYPE_LARGE       1U

/* Well-known SUID lookup sensor UUID (16 bytes of 0xAB) */
#define UKE_SSC_SUID_LOOKUP_LO          0xABABABABABABABABULL
#define UKE_SSC_SUID_LOOKUP_HI          0xABABABABABABABABULL

/* Standard Qualcomm SensingHub (SSC) protobuf message IDs */
#define UKE_SSC_PB_MSG_ATTR_REQ         1U
#define UKE_SSC_PB_MSG_DISABLE_REQ      10U
#define UKE_SSC_PB_MSG_ATTR_EVT         128U
#define UKE_SSC_PB_MSG_SUID_REQ         512U
#define UKE_SSC_PB_MSG_STD_STREAM_REQ   513U
#define UKE_SSC_PB_MSG_STD_ONCHANGE_REQ 514U
#define UKE_SSC_PB_MSG_SUID_EVT         768U
#define UKE_SSC_PB_MSG_STD_SENSOR_EVT   1025U

#define UKE_SSC_MAX_EVENTS              16U
#define UKE_SSC_MAX_SUIDS               8U
#define UKE_SSC_MAX_VALUES              8U
#define UKE_SSC_MAX_PB_REQ              256U

typedef struct _UKE_SSC_SUID {
    uint64_t Low;
    uint64_t High;
} UKE_SSC_SUID;

typedef struct _UKE_SSC_EVENT_ITEM {
    uint32_t       MsgId;
    uint64_t       Ticks;
    const uint8_t *Payload;
    uint32_t       PayloadLen;
} UKE_SSC_EVENT_ITEM;

typedef struct _UKE_SSC_EVENT_LIST {
    UKE_SSC_SUID       Suid;
    uint32_t           Count;
    UKE_SSC_EVENT_ITEM Events[UKE_SSC_MAX_EVENTS];
} UKE_SSC_EVENT_LIST;

typedef struct _UKE_SSC_SUID_LIST {
    char         DataType[64];
    uint32_t     Count;
    UKE_SSC_SUID Suids[UKE_SSC_MAX_SUIDS];
} UKE_SSC_SUID_LIST;

typedef struct _UKE_SSC_SAMPLE {
    uint32_t Count;
    uint32_t Status;
    float    Values[UKE_SSC_MAX_VALUES];
} UKE_SSC_SAMPLE;

typedef struct _UKE_SSC_ATTRS {
    char     Name[64];
    char     DataType[64];
    uint32_t Available;
    uint32_t StreamType; /* 0=streaming, 1=on-change, 2=single-output */
} UKE_SSC_ATTRS;

typedef struct _UKE_SSC_QMI_RSP {
    uint16_t TxnId;
    uint16_t ResultCode;
    uint16_t ErrorCode;
    uint32_t HasClientId;
    uint64_t ClientId;
    uint32_t HasSscErr;
    uint32_t SscErr;
} UKE_SSC_QMI_RSP;

typedef struct _UKE_SSC_QMI_IND {
    uint16_t       TxnId;
    uint16_t       MsgId;
    uint64_t       ClientId;
    const uint8_t *PbPayload;
    uint32_t       PbPayloadLen;
} UKE_SSC_QMI_IND;

/* Protobuf client request encoders (return encoded bytes or 0 on error) */
uint32_t UkeSscEncodeLookupReq(const char *dataType, uint8_t *out, uint32_t cap);
uint32_t UkeSscEncodeAttrReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap);
uint32_t UkeSscEncodeStreamReq(UKE_SSC_SUID suid, float rateHz, uint8_t *out, uint32_t cap);
uint32_t UkeSscEncodeOnChangeReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap);
uint32_t UkeSscEncodeDisableReq(UKE_SSC_SUID suid, uint8_t *out, uint32_t cap);

/* QMI Service 400 framing */
uint32_t UkeSscWrapQmiReq(
    uint16_t txnId,
    const uint8_t *pbReq,
    uint32_t pbLen,
    uint32_t requestLarge,
    uint8_t *out,
    uint32_t cap
);
int UkeSscParseQmiRsp(const uint8_t *pkt, uint32_t pktLen, UKE_SSC_QMI_RSP *outRsp);
int UkeSscParseQmiInd(const uint8_t *pkt, uint32_t pktLen, UKE_SSC_QMI_IND *outInd);

/* Protobuf event decoders (return 1 on success, 0 on error) */
int UkeSscDecodeEvents(const uint8_t *pb, uint32_t pbLen, UKE_SSC_EVENT_LIST *outList);
int UkeSscDecodeSuidEvent(const uint8_t *pb, uint32_t pbLen, UKE_SSC_SUID_LIST *outList);
int UkeSscPickUnboundSuid(const UKE_SSC_SUID_LIST *list, const UKE_SSC_SUID *bound, uint32_t boundCount, UKE_SSC_SUID *suid);
int UkeSscDecodeStdSample(const uint8_t *pb, uint32_t pbLen, UKE_SSC_SAMPLE *outSample);
int UkeSscDecodeAttrEvent(const uint8_t *pb, uint32_t pbLen, UKE_SSC_ATTRS *outAttrs);

/* Unit conversions for Windows SensorsCx */
void UkeSscAccelMs2ToGs(const float inMs2[3], float outGs[3]);
void UkeSscGyroRadToDeg(const float inRad[3], float outDeg[3]);

#ifdef __cplusplus
}
#endif
