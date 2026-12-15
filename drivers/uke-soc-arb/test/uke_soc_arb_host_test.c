// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>

#include "../src/uke_soc_arb_hw.h"
#include "../../common/tier0_hdr/uke_endian.h"
#include "../../common/tier1_proto/uke_clk_agg.h"
#include "../../common/tier1_proto/uke_smmu_alloc.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); } \
} while (0)

static void TestCmdDbParsing(void)
{
    static uke_u8 db[4096];
    UKE_ARB_CMDDB_ENTRY ent;
    UKE_RPMH_AGG agg;
    UKE_RPMH_HW_OPS ops;
    uke_u32 vrmCnt = 0, arcCnt = 0, bcmCnt = 0;

    memset(db, 0, sizeof(db));
    UkeWriteLe32(db + 0, 1U);
    UkeWriteLe32(db + 4, UKE_ARB_CMDDB_MAGIC);

    /* Slave 0: VRM (4), hdrOffset=0, dataOffset=0x200, cnt=1 ("smpb2" @ 0x30100) */
    UkeWriteLe16(db + 0x08 + 0, UKE_ARB_CMDDB_SLV_VRM);
    UkeWriteLe16(db + 0x08 + 2, 0x0000U);
    UkeWriteLe16(db + 0x08 + 4, 0x0200U);
    UkeWriteLe16(db + 0x08 + 6, 1U);
    memcpy(db + UKE_ARB_CMDDB_HDR_SIZE + 0x00, "smpb2", 5);
    UkeWriteLe32(db + UKE_ARB_CMDDB_HDR_SIZE + 0x10, 0x30100U);

    /* Slave 1: ARC (3), hdrOffset=0x18, dataOffset=0x220, cnt=1 ("xo.lvl" @ 0x31000, 3 levels) */
    UkeWriteLe16(db + 0x18 + 0, UKE_ARB_CMDDB_SLV_ARC);
    UkeWriteLe16(db + 0x18 + 2, 0x0018U);
    UkeWriteLe16(db + 0x18 + 4, 0x0220U);
    UkeWriteLe16(db + 0x18 + 6, 1U);
    memcpy(db + UKE_ARB_CMDDB_HDR_SIZE + 0x18, "xo.lvl", 6);
    UkeWriteLe32(db + UKE_ARB_CMDDB_HDR_SIZE + 0x18 + 0x10, 0x31000U);
    UkeWriteLe16(db + UKE_ARB_CMDDB_HDR_SIZE + 0x18 + 0x14, 6U);
    UkeWriteLe16(db + UKE_ARB_CMDDB_HDR_SIZE + 0x18 + 0x16, 0x0000U);
    UkeWriteLe16(db + UKE_ARB_CMDDB_HDR_SIZE + 0x220 + 0, 0x0000U);
    UkeWriteLe16(db + UKE_ARB_CMDDB_HDR_SIZE + 0x220 + 2, 0x0040U);
    UkeWriteLe16(db + UKE_ARB_CMDDB_HDR_SIZE + 0x220 + 4, 0x0080U);

    /* Slave 2: BCM (5), hdrOffset=0x30, dataOffset=0x240, cnt=1 ("MM0" @ 0x32000) */
    UkeWriteLe16(db + 0x28 + 0, UKE_ARB_CMDDB_SLV_BCM);
    UkeWriteLe16(db + 0x28 + 2, 0x0030U);
    UkeWriteLe16(db + 0x28 + 4, 0x0240U);
    UkeWriteLe16(db + 0x28 + 6, 1U);
    memcpy(db + UKE_ARB_CMDDB_HDR_SIZE + 0x30, "MM0", 3);
    UkeWriteLe32(db + UKE_ARB_CMDDB_HDR_SIZE + 0x30 + 0x10, 0x32000U);

    CHECK(UkeArbCmdDbLookupRaw(db, sizeof(db), "smpb2", &ent) == UKE_STATUS_OK &&
          ent.Addr == 0x30100U && ent.SlvId == UKE_ARB_CMDDB_SLV_VRM, "CmdDb lookup smpb2");
    CHECK(UkeArbCmdDbLookupRaw(db, sizeof(db), "xo.lvl", &ent) == UKE_STATUS_OK &&
          ent.AuxLen == 6U && UkeReadLe16(ent.AuxData + 4) == 0x0080U, "CmdDb lookup xo.lvl aux LUT");
    CHECK(UkeArbCmdDbLookupRaw(db, sizeof(db), "missing", &ent) == UKE_STATUS_NOT_FOUND, "CmdDb missing returns NOT_FOUND");

    ops.Ctx = NULL;
    ops.EmitBatch = (UKE_STATUS (*)(void *, const UKE_RPMH_CMD *, uke_u32))1;
    CHECK(UkeRpmhInit(&agg, &ops) == UKE_STATUS_OK, "RPMh init for bind");
    UkeArbCmdDbBindAll(db, sizeof(db), &agg, &vrmCnt, &arcCnt, &bcmCnt);
    CHECK(vrmCnt == 1U && arcCnt == 1U && bcmCnt == 1U, "CmdDbBindAll bound 1 VRM, 1 ARC, 1 BCM");
}

