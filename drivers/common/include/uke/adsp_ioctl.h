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
typedef int32_t  INT32;
typedef int64_t  INT64;
#endif
#ifndef CTL_CODE
#define FILE_DEVICE_UNKNOWN 0x00000022U
#define METHOD_BUFFERED     0U
#define FILE_ANY_ACCESS     0U
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_ADSP_DEVICE_NAME_W      L"\\Device\\UkeAdsp"
#define UKE_ADSP_SYMLINK_NAME_W     L"\\DosDevices\\UkeAdsp"
#define UKE_ADSP_USER_PATH_W        L"\\\\.\\UkeAdsp"

#define UKE_ADSP_CH_IPCRTR          0U
#define UKE_ADSP_CH_ADSP_APPS       1U
#define UKE_ADSP_CH_PMIC_RTR        2U
#define UKE_ADSP_CH_FASTRPC         3U
#define UKE_ADSP_MAX_CHANNELS       4U

#define UKE_ADSP_MAX_IOCTL_PAYLOAD  4096U
#define UKE_ADSP_MAX_REMOTE_SVCS    32U

/* IOCTL codes exposed by \\Device\\UkeAdsp for kernel & authorized UMDF clients (Stages 2..5) */
#define IOCTL_UKE_ADSP_GET_STATUS         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_ADSP_GLINK_SEND         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_ADSP_GLINK_RECV         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_ADSP_GPR_XCHG           CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_ADSP_QRTR_SEND          CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_ADSP_QRTR_RECV          CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_ADSP_QRTR_LOOKUP        CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_ADSP_QRTR_ANNOUNCE_TFTP CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_ADSP_FASTRPC_ATTACH     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x808, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_ADSP_FASTRPC_INVOKE     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x809, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)

/* One manual-reset stop event per open, supplied by the owning UMDF worker.
 * The event handle is resolved in the issuing process and is never retained. */
#define IOCTL_UKE_ADSP_BIND_STOP_EVENT    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80A, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
typedef struct _UKE_ADSP_BIND_STOP_EVENT {
    UINT64 EventHandle;
} UKE_ADSP_BIND_STOP_EVENT;

#define UKE_FASTRPC_PD_ROOT               0U
#define UKE_FASTRPC_PD_USER               1U
#define UKE_FASTRPC_PD_SENSORS            2U
#define UKE_FASTRPC_MAX_BUFS              8U
#define UKE_FASTRPC_MAX_DATA_BYTES        16384U

#define UKE_FASTRPC_SCALARS(method, inbufs, outbufs) \
    (((((UINT32)(method)) & 0x1FU) << 24U) | ((((UINT32)(inbufs)) & 0xFFU) << 16U) | ((((UINT32)(outbufs)) & 0xFFU) << 8U))
#define UKE_FASTRPC_SC_METHOD(sc)         (((sc) >> 24U) & 0x1FU)
#define UKE_FASTRPC_SC_INBUFS(sc)         (((sc) >> 16U) & 0xFFU)
#define UKE_FASTRPC_SC_OUTBUFS(sc)        (((sc) >> 8U) & 0xFFU)

typedef struct _UKE_ADSP_QRTR_SVC_ENTRY {
    UINT32 Service;
    UINT32 Instance;
    UINT32 Node;
    UINT32 Port;
} UKE_ADSP_QRTR_SVC_ENTRY;

typedef struct _UKE_ADSP_STATUS {
    UINT32 Stage;
    UINT32 LastError;
    INT64  LastSmcR0;
    UINT64 LastSmcR1;
    UINT32 SlaveKernelVal;
    UINT32 HandoverDone;
    UINT32 BootTimeMs;
    UINT32 GlinkVersionAgreed;
    UINT32 GlinkRxMsgs;
    UINT32 GlinkTxMsgs;
    UINT32 ChannelUpMask;
    UINT32 ApmSpfReady;
    UINT32 ApmSpfStatus;
    UINT32 QrtrHelloRx;
    UINT32 QrtrRemoteNode;
    UINT32 QrtrServlocReqs;
    UINT32 QrtrServlocAns;
    UINT32 QrtrRemoteSvcCount;
    UINT32 UnknownOpenCount;
    UINT32 Reserved;
    char   CrashReason[96];
    char   UnknownNames[64];
    UKE_ADSP_QRTR_SVC_ENTRY RemoteSvcs[UKE_ADSP_MAX_REMOTE_SVCS];
} UKE_ADSP_STATUS;

