// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/uke_ufs_hw.h"
#include "../src/uke_ufs_codec.h"

int main(void) {
    UKE_UFS_UCD_SLOT slot;
    UKE_UFSHCI_UTRD utrd;
    UKE_UFS_DECODED_RESULT decoded;

    /* 1. Verify JESD223 structure sizes and slot geometry */
    assert(sizeof(UKE_UFSHCI_UTRD) == 32u);
    assert(sizeof(UKE_UFSHCI_PRDT_ENTRY) == 16u);
    assert(sizeof(UKE_UFSHCI_UTMRD) == 80u);
    assert(sizeof(UKE_UFSHCI_COMMAND_UPIU) == 32u);
    assert(sizeof(UKE_UFSHCI_RESPONSE_UPIU) == 52u);
    assert(sizeof(UKE_UFSHCI_QUERY_UPIU) == 32u);
    assert(sizeof(UKE_UFSHCI_NOP_UPIU) == 32u);
    assert(sizeof(UKE_UFS_UCD_SLOT) == 4096u);
    assert(offsetof(UKE_UFS_UCD_SLOT, RespBytes) == 0x80u);
    assert(offsetof(UKE_UFS_UCD_SLOT, Prdt) == 0x100u);

    /* 2. NOP OUT encoding */
    UkeUfsEncodeNopOut(&slot, 0x17u);
    assert(slot.ReqBytes[0] == UFS_UPIU_TX_NOP_OUT);
    assert(slot.ReqBytes[3] == 0x17u);

    /* 3. Query Write Flag (fDeviceInit = 0x01) */
    UkeUfsEncodeQueryFlag(&slot, 0x05u, 1u, UFS_QUERY_OP_SET_FLAG, UFS_QUERY_FLAG_DEVICE_INIT);
    assert(slot.ReqBytes[0] == UFS_UPIU_TX_QUERY_REQ);
    assert(slot.ReqBytes[3] == 0x05u);
    assert(slot.ReqBytes[5] == UFS_QUERY_FUNC_STD_WRITE);
    assert(slot.ReqBytes[12] == UFS_QUERY_OP_SET_FLAG);
    assert(slot.ReqBytes[13] == UFS_QUERY_FLAG_DEVICE_INIT);

    /* 4. SCSI READ(10) 256 KiB command + multi-fragment PRDT + UTRD encoding */
    {
        uint8_t cdb[10] = { 0x28u, 0x00u, 0x00u, 0x01u, 0x02u, 0x03u, 0x00u, 0x00u, 0x40u, 0x00u };
        UKE_UFS_SG_FRAGMENT frags[2] = {
            { 0x0000000180001000ull, 0x40000u },
            { 0x0000000280005000ull, 0x40000u }
        };
        uint32_t totalBytes = 0u;
        uint16_t prdtN;
        const UKE_UFSHCI_COMMAND_UPIU* cmd = (const UKE_UFSHCI_COMMAND_UPIU*)slot.ReqBytes;

        UkeUfsEncodeCommand(&slot, 0x03u, 0x00u, UFS_TRD_DD_READ, 0x80000u, cdb, sizeof(cdb));
        assert(cmd->Hdr.TransType == UFS_UPIU_TX_COMMAND);
        assert(cmd->Hdr.Flags == UFS_UPIU_CMD_FLAG_READ);
        assert(cmd->Hdr.Lun == 0x00u);
        assert(cmd->Hdr.TaskTag == 0x03u);
        assert(cmd->ExpDataTranLenBe == UkeSwap32(0x80000u));
        assert(memcmp(cmd->Cdb, cdb, 10u) == 0);
        assert(cmd->Cdb[10] == 0u);

        prdtN = UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, frags, 2u, &totalBytes);
        assert(prdtN == 2u);
        assert(totalBytes == 0x80000u);
        assert(slot.Prdt[0].DbAddr == 0x80001000u);
        assert(slot.Prdt[0].DbAddrU == 0x00000001u);
        assert(slot.Prdt[0].DbCount == 0x3FFFFu);
        assert(slot.Prdt[1].DbAddr == 0x80005000u);
        assert(slot.Prdt[1].DbAddrU == 0x00000002u);

        /* Splitting >256 KiB single fragment automatically across multiple PRDTs */
        {
            UKE_UFS_SG_FRAGMENT bigFrag = { 0x0000000090000000ull, 0x80000u };
            uint32_t splitTotal = 0u;
            uint16_t splitN = UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, &bigFrag, 1u, &splitTotal);
            assert(splitN == 2u);
            assert(splitTotal == 0x80000u);
            assert(slot.Prdt[0].DbAddr == 0x90000000u && slot.Prdt[0].DbCount == 0x3FFFFu);
            assert(slot.Prdt[1].DbAddr == 0x90040000u && slot.Prdt[1].DbCount == 0x3FFFFu);
        }

        /* Unaligned fragment rejection */
        {
            UKE_UFS_SG_FRAGMENT badFrag = { 0x90000002ull, 64u };
            assert(UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, &badFrag, 1u, NULL) == 0u);
        }

        UkeUfsEncodeUtrd(&utrd, 0x00000001A0002000ull, UFS_TRD_DD_READ,
                         UFS_UCD_RESP_OFFSET_BYTES, UFS_UCD_RESP_MAX_BYTES,
                         UFS_UCD_PRDT_OFFSET_BYTES, prdtN);
        assert(utrd.Dw0 == ((1u << 28) | (2u << 25) | (1u << 24)));
        assert((utrd.Dw2 & 0xFFu) == UFS_TRD_OCS_INIT);
        assert(utrd.UcdBa == 0xA0002000u);
        assert(utrd.UcdBaU == 0x00000001u);
        assert(utrd.RuO == 32u);
        assert(utrd.RuL == 32u);
        assert(utrd.PrdtO == 64u);
        assert(utrd.PrdtL == 2u);
    }

    /* 5. Response UPIU + Sense decoding + Write-Protect guard */
    {
        UKE_UFSHCI_RESPONSE_UPIU* resp = (UKE_UFSHCI_RESPONSE_UPIU*)slot.RespBytes;
        memset(resp, 0, sizeof(*resp));
        utrd.Dw2 = UFS_TRD_OCS_SUCCESS;
        resp->Hdr.TransType = UFS_UPIU_TX_RESPONSE;
        resp->Hdr.Response = 0x01u; /* TARGET FAILURE */
        resp->Hdr.Status = 0x02u;   /* CHECK CONDITION */
        resp->ResidualTranCountBe = UkeSwap32(512u);
        resp->SenseDataLenBe = UkeSwap16(18u);
        resp->SenseData[0] = 0x70u;
        resp->SenseData[2] = 0x05u; /* ILLEGAL REQUEST */
        resp->SenseData[12] = 0x20u;

        UkeUfsDecodeResponse(&utrd, &slot, &decoded);
        assert(decoded.Ocs == 0u);
        assert(decoded.UpiuTransType == UFS_UPIU_TX_RESPONSE);
        assert(decoded.UpiuResponse == 0x01u);
        assert(decoded.ScsiStatus == 0x02u);
        assert(decoded.ResidualCount == 512u);
        assert(decoded.SenseLength == 18u);
        assert(decoded.SenseData[0] == 0x70u && decoded.SenseData[2] == 0x05u && decoded.SenseData[12] == 0x20u);

        assert(UkeUfsIsWriteCommand(0x2Au) == 1);
        assert(UkeUfsIsWriteCommand(0x8Au) == 1);
        assert(UkeUfsIsWriteCommand(0x35u) == 1);
        assert(UkeUfsIsWriteCommand(0x41u) == 1);
        assert(UkeUfsIsWriteCommand(0x93u) == 1);
        assert(UkeUfsIsWriteCommand(0x15u) == 1);
        assert(UkeUfsIsWriteCommand(0x3Fu) == 1);
        assert(UkeUfsIsWriteCommand(0x48u) == 1);
        assert(UkeUfsIsWriteCommand(0x55u) == 1);
        assert(UkeUfsIsWriteCommand(0x83u) == 1);
        assert(UkeUfsIsWriteCommand(0x89u) == 1);
        assert(UkeUfsIsWriteCommand(0x8Bu) == 1);
        assert(UkeUfsIsWriteCommand(0x9Au) == 1);
        assert(UkeUfsIsWriteCommand(0x9Fu) == 1);
        assert(UkeUfsIsWriteCommand(0x28u) == 0);
        assert(UkeUfsIsWriteCommand(0x12u) == 0);
        assert(UkeUfsIsWriteCommand(0xA0u) == 0);

        /* 6. LBA allowlist write guard (e8c12a12 sda35 window 17213184..30709503) */
        {
            const uint64_t s = 17213184ull;
            const uint64_t e = 30709503ull;
            uint8_t w10_ok[10]    = { 0x2Au, 0, 0x01u, 0x06u, 0xA8u, 0x00u, 0, 0x00u, 0x08u, 0 }; /* LBA 17213440, 8 blks */
            uint8_t w10_end[10]   = { 0x2Au, 0, 0x01u, 0xD4u, 0x97u, 0xFFu, 0, 0x00u, 0x01u, 0 }; /* LBA 30709759 -> out */
            uint8_t w10_edge[10]  = { 0x2Au, 0, 0x01u, 0xD4u, 0x96u, 0xFFu, 0, 0x00u, 0x01u, 0 }; /* LBA 30709503, 1 blk -> ok */
            uint8_t w10_cross[10] = { 0x2Au, 0, 0x01u, 0xD4u, 0x96u, 0xFFu, 0, 0x00u, 0x02u, 0 }; /* LBA 30709503, 2 blks -> cross */
            uint8_t w10_pre[10]   = { 0x2Au, 0, 0x01u, 0x06u, 0xA6u, 0xFFu, 0, 0x00u, 0x02u, 0 }; /* LBA 17213183, 2 blks -> cross */
            uint8_t w10_gpt[10]   = { 0x2Au, 0, 0x00u, 0x00u, 0x00u, 0x01u, 0, 0x00u, 0x01u, 0 }; /* GPT LBA 1 */
            uint8_t w16_ovf[16]   = { 0x8Au, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 2, 0, 0 };
            uint8_t unmap6[6]     = { 0x42u, 0, 0, 0, 0, 0 };
            uint8_t r10_gpt[10]   = { 0x28u, 0, 0, 0, 0, 1, 0, 0, 1, 0 };

            assert(UkeUfsIsWriteAllowed(1u, 0u, w10_ok, sizeof(w10_ok), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, s, e) == 1);
            assert(UkeUfsIsWriteAllowed(0u, 1u, w10_ok, sizeof(w10_ok), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_edge, sizeof(w10_edge), 0u, s, e) == 1);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_end, sizeof(w10_end), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_cross, sizeof(w10_cross), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_pre, sizeof(w10_pre), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_gpt, sizeof(w10_gpt), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w16_ovf, sizeof(w16_ovf), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, unmap6, sizeof(unmap6), 0u, s, e) == 0);
            assert(UkeUfsIsWriteAllowed(0u, 0u, r10_gpt, sizeof(r10_gpt), 0u, s, e) == 1);
            assert(UkeUfsIsWriteAllowed(0u, 0u, w10_gpt, sizeof(w10_gpt), 0u, 0u, 0u) == 1);
        }
    }

    /* 7. Microsoft boot-drive / dump-mode compliance checks */
    {
        assert(UFS_DUMP_UNCACHED_POOL_BYTES <= 32768u);
        assert(UFS_DUMP_UNCACHED_POOL_BYTES == 12288u);
        assert(UFS_DUMP_MAX_SCSI_SLOTS == 1u);
        assert(UFS_DUMP_INTERNAL_SLOT == 0u);
        assert(UFS_DUMP_MAX_XFER_BYTES == 65536u);

        assert(UkeUfsParseDumpArgumentString(NULL) == 0u);
        assert(UkeUfsParseDumpArgumentString("") == 0u);
        assert(UkeUfsParseDumpArgumentString("dump=0") == 0u);
        assert(UkeUfsParseDumpArgumentString("foo=bar;baz=1") == 0u);
        assert(UkeUfsParseDumpArgumentString("dump=1") == 1u);
        assert(UkeUfsParseDumpArgumentString("DUMP=1") == 1u);
        assert(UkeUfsParseDumpArgumentString("foo=0; dump=1; bar=2") == 1u);
        assert(UkeUfsParseDumpArgumentString("dump=2") == 2u);
        assert(UkeUfsParseDumpArgumentString("hiber=1") == 2u);
        assert(UkeUfsParseDumpArgumentString("HIBER=1") == 2u);
        assert(UkeUfsParseDumpArgumentString("markdump=1") == 3u);
        assert(UkeUfsParseDumpArgumentString("dump=3") == 3u);
        assert(UkeUfsParseDumpArgumentString("dump=4") == 4u);
        assert(UkeUfsParseDumpArgumentString("notdump=1") == 0u);

        /* Direct streaming PRDT append without stack fragment array */
        {
            uint16_t cnt = 0u;
            cnt = UkeUfsAppendPrdtSegment(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, cnt, 0x0000000180000000ull, 0x1000u);
            assert(cnt == 1u);
            cnt = UkeUfsAppendPrdtSegment(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, cnt, 0x0000000180004000ull, 0x2000u);
            assert(cnt == 2u);
            assert(slot.Prdt[0].DbAddr == 0x80000000u && slot.Prdt[0].DbCount == 0x0FFFu);
            assert(slot.Prdt[1].DbAddr == 0x80004000u && slot.Prdt[1].DbCount == 0x1FFFu);
            assert(UkeUfsAppendPrdtSegment(slot.Prdt, 2u, cnt, 0x80008000ull, 0x1000u) == 0u);
        }
    }

    /* 8. UNMAP descriptor range validation & UTMRL Task Management UPIU codec (P1-W3) */
    {
        const uint64_t winStart = 17078016ull; /* real Pad 7 esp+msr+win start (4 KiB blocks) */
        const uint64_t winEnd   = 30709503ull; /* real Pad 7 win end before backup GPT 30709755 */
        uint8_t unmapCdb[10] = { 0x42u, 0, 0, 0, 0, 0, 0, 0, 24u, 0 };
        uint8_t unmapOk[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0, 0, 0, 0, 0x01u, 0x04u, 0x97u, 0x00u, /* LBA 17078016 */
            0, 0, 0, 16u,                            /* 16 blocks */
            0, 0, 0, 0
        };
        uint8_t unmapGpt[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0, 0, 0, 0, 0x00u, 0x00u, 0x00u, 0x01u, /* Primary GPT LBA 1 */
            0, 0, 0, 1u,
            0, 0, 0, 0
        };
        uint8_t unmapBackupGpt[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0, 0, 0, 0, 0x01u, 0xD4u, 0x96u, 0xFFu, /* LBA 30709503 */
            0, 0, 0, 2u,                             /* crosses past winEnd */
            0, 0, 0, 0
        };
        UKE_UFSHCI_UTMRD tm;
        uint8_t ocs = 0xFFu, svc = 0xFFu;

        assert(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 1);
        assert(UkeUfsIsUnmapPayloadAllowed(1u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 0);
        assert(UkeUfsIsUnmapPayloadAllowed(0u, 1u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 0);
        assert(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapGpt, sizeof(unmapGpt), 0u, winStart, winEnd) == 0);
        assert(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapBackupGpt, sizeof(unmapBackupGpt), 0u, winStart, winEnd) == 0);
        assert(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, 12u, 0u, winStart, winEnd) == 0);
        assert(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), NULL, 24u, 0u, winStart, winEnd) == 0);

        UkeUfsEncodeTmRequest(&tm, 0xC3u, 0x02u, UFS_TM_FUNC_ABORT_TASK, 0x07u);
        assert(tm.Dw0 == (1u << 24));
        assert((tm.Dw2 & 0xFFu) == UFS_TRD_OCS_INIT);
        assert(tm.TmReq[0] == UFS_UPIU_TX_TASK_REQ);
        assert(tm.TmReq[2] == 0x02u && tm.TmReq[3] == 0xC3u && tm.TmReq[5] == UFS_TM_FUNC_ABORT_TASK);
        assert(tm.TmReq[15] == 0x02u && tm.TmReq[19] == 0x07u);

        tm.Dw2 = UFS_TRD_OCS_SUCCESS;
        tm.TmResp[0] = UFS_UPIU_TX_TASK_RESP;
        tm.TmResp[6] = 0x00u;
        tm.TmResp[15] = UFS_TM_RESP_COMPLETE;
        UkeUfsDecodeTmResponse(&tm, &ocs, &svc);
        assert(ocs == UFS_TRD_OCS_SUCCESS && svc == UFS_TM_RESP_COMPLETE);
    }

    /* 7. Read-only RPMB WLUN 0xC4 helpers & strict write-blocking safety gate */
    {
        uint8_t frame[512];
        uint8_t cdb[12];
        uint8_t unitDesc[0x23];
        const UKE_UFSHCI_QUERY_UPIU* q = (const UKE_UFSHCI_QUERY_UPIU*)slot.ReqBytes;

        UkeUfsEncodeQueryDesc(&slot, 0xB1u, 0x02u, 0xC4u, 0x23u);
        assert(q->Hdr.TransType == UFS_UPIU_TX_QUERY_REQ);
        assert(q->Hdr.QueryFuncOrRsvd == UFS_QUERY_FUNC_STD_READ);
        assert(q->Opcode == UFS_QUERY_OP_READ_DESC);
        assert(q->Idn == 0x02u && q->Index == 0xC4u);
        assert(q->LengthBe == UkeSwap16(0x23u));

        memset(frame, 0, sizeof(frame));
        /* Blocked opcodes: 0x0000, 0x0001 (Write Key), 0x0003 (Auth Write), 0xFFFF */
        assert(UkeUfsRpmbIsReadOnlyFrame(NULL) == 0);
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0x00u; frame[511] = 0x01u;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0x00u; frame[511] = 0x03u;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0xFFu; frame[511] = 0xFFu;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        /* Allowed read-only opcodes: 0x0002 (Get Counter), 0x0004 (Auth Read), 0x0005 (Read Result) */
        frame[510] = 0x00u; frame[511] = 0x02u;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);
        frame[510] = 0x00u; frame[511] = 0x04u;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);
        frame[510] = 0x00u; frame[511] = 0x05u;
        assert(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);

        UkeUfsRpmbBuildSecOutCdb(cdb, 512u);
        assert(cdb[0] == 0xB5u && cdb[1] == 0xECu && cdb[2] == 0x00u && cdb[3] == 0x01u);
        assert(cdb[6] == 0x00u && cdb[7] == 0x00u && cdb[8] == 0x02u && cdb[9] == 0x00u);

        UkeUfsRpmbBuildSecInCdb(cdb, 4096u);
        assert(cdb[0] == 0xA2u && cdb[1] == 0xECu && cdb[2] == 0x00u && cdb[3] == 0x01u);
        assert(cdb[6] == 0x00u && cdb[7] == 0x00u && cdb[8] == 0x10u && cdb[9] == 0x00u);

        memset(unitDesc, 0, sizeof(unitDesc));
        unitDesc[0x13] = 0x80u; /* 128 * 128 KiB = 16 MiB = 32768 512B sectors */
        assert(UkeUfsRpmbCalcNumSectors(0x03u, unitDesc, sizeof(unitDesc)) == 32768u);
        unitDesc[0x13] = 0x00u;
        unitDesc[0x10] = 0x01u; /* qLogicalBlockCount lo32 = 0x00010000 (256B units) -> 32768 512B sectors */
        assert(UkeUfsRpmbCalcNumSectors(0x02u, unitDesc, sizeof(unitDesc)) == 32768u);
    }

    /* 8. Surgical GPT-metadata-only A/B slot switch guards & WRITE_ATTR query encoder */
    {
        uint8_t unitDesc[0x24];
        const UKE_UFSHCI_QUERY_UPIU* q = (const UKE_UFSHCI_QUERY_UPIU*)slot.ReqBytes;

        UkeUfsEncodeQueryWriteAttr(&slot, 0xB2u, UFS_QUERY_ATTR_BOOT_LUN_EN, 2u);
        assert(q->Hdr.TransType == UFS_UPIU_TX_QUERY_REQ);
        assert(q->Hdr.QueryFuncOrRsvd == UFS_QUERY_FUNC_STD_WRITE);
        assert(q->Opcode == UFS_QUERY_OP_WRITE_ATTR);
        assert(q->Idn == UFS_QUERY_ATTR_BOOT_LUN_EN);
        assert(q->ValueBe == UkeSwap32(2u));

        memset(unitDesc, 0, sizeof(unitDesc));
        /* qLogicalBlockCount = 499712 (0x0007A000) for Pad 7 LUN4 */
        unitDesc[0x10] = 0x07u; unitDesc[0x11] = 0xA0u; unitDesc[0x12] = 0x00u;
        assert(UkeUfsParseUnitLogicalBlockCount(unitDesc, sizeof(unitDesc)) == 499712ull);
        assert(UkeUfsParseUnitLogicalBlockCount(unitDesc, 0x10u) == 0ull);

        /* Allowed: Primary GPT (LBA 1..5) and Backup GPT (last 16 LBAs) on LUN 0,1,2,4 */
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 1ull, 1u, 499712ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 2ull, 3u, 499712ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(0u, 2ull, 4u, 30709760ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 499705ull, 3u, 499712ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 499711ull, 1u, 499712ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(1u, 1ull, 1u, 3072ull) == 1);
        assert(UkeUfsIsGptMetadataRangeAllowed(2u, 3067ull, 1u, 3072ull) == 1);

        /* Denied: MBR LBA 0, any payload LBA >= 6, >4 blocks, forbidden LUNs (3, 5, 0xC4) */
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 0ull, 1u, 499712ull) == 0);
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 6ull, 1u, 499712ull) == 0);
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 75910ull, 1u, 499712ull) == 0); /* boot_a */
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 499695ull, 1u, 499712ull) == 0); /* just before backup window */
        assert(UkeUfsIsGptMetadataRangeAllowed(4u, 2ull, 5u, 499712ull) == 0);
        assert(UkeUfsIsGptMetadataRangeAllowed(3u, 1ull, 1u, 2048ull) == 0);
        assert(UkeUfsIsGptMetadataRangeAllowed(5u, 1ull, 1u, 16384ull) == 0);
        assert(UkeUfsIsGptMetadataRangeAllowed(0xC4u, 1ull, 1u, 32768ull) == 0);
    }

    puts("UKE UFS codec and UFSHCI structure unit tests PASSED.");
    return 0;
}
