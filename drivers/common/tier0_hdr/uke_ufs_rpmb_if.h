// SPDX-License-Identifier: MIT
#pragma once

/*
 * uke_ufs_rpmb_if.h - Clean-room read-only UFS RPMB WLUN (0xC4) StorPort
 * miniport IOCTL contract shared between uke_ufs.sys and uke_qtee.sys.
 *
 * Strictly READ-ONLY by design: only JEDEC RPMB request opcodes 0x0002
 * (Get Write Counter), 0x0004 (Authenticated Data Read), and 0x0005
 * (Result Register Read) are accepted. Authentication Key Programming (0x0001)
 * and Authenticated Data Write (0x0003) are unconditionally rejected.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_UFS_RPMB_SIGNATURE       "UKERPMB0"
#define UKE_UFS_RPMB_SIGNATURE_LEN   8u

#define UKE_UFS_RPMB_CTL_GET_INFO    0x55525001u
#define UKE_UFS_RPMB_CTL_READ_FRAMES 0x55525002u

#define UKE_UFS_RPMB_WLUN            0xC4u
#define UKE_UFS_RPMB_FRAME_BYTES     512u
#define UKE_UFS_RPMB_MAX_RSP_FRAMES  32u
#define UKE_UFS_RPMB_DEV_TYPE_UFS    9u

/* JEDEC JESD220 / eMMC RPMB message types (big-endian at frame bytes 510..511) */
#define UKE_UFS_RPMB_MSG_WRITE_KEY   0x0001u /* BLOCKED */
#define UKE_UFS_RPMB_MSG_GET_COUNTER 0x0002u /* ALLOWED */
#define UKE_UFS_RPMB_MSG_AUTH_WRITE  0x0003u /* BLOCKED */
#define UKE_UFS_RPMB_MSG_AUTH_READ   0x0004u /* ALLOWED */
#define UKE_UFS_RPMB_MSG_READ_RESULT 0x0005u /* ALLOWED */

/* SRB_IO_CONTROL.ReturnCode values */
#define UKE_UFS_RPMB_OK                0u
#define UKE_UFS_RPMB_ERR_INVALID       1u
#define UKE_UFS_RPMB_ERR_WRITE_BLOCKED 2u
#define UKE_UFS_RPMB_ERR_NOT_READY     3u
#define UKE_UFS_RPMB_ERR_BUSY          4u
#define UKE_UFS_RPMB_ERR_IO            5u

typedef struct _UKE_UFS_RPMB_INFO_DATA {
    uint32_t RpmbNumSectors;  /* Number of 512-byte sectors in RPMB Region 0 */
    uint32_t RelWrCount;      /* Effective max frames per read (<= UKE_UFS_RPMB_MAX_RSP_FRAMES) */
    uint32_t DevType;         /* 9 = UFS */
    uint32_t SpecVersionHi;   /* Device Descriptor[0x10] (e.g. 0x03 or 0x04) */
    uint32_t RawRwSize;       /* Uncapped bRPMB_ReadWriteSize from Geometry Descriptor[0x17] */
    uint32_t RawUnitByte13;   /* Unit Descriptor(0xC4)[0x13] (bRPMBRegion0Size) */
} UKE_UFS_RPMB_INFO_DATA;

typedef struct _UKE_UFS_RPMB_READ_HDR {
    uint32_t RspFrameCount;   /* Input: 1..UKE_UFS_RPMB_MAX_RSP_FRAMES */
    uint32_t OutRspBytes;     /* Output: bytes written immediately following this header */
    uint32_t OutScsiStatus;   /* Output: last SCSI status byte */
    uint32_t OutStage;        /* Output: 0=ok, 1=sec_out fail, 2=sec_in fail */
    uint8_t  ReqFrame[UKE_UFS_RPMB_FRAME_BYTES]; /* Input: 512B read-only RPMB request frame */
} UKE_UFS_RPMB_READ_HDR;

#ifdef __cplusplus
}
#endif
