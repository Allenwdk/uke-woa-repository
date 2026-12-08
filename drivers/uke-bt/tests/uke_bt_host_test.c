// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "uke_bt_proto.h"
#include "uke_qup_uart_hw.h"

typedef struct _TEST_CAP {
    int Count;
    int IbsCount;
    int WakeAcks;
    uke_bt_u8 Types[8];
    uke_bt_u32 Lens[8];
    uke_bt_u8 FirstByte[8];
    uke_bt_u8 LastByte[8];
} TEST_CAP;

static void TestPktCb(void *Ctx, uke_bt_u8 PktType, const uke_bt_u8 *Payload, uke_bt_u32 PayloadLen)
{
    TEST_CAP *c = (TEST_CAP *)Ctx;
    if (Payload == NULL || PayloadLen == 0U) {
        c->IbsCount++;
        if (PktType == UKE_BT_IBS_WAKE_ACK) {
            c->WakeAcks++;
        }
        return;
    }
    if (c->Count < 8) {
        c->Types[c->Count] = PktType;
        c->Lens[c->Count] = PayloadLen;
        c->FirstByte[c->Count] = Payload[0];
        c->LastByte[c->Count] = Payload[PayloadLen - 1U];
    }
    c->Count++;
}

static uke_bt_u8 *ReadFileAll(const char *Path, uke_bt_u32 *OutLen)
{
    FILE *f = fopen(Path, "rb");
    long sz;
    uke_bt_u8 *buf;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    buf = (uke_bt_u8 *)malloc((size_t)sz);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    *OutLen = (uke_bt_u32)sz;
    return buf;
}

typedef struct _TEST_RX_REFILL {
    uke_bt_u8 Bytes[2];
    uke_bt_u32 Length;
    int KeepMasked;
} TEST_RX_REFILL;

typedef struct _TEST_RX_DRAIN {
    UKE_BT_H4_PARSER Parser;
    TEST_CAP Capture;
    uke_bt_u8 Ring[UKE_BT_RX_RING_SIZE];
    uke_bt_u32 Read;
    uke_bt_u32 Write;
    int Masked;
    const TEST_RX_REFILL *Refills;
    uke_bt_u32 RefillCount;
    uke_bt_u32 RefillIndex;
    uke_bt_u32 Batches;
} TEST_RX_DRAIN;

static uke_bt_u32 TestRxDrainBatch(void *Context, int *Pending)
{
    TEST_RX_DRAIN *ctx = (TEST_RX_DRAIN *)Context;
    uke_bt_u32 bytes = UkeBtRxRingUsed(ctx->Write, ctx->Read);

    ctx->Batches++;
    while (ctx->Read != ctx->Write) {
        UkeBtH4ParserFeed(&ctx->Parser, &ctx->Ring[ctx->Read], 1U, TestPktCb, &ctx->Capture);
        ctx->Read = (ctx->Read + 1U) & (UKE_BT_RX_RING_SIZE - 1U);
    }
    if (ctx->Masked && ctx->RefillIndex < ctx->RefillCount) {
        const TEST_RX_REFILL *refill = &ctx->Refills[ctx->RefillIndex++];
        for (uke_bt_u32 i = 0U; i < refill->Length; ++i) {
            ctx->Ring[ctx->Write] = refill->Bytes[i];
            ctx->Write = (ctx->Write + 1U) & (UKE_BT_RX_RING_SIZE - 1U);
        }
        ctx->Masked = refill->KeepMasked;
    }
    *Pending = UkeBtRxWorkPending(ctx->Read, ctx->Write, ctx->Masked, 1);
    return bytes;
}

