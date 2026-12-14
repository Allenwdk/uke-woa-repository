// SPDX-License-Identifier: MIT
#include "uke_wpss_qmi_internal.h"

/* =========================================================================
 * Layer 2: QRTR v1 Framing & Control Protocol (Spec 02 Sec 4)
 * ========================================================================= */

UINT32 UkeQrtrEncodeV1(
    const UKE_QRTR_HDR *hdr,
    const UINT8 *payload,
    UINT32 payloadLen,
    UINT8 *outWire,
    UINT32 outWireCap,
    UINT32 *outWireLen
)
{
    UINT32 paddedPayloadLen;
    UINT32 totalLen;
    UINT32 padBytes;

    if (hdr == 0 || payload == 0 || payloadLen == 0U || outWire == 0 || outWireLen == 0) {
        return UKE_QMI_ERR_QRTR_ENCODE;
    }

    paddedPayloadLen = (payloadLen + 3U) & ~3U;
    totalLen = UKE_QRTR_HDR_V1_SIZE + paddedPayloadLen;
    if (totalLen > outWireCap) {
        return UKE_QMI_ERR_QRTR_ENCODE;
    }

    UkeWrLe32(outWire + 0x00U, UKE_QRTR_PROTO_VER_1);
    UkeWrLe32(outWire + 0x04U, hdr->Type);
    UkeWrLe32(outWire + 0x08U, hdr->SrcNodeId);
    UkeWrLe32(outWire + 0x0CU, hdr->SrcPortId);
    UkeWrLe32(outWire + 0x10U, hdr->ConfirmRx);
    UkeWrLe32(outWire + 0x14U, payloadLen);
    UkeWrLe32(outWire + 0x18U, hdr->DstNodeId);
    UkeWrLe32(outWire + 0x1CU, hdr->DstPortId);

    UkeQmiCopyMem(outWire + UKE_QRTR_HDR_V1_SIZE, payload, payloadLen);
    padBytes = paddedPayloadLen - payloadLen;
    if (padBytes > 0U) {
        UkeQmiZeroMem(outWire + UKE_QRTR_HDR_V1_SIZE + payloadLen, padBytes);
    }

    *outWireLen = totalLen;
    return UKE_QMI_OK;
}

static UINT32 UkeQrtrSignExtend16(UINT16 val)
{
    if (val >= 0xFFFEU) {
        return 0xFFFF0000U | (UINT32)val;
    }
    return (UINT32)val;
}

UINT32 UkeQrtrDecode(
    const UINT8 *wire,
    UINT32 wireLen,
    UKE_QRTR_HDR *outHdr,
    const UINT8 **outPayload,
    UINT32 *outPayloadLen
)
{
    UINT32 ver;

    if (wire == 0 || wireLen < 16U || outHdr == 0 || outPayload == 0 || outPayloadLen == 0) {
        return UKE_QMI_ERR_QRTR_DECODE;
    }
    if ((wireLen & 3U) != 0U) {
        return UKE_QMI_ERR_QRTR_DECODE;
    }

    UkeQmiZeroMem(outHdr, (UINT32)sizeof(*outHdr));
    ver = wire[0];

    if (ver == UKE_QRTR_PROTO_VER_1) {
        UINT32 size;
        UINT32 expected;

        if (wireLen < UKE_QRTR_HDR_V1_SIZE) {
            return UKE_QMI_ERR_QRTR_DECODE;
        }
        outHdr->Version   = UkeRdLe32(wire + 0x00U);
        outHdr->Type      = UkeRdLe32(wire + 0x04U);
        outHdr->SrcNodeId = UkeRdLe32(wire + 0x08U);
        outHdr->SrcPortId = UkeRdLe32(wire + 0x0CU);
        outHdr->ConfirmRx = UkeRdLe32(wire + 0x10U);
        size              = UkeRdLe32(wire + 0x14U);
        outHdr->Size      = size;
        outHdr->DstNodeId = UkeRdLe32(wire + 0x18U);
        outHdr->DstPortId = UkeRdLe32(wire + 0x1CU);

        expected = UKE_QRTR_HDR_V1_SIZE + ((size + 3U) & ~3U);
        if (outHdr->Version != UKE_QRTR_PROTO_VER_1 || size == 0U || expected > wireLen) {
            return UKE_QMI_ERR_QRTR_DECODE;
        }
        *outPayload    = wire + UKE_QRTR_HDR_V1_SIZE;
        *outPayloadLen = size;
        return UKE_QMI_OK;
    }

    if (ver == UKE_QRTR_PROTO_VER_3) {
        UINT32 optLen = (UINT32)wire[3];
        UINT32 hdrLen = 16U + optLen;
        UINT32 size   = UkeRdLe32(wire + 4U);
        UINT32 expected;

        if (hdrLen > wireLen || size == 0U) {
            return UKE_QMI_ERR_QRTR_DECODE;
        }
        outHdr->Version   = UKE_QRTR_PROTO_VER_3;
        outHdr->Type      = (UINT32)wire[1];
        outHdr->ConfirmRx = (UINT32)(wire[2] & 1U);
        outHdr->Size      = size;
        outHdr->SrcNodeId = UkeQrtrSignExtend16(UkeRdLe16(wire + 8U));
        outHdr->SrcPortId = UkeQrtrSignExtend16(UkeRdLe16(wire + 10U));
        outHdr->DstNodeId = UkeQrtrSignExtend16(UkeRdLe16(wire + 12U));
        outHdr->DstPortId = UkeQrtrSignExtend16(UkeRdLe16(wire + 14U));

        expected = hdrLen + ((size + 3U) & ~3U);
        if (expected > wireLen) {
            return UKE_QMI_ERR_QRTR_DECODE;
        }
        *outPayload    = wire + hdrLen;
        *outPayloadLen = size;
        return UKE_QMI_OK;
    }

    return UKE_QMI_ERR_QRTR_DECODE;
}