typedef struct _MOCK_MMIO {
    uke_u32 Regs[0x1000];
    uke_u32 Kicks;
    uke_u32 RejectedWrite;
    uke_u32 EnableTrace[4];
    uke_u32 EnableWrites;
} MOCK_MMIO;

static uke_u32 MockRead(void *ctx, uke_u32 off) { return ((MOCK_MMIO *)ctx)->Regs[off / 4U]; }
static void MockWrite(void *ctx, uke_u32 off, uke_u32 val)
{
    MOCK_MMIO *m = (MOCK_MMIO *)ctx;
    const uke_u32 sleepEn = UKE_ARB_RSC_TCS_BASE +
        UKE_ARB_RSC_SLEEP_TCS * UKE_ARB_RSC_TCS_STRIDE + UKE_ARB_RSC_TCS_CMD_EN;
    const uke_u32 wakeEn = UKE_ARB_RSC_TCS_BASE +
        UKE_ARB_RSC_WAKE_TCS * UKE_ARB_RSC_TCS_STRIDE + UKE_ARB_RSC_TCS_CMD_EN;
    if (off == m->RejectedWrite && off != 0U) {
        return;
    }
    m->Regs[off / 4U] = val;
    if ((off == sleepEn || off == wakeEn) && m->EnableWrites < 4U) {
        m->EnableTrace[m->EnableWrites++] = off;
    }
    /* Simulate RSC AMC trigger immediately setting IRQ_STATUS bit 3 */
    if (off == (UKE_ARB_RSC_TCS_BASE + (3U * UKE_ARB_RSC_TCS_STRIDE) + UKE_ARB_RSC_TCS_CTRL) &&
        val == (UKE_ARB_RSC_AMC_EN | UKE_ARB_RSC_AMC_TRIG)) {
        m->Regs[UKE_ARB_RSC_IRQ_STATUS / 4U] |= (1U << 3);
    }
    /* Simulate exact SM7675 QMP AOP acks on MCORE_LINK_ACK(0x24), MCORE_CH_ACK(0x2C), MCORE_CH_STATE(0x18) */
    if (off == 0x24U && val == UKE_ARB_QMP_CONNECTED) m->Regs[0x28U / 4U] = UKE_ARB_QMP_CONNECTED;
    if (off == 0x2CU && val == UKE_ARB_QMP_CONNECTED) m->Regs[0x14U / 4U] = UKE_ARB_QMP_CONNECTED;
    if (off == 0x18U && val == UKE_ARB_QMP_CONNECTED) m->Regs[0x30U / 4U] = UKE_ARB_QMP_CONNECTED;
    if (off == UKE_ARB_IPCC_SEND_ID) {
        m->Kicks++;
    }
}
static void MockQmpIpccWrite(void *ctx, uke_u32 off, uke_u32 val)
{
    MOCK_MMIO *m = (MOCK_MMIO *)ctx;
    (void)val;
    if (off == UKE_ARB_IPCC_SEND_ID) {
        m->Kicks++;
        /* AOP consumes message at mboxOff (0x80) */
        m->Regs[0x80U / 4U] = 0U;
    }
}
static void MockDelay(void *ctx, uke_u32 us) { (void)ctx; (void)us; }
static void MockBar(void *ctx) { (void)ctx; }

