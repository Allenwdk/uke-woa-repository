// SPDX-License-Identifier: MIT
#include "uke_ufs_codec.h"

static void uke_zero(void* dst, size_t len) {
    uint8_t* p = (uint8_t*)dst;
    size_t i;
    for (i = 0u; i < len; ++i) {
        p[i] = 0u;
    }
}

static void uke_copy(void* dst, const void* src, size_t len) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    size_t i;
    for (i = 0u; i < len; ++i) {
        d[i] = s[i];
    }
}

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
    if (q != NULL) {
        q->Opcode = opcode;
        q->Idn = idn;
    }
}

void UkeUfsEncodeQueryDesc(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t idn,
    uint8_t index,
    uint16_t length
) {
    UKE_UFSHCI_QUERY_UPIU* q;
    uke_zero(slot->ReqBytes, sizeof(slot->ReqBytes));
    uke_zero(slot->RespBytes, sizeof(slot->RespBytes));
    q = (UKE_UFSHCI_QUERY_UPIU*)slot->ReqBytes;
    q->Hdr.TransType = UFS_UPIU_TX_QUERY_REQ;
    q->Hdr.TaskTag = taskTag;
    q->Hdr.QueryFuncOrRsvd = UFS_QUERY_FUNC_STD_READ;
    q->Opcode = UFS_QUERY_OP_READ_DESC;
    q->Idn = idn;
    q->Index = index;
    q->Selector = 0u;
    q->LengthBe = UkeSwap16(length);
}

void UkeUfsEncodeQueryWriteAttr(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t idn,
    uint32_t value
) {
    UKE_UFSHCI_QUERY_UPIU* q;
    uke_zero(slot->ReqBytes, sizeof(slot->ReqBytes));
    uke_zero(slot->RespBytes, sizeof(slot->RespBytes));
    q = (UKE_UFSHCI_QUERY_UPIU*)slot->ReqBytes;
    q->Hdr.TransType = UFS_UPIU_TX_QUERY_REQ;
    q->Hdr.TaskTag = taskTag;
    q->Hdr.QueryFuncOrRsvd = UFS_QUERY_FUNC_STD_WRITE;
    q->Opcode = UFS_QUERY_OP_WRITE_ATTR;
    q->Idn = idn;
    q->Index = 0u;
    q->Selector = 0u;
    q->ValueBe = UkeSwap32(value);
}

uint64_t UkeUfsParseUnitLogicalBlockCount(const uint8_t* unitDesc, uint32_t unitDescLen) {
    uint64_t val = 0ull;
    uint32_t i;
    /* JEDEC JESD220 Unit Descriptor: qLogicalBlockCount is big-endian 8B at offset 0x0B..0x12. */
    if (unitDesc == NULL || unitDescLen < 0x13u) {
        return 0ull;
    }
    for (i = 0u; i < 8u; ++i) {
        val = (val << 8) | (uint64_t)unitDesc[0x0Bu + i];
    }
    return val;
}

int UkeUfsIsGptMetadataRangeAllowed(
    uint8_t lun,
    uint64_t startLba,
    uint32_t blockCount,
    uint64_t lunTotalBlocks
) {
    uint64_t endExclusive;
    if (lun != 0u && lun != 1u && lun != 2u && lun != 4u) {
        return 0;
    }
    if (blockCount == 0u || blockCount > 4u) {
        return 0;
    }
    if (lunTotalBlocks < 32ull || startLba > lunTotalBlocks || (uint64_t)blockCount > (lunTotalBlocks - startLba)) {
        return 0;
    }
    if (startLba > 0xFFFFFFFFull) {
        return 0;
    }
    endExclusive = startLba + (uint64_t)blockCount;
    /* Primary GPT metadata ONLY: LBAs 1..5 (never MBR LBA 0, never partition payload LBAs >= 6). */
    if (startLba >= 1ull && endExclusive <= 6ull) {
        return 1;
    }
    /* Backup GPT metadata ONLY: last 16 LBAs of the LUN. */
    if (startLba >= (lunTotalBlocks - 16ull) && endExclusive <= lunTotalBlocks) {
        return 1;
    }
    return 0;
}

int UkeUfsRpmbIsReadOnlyFrame(const uint8_t* frame512) {
    uint16_t msgType;
    if (frame512 == NULL) {
        return 0;
    }
    msgType = (uint16_t)(((uint16_t)frame512[510] << 8) | (uint16_t)frame512[511]);
    return (msgType == 0x0002u || msgType == 0x0004u || msgType == 0x0005u) ? 1 : 0;
}

void UkeUfsRpmbBuildSecOutCdb(uint8_t cdb12[12], uint32_t xferBytes) {
    uke_zero(cdb12, 12u);
    cdb12[0] = 0xB5u; /* SECURITY PROTOCOL OUT */
    cdb12[1] = 0xECu; /* JEDEC UFS Security Protocol */
    cdb12[2] = 0x00u;
    cdb12[3] = 0x01u; /* RPMB Security Protocol Specific = 0x0001 */
    cdb12[6] = (uint8_t)((xferBytes >> 24) & 0xFFu);
    cdb12[7] = (uint8_t)((xferBytes >> 16) & 0xFFu);
    cdb12[8] = (uint8_t)((xferBytes >> 8) & 0xFFu);
    cdb12[9] = (uint8_t)(xferBytes & 0xFFu);
}

