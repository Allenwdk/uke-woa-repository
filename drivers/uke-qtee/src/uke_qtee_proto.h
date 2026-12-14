// SPDX-License-Identifier: MIT
#pragma once

/*
 * Portable Qualcomm QTEE Mink SMCInvoke wire codec & Xiaomi DevAuth TA
 * protocol builders/parsers (zero WDK dependency; host-unit-testable).
 *
 * Derived clean-room from SM7675 (xiaomi-uke) stock hardware/firmware ABI:
 *   - SMCInvoke function IDs: 0x72000602 (SHMBridge), 0x72000600 (legacy),
 *     0x72000601 (callback response), param_id = 0x224
 *   - SHMBridge SMC IDs: 0x42000C1C (enable), 0x42000C1E (create), 0x42000C1D (delete)
 *   - Mink RootEnv handle = 0, IClientEnv_OP_registerAsClient = 1 (counts=0x1001),
 *     IClientEnv_OP_open = 0 (counts=0x1001), CQSEEComCompatAppLoader UID = 0x7A,
 *     lookupTA = 2 (counts=0x1011), loadFromBuffer = 1 (counts=0x1002),
 *     loadFromRegion = 0 (counts=0x1101), IQSEEComCompat_OP_sendRequest = 0 (counts=0x424)
 *   - DevAuth QSEECom command frame: 0x1040B req + 0x1040B rsp;
 *     cmd_id 0x2003 (key_version), 0x2008 (challenge_get), 0x2020 (offline token_get),
 *     0x2010 (online token_get)
 */

#include "../../common/tier0_hdr/uke_qtee_if.h"

