// SPDX-License-Identifier: MIT
#include "uke_ufs_codec.h"

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
#define uke_zero(dst, len) RtlZeroMemory((dst), (len))
#define uke_copy(dst, src, len) RtlCopyMemory((dst), (src), (len))
#else
#include <string.h>
#define uke_zero(dst, len) memset((dst), 0, (len))
#define uke_copy(dst, src, len) memcpy((dst), (src), (len))
#endif

void UkeUfsEncodeUtrd(
    UKE_UFSHCI_UTRD* utrd,
    uint64_t ucdPhysAddr,
    uint32_t dataDirection,
    uint16_t respOffsetBytes,
    uint16_t respLenBytes,
    uint16_t prdtOffsetBytes,
    uint16_t prdtEntries
) {
    uke_zero(utrd, sizeof(*utrd));
    utrd->Dw0 = ((UFS_TRD_CMD_TYPE_STORAGE & 0xFu) << 28) |
                ((dataDirection & 0x3u) << 25) |
                (1u << 24); /* Interrupt on completion */
    utrd->Dw2 = UFS_TRD_OCS_INIT;
    utrd->UcdBa = (uint32_t)(ucdPhysAddr & 0xFFFFFF80ull);
    utrd->UcdBaU = (uint32_t)(ucdPhysAddr >> 32);
    utrd->RuO = (uint16_t)(respOffsetBytes / 4u);
    utrd->RuL = (uint16_t)(respLenBytes / 4u);
    utrd->PrdtO = (uint16_t)(prdtOffsetBytes / 4u);
    utrd->PrdtL = prdtEntries;
}

void UkeUfsEncodeNopOut(UKE_UFS_UCD_SLOT* slot, uint8_t taskTag) {
    UKE_UFSHCI_NOP_UPIU* nop;
    uke_zero(slot->ReqBytes, sizeof(slot->ReqBytes));
    uke_zero(slot->RespBytes, sizeof(slot->RespBytes));
    nop = (UKE_UFSHCI_NOP_UPIU*)slot->ReqBytes;
    nop->Hdr.TransType = UFS_UPIU_TX_NOP_OUT;
    nop->Hdr.TaskTag = taskTag;
}

void UkeUfsEncodeQueryFlag(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t isWrite,
    uint8_t opcode,
    uint8_t idn
) {
    UKE_UFSHCI_QUERY_UPIU* q;
    uke_zero(slot->ReqBytes, sizeof(slot->ReqBytes));
    uke_zero(slot->RespBytes, sizeof(slot->RespBytes));
    q = (UKE_UFSHCI_QUERY_UPIU*)slot->ReqBytes;
    q->Hdr.TransType = UFS_UPIU_TX_QUERY_REQ;
    q->Hdr.TaskTag = taskTag;
    q->Hdr.QueryFuncOrRsvd = isWrite ? UFS_QUERY_FUNC_STD_WRITE : UFS_QUERY_FUNC_STD_READ;
    q->Opcode = opcode;
    q->Idn = idn;
}

void UkeUfsEncodeCommand(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t lun,
    uint32_t dataDirection,
    uint32_t dataTransferLength,
    const uint8_t* cdb,
    uint8_t cdbLength
) {
    UKE_UFSHCI_COMMAND_UPIU* cmd;
    uint8_t copyLen;
    uke_zero(slot->ReqBytes, sizeof(slot->ReqBytes));
    uke_zero(slot->RespBytes, sizeof(slot->RespBytes));
    cmd = (UKE_UFSHCI_COMMAND_UPIU*)slot->ReqBytes;
    cmd->Hdr.TransType = UFS_UPIU_TX_COMMAND;
    if (dataDirection == UFS_TRD_DD_READ) {
        cmd->Hdr.Flags = UFS_UPIU_CMD_FLAG_READ;
    } else if (dataDirection == UFS_TRD_DD_WRITE) {
        cmd->Hdr.Flags = UFS_UPIU_CMD_FLAG_WRITE;
    }
    cmd->Hdr.Lun = lun;
    cmd->Hdr.TaskTag = taskTag;
    cmd->Hdr.CmdSetAndIid = 0x00u; /* SCSI command set */
    cmd->ExpDataTranLenBe = UkeSwap32(dataTransferLength);
    copyLen = (cdbLength > 16u) ? 16u : cdbLength;
    if (cdb != NULL && copyLen > 0u) {
        uke_copy(cmd->Cdb, cdb, copyLen);
    }
}