void UkeUfsRpmbBuildSecInCdb(uint8_t cdb12[12], uint32_t xferBytes) {
    uke_zero(cdb12, 12u);
    cdb12[0] = 0xA2u; /* SECURITY PROTOCOL IN */
    cdb12[1] = 0xECu; /* JEDEC UFS Security Protocol */
    cdb12[2] = 0x00u;
    cdb12[3] = 0x01u; /* RPMB Security Protocol Specific = 0x0001 */
    cdb12[6] = (uint8_t)((xferBytes >> 24) & 0xFFu);
    cdb12[7] = (uint8_t)((xferBytes >> 16) & 0xFFu);
    cdb12[8] = (uint8_t)((xferBytes >> 8) & 0xFFu);
    cdb12[9] = (uint8_t)(xferBytes & 0xFFu);
}

uint32_t UkeUfsRpmbCalcNumSectors(uint8_t specVerHi, const uint8_t* unitDesc, uint32_t unitDescLen) {
    if (unitDesc == NULL) {
        return 0u;
    }
    /* UFS 3.0+ RPMB Unit Descriptor byte 0x13 = bRPMBRegion0Size in 128 KiB units (256 * 512B sectors). */
    if (specVerHi > 2u && unitDescLen > 0x13u && unitDesc[0x13] != 0u) {
        return ((uint32_t)unitDesc[0x13]) << 8u;
    }
    if (unitDescLen >= 0x13u) {
        uint32_t lo32 = ((uint32_t)unitDesc[0x0F] << 24) |
                        ((uint32_t)unitDesc[0x10] << 16) |
                        ((uint32_t)unitDesc[0x11] << 8)  |
                        (uint32_t)unitDesc[0x12];
        return lo32 >> 1u;
    }
    return 0u;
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

void UkeUfsEncodeTmRequest(
    UKE_UFSHCI_UTMRD* utmrd,
    uint8_t taskTag,
    uint8_t lun,
    uint8_t tmFunc,
    uint8_t targetTaskTag
) {
    uint32_t p1Be;
    uint32_t p2Be;
    uke_zero(utmrd, sizeof(*utmrd));
    utmrd->Dw0 = (1u << 24); /* Interrupt on completion */
    utmrd->Dw2 = UFS_TRD_OCS_INIT;
    utmrd->TmReq[0] = UFS_UPIU_TX_TASK_REQ;
    utmrd->TmReq[2] = lun;
    utmrd->TmReq[3] = taskTag;
    utmrd->TmReq[5] = tmFunc;
    p1Be = UkeSwap32((uint32_t)lun);
    p2Be = UkeSwap32((uint32_t)targetTaskTag);
    uke_copy(utmrd->TmReq + 12u, &p1Be, 4u);
    uke_copy(utmrd->TmReq + 16u, &p2Be, 4u);
}

void UkeUfsDecodeTmResponse(
    const UKE_UFSHCI_UTMRD* utmrd,
    uint8_t* outOcs,
    uint8_t* outSvcResp
) {
    uint8_t ocs = (uint8_t)(utmrd->Dw2 & 0xFFu);
    uint8_t svc = 0xFFu;
    if ((utmrd->TmResp[0] & 0x3Fu) == UFS_UPIU_TX_TASK_RESP && utmrd->TmResp[6] == 0u) {
        /* JESD223 Table 10.22: Output Parameter 1 (bytes 12..15, big-endian) low byte = TM Service Response */
        svc = utmrd->TmResp[15];
    }
    if (outOcs != NULL) {
        *outOcs = ocs;
    }
    if (outSvcResp != NULL) {
        *outSvcResp = svc;
    }
}

uint16_t UkeUfsAppendPrdtSegment(
    UKE_UFSHCI_PRDT_ENTRY* prdt,
    uint16_t maxEntries,
    uint16_t currentCount,
    uint64_t physAddr,
    uint32_t length
) {
    uint16_t count = currentCount;
    uint64_t addr = physAddr;
    uint32_t rem = length;
    if ((addr & 0x3ull) != 0ull || rem == 0u) {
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
    }
    return count;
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
        uint16_t nextCount = UkeUfsAppendPrdtSegment(
            prdt, maxEntries, count, fragments[i].PhysAddr, fragments[i].Length
        );
        if (nextCount == 0u) {
            return 0u;
        }
        count = nextCount;
        total += fragments[i].Length;
    }

    if (outTotalBytes != NULL) {
        *outTotalBytes = total;
    }
    return count;
}