static void TestRscQmpTcsr(void)
{
    static MOCK_MMIO rsc, qmp, tcsr;
    UKE_ARB_MMIO_OPS rscOps = { &rsc, MockRead, MockWrite, MockDelay, MockBar };
    UKE_ARB_MMIO_OPS qmpOps = { &qmp, MockRead, MockWrite, MockDelay, MockBar };
    UKE_ARB_MMIO_OPS ipccOps = { &qmp, MockRead, MockQmpIpccWrite, MockDelay, MockBar };
    UKE_ARB_MMIO_OPS tcsrOps = { &tcsr, MockRead, MockWrite, MockDelay, MockBar };
    UKE_RPMH_CMD cmds[2] = { { 0x30100U, 1256U }, { 0x30104U, 1U } };
    const char *msg = "{class: image, res: wpss, val: on}";

    memset(&rsc, 0, sizeof(rsc));
    rsc.Regs[UKE_ARB_RSC_DRV_ID / 4U] = 0x00030200U; /* RSC v3.2 */
    rsc.Regs[(UKE_ARB_RSC_TCS_BASE + (3U * UKE_ARB_RSC_TCS_STRIDE) + UKE_ARB_RSC_TCS_STATUS) / 4U] = 1U;
    CHECK(UkeArbRscEmitBatch(&rscOps, cmds, 2U, 10000U) == UKE_STATUS_OK, "RSC v3 AMC batch OK");
    CHECK(rsc.Regs[(UKE_ARB_RSC_TCS_BASE + (3U * UKE_ARB_RSC_TCS_STRIDE) + UKE_ARB_RSC_CMD_ADDR) / 4U] == 0x30100U,
          "RSC wrote cmd[0].Addr to TCS 3");

    memset(&qmp, 0, sizeof(qmp));
    qmp.Regs[0x00U / 4U] = UKE_ARB_QMP_MAGIC;
    qmp.Regs[0x0CU / 4U] = UKE_ARB_QMP_CONNECTED; /* UCORE_LINK_STATE */
    qmp.Regs[0x10U / 4U] = UKE_ARB_QMP_CONNECTED; /* MCORE_LINK_STATE */
    qmp.Regs[0x14U / 4U] = UKE_ARB_QMP_CONNECTED; /* UCORE_CH_STATE */
    qmp.Regs[0x18U / 4U] = UKE_ARB_QMP_CONNECTED; /* MCORE_CH_STATE */
    qmp.Regs[0x24U / 4U] = 0xFFFF0000U;           /* MCORE_LINK_ACK (unacked) */
    qmp.Regs[0x28U / 4U] = 0xFFFF0000U;           /* UCORE_LINK_ACK (unacked) */
    qmp.Regs[0x2CU / 4U] = 0xFFFF0000U;           /* MCORE_CH_ACK (Pad 7 cold boot) */
    qmp.Regs[0x30U / 4U] = 0xFFFF0000U;           /* UCORE_CH_ACK (Pad 7 cold boot) */
    qmp.Regs[0x34U / 4U] = 0x60U;
    qmp.Regs[0x38U / 4U] = 0x80U;
    CHECK(UkeArbQmpSendJson(&qmpOps, &ipccOps, msg, (uke_u32)strlen(msg), 10000U) == UKE_STATUS_OK,
          "QMP handshake + JSON TX OK");
    CHECK(qmp.Kicks == 4U, "QMP rang IPCC doorbell for link, ch_ack, ch_state, and TX");

    memset(&tcsr, 0, sizeof(tcsr));
    CHECK(UkeArbTcsr3AcquireHw(&tcsrOps, 1000U) == UKE_STATUS_OK, "TCSR3 acquire OK");
    CHECK(tcsr.Regs[0] == UKE_ARB_TCSR_HOST_APPS, "TCSR3 holds APPS host ID 1");
    UkeArbTcsr3ReleaseHw(&tcsrOps);
    CHECK(tcsr.Regs[0] == 0U, "TCSR3 released to 0");
}