static UINT32 UkeGlinkTrySendIpcrtrNoPoll(
    UKE_GLINK_CTX *glink,
    const UINT8 *payload,
    UINT32 payloadLen
)
{
    UKE_GLINK_REMOTE_INTENT *intent;
    UINT32 needed;
    UINT8 hdr[16];
    UINT32 err;

    if (glink == 0 || payload == 0 || payloadLen == 0U || payloadLen > UKE_GLINK_MAX_TX_CHUNK) {
        return UKE_QMI_ERR_INVALID_PARAM;
    }
    if (glink->RemoteIpcrtrOpen == 0U || glink->LocalIpcrtrAcked == 0U) {
        return UKE_QMI_ERR_GLINK_NOT_OPEN;
    }

    needed = (16U + payloadLen + 7U) & ~7U;
    if (UkeGlinkTxAvail(glink) < needed) {
        return UKE_QMI_ERR_GLINK_TX_FULL;
    }

    intent = UkeGlinkAcquireRemoteIntent(glink, payloadLen);
    if (intent == 0) {
        return UKE_QMI_ERR_GLINK_NO_INTENT;
    }

    UkeWrLe16(hdr + 0U, (UINT16)UKE_GLINK_CMD_TX_DATA);
    UkeWrLe16(hdr + 2U, (UINT16)UKE_GLINK_LOCAL_IPCRTR_CID);
    UkeWrLe32(hdr + 4U, intent->Riid);
    UkeWrLe32(hdr + 8U, payloadLen);
    UkeWrLe32(hdr + 12U, 0U);

    err = UkeGlinkTxWrite(glink, hdr, 16U, payload, payloadLen);
    if (err != UKE_QMI_OK) {
        intent->InUse = 0U;
    }
    return err;
}

static UINT32 UkeQrtrSendCtrlRaw(
    UKE_QRTR_CTX *qrtr,
    UINT32 type,
    UINT32 dstNodeId,
    const UINT8 ctrlPayload[UKE_QRTR_CTRL_PKT_SIZE],
    UINT32 timeoutMs,
    UINT32 nonBlockingNoPoll
)
{
    UKE_QRTR_HDR hdr;
    UINT8 wire[UKE_QRTR_CTRL_WIRE_SIZE];
    UINT32 wireLen = 0U;
    UINT32 err;

    UkeQmiZeroMem(&hdr, (UINT32)sizeof(hdr));
    hdr.Version   = UKE_QRTR_PROTO_VER_1;
    hdr.Type      = type;
    hdr.SrcNodeId = qrtr->LocalNodeId;
    hdr.SrcPortId = UKE_QRTR_PORT_CTRL;
    hdr.ConfirmRx = 0U;
    hdr.Size      = UKE_QRTR_CTRL_PKT_SIZE;
    hdr.DstNodeId = dstNodeId;
    hdr.DstPortId = UKE_QRTR_PORT_CTRL;

    err = UkeQrtrEncodeV1(&hdr, ctrlPayload, UKE_QRTR_CTRL_PKT_SIZE, wire, (UINT32)sizeof(wire), &wireLen);
    if (err != UKE_QMI_OK) {
        return err;
    }
    if (nonBlockingNoPoll != 0U) {
        return UkeGlinkTrySendIpcrtrNoPoll(qrtr->Glink, wire, wireLen);
    }
    return UkeGlinkSendIpcrtr(qrtr->Glink, wire, wireLen, timeoutMs);
}

