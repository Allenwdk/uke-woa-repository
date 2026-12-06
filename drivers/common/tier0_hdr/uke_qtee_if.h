// SPDX-License-Identifier: MIT
#pragma once

/*
 * Public kernel & admin-IOCTL contract for the standalone Xiaomi Pad 7
 * (SM7675 / xiaomi-uke) Qualcomm QTEE / SMCInvoke Transport Driver (uke_qtee).
 *
 * Exposes generic QSEECom-compatible Trusted Application (TA) loading and
 * command dispatch over QTEE Mink SMCInvoke so multiple drivers (e.g. uke_kbd
 * mutual auth, future HDCP/DRM/sensor/pen TA clients) share one serialized
 * TrustZone transport without duplicating SMC or SHMBridge plumbing.
 */

#include "uke_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* {7F6D9E24-4B31-4E58-A12C-8D3A61E094B1} */
#ifdef DEFINE_GUID
DEFINE_GUID(
    GUID_DEVINTERFACE_UKE_QTEE,
    0x7f6d9e24, 0x4b31, 0x4e58,
    0xa1, 0x2c, 0x8d, 0x3a, 0x61, 0xe0, 0x94, 0xb1
);

/* {A3C41890-91E2-4C7A-B623-2D590F8411E7} */
DEFINE_GUID(
    GUID_UKE_QTEE_INTERFACE,
    0xa3c41890, 0x91e2, 0x4c7a,
    0xb6, 0x23, 0x2d, 0x59, 0x0f, 0x84, 0x11, 0xe7
);
#endif

#define UKE_QTEE_INTERFACE_VERSION      1U
#define UKE_QTEE_DEVICE_NAME_W          L"\\Device\\UkeQtee"
#define UKE_QTEE_DOS_NAME_W             L"\\DosDevices\\UkeQtee"
#define UKE_QTEE_TA_NAME_MAX            48U
#define UKE_QTEE_MAX_TA_PAYLOAD         4224U /* >= 0x1040 (4160B) QSEECom devauth buffer */

#define FILE_DEVICE_UKE_QTEE            0x8025U

#define IOCTL_UKE_QTEE_GET_STATUS \
    CTL_CODE(FILE_DEVICE_UKE_QTEE, 0x800U, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_UKE_QTEE_SEND_TA_CMD \
    CTL_CODE(FILE_DEVICE_UKE_QTEE, 0x801U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_UKE_QTEE_LOAD_TA \
    CTL_CODE(FILE_DEVICE_UKE_QTEE, 0x802U, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

typedef struct _UKE_QTEE_STATUS_INFO {
    uke_u32 Version;
    uke_u32 Flags;           /* bit0=Ready, bit1=ShmBridgeActive, bit2=ClientEnvReady, bit3=AppLoaderReady */
    uke_u32 LoadedTaCount;
    uke_u32 SmcCallCount;
    uke_i32 LastTzResult;
    uke_u32 DevAuthLoaded;
    uke_u32 DevAuthKeyVersion;
    uke_u32 Reserved;
} UKE_QTEE_STATUS_INFO;

typedef struct _UKE_QTEE_TA_CMD_REQ {
    char    AppName[UKE_QTEE_TA_NAME_MAX];
    uke_u32 ReqLen;
    uke_u32 RspCap;
    uke_u8  ReqData[UKE_QTEE_MAX_TA_PAYLOAD];
} UKE_QTEE_TA_CMD_REQ;

typedef struct _UKE_QTEE_TA_CMD_RSP {
    uke_i32 TzResult;
    uke_u32 RspLen;
    uke_u8  RspData[UKE_QTEE_MAX_TA_PAYLOAD];
} UKE_QTEE_TA_CMD_RSP;

typedef struct _UKE_QTEE_LOAD_TA_REQ {
    char    AppName[UKE_QTEE_TA_NAME_MAX];
    uke_u32 Flags;           /* 0 = lookup or load from \SystemRoot\System32\drivers\uke_qtee\<AppName>.mbn */
    uke_u32 Reserved;
} UKE_QTEE_LOAD_TA_REQ;

#ifdef _NTDDK_
typedef NTSTATUS (*PFN_UKE_QTEE_ENSURE_TA)(
    _In_ PVOID Context,
    _In_z_ const char *AppName
);

typedef NTSTATUS (*PFN_UKE_QTEE_SEND_TA_CMD)(
    _In_ PVOID Context,
    _In_z_ const char *AppName,
    _In_reads_bytes_(ReqLen) const VOID *ReqBuf,
    _In_ ULONG ReqLen,
    _Out_writes_bytes_to_(RspCap, *OutRspLen) VOID *RspBuf,
    _In_ ULONG RspCap,
    _Out_opt_ ULONG *OutRspLen,
    _Out_opt_ INT32 *OutTzResult
);

typedef NTSTATUS (*PFN_UKE_QTEE_GET_STATUS)(
    _In_ PVOID Context,
    _Out_ UKE_QTEE_STATUS_INFO *OutStatus
);

typedef struct _UKE_QTEE_INTERFACE {
    INTERFACE                  InterfaceHeader;
    PFN_UKE_QTEE_ENSURE_TA     EnsureTaLoaded;
    PFN_UKE_QTEE_SEND_TA_CMD   SendTaCmd;
    PFN_UKE_QTEE_GET_STATUS    GetStatus;
} UKE_QTEE_INTERFACE, *PUKE_QTEE_INTERFACE;
#endif

#ifdef __cplusplus
}
#endif
