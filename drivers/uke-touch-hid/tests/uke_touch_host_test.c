// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uke_touch_proto.h"

static void WriteLe16(uke_u8 *p, uke_u16 v)
{
    p[0] = (uke_u8)(v & 0xFFU);
    p[1] = (uke_u8)((v >> 8) & 0xFFU);
}

static void WriteLe32(uke_u8 *p, uke_u32 v)
{
    p[0] = (uke_u8)(v & 0xFFU);
    p[1] = (uke_u8)((v >> 8) & 0xFFU);
    p[2] = (uke_u8)((v >> 16) & 0xFFU);
    p[3] = (uke_u8)((v >> 24) & 0xFFU);
}

static void BuildValidThpFrame(uke_u8 frame[UKE_TOUCH_THP_FRAME_SIZE], uke_u16 counter, uke_i16 peakVal)
{
    uke_u8 *h = frame + UKE_TOUCH_THP_HDR_OFFSET;
    uke_u32 length = 0x4BFU;
    uke_u16 check1 = 0x1234U;
    uke_u32 sum = 0U;
    uke_u32 off;

    memset(frame, 0, UKE_TOUCH_THP_FRAME_SIZE);
    h[0] = 0xA5U;
    h[1] = 0x61U;
    WriteLe16(h + 2, counter);
    WriteLe32(h + 8, length);
    WriteLe16(h + 12, (uke_u16)(check1 ^ 0xFFFFU));
    WriteLe32(h + 16, ~length);
    h[24] = 2U;
    h[48] = UKE_TOUCH_COLS;
    h[49] = UKE_TOUCH_ROWS;
    h[56] = 3U;

    if (peakVal != 0) {
        /* Peak at row 10, col 30, plus asymmetric neighbor to exercise 3x3 centroid */
        uke_u32 idx = (10U * UKE_TOUCH_COLS) + 30U;
        WriteLe16(h + 64U + (idx * 2U), (uke_u16)peakVal);
        WriteLe16(h + 64U + ((idx + 1U) * 2U), (uke_u16)(peakVal / 4));
    }

    WriteLe16(h + 4, check1);
    sum = check1;
    for (off = 2U; off < (length * 4U); off += 2U) {
        sum += (uke_u16)(h[20U + off] | ((uke_u16)h[21U + off] << 8));
    }
    WriteLe16(h + 20, (uke_u16)((0x10000U - (sum & 0xFFFFU)) & 0xFFFFU));
}