static void UkeQrtrFlushPendingResume(UKE_QRTR_CTX *qrtr)
{
    while (qrtr != 0 && qrtr->PendingResumeCount > 0U) {
        UINT8 resumePkt[UKE_QRTR_CTRL_PKT_SIZE];
        UINT32 remoteNode = qrtr->PendingResumeRemoteNode[0];
        UINT32 clientNode = qrtr->PendingResumeClientNode[0];
        UINT32 clientPort = qrtr->PendingResumeClientPort[0];
        UINT32 i;

        UkeQmiZeroMem(resumePkt, (UINT32)sizeof(resumePkt));
        UkeWrLe32(resumePkt + 0x00U, UKE_QRTR_TYPE_RESUME_TX);
        UkeWrLe32(resumePkt + 0x04U, clientNode);
        UkeWrLe32(resumePkt + 0x08U, clientPort);

        if (UkeQrtrSendCtrlRaw(qrtr, UKE_QRTR_TYPE_RESUME_TX, remoteNode, resumePkt, 200U, 0U) != UKE_QMI_OK) {
            break;
        }
        qrtr->ResumeTxSentCount++;
        qrtr->PendingResumeCount--;
        for (i = 0U; i < qrtr->PendingResumeCount; ++i) {
            qrtr->PendingResumeRemoteNode[i] = qrtr->PendingResumeRemoteNode[i + 1U];
            qrtr->PendingResumeClientNode[i] = qrtr->PendingResumeClientNode[i + 1U];
            qrtr->PendingResumeClientPort[i] = qrtr->PendingResumeClientPort[i + 1U];
        }
    }
}