static void TestSleepWakeProgramming(void)
{
    static MOCK_MMIO rsc;
    UKE_ARB_MMIO_OPS ops = { &rsc, MockRead, MockWrite, MockDelay, MockBar };
    UKE_ARB_SLEEP_TCS set = {0};
    const uke_u32 sleepBase = UKE_ARB_RSC_TCS_BASE + UKE_ARB_RSC_SLEEP_TCS * UKE_ARB_RSC_TCS_STRIDE;
    const uke_u32 wakeBase = UKE_ARB_RSC_TCS_BASE + UKE_ARB_RSC_WAKE_TCS * UKE_ARB_RSC_TCS_STRIDE;
    const uke_u32 sleepEn = sleepBase + UKE_ARB_RSC_TCS_CMD_EN;
    const uke_u32 wakeEn = wakeBase + UKE_ARB_RSC_TCS_CMD_EN;
    UKE_RPMH_CMD sleep[] = { {0x31000U, 1U}, {0x31010U, 2U} };
    UKE_RPMH_CMD wake[] = { {0x31000U, 3U}, {0x31010U, 4U} };

    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 2U) == UKE_STATUS_NOT_SUPPORTED,
          "unrecognized RSC version rejected");
    rsc.Regs[UKE_ARB_RSC_DRV_ID / 4U] = 0x00030200U;
    rsc.Regs[UKE_ARB_RSC_CONFIG / 4U] = (16U << 27) | (8U << 12);
    rsc.Regs[(sleepBase + UKE_ARB_RSC_TCS_STATUS) / 4U] = 1U;
    rsc.Regs[(wakeBase + UKE_ARB_RSC_TCS_STATUS) / 4U] = 1U;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 0U) == UKE_STATUS_INVALID_PARAM,
          "empty set rejected");
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 33U) == UKE_STATUS_INVALID_PARAM,
          "oversized set rejected");
    rsc.Regs[sleepEn / 4U] = 8U;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 2U) == UKE_STATUS_BUSY &&
          rsc.Regs[sleepEn / 4U] == 8U && rsc.EnableWrites == 0U, "firmware-owned slot untouched");
    rsc.Regs[sleepEn / 4U] = 0U;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 2U) == UKE_STATUS_OK, "sleep/wake committed");
    CHECK(rsc.EnableWrites == 2U && rsc.EnableTrace[0] == wakeEn && rsc.EnableTrace[1] == sleepEn,
          "wake published before sleep");
    CHECK(set.Commands[0] == 3U && set.Commands[5] == 3U, "command mask covers both commands");
    CHECK(rsc.Regs[(sleepBase + UKE_ARB_RSC_CMD_MSGID) / 4U] == UKE_ARB_RSC_MSGID_WRITE &&
          rsc.Regs[(sleepBase + UKE_ARB_RSC_CMD_DATA + UKE_ARB_RSC_CMD_STRIDE) / 4U] == 2U &&
          rsc.Regs[(wakeBase + UKE_ARB_RSC_CMD_DATA + UKE_ARB_RSC_CMD_STRIDE) / 4U] == 4U,
          "non-AMC message ID and distinct sleep/wake payloads");
    CHECK(rsc.Regs[(sleepBase + UKE_ARB_RSC_TCS_CTRL) / 4U] == 0U &&
          rsc.Regs[(wakeBase + UKE_ARB_RSC_TCS_CTRL) / 4U] == 0U &&
          rsc.Regs[UKE_ARB_RSC_IRQ_STATUS / 4U] == 0U, "no software trigger");
    CHECK(UkeArbRscClearSleepSet(&ops, &set) == UKE_STATUS_OK &&
          rsc.EnableTrace[2] == sleepEn && rsc.EnableTrace[3] == wakeEn &&
          set.SleepMask == 0U && set.WakeMask == 0U, "sleep disabled before wake");
    CHECK(UkeArbRscClearSleepSet(&ops, &set) == UKE_STATUS_OK, "clear is idempotent");

    rsc.RejectedWrite = sleepEn;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 2U) == UKE_STATUS_HW_FAULT &&
          set.SleepMask == 0U && set.WakeMask == 0U && rsc.Regs[wakeEn / 4U] == 0U,
          "sleep mask readback fault rolls back both slots");
    rsc.RejectedWrite = sleepBase + UKE_ARB_RSC_CMD_DATA;
    sleep[0].Data = 5U;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, sleep, wake, 2U) == UKE_STATUS_HW_FAULT &&
          rsc.Regs[wakeEn / 4U] == 0U && rsc.Regs[sleepEn / 4U] == 0U,
          "payload readback failure never publishes a partial batch");
}