static char uke_tolower_ascii(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static int uke_match_token_prefix(const char* p, const char* token) {
    size_t i = 0u;
    while (token[i] != '\0') {
        if (p[i] == '\0' || uke_tolower_ascii(p[i]) != token[i]) {
            return 0;
        }
        ++i;
    }
    return 1;
}

static int uke_is_delim(char c) {
    return (c == '\0' || c == ' ' || c == '\t' || c == ';' || c == ',' || c == '\r' || c == '\n');
}

uint8_t UkeUfsParseDumpArgumentString(const char* argString) {
    const char* p = argString;
    if (p == NULL) {
        return 0u;
    }
    while (*p != '\0') {
        while (*p != '\0' && uke_is_delim(*p)) {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        if (uke_match_token_prefix(p, "dump=")) {
            char v = p[5];
            if (v == '1') {
                return 1u; /* DUMP_MODE_CRASH */
            }
            if (v == '2') {
                return 2u; /* DUMP_MODE_HIBER */
            }
            if (v == '3') {
                return 3u; /* DUMP_MODE_MARK_MEMORY */
            }
            if (v == '4') {
                return 4u; /* DUMP_MODE_RESUME */
            }
            if (v >= '1' && v <= '9') {
                return 1u;
            }
        } else if (uke_match_token_prefix(p, "hiber=")) {
            if (p[6] >= '1' && p[6] <= '9') {
                return 2u; /* DUMP_MODE_HIBER */
            }
        } else if (uke_match_token_prefix(p, "markdump=")) {
            if (p[9] >= '1' && p[9] <= '9') {
                return 3u; /* DUMP_MODE_MARK_MEMORY */
            }
        }
        while (*p != '\0' && !uke_is_delim(*p)) {
            ++p;
        }
    }
    return 0u;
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
    case 0x04u: /* FORMAT UNIT */
    case 0x0Au: /* WRITE(6) */
    case 0x15u: /* MODE SELECT(6) */
    case 0x2Au: /* WRITE(10) */
    case 0x2Eu: /* WRITE AND VERIFY(10) */
    case 0x35u: /* SYNCHRONIZE CACHE(10) */
    case 0x3Bu: /* WRITE BUFFER */
    case 0x3Fu: /* WRITE LONG(10) */
    case 0x41u: /* WRITE SAME(10) */
    case 0x42u: /* UNMAP */
    case 0x48u: /* SANITIZE */
    case 0x55u: /* MODE SELECT(10) */
    case 0x83u: /* EXTENDED COPY */
    case 0x89u: /* COMPARE AND WRITE */
    case 0x8Au: /* WRITE(16) */
    case 0x8Bu: /* ORWRITE(16) */
    case 0x8Eu: /* WRITE AND VERIFY(16) */
    case 0x91u: /* SYNCHRONIZE CACHE(16) */
    case 0x93u: /* WRITE SAME(16) */
    case 0x9Au: /* WRITE STREAM(16) */
    case 0x9Fu: /* WRITE LONG(16) */
    case 0xAAu: /* WRITE(12) */
    case 0xB5u: /* SECURITY PROTOCOL OUT */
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

int UkeUfsIsUnmapPayloadAllowed(
    uint8_t readOnlyMode,
    uint8_t lun,
    const uint8_t* cdb,
    uint8_t cdbLength,
    const uint8_t* payload,
    uint32_t payloadLen,
    uint8_t allowLun,
    uint64_t allowStartLba,
    uint64_t allowEndLba
) {
    uint32_t dataLen;
    uint32_t blkDescLen;
    uint32_t descCount;
    uint32_t i;

    if (cdb == NULL || cdbLength < 10u || cdb[0] != 0x42u) {
        return 0;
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
    if (payload == NULL || payloadLen < 8u) {
        return 0;
    }
    dataLen = ((uint32_t)payload[0] << 8) | (uint32_t)payload[1];
    blkDescLen = ((uint32_t)payload[2] << 8) | (uint32_t)payload[3];
    if ((2u + dataLen) > payloadLen || (blkDescLen & 0xFu) != 0u || (8u + blkDescLen) > payloadLen) {
        return 0;
    }
    descCount = blkDescLen / 16u;
    for (i = 0u; i < descCount; ++i) {
        const uint8_t* d = payload + 8u + (i * 16u);
        uint64_t lba = ((uint64_t)d[0] << 56) | ((uint64_t)d[1] << 48) |
                       ((uint64_t)d[2] << 40) | ((uint64_t)d[3] << 32) |
                       ((uint64_t)d[4] << 24) | ((uint64_t)d[5] << 16) |
                       ((uint64_t)d[6] << 8)  | (uint64_t)d[7];
        uint32_t blocks = ((uint32_t)d[8] << 24) | ((uint32_t)d[9] << 16) |
                          ((uint32_t)d[10] << 8) | (uint32_t)d[11];
        if (blocks == 0u) {
            continue;
        }
        if (lba < allowStartLba || lba > allowEndLba || ((uint64_t)(blocks - 1u) > (allowEndLba - lba))) {
            return 0;
        }
    }
    return 1;
}