static void UkeQrtrOnGlinkRx(void *callbackCtx, const UINT8 *payload, UINT32 payloadLen)
{
    UKE_QRTR_CTX *qrtr = (UKE_QRTR_CTX *)callbackCtx;
    UKE_QRTR_HDR hdr;
    const UINT8 *body = 0;
    UINT32 bodyLen = 0U;

    if (qrtr == 0) {
        return;
    }
    if (UkeQrtrDecode(payload, payloadLen, &hdr, &body, &bodyLen) != UKE_QMI_OK) {
        return;
    }

    /* Spec 02 Sec 4.1: send RESUME_TX whenever confirm_rx != 0 (non-recursive!) */
    if (hdr.ConfirmRx != 0U) {
        UINT8 resumePkt[UKE_QRTR_CTRL_PKT_SIZE];
        UINT32 clientNode = (hdr.DstNodeId != 0U) ? hdr.DstNodeId : qrtr->LocalNodeId;
        UINT32 clientPort = hdr.DstPortId;
        UkeQmiZeroMem(resumePkt, (UINT32)sizeof(resumePkt));
        UkeWrLe32(resumePkt + 0x00U, UKE_QRTR_TYPE_RESUME_TX);
        UkeWrLe32(resumePkt + 0x04U, clientNode);
        UkeWrLe32(resumePkt + 0x08U, clientPort);
        if (UkeQrtrSendCtrlRaw(qrtr, UKE_QRTR_TYPE_RESUME_TX, hdr.SrcNodeId, resumePkt, 0U, 1U) == UKE_QMI_OK) {
            qrtr->ResumeTxSentCount++;
        } else if (qrtr->PendingResumeCount < 4U) {
            qrtr->PendingResumeRemoteNode[qrtr->PendingResumeCount] = hdr.SrcNodeId;
            qrtr->PendingResumeClientNode[qrtr->PendingResumeCount] = clientNode;
            qrtr->PendingResumeClientPort[qrtr->PendingResumeCount] = clientPort;
            qrtr->PendingResumeCount++;
        }
    }

    switch (hdr.Type) {
    case UKE_QRTR_TYPE_HELLO:
        qrtr->HelloReceived = 1U;
        qrtr->RemoteNodeId  = hdr.SrcNodeId;
        break;

    case UKE_QRTR_TYPE_BYE:
        if (qrtr->DmsFound && hdr.SrcNodeId == qrtr->DmsNode) {
            qrtr->DmsFound = 0U;
        }
        if (hdr.SrcNodeId != (qrtr->WlfwFound ? qrtr->WlfwNode : qrtr->RemoteNodeId)) {
            break;
        }
        qrtr->RemoteByeSeen = 1U;
        qrtr->WlfwFound     = 0U;

        break;

    case UKE_QRTR_TYPE_NEW_SERVER:
        if (bodyLen >= UKE_QRTR_CTRL_PKT_SIZE) {
            UINT32 svc  = UkeRdLe32(body + 0x04U);
            UINT32 inst = UkeRdLe32(body + 0x08U);
            UINT32 node = UkeRdLe32(body + 0x0CU);
            UINT32 port = UkeRdLe32(body + 0x10U);
            UINT32 qmiVer  = inst & 0xFFU;
            UINT32 qmiInst = inst >> 8U;

            /* Spec 02 Sec 4.3 & 5.2: WCN6750 WLFW is service 0x45, ver=1, inst=3 (0x0301)! */
            if (svc == UKE_QMI_SVC_WLFW &&
                qmiVer == UKE_QMI_WLFW_VERSION &&
                qmiInst == UKE_QMI_WLFW_INSTANCE_WCN6750) {
                /* A changed endpoint requires a fresh protocol session. */
                if (qrtr->RemoteByeSeen || (qrtr->WlfwFound &&
                    (node != qrtr->WlfwNode || port != qrtr->WlfwPort))) {
                    qrtr->RemoteByeSeen = 1U;
                    qrtr->WlfwFound = 0U;
                    break;
                }
                qrtr->WlfwFound = 1U;
                qrtr->WlfwNode  = node;
                qrtr->WlfwPort  = port;
            } else if (svc == UKE_QMI_SVC_DMS && inst == UKE_QMI_DMS_QRTR_INSTANCE) {
                qrtr->DmsFound = 1U;
                qrtr->DmsNode  = node;
                qrtr->DmsPort  = port;
            }
        }
        break;

    case UKE_QRTR_TYPE_DEL_SERVER:
        if (bodyLen >= UKE_QRTR_CTRL_PKT_SIZE) {
            UINT32 svc  = UkeRdLe32(body + 0x04U);
            UINT32 inst = UkeRdLe32(body + 0x08U);
            UINT32 node = UkeRdLe32(body + 0x0CU);
            UINT32 port = UkeRdLe32(body + 0x10U);
            if (svc == UKE_QMI_SVC_DMS && inst == UKE_QMI_DMS_QRTR_INSTANCE &&
                node == qrtr->DmsNode && port == qrtr->DmsPort) {
                qrtr->DmsFound = 0U;
            }
            if (svc == UKE_QMI_SVC_WLFW && inst == UKE_QMI_WLFW_QRTR_INSTANCE &&
                qrtr->WlfwFound && node == qrtr->WlfwNode && port == qrtr->WlfwPort) {
                qrtr->RemoteByeSeen = 1U;
                qrtr->WlfwFound = 0U;
            }
        }
        break;

    case UKE_QRTR_TYPE_DATA:
        if (qrtr->OnData != 0) {
            qrtr->OnData(qrtr->OnDataCtx, &hdr, body, bodyLen);
        }
        break;

    default:
        break;
    }
}

void UkeQrtrInit(
    UKE_QRTR_CTX *qrtr,
    UKE_GLINK_CTX *glink,
    UKE_QRTR_DATA_CALLBACK_FN onData,
    void *onDataCtx
)
{
    if (qrtr == 0) {
        return;
    }
    UkeQmiZeroMem(qrtr, (UINT32)sizeof(*qrtr));
    qrtr->Glink       = glink;
    qrtr->OnData      = onData;
    qrtr->OnDataCtx   = onDataCtx;
    qrtr->LocalNodeId = UKE_QRTR_LOCAL_NODE_ID;
    qrtr->LocalPortId = UKE_QRTR_LOCAL_PORT_WLFW;

    if (glink != 0) {
        glink->OnRxPacket = UkeQrtrOnGlinkRx;
        glink->OnRxCtx    = qrtr;
    }
}