static void TestMultiSlot(void)
{
    static MOCK_MMIO rsc;
    UKE_ARB_MMIO_OPS ops = { &rsc, MockRead, MockWrite, MockDelay, MockBar };
    UKE_ARB_SLEEP_TCS set = {0};
    UKE_RPMH_CMD cmds[32];
    rsc.Regs[0] = 0x30200U;
    rsc.Regs[UKE_ARB_RSC_CONFIG / 4U] = (16U << 27) | (8U << 12);
    for (uke_u32 i = 0U; i < 32U; ++i) {
        cmds[i].Addr = 0x31000U + i * 4U;
        cmds[i].Data = i;
    }
    for (uke_u32 i = 1U; i < 7U; ++i) {
        rsc.Regs[(UKE_ARB_RSC_TCS_BASE + i * UKE_ARB_RSC_TCS_STRIDE + UKE_ARB_RSC_TCS_STATUS) / 4U] = 1U;
    }
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 17U) == UKE_STATUS_OK &&
          set.SleepMask == 6U && set.WakeMask == 96U && set.Commands[1] == 65535U &&
          set.Commands[2] == 1U && set.Commands[6] == 1U, "spread across free sleep and wake slots");
    CHECK(rsc.Regs[(UKE_ARB_RSC_TCS_BASE + 6U * UKE_ARB_RSC_TCS_STRIDE + UKE_ARB_RSC_CMD_DATA) / 4U]
          == 16U && !set.Commands[3] && !set.Commands[4], "second slot payload and AMC isolation");
    const uke_u32 wake6 = UKE_ARB_RSC_TCS_BASE + 6U * UKE_ARB_RSC_TCS_STRIDE;
    rsc.RejectedWrite = wake6 + UKE_ARB_RSC_TCS_CMD_EN;
    CHECK(UkeArbRscClearSleepSet(&ops, &set) == UKE_STATUS_HW_FAULT &&
          !set.SleepMask && set.WakeMask == 64U && set.Commands[6] == 1U,
          "partial clear keeps only the outstanding wake slot");
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 1U) == UKE_STATUS_BUSY,
          "an incomplete teardown cannot become a new epoch");
    rsc.RejectedWrite = 0U;
    CHECK(UkeArbRscClearSleepSet(&ops, &set) == UKE_STATUS_OK, "clear multiple slots");
    rsc.Regs[(wake6 + UKE_ARB_RSC_TCS_CMD_EN) / 4U] = 2U;
    rsc.Regs[(wake6 + UKE_ARB_RSC_CMD_ADDR + UKE_ARB_RSC_CMD_STRIDE) / 4U] = cmds[0].Addr;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 1U) == UKE_STATUS_BUSY &&
          !set.SleepMask && !set.WakeMask, "foreign command conflicts even in a spare slot");
    rsc.Regs[(wake6 + UKE_ARB_RSC_CMD_ADDR + UKE_ARB_RSC_CMD_STRIDE) / 4U] = 0x41000U;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 1U) == UKE_STATUS_OK &&
          UkeArbRscClearSleepSet(&ops, &set) == UKE_STATUS_OK &&
          rsc.Regs[(wake6 + UKE_ARB_RSC_TCS_CMD_EN) / 4U] == 2U,
          "unrelated firmware votes survive an entire epoch");
    rsc.Regs[(wake6 + UKE_ARB_RSC_TCS_CMD_EN) / 4U] = 0U;
    rsc.RejectedWrite = UKE_ARB_RSC_TCS_BASE + UKE_ARB_RSC_TCS_STRIDE + UKE_ARB_RSC_TCS_CMD_EN;
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 32U) == UKE_STATUS_HW_FAULT &&
          !set.SleepMask && !set.WakeMask, "rollback after last mask fails");
    rsc.Regs[UKE_ARB_RSC_CONFIG / 4U] = (8U << 27) | (8U << 12);
    CHECK(UkeArbRscProgramSleepSet(&ops, &set, cmds, cmds, 17U) == UKE_STATUS_NO_RESOURCES,
          "respect smaller hardware width");
}