#ifdef __cplusplus
extern "C" {
#endif

/* SMCCC / QCOM SCM function IDs (SM7675 / cliffs) */
#define UKE_QTEE_SMC64_DEREGISTER_LISTENER 0x72000202ULL
#define UKE_QTEE_SMC32_DEREGISTER_LISTENER 0x32000202ULL
#define UKE_QTEE_SMC_PARAM_DEREG_LISTENER  0x00000001ULL /* 1 arg: VAL(listener_id) */
#define UKE_QTEE_SMC64_INVOKE_LEGACY       0x72000600ULL
#define UKE_QTEE_SMC64_INVOKE_CB_RSP      0x72000601ULL
#define UKE_QTEE_SMC64_INVOKE             0x72000602ULL
#define UKE_QTEE_SMC32_INVOKE_LEGACY      0x32000600ULL
#define UKE_QTEE_SMC32_INVOKE             0x32000602ULL
#define UKE_QTEE_SMC_PARAM_INVOKE         0x00000224ULL /* 4 args: RW, VAL, RW, VAL */
#define UKE_QTEE_SMC_PARAM_CB_RSP         0x00000022ULL /* 2 args: RW, VAL */

#define UKE_QTEE_SMC64_SHMBRIDGE_ENABLE   0x42000C1CULL
#define UKE_QTEE_SMC64_SHMBRIDGE_DELETE   0x42000C1DULL
#define UKE_QTEE_SMC64_SHMBRIDGE_CREATE   0x42000C1EULL
#define UKE_QTEE_SMC_PARAM_SHM_ENABLE     0x00000000ULL
#define UKE_QTEE_SMC_PARAM_SHM_DELETE     0x00000001ULL
#define UKE_QTEE_SMC_PARAM_SHM_CREATE     0x00000004ULL

/* Mink ObjectCounts packing */
#define UKE_MINK_COUNTS(nBI, nBO, nOI, nOO) \
    (((uke_u32)(nBI) & 0xFU) | \
     (((uke_u32)(nBO) & 0xFU) << 4U) | \
     (((uke_u32)(nOI) & 0xFU) << 8U) | \
     (((uke_u32)(nOO) & 0xFU) << 12U))

#define UKE_MINK_NUM_BI(k)   ((k) & 0xFU)
#define UKE_MINK_NUM_BO(k)   (((k) >> 4U) & 0xFU)
#define UKE_MINK_NUM_OI(k)   (((k) >> 8U) & 0xFU)
#define UKE_MINK_NUM_OO(k)   (((k) >> 12U) & 0xFU)
#define UKE_MINK_NUM_ARGS(k) (UKE_MINK_NUM_BI(k) + UKE_MINK_NUM_BO(k) + UKE_MINK_NUM_OI(k) + UKE_MINK_NUM_OO(k))

#define UKE_MINK_ROOT_ENV_HANDLE          1U /* smcinvoke_open:0x9668 -> tzhandle=1 */
#define UKE_MINK_OP_RELEASE               0xFFFFU
#define UKE_MINK_CLIENT_ENV_OP_OPEN       0U
#define UKE_MINK_CLIENT_ENV_OP_REG_CLIENT 1U
#define UKE_MINK_UID_APP_LOADER           3U    /* CAppLoader_UID: IAppLoader */
#define UKE_MINK_APP_LOADER_OP_LOAD_BUF   0U    /* loadFromBuffer(BI[0]=elf) -> OO[0]=IAppController */
#define UKE_MINK_UID_REG_LISTENER_CBO     0x57U /* 87: CRegisterListenerCBO */
#define UKE_MINK_REG_LISTENER_OP_REG      0U    /* register(BI[0]=id, OI[0]=cbo, OI[1]=memObj) counts=0x201 */
#define UKE_MINK_UID_QSEECOM_COMPAT_LDR   0x7AU /* 122: CQSEEComCompatAppLoader */

/* QSEECom listener service IDs (from SM7675 qseecomd) */
#define UKE_QTEE_LISTENER_FS              0x000AU
#define UKE_QTEE_LISTENER_RPMB            0x2000U

/* RPMB listener (0x2000) shared-buffer command IDs (SM7675 librpmb.so::smci_dispatch) */
#define UKE_RPMB_LISTENER_CMD_INIT        0x101U
#define UKE_RPMB_LISTENER_CMD_READ        0x102U
#define UKE_RPMB_LISTENER_CMD_WRITE       0x103U /* Blocked (read-only) */
#define UKE_RPMB_LISTENER_CMD_PART_CFG    0x104U
#define UKE_RPMB_LISTENER_RSP_OFFSET      0x14U

/* FILE_SERVICE listener (0x000A) shared-buffer command IDs (SM7675 libdrmfs.so::smci_dispatch) */
#define UKE_FS_LISTENER_CMD_OPEN          0x202U
#define UKE_FS_LISTENER_CMD_READ          0x207U
#define UKE_FS_LISTENER_CMD_WRITE         0x208U
#define UKE_FS_LISTENER_CMD_CLOSE         0x209U
#define UKE_FS_LISTENER_CMD_LSEEK         0x20AU
#define UKE_FS_LISTENER_CMD_FSTAT         0x20EU
#define UKE_FS_LISTENER_CMD_LSTAT         0x20FU
#define UKE_FS_LISTENER_CMD_FSYNC         0x216U
#define UKE_FS_LISTENER_CMD_MKDIR         0x218U
#define UKE_FS_LISTENER_CMD_ERRNO         0x21DU
#define UKE_FS_LISTENER_MAX_IO            20000U
#define UKE_FS_LISTENER_READ_RET_OFF      0x4E24U
#define UKE_FS_LISTENER_WRITE_LEN_OFF     0x4E28U
#define UKE_FS_LISTENER_BUF_MIN           0x4E48U

#define UKE_MEMFS_MAX_FILES               4U
#define UKE_MEMFS_MAX_FDS                 8U
#define UKE_MEMFS_MAX_PATH                256U
#define UKE_MEMFS_MAX_FILE_BYTES          4096U

typedef struct _UKE_QTEE_MEMFS_FILE {
    uke_u8  InUse;
    uke_u8  Reserved[3];
    uke_u32 Size;
    char    Path[UKE_MEMFS_MAX_PATH];
    uke_u8  Data[UKE_MEMFS_MAX_FILE_BYTES];
} UKE_QTEE_MEMFS_FILE;

typedef struct _UKE_QTEE_MEMFS_FD {
    uke_u8  InUse;
    uke_u8  FileIdx;
    uke_u8  Reserved[2];
    uke_u32 Pos;
} UKE_QTEE_MEMFS_FD;

typedef struct _UKE_QTEE_MEMFS {
    uke_i32 LastErrno;
    UKE_QTEE_MEMFS_FILE Files[UKE_MEMFS_MAX_FILES];
    UKE_QTEE_MEMFS_FD   Fds[UKE_MEMFS_MAX_FDS];
} UKE_QTEE_MEMFS;

/* Open file descriptions belong to the old TA. Preserve the in-memory files. */
void UkeQteeMemFsCloseSession(UKE_QTEE_MEMFS *fs);
#define UKE_MINK_QSEECOM_LDR_OP_LOAD_REG  0U
#define UKE_MINK_QSEECOM_LDR_OP_LOAD_BUF  1U
#define UKE_MINK_QSEECOM_LDR_OP_LOOKUP_TA 2U
#define UKE_MINK_QSEECOM_OP_SEND_REQ      0U
#define UKE_MINK_QSEECOM_OP_DISCONNECT    1U
#define UKE_MINK_QSEECOM_OP_UNLOAD        2U

#define UKE_MINK_MSG_TYPE_RESPONSE        0U
#define UKE_MINK_MSG_TYPE_CALLBACK_REQ    1U

#define UKE_MINK_MAX_ARGS                 16U

typedef struct _UKE_MINK_BUF_ARG {
    void   *Ptr;
    uke_u32 Size;
    uke_u32 Reserved;
} UKE_MINK_BUF_ARG;

typedef struct _UKE_MINK_ARG {
    uke_u32 IsObj;
    uke_i32 Handle;
    void   *Ptr;
    uke_u32 Size;
    uke_u32 Reserved;
} UKE_MINK_ARG;

/* DevAuth TA QSEECom binary protocol constants */
#define UKE_DEVAUTH_TA_NAME               "devauth"
#define UKE_DEVAUTH_MSG_VERSION           1U
#define UKE_DEVAUTH_BUF_BYTES             0x1040U /* 4160 bytes */
#define UKE_DEVAUTH_DATA_MAX              0x1000U /* 4096 bytes */

#define UKE_DEVAUTH_CMD_KEY_VERSION       0x2003U
#define UKE_DEVAUTH_CMD_CHALLENGE_GET     0x2008U
#define UKE_DEVAUTH_CMD_TOKEN_GET_ONLINE  0x2010U
#define UKE_DEVAUTH_CMD_TOKEN_GET_OFFLINE 0x2020U

/*
 * Marshal a Mink SMCInvoke request into `outWireBuf` (8-byte aligned layout).
 * Returns total marshaled byte size on success, or 0 on invalid arguments/overflow.
 */
uke_u32 UkeMinkMarshalRequest(
    uke_u32 handle,
    uke_u32 op,
    uke_u32 counts,
    const UKE_MINK_ARG *args,
    uke_u8 *outWireBuf,
    uke_u32 outWireCap
);

/*
 * Unmarshal a Mink SMCInvoke in-place response from `inWireBuf` (the request
 * buffer overwritten in-place by TZ after SMC returns R0=0, R1=0, R2=0) into
 * caller's BO/OO slots. Matches smcinvoke_dlkm.ko::marshal_out_invoke_req.
 * BO Size is capacity on entry, actual length only on success. A NULL BO Ptr
 * discards the data but still enforces capacity. Failure leaves all caller
 * slots and destination bytes untouched.
 */
int UkeMinkUnmarshalResponse(
    const uke_u8 *inWireBuf,
    uke_u32 inWireLen,
    uke_u32 expectedCounts,
    UKE_MINK_ARG *ioArgs
);

/* After validating/saving both lengths, snapshot the METHOD_BUFFERED request
 * before clearing the possibly identical output address. reqCopy holds reqLen bytes. */
void UkeQteePrepareBufferedCommand(
    const UKE_QTEE_TA_CMD_REQ *req, UKE_QTEE_TA_CMD_RSP *rsp,
    char name[UKE_QTEE_TA_NAME_MAX], uke_u8 *reqCopy, uke_u32 reqLen
);

/*
 * Build minimal CBOR credentials map {1: uid(0), 6: timestampMs} for
 * IClientEnv_OP_registerAsClient. Returns bytes written (<= outCap), or 0 on error.
 */
uke_u32 UkeMinkBuildClientCredsCbor(
    uke_u64 timestampMs,
    uke_u8 *outBuf,
    uke_u32 outCap
);

/*
 * Build a 0x1040-byte DevAuth TA QSEECom request frame.
 * Returns UKE_DEVAUTH_BUF_BYTES on success, or 0 on error.
 */
uke_u32 UkeDevAuthBuildCmd(
    uke_u32 cmdId,
    const uke_u8 *payload,
    uke_u32 payloadLen,
    uke_u8 *outReqBuf,
    uke_u32 outReqCap
);

/*
 * Parse a 0x1040-byte DevAuth TA QSEECom response frame.
 * Returns 1 if structurally valid (check *outTaStatus == 0 for TA success), 0 otherwise.
 * Never partially copies data; *outDataLen is zero on failure.
 */
int UkeDevAuthParseRsp(
    const uke_u8 *rspBuf,
    uke_u32 rspLen,
    uke_i32 *outTaStatus,
    uke_u8 *outData,
    uke_u32 outDataCap,
    uke_u32 *outDataLen
);

/*
 * Pack DevAuth token_get (0x2020 offline / 0x2010 online) payload:
 *   uid_hex[32] (lowercase ASCII) || keyMeta_hex[8] (lowercase ASCII) || challenge[16] (raw) = 56 bytes.
 * Returns 56 on success, 0 on error.
 */
uke_u32 UkeDevAuthPackTokenGetPayload(
    const uke_u8 uid[16],
    const uke_u8 keyMeta[4],
    const uke_u8 challenge[16],
    uke_u8 *outBuf,
    uke_u32 outCap
);

/*
 * Compute IEEE 802.3 CRC32 (matches Devauth_Make_Crc32 in stock libmidevauth.so).
 */
uke_u32 UkeDevAuthCrc32(const uke_u8 *data, uke_u32 len);

/*
 * Format RPMB_INIT (0x101) response into shared buffer (matches SM7675 librpmb.so).
 */
int UkeQteeRpmbFormatInitRsp(
    uke_u8 *sharedBuf,
    uke_u32 sharedCap,
    uke_u32 reqVersion,
    uke_i32 status,
    uke_u32 numSectors,
    uke_u32 relWrCount,
    uke_u32 devType
);

/*
 * Format RPMB_READ (0x102) or rejected RPMB_WRITE (0x103) response header in-place.
 */
int UkeQteeRpmbFormatRwRsp(
    uke_u8 *sharedBuf,
    uke_u32 sharedCap,
    uke_i32 status,
    uke_u32 rspBytes
);

/*
 * Format RPMB_PARTITION_CFG (0x104) empty/unsupported response in-place.
 */
int UkeQteeRpmbFormatPartCfgRsp(uke_u8 *sharedBuf, uke_u32 sharedCap);

/*
 * Handle a FILE_SERVICE (0x000A) shared-buffer request in-place against RAM VFS.
 * Returns 0 on dispatched request, or -1 if buffer is invalid.
 */
uke_i32 UkeQteeMemFsDispatch(
    UKE_QTEE_MEMFS *fs,
    uke_u8 *sharedBuf,
    uke_u32 sharedCap,
    uke_u32 *outCmdId
);

#ifdef __cplusplus
}
#endif