UINT32 UkeQrtrSendHello(UKE_QRTR_CTX *qrtr, UINT32 timeoutMs)
{
    UINT8 pkt[UKE_QRTR_CTRL_PKT_SIZE];
    UINT32 err;

    if (qrtr == 0 || qrtr->Glink == 0) {
        return UKE_QMI_ERR_INVALID_PARAM;
    }

    UkeQmiZeroMem(pkt, (UINT32)sizeof(pkt));
    UkeWrLe32(pkt + 0x00U, UKE_QRTR_TYPE_HELLO);
    err = UkeQrtrSendCtrlRaw(qrtr, UKE_QRTR_TYPE_HELLO, UKE_QRTR_NODE_BCAST, pkt, timeoutMs, 0U);
    if (err == UKE_QMI_OK) {
        qrtr->HelloSent = 1U;
    }
    return err;
}

UINT32 UkeQrtrPoll(UKE_QRTR_CTX *qrtr)
{
    UINT32 err;

    if (qrtr == 0 || qrtr->Glink == 0) {
        return UKE_QMI_ERR_INVALID_PARAM;
    }
    err = UkeGlinkPollRx(qrtr->Glink);
    if (err != UKE_QMI_OK) {
        return err;
    }
    if (qrtr->RemoteByeSeen) {
        return UKE_QMI_ERR_REMOTE_BYE;
    }
    UkeQrtrFlushPendingResume(qrtr);
    return UKE_QMI_OK;
}

UINT32 UkeQrtrSendData(
    UKE_QRTR_CTX *qrtr,
    UINT32 dstNodeId,
    UINT32 dstPortId,
    const UINT8 *payload,
    UINT32 payloadLen,
    UINT32 timeoutMs
)
{
    UKE_QRTR_HDR hdr;
    UINT32 wireLen = 0U;
    UINT32 err;

    if (qrtr == 0 || qrtr->Glink == 0 || payload == 0 || payloadLen == 0U) {
        return UKE_QMI_ERR_INVALID_PARAM;
    }

    UkeQmiZeroMem(&hdr, (UINT32)sizeof(hdr));
    hdr.Version   = UKE_QRTR_PROTO_VER_1;
    hdr.Type      = UKE_QRTR_TYPE_DATA;
    hdr.SrcNodeId = qrtr->LocalNodeId;
    hdr.SrcPortId = qrtr->LocalPortId;
    hdr.ConfirmRx = 0U;
    hdr.Size      = payloadLen;
    hdr.DstNodeId = dstNodeId;
    hdr.DstPortId = dstPortId;

    err = UkeQrtrEncodeV1(
        &hdr,
        payload,
        payloadLen,
        qrtr->TxWireBuf,
        (UINT32)sizeof(qrtr->TxWireBuf),
        &wireLen
    );
    if (err != UKE_QMI_OK) {
        return err;
    }
    return UkeGlinkSendIpcrtr(qrtr->Glink, qrtr->TxWireBuf, wireLen, timeoutMs);
}

UINT32 UkeQrtrWaitForWlfw(UKE_QRTR_CTX *qrtr, UINT32 timeoutMs)
{
    UINT64 fallbackUs = 0ULL;
    UINT64 deadlineUs;
    UINT32 effMs = (timeoutMs == 0U) ? UKE_QMI_DEFAULT_TIMEOUT_MS : timeoutMs;

    if (qrtr == 0 || qrtr->Glink == 0) {
        return UKE_QMI_ERR_INVALID_PARAM;
    }

    deadlineUs = UkeGlinkNowUs(qrtr->Glink, fallbackUs) + ((UINT64)effMs * 1000ULL);
    for (;;) {
        UINT32 err = UkeQrtrPoll(qrtr);
        if (err != UKE_QMI_OK) {
            return err;
        }
        if (qrtr->WlfwFound != 0U) {
            return UKE_QMI_OK;
        }
        if (UkeGlinkNowUs(qrtr->Glink, fallbackUs) >= deadlineUs) {
            return UKE_QMI_ERR_SERVER_TIMEOUT;
        }
        UkeGlinkDelayStep(qrtr->Glink, UKE_QMI_POLL_STEP_US, &fallbackUs);
    }
}