static void TestSleepVotes(void)
{
    UKE_RPMH_AGG agg = {0};
    UKE_ARB_SLEEP_VOTES votes;
    uke_u32 levels[3] = {0U, 0x40U, 0x30U};
    CHECK(UkeArbBuildSleepVotes(&agg, levels, &votes) == UKE_STATUS_NOT_READY, "empty snapshot");
    for (uke_u32 i = 0; i < 7U; ++i) {
        UKE_RPMH_ARC_STATE *arc = &agg.Arc[i];
        arc->Resolved = 1U;
        arc->CmdDbAddr = 0x31000U + i * 4U;
        arc->AuxLevelCount = 3U;
        arc->AuxVlvlLut[1] = 0x40U;
        arc->AuxVlvlLut[2] = 0x100U;
        CHECK(UkeArbBuildSleepVotes(&agg, levels, &votes) != UKE_STATUS_OK || votes.Count == i,
              "binding alone adds no request");
        arc->HwVlvl = 0x100U;
        arc->HwHlvl = 2U;
    }
    agg.Bcm[1].Resolved = 1U;
    agg.Bcm[1].CmdDbAddr = 0x32000U;
    agg.Bcm[1].HwVoteX = 7U;
    agg.Bcm[1].HwVoteY = 23U;
    CHECK(UkeArbBuildSleepVotes(&agg, levels, &votes) == UKE_STATUS_OK && votes.Count == 8U, "active only");
    for (uke_u32 i = 0; i < 7U; ++i) {
        CHECK(votes.Sleep[i].Data == ((i == 1U || i == 2U) ? 1U : 0U) && votes.Wake[i].Data == 2U &&
              votes.Wake[i].Addr == agg.Arc[i].CmdDbAddr, "sleep VLVL mapped and exact wake HLVL");
    }
    CHECK(votes.Sleep[7].Data == 0x40000000U && votes.Wake[7].Data == (0x60000000U | 7U << 14 | 23U),
          "BCM zero bandwidth and exact active bandwidth");
    levels[1] = 0x180U;
    CHECK(UkeArbBuildSleepVotes(&agg, levels, &votes) == UKE_STATUS_OUT_OF_RANGE && !votes.Count,
          "reject floor above active");
    levels[1] = 0U;
    agg.Arc[6].HwHlvl = 3U;
    CHECK(UkeArbBuildSleepVotes(&agg, levels, &votes) == UKE_STATUS_NOT_READY && !votes.Count,
          "reject invalid HLVL without publishing a partial snapshot");
}

typedef struct _MOCK_CLK_HW {
    uke_u32 Regs[UKE_CLK_VOTE_REGS];
    uke_u32 Writes;
} MOCK_CLK_HW;

static uke_u32 MockClkRead(void *ctx, uke_u32 regIdx) { return ((MOCK_CLK_HW *)ctx)->Regs[regIdx]; }
static void MockClkWrite(void *ctx, uke_u32 regIdx, uke_u32 val)
{
    MOCK_CLK_HW *m = (MOCK_CLK_HW *)ctx;
    m->Regs[regIdx] = val;
    m->Writes++;
}

typedef struct _MOCK_RPMH_HW {
    uke_u32 EmitCalls;
    uke_u32 FailEmit;
    uke_u32 LastAddr;
    uke_u32 LastData;
} MOCK_RPMH_HW;

static UKE_STATUS MockRpmhEmit(void *ctx, const UKE_RPMH_CMD *cmds, uke_u32 count)
{
    MOCK_RPMH_HW *m = (MOCK_RPMH_HW *)ctx;
    m->EmitCalls++;
    if (m->EmitCalls == m->FailEmit) return UKE_STATUS_TIMEOUT;
    if (count > 0U) {
        m->LastAddr = cmds[count - 1U].Addr;
        m->LastData = cmds[count - 1U].Data;
    }
    return UKE_STATUS_OK;
}

typedef struct _MOCK_SMMU_HW {
    uke_u32 Gr0[0x1000];
    uke_u32 Gr1[0x1000];
    uke_u32 CbSctlr[UKE_SMMU_MAX_CBS];
    uke_u32 CbFsr[UKE_SMMU_MAX_CBS];
} MOCK_SMMU_HW;

static uke_u32 MockSmmuRdGr0(void *ctx, uke_u32 off) { return ((MOCK_SMMU_HW *)ctx)->Gr0[off / 4U]; }
static void MockSmmuWrGr0(void *ctx, uke_u32 off, uke_u32 val) { ((MOCK_SMMU_HW *)ctx)->Gr0[off / 4U] = val; }
static uke_u32 MockSmmuRdGr1(void *ctx, uke_u32 off) { return ((MOCK_SMMU_HW *)ctx)->Gr1[off / 4U]; }
static void MockSmmuWrGr1(void *ctx, uke_u32 off, uke_u32 val) { ((MOCK_SMMU_HW *)ctx)->Gr1[off / 4U] = val; }
static UKE_STATUS MockSmmuMapCb(void *ctx, uke_u32 cb)
{
    (void)ctx;
    (void)cb;
    return UKE_STATUS_OK;
}
static uke_u32 MockSmmuRdCb(void *ctx, uke_u32 cb, uke_u32 off)
{
    MOCK_SMMU_HW *m = (MOCK_SMMU_HW *)ctx;
    if (off == UKE_SMMU_CB_SCTLR) return m->CbSctlr[cb];
    if (off == UKE_SMMU_CB_FSR) return m->CbFsr[cb];
    return 0U;
}
static void MockSmmuWrCb(void *ctx, uke_u32 cb, uke_u32 off, uke_u32 val)
{
    MOCK_SMMU_HW *m = (MOCK_SMMU_HW *)ctx;
    if (off == UKE_SMMU_CB_SCTLR) m->CbSctlr[cb] = val;
    if (off == UKE_SMMU_CB_FSR) m->CbFsr[cb] = val;
}