uint16_t UkeUfsEncodePrdtFromFragments(
    UKE_UFSHCI_PRDT_ENTRY* prdt,
    uint16_t maxEntries,
    const UKE_UFS_SG_FRAGMENT* fragments,
    uint32_t fragmentCount,
    uint32_t* outTotalBytes
) {
    uint16_t count = 0u;
    uint32_t total = 0u;
    uint32_t i;

    for (i = 0u; i < fragmentCount; ++i) {
        uint64_t addr = fragments[i].PhysAddr;
        uint32_t rem = fragments[i].Length;
        if ((addr & 0x3ull) != 0ull) {
            return 0u; /* UFSHCI PRDT Base Address must be DWORD-aligned */
        }
        while (rem > 0u) {
            uint32_t seg = (rem > UFS_MAX_PRDT_SEG_BYTES) ? UFS_MAX_PRDT_SEG_BYTES : rem;
            uint32_t alignedSeg;
            if (count >= maxEntries) {
                return 0u;
            }
            /* UFSHCI DbCount bits[1:0] are 11b (4-byte granularity - 1). */
            alignedSeg = (seg + 3u) & ~3u;
            prdt[count].DbAddr = (uint32_t)(addr & 0xFFFFFFFCull);
            prdt[count].DbAddrU = (uint32_t)(addr >> 32);
            prdt[count].Reserved = 0u;
            prdt[count].DbCount = (alignedSeg - 1u) & 0x3FFFFu;
            ++count;
            addr += seg;
            rem -= seg;
            total += seg;
        }
    }

    if (outTotalBytes != NULL) {
        *outTotalBytes = total;
    }
    return count;
}

void UkeUfsDecodeResponse(
    const UKE_UFSHCI_UTRD* utrd,
    const UKE_UFS_UCD_SLOT* slot,
    UKE_UFS_DECODED_RESULT* outResult
) {
    const UKE_UFSHCI_RESPONSE_UPIU* resp = (const UKE_UFSHCI_RESPONSE_UPIU*)slot->RespBytes;
    uint16_t senseLen;
    uke_zero(outResult, sizeof(*outResult));
    outResult->Ocs = (uint8_t)(utrd->Dw2 & 0xFFu);
    outResult->UpiuTransType = (uint8_t)(resp->Hdr.TransType & 0x3Fu);
    outResult->UpiuResponse = resp->Hdr.Response;
    outResult->ScsiStatus = resp->Hdr.Status;
    outResult->ResidualCount = UkeSwap32(resp->ResidualTranCountBe);
    senseLen = UkeSwap16(resp->SenseDataLenBe);
    if (senseLen > sizeof(outResult->SenseData)) {
        senseLen = (uint16_t)sizeof(outResult->SenseData);
    }
    outResult->SenseLength = senseLen;
    if (senseLen > 0u) {
        uke_copy(outResult->SenseData, resp->SenseData, senseLen);
    }
}

int UkeUfsIsWriteCommand(uint8_t cdbOpcode) {
    switch (cdbOpcode) {
    case 0x0Au: /* WRITE(6) */
    case 0x2Au: /* WRITE(10) */
    case 0x2Eu: /* WRITE AND VERIFY(10) */
    case 0x35u: /* SYNCHRONIZE CACHE(10) */
    case 0x3Bu: /* WRITE BUFFER */
    case 0x41u: /* WRITE SAME(10) */
    case 0x42u: /* UNMAP */
    case 0x8Au: /* WRITE(16) */
    case 0x8Eu: /* WRITE AND VERIFY(16) */
    case 0x91u: /* SYNCHRONIZE CACHE(16) */
    case 0x93u: /* WRITE SAME(16) */
    case 0xAAu: /* WRITE(12) */
    case 0xB5u: /* SECURITY PROTOCOL OUT */
    case 0x04u: /* FORMAT UNIT */
        return 1;
    default:
        return 0;
    }
}