int main(void)
{
    uke_u8 cmd[3] = {0};
    uke_u8 tx[16] = {0};
    uke_u8 rx[16] = {0};
    uke_u8 payload[6] = {0};
    uke_u8 zero6[6] = {0};
    uke_u8 cmdByte = UKE_NVT_CMD_ENG_RST;
    uke_u32 wireLen = 0U;
    uke_u32 chipId = 0U;
    const uke_u8 trimWire[8] = {0xFFU, 0xAAU, 0xFFU, 0xFFU, 0xFFU, 0x32U, 0x65U, 0x03U};
    const uke_u8 badTrim[6] = {0xFFU, 0xFFU, 0xFFU, 0x32U, 0x65U, 0x00U};
    uke_u32 evAddr = 0U;
    uke_u32 rawAddr = 0U;
    uke_u8 fwInfo[UKE_NVT_FW_INFO_PAYLOAD_LEN];
    uke_u8 fwVer = 0U;
    uke_u16 maxX = 0U;
    uke_u16 maxY = 0U;
    uke_u8 wdBuf[16];
    uke_u8 resetCode = 0U;
    uke_u8 ptPkt[65];
    uke_u32 ptSum = 0U;
    uke_u32 i;
    static uke_u8 frame[UKE_TOUCH_THP_FRAME_SIZE];
    static UKE_TOUCH_THP_STATE state;
    UKE_TOUCH_CONTACT contacts[UKE_TOUCH_MAX_CONTACTS];
    UKE_TOUCH_CONTACT tenContacts[UKE_TOUCH_MAX_CONTACTS];
    uke_u32 cCount = 0U;
    uke_u16 cnt = 0U;
    uke_u8 sm = 0U;
    uke_u8 rep[UKE_TOUCH_INPUT_REPORT_LEN];

    /* 0. 10-contact HID Report Descriptor invariants */
    assert(sizeof(g_UkeTouchHidDescriptor) == UKE_TOUCH_HID_DESC_LEN);
    assert(UKE_TOUCH_HID_DESC_LEN == 785U);
    assert(g_UkeTouchHidDescriptor[6] == 0x85U && g_UkeTouchHidDescriptor[7] == 0x01U);
    assert(g_UkeTouchHidDescriptor[UKE_TOUCH_HID_DESC_LEN - 1U] == 0xC0U);

    /* 1. Novatek NT36532 profile table & XDATA page switch */
    assert(g_UkeNvtRegProfiles[0].TrimAddr == 0x001FB104U && g_UkeNvtRegProfiles[0].SwrstN8Addr == 0x001FB43EU);
    assert(g_UkeNvtRegProfiles[1].TrimAddr == 0x0003F004U && g_UkeNvtRegProfiles[1].SwrstN8Addr == 0x0003F0FEU);
    assert(g_UkeNvtRegProfiles[2].TrimAddr == 0x0001F64EU && g_UkeNvtRegProfiles[2].SwrstN8Addr == 0x0001F01AU);
    UkeTouchBuildSetPageCmd(UKE_NVT_TRIM_ADDR_PRIMARY, cmd);
    assert(cmd[0] == 0xFFU && cmd[1] == 0x3FU && cmd[2] == 0x62U);
    UkeTouchBuildSetPageCmd(UKE_NVT_ENG_RST_ADDR, cmd);
    assert(cmd[0] == 0xFFU && cmd[1] == 0xFFU && cmd[2] == 0xFFU);
    UkeTouchBuildSetPageCmd(UKE_NVT_CASCADE_EVENT_BUF_ADDR, cmd);
    assert(cmd[0] == 0xFFU && cmd[1] == 0x23U && cmd[2] == 0x88U);

    /* 2. SPI write framing (0x80 write bit), SPI read turnaround discard, and trim ID match */
    UkeTouchPrepareSpiWrite((uke_u8)(UKE_NVT_ENG_RST_ADDR & 0x7FU), &cmdByte, 1U, tx, &wireLen);
    assert(wireLen == 2U && tx[0] == 0x80U && tx[1] == 0x5AU);
    UkeTouchPrepareSpiWrite((uke_u8)(UKE_NVT_TRIM_ADDR_PRIMARY & 0x7FU), zero6, 6U, tx, &wireLen);
    assert(wireLen == 7U && tx[0] == 0x84U && tx[1] == 0U && tx[6] == 0U);
    UkeTouchPrepareSpiRead((uke_u8)(UKE_NVT_TRIM_ADDR_PRIMARY & 0x7FU), 6U, tx, &wireLen);
    assert(wireLen == 8U && tx[0] == 0x04U && tx[1] == 0U);
    memcpy(rx, trimWire, 8U);
    assert(UkeTouchExtractSpiReadPayload(rx, wireLen, payload, 6U) == 1);
    assert(UkeTouchMatchTrimId(payload, &chipId) == 1 && chipId == 0x36532U);
    assert(UkeTouchMatchTrimId(badTrim, &chipId) == 0);

    /* 3. Cascade (bit0 == 0) vs Single (bit0 == 1) chip mmap selection */
    assert(UkeTouchSelectMmap(0x00U, &evAddr, &rawAddr) == 1);
    assert(evAddr == UKE_NVT_CASCADE_EVENT_BUF_ADDR && rawAddr == UKE_NVT_CASCADE_RAW_PIPE0_ADDR);
    assert(UkeTouchSelectMmap(0x02U, &evAddr, &rawAddr) == 1);
    assert(evAddr == UKE_NVT_CASCADE_EVENT_BUF_ADDR && rawAddr == UKE_NVT_CASCADE_RAW_PIPE0_ADDR);
    assert(UkeTouchSelectMmap(0x01U, &evAddr, &rawAddr) == 0);
    assert(evAddr == UKE_NVT_EVENT_BUF_ADDR && rawAddr == UKE_NVT_RAW_PIPE0_ADDR);
    assert(UkeTouchSelectMmap(0x03U, &evAddr, &rawAddr) == 0);
    assert(evAddr == UKE_NVT_EVENT_BUF_ADDR && rawAddr == UKE_NVT_RAW_PIPE0_ADDR);

    /* 4. FW info checksum + BE16 coordinate bounds */
    memset(fwInfo, 0, sizeof(fwInfo));
    fwInfo[0] = 0x21U;
    fwInfo[1] = 0xDEU; /* 0x21 + 0xDE == 0xFF */
    fwInfo[4] = 0x0CU; fwInfo[5] = 0x80U; /* BE16 3200 */
    fwInfo[6] = 0x08U; fwInfo[7] = 0x58U; /* BE16 2136 */
    assert(UkeTouchValidateFwInfo(fwInfo, sizeof(fwInfo), &fwVer, &maxX, &maxY) == 1);
    assert(fwVer == 0x21U && maxX == 3200U && maxY == 2136U);
    fwInfo[1] = 0xDFU;
    assert(UkeTouchValidateFwInfo(fwInfo, sizeof(fwInfo), &fwVer, &maxX, &maxY) == 0);

    /* 5. Watchdog detection (10 allowed, 11th triggers SW reset code & resets counter) */
    memset(&state, 0, sizeof(state));
    memset(wdBuf, 0xFEU, sizeof(wdBuf));
    for (i = 0U; i < UKE_TOUCH_WATCHDOG_LIMIT; ++i) {
        assert(UkeTouchCheckWatchdog(&state, wdBuf, sizeof(wdBuf), &resetCode) == 1);
        assert(resetCode == 0U && state.WatchdogCount == (i + 1U));
    }
    wdBuf[0] = 0x00U;
    assert(UkeTouchCheckWatchdog(&state, wdBuf, sizeof(wdBuf), &resetCode) == 0);
    assert(state.WatchdogCount == 0U && resetCode == 0U);
    memset(wdBuf, 0xFEU, sizeof(wdBuf));
    for (i = 0U; i < UKE_TOUCH_WATCHDOG_LIMIT; ++i) {
        assert(UkeTouchCheckWatchdog(&state, wdBuf, sizeof(wdBuf), &resetCode) == 1);
        assert(resetCode == 0U);
    }
    assert(UkeTouchCheckWatchdog(&state, wdBuf, sizeof(wdBuf), &resetCode) == 1);
    assert(resetCode == 0xFEU && state.WatchdogCount == 0U);

    /* 6. Point packet 65-byte two's complement checksum */
    for (i = 0U; i < 64U; ++i) {
        ptPkt[i] = (uke_u8)(i + 1U);
        ptSum += ptPkt[i];
    }
    ptPkt[64] = (uke_u8)((0U - ptSum) & 0xFFU);
    assert(UkeTouchValidatePointChecksum(ptPkt, sizeof(ptPkt)) == 1);
    ptPkt[64] ^= 0x01U;
    assert(UkeTouchValidatePointChecksum(ptPkt, sizeof(ptPkt)) == 0);

    /* 7. THP 5432-byte checksum + baseline + weighted sub-cell centroid + 10-contact report */
    memset(&state, 0, sizeof(state));
    BuildValidThpFrame(frame, 1U, 0);
    assert(UkeTouchValidateThpPacket(frame, sizeof(frame), &cnt, &sm) == 1);
    assert(cnt == 1U && sm == 2U);
    assert(UkeTouchExtractContactsFromThp(&state, frame, 100, contacts, UKE_TOUCH_MAX_CONTACTS, &cCount) == 1);
    assert(state.HasBaseline == 1U && cCount == 0U);

    BuildValidThpFrame(frame, 2U, 500);
    assert(UkeTouchExtractContactsFromThp(&state, frame, 100, contacts, UKE_TOUCH_MAX_CONTACTS, &cCount) == 1);
    assert(cCount == 1U && contacts[0].TipSwitch == 1U);
    /* Peak at col=30 (center ~16266) shifted slightly right by col=31 (+125) -> ~(30.2 + 0.5)/60 * 31999 */
    assert(contacts[0].X > 16266U && contacts[0].X < 16600U);
    assert(contacts[0].Y > 5400U && contacts[0].Y < 5800U);

    UkeTouchBuildInputReport(contacts, cCount, 1234U, rep);
    assert(rep[0] == 0x01U && rep[1] == 0x03U && rep[61] == 1U);

    for (i = 0U; i < UKE_TOUCH_MAX_CONTACTS; ++i) {
        tenContacts[i].TipSwitch = 1U;
        tenContacts[i].ContactId = (uke_u8)i;
        tenContacts[i].X = (uke_u16)(1000U + (i * 500U));
        tenContacts[i].Y = (uke_u16)(2000U + (i * 300U));
    }
    UkeTouchBuildInputReport(tenContacts, UKE_TOUCH_MAX_CONTACTS, 0xABCDU, rep);
    assert(rep[0] == 0x01U && rep[61] == 10U && rep[62] == 0xCDU && rep[63] == 0xABU);
    assert(rep[1 + (9U * 6U) + 0U] == 0x03U);
    assert(rep[1 + (9U * 6U) + 1U] == 9U);
    assert((uke_u16)(rep[1 + (9U * 6U) + 2U] | ((uke_u16)rep[1 + (9U * 6U) + 3U] << 8)) == 5500U);
    assert((uke_u16)(rep[1 + (9U * 6U) + 4U] | ((uke_u16)rep[1 + (9U * 6U) + 5U] << 8)) == 4700U);

    /* NULL contacts must emit 0 contacts rather than empty slots with ContactCount > 0 */
    UkeTouchBuildInputReport(NULL, 4U, 0x1122U, rep);
    assert(rep[0] == 0x01U && rep[1] == 0U && rep[61] == 0U && rep[62] == 0x22U && rep[63] == 0x11U);

    /* 8. Real O82 CSOT & TM firmware partition parser + ILM/DLM CRC-32 */
    {
        static const char *kFwPaths[2] = {
            "..\\..\\firmware\\novatek_nt36532_o82_fw_csot.bin",
            "..\\..\\firmware\\novatek_nt36532_o82_fw_tm.bin"
        };
        static uke_u8 fwBuf[262144];
        UKE_NVT_FW_IMAGE fw;
        uke_u32 k;

        for (k = 0U; k < 2U; ++k) {
            FILE *fp = fopen(kFwPaths[k], "rb");
            size_t nRead;
            assert(fp != NULL);
            nRead = fread(fwBuf, 1U, sizeof(fwBuf), fp);
            fclose(fp);
            assert(nRead == 245760U);
            assert(UkeTouchParseFwImage(fwBuf, (uke_u32)nRead, &fw) == 1);
            assert(fw.Count == 16U);
            assert(fw.Cascade2ndHeader == 1U);
            assert(fw.Parts[0].SramAddr == 0x00000000U && fw.Parts[0].Size > 65536U && fw.Parts[0].Crc != 0U);
            assert(fw.Parts[1].SramAddr == 0x00100000U && fw.Parts[1].Size > 65536U && fw.Parts[1].Crc != 0U);
        }
    }

    /* 9. Upgraded tracking core: Y-axis mirror (row 10 -> near bottom), ridge merge, persistent ContactId, clean lift */
    {
        static UKE_TOUCH_TRACK_CORE core;
        UKE_TOUCH_CONTACT tContacts[UKE_TOUCH_MAX_CONTACTS];
        uke_u32 tCount = 0U;
        uke_u8 firstId = 0xFFU;

        UkeTouchTrackCoreReset(&core, 0U, 1U);
        /* Frame 1 (type 2): establishes baseline immediately */
        BuildValidThpFrame(frame, 10U, 0);
        assert(UkeTouchTrackProcessThp(&core, frame, tContacts, UKE_TOUCH_MAX_CONTACTS, &tCount) == 1);
        assert(core.HaveReference == 1U && tCount == 0U);

        /* Frame 2 (type 4): first finger sample at row 10, col 30 (debounced age=1 -> 0 reported) */
        BuildValidThpFrame(frame, 11U, 600);
        frame[UKE_TOUCH_THP_HDR_OFFSET + 24] = 4U;
        assert(UkeTouchTrackProcessThp(&core, frame, tContacts, UKE_TOUCH_MAX_CONTACTS, &tCount) == 1);
        assert(tCount == 0U);

        /* Frame 3 (type 4): second sample (age=2 -> confirmed!), plus secondary ridge peak at col 32 merged into 1 finger */
        BuildValidThpFrame(frame, 12U, 600);
        frame[UKE_TOUCH_THP_HDR_OFFSET + 24] = 4U;
        WriteLe16(frame + UKE_TOUCH_THP_HDR_OFFSET + 64U + (((10U * UKE_TOUCH_COLS) + 32U) * 2U), 450U);
        assert(UkeTouchTrackProcessThp(&core, frame, tContacts, UKE_TOUCH_MAX_CONTACTS, &tCount) == 1);
        assert(tCount == 1U && tContacts[0].TipSwitch == 1U);
        firstId = tContacts[0].ContactId;
        /* Row 10 of 40 is ~25% from row 0; with InvertY=1 it MUST map to ~75% of Y_MAX (> 14000) */
        assert(tContacts[0].Y > 14000U && tContacts[0].Y < 17000U);
        assert(tContacts[0].X > 15500U && tContacts[0].X < 18000U);

        /* Frame 4 (type 4): finger stays/moves slightly -> keeps exact same persistent ContactId */
        BuildValidThpFrame(frame, 13U, 600);
        frame[UKE_TOUCH_THP_HDR_OFFSET + 24] = 4U;
        assert(UkeTouchTrackProcessThp(&core, frame, tContacts, UKE_TOUCH_MAX_CONTACTS, &tCount) == 1);
        assert(tCount == 1U && tContacts[0].ContactId == firstId);

        /* Frame 5 (type 4): quiet frame -> releases immediately */
        BuildValidThpFrame(frame, 14U, 0);
        frame[UKE_TOUCH_THP_HDR_OFFSET + 24] = 4U;
        assert(UkeTouchTrackProcessThp(&core, frame, tContacts, UKE_TOUCH_MAX_CONTACTS, &tCount) == 1);
        assert(tCount == 0U);

        /* 10. Explicit TipSwitch=0 lift packet merge for Windows Multi-Touch HID */
        {
            UKE_TOUCH_CONTACT prev[2] = {
                { 1U, 0U, 12000U, 8000U },
                { 1U, 1U, 20000U, 9000U }
            };
            UKE_TOUCH_CONTACT curr[1] = {
                { 1U, 1U, 20100U, 9050U }
            };
            UKE_TOUCH_CONTACT emit[UKE_TOUCH_MAX_CONTACTS];
            uke_u8 liftReport[UKE_TOUCH_INPUT_REPORT_LEN];
            uke_u32 emitCount = 0U;

            /* Contact 0 lifts while contact 1 stays down */
            UkeTouchMergeLiftContacts(prev, 2U, curr, 1U, emit, UKE_TOUCH_MAX_CONTACTS, &emitCount);
            assert(emitCount == 2U);
            assert(emit[0].ContactId == 1U && emit[0].TipSwitch == 1U);
            assert(emit[1].ContactId == 0U && emit[1].TipSwitch == 0U && emit[1].X == 12000U && emit[1].Y == 8000U);

            /* Contact 1 lifts (currCount == 0) -> MUST emit 1 contact with TipSwitch=0 */
            UkeTouchMergeLiftContacts(curr, 1U, 0, 0U, emit, UKE_TOUCH_MAX_CONTACTS, &emitCount);
            assert(emitCount == 1U);
            assert(emit[0].ContactId == 1U && emit[0].TipSwitch == 0U && emit[0].X == 20100U && emit[0].Y == 9050U);

            UkeTouchBuildInputReport(emit, emitCount, 1234U, liftReport);
            assert(liftReport[0] == UKE_TOUCH_REPORT_ID_INPUT);
            assert(liftReport[1] == 0x00U); /* TipSwitch=0, InRange=0 */
            assert(liftReport[2] == 1U);    /* ContactId=1 */
            assert(liftReport[61] == 1U);   /* ContactCount=1 */
        }
    }

    printf("UKE_TOUCH_HID_HOST_TEST=PASS (all assertions passed)\n");
    return 0;
}