static void TestS4ColdResumeReplay(void)
{
    MOCK_CLK_HW clkHw;
    UKE_CLK_HW_OPS clkOps = { &clkHw, MockClkRead, MockClkWrite };
    UKE_CLK_AGG clkAgg;
    MOCK_RPMH_HW rpmhHw;
    UKE_RPMH_HW_OPS rpmhOps = { &rpmhHw, MockRpmhEmit };
    UKE_RPMH_AGG rpmhAgg;
    static MOCK_SMMU_HW smmuHw;
    UKE_SMMU_HW_OPS smmuOps = { &smmuHw, MockSmmuRdGr0, MockSmmuWrGr0, MockSmmuRdGr1, MockSmmuWrGr1, MockSmmuRdCb, MockSmmuWrCb, MockBar, MockSmmuMapCb };
    UKE_SMMU_ALLOC smmuAlloc;
    UKE_SMMU_ALLOC_REQ req;
    uke_u32 clientId = 0U, handleId = 0U, smrIdx = 0U, cbIdx = 0U, extraSmr = 0U;
    uke_u8 shared = 0U;
    uke_u16 lut[3] = { 0x0000U, 0x0040U, 0x0080U };

    /* 1. GCC clock aggregator: cold-boot reset clears HW reg while UnionMask retains bit. */
    memset(&clkHw, 0, sizeof(clkHw));
    clkHw.Regs[0] = 0x00000001U; /* BootMask bit 0 */
    CHECK(UkeClkAggInit(&clkAgg, &clkOps) == UKE_STATUS_OK, "clk agg init");
    CHECK(UkeClkAggVote(&clkAgg, 0U, 0U, 0x00000010U, UKE_TRUE) == UKE_STATUS_OK, "clk vote bit 4");
    CHECK((clkHw.Regs[0] & 0x10U) == 0x10U, "clk hw bit 4 set");
    /* Simulate S4 cold boot clearing HW register to 0 while client did not unvote. */
    clkHw.Regs[0] = 0U;
    CHECK(UkeClkAggVote(&clkAgg, 0U, 0U, 0x00000010U, UKE_TRUE) == UKE_STATUS_OK, "clk re-vote after cold boot");
    CHECK((clkHw.Regs[0] & 0x10U) == 0x10U, "ApplyDelta restores bit 4 even when oldUnion == newUnion");
    clkHw.Regs[0] = 0U;
    CHECK(UkeClkAggReplay(&clkAgg) == UKE_STATUS_OK, "clk replay OK");
    CHECK((clkHw.Regs[0] & 0x10U) == 0x10U, "clk replay restores UnionMask bit 4");

    clkHw.Regs[0] |= 0x81U;
    CHECK(UkeClkAggVote(&clkAgg, 0U, 0U, 1U, UKE_TRUE) == UKE_STATUS_OK &&
          UkeClkAggUnregisterClient(&clkAgg, 0U) == UKE_STATUS_OK && clkHw.Regs[0] == 0x81U,
          "preserve boot and unrelated firmware votes after replay");

    /* 2. RPMh aggregator replay after S4 cold boot. */
    memset(&rpmhHw, 0, sizeof(rpmhHw));
    CHECK(UkeRpmhInit(&rpmhAgg, &rpmhOps) == UKE_STATUS_OK, "rpmh init");
    CHECK(UkeRpmhBindVrmAddr(&rpmhAgg, "smpb2", 0x30100U) == UKE_STATUS_OK, "bind smpb2");
    CHECK(UkeRpmhBindArcAddr(&rpmhAgg, "xo.lvl", 0x31000U, lut, 3U) == UKE_STATUS_OK, "bind xo.lvl");
    CHECK(UkeRpmhBindBcmAddr(&rpmhAgg, "MM0", 0x32000U) == UKE_STATUS_OK, "bind MM0");
    CHECK(UkeRpmhRegisterClient(&rpmhAgg, &clientId) == UKE_STATUS_OK, "register rpmh client");
    CHECK(UkeRpmhVoteVrm(&rpmhAgg, clientId, "smpb2", 1256U, 1U, 7U, 1U) == UKE_STATUS_OK, "vote smpb2");
    CHECK(UkeRpmhVoteArc(&rpmhAgg, clientId, "xo.lvl", 0x0080U) == UKE_STATUS_OK, "vote xo.lvl");
    CHECK(UkeRpmhVoteBcm(&rpmhAgg, clientId, "MM0", 100U, 50U) == UKE_STATUS_OK, "vote MM0");
    rpmhHw.EmitCalls = 0U;
    rpmhHw.FailEmit = 1U;
    CHECK(UkeRpmhReplay(&rpmhAgg) == UKE_STATUS_TIMEOUT, "S4 propagates the first RPMh timeout");
    rpmhHw.EmitCalls = 0U;
    rpmhHw.FailEmit = 0U;
    CHECK(UkeRpmhReplay(&rpmhAgg) == UKE_STATUS_OK, "rpmh replay OK");
    CHECK(rpmhHw.EmitCalls == 3U, "rpmh replay emitted VRM + ARC + BCM batches");

    /* 3. QSMMUv500 allocator replay (primary + extra SID). */
    memset(&smmuHw, 0, sizeof(smmuHw));
    smmuHw.Gr0[UKE_SMMU_GR0_IDR0 / 4U] = 32U;
    smmuHw.Gr0[UKE_SMMU_GR0_IDR1 / 4U] = 32U;
    CHECK(UkeSmmuAllocInit(&smmuAlloc, &smmuOps, 0U) == UKE_STATUS_OK, "smmu init");
    memset(&req, 0, sizeof(req));
    req.ClientId = 1U;
    req.Sid = 0x00A3U;
    req.TransMode = UKE_SMMU_ALLOC_BYPASS_S1_OFF;
    req.CbarAttr = 0x00010000U;
    req.PreferCbHint = 0xFFU;
    CHECK(UkeSmmuAcquire(&smmuAlloc, &req, &handleId, &smrIdx, &cbIdx, &shared) == UKE_STATUS_OK, "smmu acquire");
    CHECK(UkeSmmuBindExtraSid(&smmuAlloc, 1U, handleId, 0x00A4U, 0U, &extraSmr) == UKE_STATUS_OK, "smmu extra sid");
    /* Simulate S4 cold boot wiping GR0/GR1/CB registers. */
    memset(&smmuHw.Gr0, 0, sizeof(smmuHw.Gr0));
    memset(&smmuHw.Gr1, 0, sizeof(smmuHw.Gr1));
    smmuHw.CbSctlr[cbIdx] = 0xFFFFFFFFU;
    CHECK(UkeSmmuReplay(&smmuAlloc) == UKE_STATUS_OK, "smmu replay OK");
    CHECK(smmuHw.Gr1[UKE_SMMU_GR1_CBA2R(cbIdx) / 4U] == 1U &&
          smmuHw.Gr1[UKE_SMMU_GR1_CBAR(cbIdx) / 4U] == 0x00010000U, "smmu replay restored CBA2R/CBAR");
    CHECK(smmuHw.CbSctlr[cbIdx] == 0U, "smmu replay cleared SCTLR for S1-OFF bypass");
    CHECK(smmuHw.Gr0[UKE_SMMU_GR0_S2CR(smrIdx) / 4U] == (UKE_SMMU_S2CR_TYPE_TRANS | cbIdx) &&
          smmuHw.Gr0[UKE_SMMU_GR0_SMR(smrIdx) / 4U] == (UKE_SMMU_SMR_VALID | 0x00A3U), "smmu replay restored primary SMR/S2CR");
    CHECK(smmuHw.Gr0[UKE_SMMU_GR0_S2CR(extraSmr) / 4U] == (UKE_SMMU_S2CR_TYPE_TRANS | cbIdx) &&
          smmuHw.Gr0[UKE_SMMU_GR0_SMR(extraSmr) / 4U] == (UKE_SMMU_SMR_VALID | 0x00A4U), "smmu replay restored extra SMR/S2CR");
}

int main(void)
{
    TestCmdDbParsing();
    TestRscQmpTcsr();
    TestSleepWakeProgramming();
    TestSleepVotes();
    TestMultiSlot();
    TestS4ColdResumeReplay();
    printf("UKE_SOC_ARB_HOST_TEST=%s (pass=%d fail=%d)\n",
           (g_fail == 0) ? "PASS" : "FAIL", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