static int TestRxDrainContinuations(void)
{
    const TEST_RX_REFILL split[] = {{{0x01U, 0x00U}, 2U, 1}, {{UKE_BT_IBS_WAKE_ACK}, 1U, 0}};
    TEST_RX_REFILL burst[UKE_BT_RX_DRAIN_MAX_BATCHES + 1U] = {0};
    TEST_RX_DRAIN ctx = {0};
    int checks = 0;
    const uke_bt_u32 budget = UKE_BT_RX_DRAIN_MAX_BATCHES;

    UkeBtH4ParserInit(&ctx.Parser);
    ctx.Read = UKE_BT_RX_RING_SIZE - 1U;
    ctx.Write = 1U;
    ctx.Ring[ctx.Read] = UKE_BT_H4_EVT;
    ctx.Ring[0] = UKE_BT_EVT_CMD_COMPLETE;
    ctx.Masked = 1;
    ctx.Refills = split;
    ctx.RefillCount = 2U;
    assert(UkeBtRxDrainBatches(TestRxDrainBatch, &ctx) == 5U); checks++;
    assert(ctx.Batches == 3U && ctx.RefillIndex == 2U); checks++;
    assert(ctx.Capture.Count == 1 && ctx.Capture.WakeAcks == 1); checks++;
    assert(!UkeBtRxWorkPending(ctx.Read, ctx.Write, ctx.Masked, 1)); checks++;

    for (uke_bt_u32 i = 0U; i <= budget; ++i) {
        burst[i].Bytes[0] = UKE_BT_IBS_WAKE_ACK;
        burst[i].Length = 1U;
        burst[i].KeepMasked = 1;
    }
    burst[budget - 1U].KeepMasked = 0;
    memset(&ctx, 0, sizeof(ctx));
    UkeBtH4ParserInit(&ctx.Parser);
    ctx.Masked = 1;
    ctx.Refills = burst;
    ctx.RefillCount = budget;
    assert(UkeBtRxDrainBatches(TestRxDrainBatch, &ctx) == budget - 1U); checks++;
    assert(ctx.Batches == budget && !ctx.Masked && ctx.Read != ctx.Write); checks++;
    assert(UkeBtRxWorkPending(ctx.Read, ctx.Write, ctx.Masked, 1)); checks++;
    assert(UkeBtRxDrainBatches(TestRxDrainBatch, &ctx) == 1U && ctx.Batches == budget + 1U); checks++;
    assert(ctx.Capture.WakeAcks == (int)budget && ctx.Read == ctx.Write); checks++;

    burst[budget - 1U].Length = 0U;
    burst[budget - 1U].KeepMasked = 1;
    burst[budget].KeepMasked = 0;
    memset(&ctx, 0, sizeof(ctx));
    UkeBtH4ParserInit(&ctx.Parser);
    ctx.Masked = 1;
    ctx.Refills = burst;
    ctx.RefillCount = budget + 1U;
    assert(UkeBtRxDrainBatches(TestRxDrainBatch, &ctx) == budget - 1U); checks++;
    assert(ctx.Batches == budget && ctx.Masked && ctx.Read == ctx.Write); checks++;
    assert(UkeBtRxWorkPending(ctx.Read, ctx.Write, ctx.Masked, 1)); checks++;
    assert(!UkeBtRxWorkPending(ctx.Read, ctx.Write, ctx.Masked, 0)); checks++;
    assert(UkeBtRxDrainBatches(TestRxDrainBatch, &ctx) == 1U && ctx.Batches == budget + 2U); checks++;
    assert(ctx.Capture.WakeAcks == (int)budget && !UkeBtRxWorkPending(ctx.Read, ctx.Write, ctx.Masked, 1)); checks++;
    return checks;
}