typedef struct _UKE_ADSP_GLINK_MSG {
    UINT32 ChannelIndex;
    UINT32 TimeoutMs;
    UINT32 Length;
    UINT32 Reserved;
    UINT8  Data[UKE_ADSP_MAX_IOCTL_PAYLOAD];
} UKE_ADSP_GLINK_MSG;

typedef struct _UKE_ADSP_GPR_XCHG_REQ {
    UINT32 SrcPort;
    UINT32 DstPort;
    UINT32 DstDomain;
    UINT32 Opcode;
    UINT32 Token;
    UINT32 TimeoutMs;
    UINT32 TxPayloadLen;
    UINT32 Reserved;
    UINT8  TxPayload[UKE_ADSP_MAX_IOCTL_PAYLOAD];
} UKE_ADSP_GPR_XCHG_REQ;

typedef struct _UKE_ADSP_GPR_XCHG_RSP {
    UINT32 SrcPort;
    UINT32 DstPort;
    UINT32 SrcDomain;
    UINT32 Opcode;
    UINT32 Token;
    UINT32 RxPayloadLen;
    UINT8  RxPayload[UKE_ADSP_MAX_IOCTL_PAYLOAD];
} UKE_ADSP_GPR_XCHG_RSP;

typedef struct _UKE_ADSP_QRTR_PACKET_IO {
    UINT32 LocalPort;
    UINT32 RemoteNode;
    UINT32 RemotePort;
    UINT32 TimeoutMs;
    UINT32 Length;
    UINT32 Reserved;
    UINT8  Data[UKE_ADSP_MAX_IOCTL_PAYLOAD];
} UKE_ADSP_QRTR_PACKET_IO;

typedef struct _UKE_ADSP_QRTR_LOOKUP_REQ {
    UINT32 Service;
    UINT32 Instance;    /* 0xFFFFFFFF = wildcard match any instance */
} UKE_ADSP_QRTR_LOOKUP_REQ;

typedef struct _UKE_ADSP_QRTR_LOOKUP_RSP {
    UINT32 Found;
    UINT32 Service;
    UINT32 Instance;
    UINT32 Node;
    UINT32 Port;
} UKE_ADSP_QRTR_LOOKUP_RSP;

typedef struct _UKE_ADSP_FASTRPC_ATTACH_REQ {
    UINT32 PdType;      /* UKE_FASTRPC_PD_ROOT(0), USER(1), SENSORS(2) */
    UINT32 TimeoutMs;
} UKE_ADSP_FASTRPC_ATTACH_REQ;

typedef struct _UKE_ADSP_FASTRPC_ATTACH_RSP {
    INT32  DspRetval;
    UINT32 ClientId;
    UINT32 SmmuOk;
    UINT32 Reserved;
} UKE_ADSP_FASTRPC_ATTACH_RSP;

typedef struct _UKE_ADSP_FASTRPC_INVOKE_IO {
    UINT32 ClientId;
    UINT32 PdType;
    UINT32 Handle;
    UINT32 Sc;
    UINT32 TimeoutMs;
    INT32  DspRetval;
    UINT32 BufLen[UKE_FASTRPC_MAX_BUFS];
    UINT32 BufOff[UKE_FASTRPC_MAX_BUFS];
    UINT32 DataLen;
    UINT32 Reserved;
    UINT8  Data[UKE_FASTRPC_MAX_DATA_BYTES];
} UKE_ADSP_FASTRPC_INVOKE_IO;

#ifdef __cplusplus
}
#endif