static int uke_parse_write_range(
    const uint8_t* cdb,
    uint8_t cdbLen,
    uint64_t* outLba,
    uint64_t* outBlocks
) {
    uint8_t op = cdb[0];
    if (op == 0x0Au) {
        uint32_t lba21;
        uint32_t blk8;
        if (cdbLen < 6u) {
            return 0;
        }
        lba21 = ((uint32_t)(cdb[1] & 0x1Fu) << 16) |
                ((uint32_t)cdb[2] << 8) |
                (uint32_t)cdb[3];
        blk8 = (cdb[4] == 0u) ? 256u : (uint32_t)cdb[4];
        *outLba = lba21;
        *outBlocks = blk8;
        return 1;
    }
    if (op == 0x2Au || op == 0x2Eu) {
        uint32_t lba32;
        uint32_t blk16;
        if (cdbLen < 10u) {
            return 0;
        }
        lba32 = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                ((uint32_t)cdb[4] << 8) | (uint32_t)cdb[5];
        blk16 = ((uint32_t)cdb[7] << 8) | (uint32_t)cdb[8];
        *outLba = lba32;
        *outBlocks = blk16;
        return 1;
    }
    if (op == 0xAAu) {
        uint32_t lba32;
        uint32_t blk32;
        if (cdbLen < 12u) {
            return 0;
        }
        lba32 = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                ((uint32_t)cdb[4] << 8) | (uint32_t)cdb[5];
        blk32 = ((uint32_t)cdb[6] << 24) | ((uint32_t)cdb[7] << 16) |
                ((uint32_t)cdb[8] << 8) | (uint32_t)cdb[9];
        *outLba = lba32;
        *outBlocks = blk32;
        return 1;
    }
    if (op == 0x8Au || op == 0x8Eu) {
        uint64_t lba64;
        uint32_t blk32;
        if (cdbLen < 16u) {
            return 0;
        }
        lba64 = ((uint64_t)cdb[2] << 56) | ((uint64_t)cdb[3] << 48) |
                ((uint64_t)cdb[4] << 40) | ((uint64_t)cdb[5] << 32) |
                ((uint64_t)cdb[6] << 24) | ((uint64_t)cdb[7] << 16) |
                ((uint64_t)cdb[8] << 8)  | (uint64_t)cdb[9];
        blk32 = ((uint32_t)cdb[10] << 24) | ((uint32_t)cdb[11] << 16) |
                ((uint32_t)cdb[12] << 8) | (uint32_t)cdb[13];
        *outLba = lba64;
        *outBlocks = blk32;
        return 1;
    }
    return 0;
}

int UkeUfsIsWriteAllowed(
    uint8_t readOnlyMode,
    uint8_t lun,
    const uint8_t* cdb,
    uint8_t cdbLength,
    uint8_t allowLun,
    uint64_t allowStartLba,
    uint64_t allowEndLba
) {
    uint64_t lba = 0u;
    uint64_t blocks = 0u;

    if (cdb == NULL || cdbLength == 0u) {
        return 0;
    }
    if (!UkeUfsIsWriteCommand(cdb[0])) {
        return 1;
    }
    if (readOnlyMode != 0u) {
        return 0;
    }
    if (allowEndLba <= allowStartLba) {
        return 1; /* Unwindowed full R/W mode */
    }
    if (lun != allowLun) {
        return 0;
    }
    if (!uke_parse_write_range(cdb, cdbLength, &lba, &blocks)) {
        return 0; /* Reject UNMAP / FORMAT UNIT / WRITE SAME / WRITE BUFFER inside window mode */
    }
    if (lba < allowStartLba || lba > allowEndLba) {
        return 0;
    }
    if (blocks == 0u) {
        return 1;
    }
    if ((blocks - 1u) > (allowEndLba - lba)) {
        return 0;
    }
    return 1;
}