int main(void)
{
    UKE_BT_H4_PARSER parser;
    TEST_CAP cap;
    uke_bt_u8 wire[260];
    uke_bt_u32 n;
    uke_bt_u8 code = 0xFFU;
    UKE_BT_SOC_VER ver;
    int asserts = 0;

    /* 1. H4 reassembler: IBS skip, split Event + back-to-back ACL + garbage sync recovery */
    UkeBtH4ParserInit(&parser);
    memset(&cap, 0, sizeof(cap));
    {
        /* IBS wake(0xFD) + Event(0x0E, len=4, 01 03 0C 00) + garbage(0xAA) + ACL(hdr=01 20 03 00, body=11 22 33) */
        const uke_bt_u8 stream[] = {
            0xFD,
            0x04, 0x0E, 0x04, 0x01, 0x03, 0x0C, 0x00,
            0xFE, 0xAA,
            0x02, 0x01, 0x20, 0x03, 0x00, 0x11, 0x22, 0x33
        };
        /* Feed byte-by-byte to stress all state transitions */
        for (size_t i = 0; i < sizeof(stream); ++i) {
            UkeBtH4ParserFeed(&parser, &stream[i], 1U, TestPktCb, &cap);
        }
        assert(cap.Count == 2); asserts++;
        assert(cap.IbsCount == 2); asserts++;
        assert(parser.IbsIgnored == 2U); asserts++;
        assert(parser.SyncDrops == 1U); asserts++;
        assert(cap.Types[0] == UKE_BT_H4_EVT && cap.Lens[0] == 6U && cap.FirstByte[0] == 0x0EU && cap.LastByte[0] == 0x00U); asserts++;
        assert(cap.Types[1] == UKE_BT_H4_ACL && cap.Lens[1] == 7U && cap.FirstByte[1] == 0x01U && cap.LastByte[1] == 0x33U); asserts++;
    }

    {
        /* WM delivers the first full word. LAST delivers IBS ACK and the packet type
         * across a software-ring wrap while the TX path still owns CMD_DONE. */
        const uke_u32 full = UkeUartDecodeRxFifoBytes(1U);
        const uke_u32 last = UkeUartDecodeRxFifoBytes(
            1U | UKE_RX_FIFO_LAST_PARTIAL | (2U << UKE_RX_FIFO_LAST_VALID_SHIFT));
        const uke_u8 eventHeader[] = { 0x0EU, 0x01U, 0x00U };
        uke_u8 pair[4] = {0};
        assert(full == 4U && last == 2U); asserts++;
        UkeUartExtractFifoWord(0x000004FCU, UkeBtRxWordBytes(last), pair);
        UkeBtH4ParserInit(&parser);
        memset(&cap, 0, sizeof(cap));
        UkeBtH4ParserFeed(&parser, pair, 1U, TestPktCb, &cap);
        UkeBtH4ParserFeed(&parser, pair + 1, 1U, TestPktCb, &cap);
        UkeBtH4ParserFeed(&parser, eventHeader, sizeof(eventHeader), TestPktCb, &cap);
        assert(cap.IbsCount == 1 && cap.Count == 1 && cap.LastByte[0] == 0x00U); asserts++;
        assert((UKE_M_IRQ_CMD_DONE & (UKE_S_IRQ_RX_DATA_MASK | UKE_S_IRQ_ERR_MASK)) == 0U); asserts++;
    }

    /* 2. Baudrate mapping & QUP1 SE2 clock planning for 115200 and 3200000 */
    assert(UkeBtBaudToQcaCode(115200U, &code) == 1 && code == 0x00U); asserts++;
    assert(UkeBtBaudToQcaCode(3200000U, &code) == 1 && code == 0x11U); asserts++;
    assert(UkeBtBaudToQcaCode(99999U, &code) == 0); asserts++;
    {
        UKE_UART_HW_CONFIG hw;
        UKE_UART_CLOCK_PLAN plan;
        assert(UkeUartLookupConfig(UKE_UART_BT_BASE_PHYS, &hw) == UKE_TRUE); asserts++;
        assert(hw.HasFlowPins == UKE_TRUE && hw.PinCount == 4U && hw.Pins[0].Pin == 40U && hw.Pins[3].Pin == 43U); asserts++;
        assert(UkeUartPlanBaudClock(3200000U, &plan) == UKE_TRUE && plan.ActualBaud == 3200000U); asserts++;
        assert(UkeUartPlanBaudClock(115200U, &plan) == UKE_TRUE && plan.ActualBaud == 115200U); asserts++;
    }

    /* 3. EDL command builders */
    n = UkeBtBuildEdlVerReq(wire, sizeof(wire));
    assert(n == 5U && wire[0] == 0x01U && wire[1] == 0x00U && wire[2] == 0xFCU && wire[3] == 0x01U && wire[4] == 0x19U); asserts++;
    n = UkeBtBuildSetBaudCmd(UKE_BT_QCA_BAUD_3200000, wire, sizeof(wire));
    assert(n == 5U && wire[1] == 0x48U && wire[2] == 0xFCU && wire[4] == 0x11U); asserts++;
    n = UkeBtBuildPatchConfigCmd(wire, sizeof(wire));
    assert(n == 9U && wire[3] == 5U && wire[4] == 0x28U && wire[5] == 0x01U); asserts++;
    n = UkeBtBuildDisableLogCmd(wire, sizeof(wire));
    assert(n == 6U && wire[1] == 0x17U && wire[2] == 0xFCU && wire[4] == 0x14U && wire[5] == 0x00U); asserts++;
    n = UkeBtBuildHciResetCmd(wire, sizeof(wire));
    assert(n == 4U && wire[1] == 0x03U && wire[2] == 0x0CU && wire[3] == 0x00U); asserts++;
    {
        const uke_bt_u8 bd[6] = { 0x02, 0x00, 0x00, 0x75, 0x67, 0x50 };
        n = UkeBtBuildWriteBdAddrCmd(bd, wire, sizeof(wire));
        assert(n == 10U && wire[1] == 0x14U && wire[2] == 0xFCU && wire[4] == 0x50U && wire[9] == 0x02U); asserts++;
    }
    {
        uke_bt_u8 seg[243];
        memset(seg, 0x5AU, sizeof(seg));
        n = UkeBtBuildTlvSegCmd(seg, 243U, wire, sizeof(wire));
        assert(n == 249U && wire[3] == 245U && wire[4] == 0x1EU && wire[5] == 243U && wire[6] == 0x5AU && wire[248] == 0x5AU); asserts++;
    }

    /* 4. Parse WCN6750 Command Complete version response */
    {
        /* CC evt: 0E len=18 ncmd=01 op=00 FC status=00 rtype=19 pad=00 prod=0x00000015 patch=0x0000 rom=0x0102 soc=0x400C0200 */
        const uke_bt_u8 evt[] = {
            0x0E, 18, 0x01, 0x00, 0xFC,
            0x00, 0x19, 0x00,
            0x15, 0x00, 0x00, 0x00,
            0x00, 0x00,
            0x02, 0x01,
            0x00, 0x02, 0x0C, 0x40
        };
        memset(&ver, 0, sizeof(ver));
        assert(UkeBtParseSocVersionResp(evt, sizeof(evt), &ver) == 1); asserts++;
        assert(ver.ProductId == 0x15U && ver.RomVer == 0x0102U && ver.RomVerByte == 0x12U); asserts++;
    }

    /* 5. Real extracted WCN6750 firmware & NVM validation */
    {
        uke_bt_u32 fwLen = 0U, nvmLen = 0U, patched = 0U;
        uke_bt_u8 isElf = 0U, dlMode = 0U;
        uke_bt_u8 nvmBd[6] = {0};
        uke_bt_u8 *mbn = ReadFileAll("../../firmware/msbtfw12.mbn", &fwLen);
        if (mbn != NULL) {
            assert(UkeBtInspectRampatch(mbn, fwLen, &isElf, &dlMode) == 1 && isElf == 1U && dlMode == UKE_BT_DL_MODE_SKIP_VSE_CC); asserts++;
            free(mbn);
        }
        uke_bt_u8 *tlv = ReadFileAll("../../firmware/msbtfw12.tlv", &fwLen);
        if (tlv != NULL) {
            assert(UkeBtInspectRampatch(tlv, fwLen, &isElf, &dlMode) == 1 && isElf == 0U && dlMode == UKE_BT_DL_MODE_SKIP_VSE_CC); asserts++;
            free(tlv);
        }
        uke_bt_u8 *nvm = ReadFileAll("../../firmware/msnv12.bin", &nvmLen);
        if (nvm != NULL) {
            assert(UkeBtPatchNvmBuffer(nvm, nvmLen, UKE_BT_QCA_BAUD_3200000, 1, nvmBd, &patched) == 1 && patched == 2U); asserts++;
            assert(nvmBd[0] == 0xADU && nvmBd[1] == 0x5AU); asserts++;
            free(nvm);
        }
    }

    assert(UkeBtRxRingUsed(0U, UKE_BT_RX_RING_SIZE - 1U) == 1U);
    assert(UkeBtRxRingUsed(UKE_BT_RX_RING_SIZE - 1U, 0U) == UKE_BT_RX_RING_SIZE - 1U);
    assert(UkeBtRxWordBytes(1U) == 1U && UkeBtRxWordBytes(3U) == 3U);
    assert(UkeBtRxWordBytes(8U) == 4U);
    assert(UkeBtRxUsesIrq(1) && !UkeBtRxUsesIrq(0));
    asserts += 5;
    asserts += TestRxDrainContinuations();
    printf("UKE_BT_HOST_TEST=PASS (%d assertions passed)\n", asserts);
    return 0;
}
