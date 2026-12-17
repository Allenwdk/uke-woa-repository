// SPDX-License-Identifier: MIT
#include <string.h>
#include "uke_wpss_test.h"

#define CHECK_POWER(expr) CHECK((expr), #expr)

/* Use the production arbiter's aggregation, floor and rollback rules.
 * Only its final AMC transport is simulated by the host RSC fixture. */
static UKE_STATUS Emit(void *context, const UKE_RPMH_CMD *commands, uke_u32 count)
{
    UKE_POWER_CTX *power = (UKE_POWER_CTX *)context;
    UKE_TEST_ARBITER *arb = (UKE_TEST_ARBITER *)power->ArbSession;
    UKE_RSC_CMD batch[3];
    CHECK_POWER(count > 0U && count <= 3U);
    for (UINT32 i = 0U; i < count; ++i) {
        /* No physical rail-off write is legal for these six resources. */
        CHECK_POWER(commands[i].Data != 0U);
        batch[i].Addr = commands[i].Addr;
        batch[i].Data = commands[i].Data;
    }
    if (arb->FailAddress == commands[0].Addr) {
        arb->FailAddress = 0U;
        return UKE_STATUS_HW_FAULT;
    }
    return UkePowerRscSendAmcBatch(power, batch, count) == UKE_PWR_OK ?
        UKE_STATUS_OK : UKE_STATUS_HW_FAULT;
}

void UkeTestAttachArbiter(UKE_POWER_CTX *power, UKE_TEST_ARBITER *arb)
{
    static const char *const arcs[] = { "xo.lvl", "cx.lvl", "mx.lvl" };
    UKE_RPMH_HW_OPS ops = { power, Emit };
    memset(arb, 0, sizeof(*arb));
    power->ArbSession = arb;
    CHECK_POWER(UkePowerInitFromCmdDb(power) == UKE_PWR_OK);
    CHECK_POWER(UkeRpmhInit(&arb->Agg, &ops) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhRegisterClient(&arb->Agg, &arb->Client) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhBindVrmAddr(&arb->Agg, "smpb1", power->Smpb1Addr) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhBindVrmAddr(&arb->Agg, "smpb2", power->Smpb2Addr) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhBindVrmAddr(&arb->Agg, "smpb3", power->Smpb3Addr) == UKE_STATUS_OK);
    for (UINT32 i = 0U; i < 3U; ++i) {
        UKE_CMDDB_ENTRY entry;
        UINT16 lut[16];
        CHECK_POWER(UkeCmdDbLookup(power->CmdDbBase, power->CmdDbSize, arcs[i], &entry) == UKE_CMDDB_ERR_NONE);
        CHECK_POWER(entry.Found && entry.AuxLen <= sizeof(lut));
        memcpy(lut, entry.AuxData, entry.AuxLen);
        CHECK_POWER(UkeRpmhBindArcAddr(&arb->Agg, arcs[i], entry.Addr, lut, entry.AuxLen / 2U) == UKE_STATUS_OK);
    }
}

/* These are the host implementations of the two arbiter calls declared
 * in uke_wpss_power.h. Count attempted withdrawals, including failures. */
UINT32 UkePowerRscVoteArc(UKE_POWER_CTX *ctx, UINT32 addr, UINT32 hlvl)
{
    UKE_TEST_ARBITER *arb = (UKE_TEST_ARBITER *)ctx->ArbSession;
    const char *name = UkeRpmhFindArcNameByAddr(&arb->Agg, addr);
    CHECK_POWER(name != NULL);
    if (!hlvl) {
        ++arb->ReleaseCalls;
        if (arb->FailRelease == addr) {
            arb->FailRelease = 0U;
            return UKE_PWR_ERR_RSC_TIMEOUT;
        }
    }
    return UkeRpmhVoteArcHlvl(&arb->Agg, arb->Client, name, hlvl) == UKE_STATUS_OK ?
        UKE_PWR_OK : UKE_PWR_ERR_RSC_TIMEOUT;
}

UINT32 UkePowerRscVoteVrm(UKE_POWER_CTX *ctx, UINT32 addr, UINT32 mv,
    UINT32 hasMode, UINT32 mode, UINT32 enable)
{
    UKE_TEST_ARBITER *arb = (UKE_TEST_ARBITER *)ctx->ArbSession;
    const char *name = UkeRpmhFindVrmNameByAddr(&arb->Agg, addr);
    CHECK_POWER(name != NULL);
    if (!enable) {
        CHECK_POWER(!mv && !hasMode && !mode);
        ++arb->ReleaseCalls;
        if (arb->FailRelease == addr) {
            arb->FailRelease = 0U;
            return UKE_PWR_ERR_RSC_TIMEOUT;
        }
    }
    return UkeRpmhVoteVrm(&arb->Agg, arb->Client, name, mv, (UINT8)hasMode,
        (UINT8)mode, (UINT8)enable) == UKE_STATUS_OK ? UKE_PWR_OK : UKE_PWR_ERR_RSC_TIMEOUT;
}

static void CheckReleased(const UKE_TEST_ARBITER *arb)
{
    for (UINT32 i = 0U; i < 3U; ++i) {
        CHECK_POWER(!arb->Agg.Arc[i].ClientVlvl[arb->Client]);
        CHECK_POWER(!arb->Agg.Vrm[i].Votes[arb->Client].Active);
        CHECK_POWER(arb->Agg.Vrm[i].HwEnabled);
    }
}

void UkeTestPowerLifecycle(UKE_POWER_CTX *power)
{
    UKE_TEST_ARBITER *arb = (UKE_TEST_ARBITER *)power->ArbSession;
    const UINT32 order[] = { power->Smpb3Addr, power->Smpb1Addr, power->Smpb2Addr,
                             power->XoAddr, power->CxAddr, power->MxAddr };
    volatile UINT8 *rsc = power->RscBase;
    UINT32 other;
    UINT32 before;
    CheckReleased(arb);

    /* Cold boot, D0 resume and SSR all use the same power transaction. */
    for (UINT32 cycle = 0U; cycle < 3U; ++cycle) {
        before = arb->ReleaseCalls;
        CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_OK);
        CHECK_POWER(power->ProxyVotedMask == UKE_PWR_ARC_ALL && power->VrmVotedMask == UKE_PWR_VRM_ALL);
        CHECK_POWER(arb->Agg.Arc[0].HwVlvl == UKE_ARC_VLVL_XO_ON);
        CHECK_POWER(arb->Agg.Arc[1].HwVlvl == UKE_ARC_VLVL_TURBO);
        CHECK_POWER(arb->Agg.Arc[2].HwVlvl == UKE_ARC_VLVL_TURBO);
        CHECK_POWER(UkePowerProxyArcOff(power) == UKE_PWR_OK);
        CHECK_POWER(arb->Agg.Arc[0].HwVlvl == 0x80U);
        CHECK_POWER(arb->Agg.Arc[1].HwVlvl == 0x40U && arb->Agg.Arc[2].HwVlvl == 0x40U);
        CHECK_POWER(!power->ProxyVotedMask && power->VrmVotedMask == UKE_PWR_VRM_ALL && power->QmpLoadStateOn);
        CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_ERR_BUSY);
        CHECK_POWER(UkePowerProxyArcOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 3U);
        /* H2: even with no RSC mapping we can retire all three WCN votes.
         * AlwaysOnProxy must not emit EN=0 on any shared supply. */
        power->RscBase = NULL;
        CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_OK && !UkePowerHasVotes(power));
        CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 6U);
        power->RscBase = rsc;
        CheckReleased(arb);
    }

    CHECK_POWER(UkeRpmhRegisterClient(&arb->Agg, &other) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhVoteArc(&arb->Agg, other, "cx.lvl", 0x100U) == UKE_STATUS_OK);
    CHECK_POWER(UkeRpmhVoteVrm(&arb->Agg, other, "smpb3", 984U, 0U, 0U, 1U) == UKE_STATUS_OK);
    CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_OK);
    before = arb->ReleaseCalls;
    arb->FailAddress = power->CxAddr;
    CHECK_POWER(UkePowerProxyArcOff(power) == UKE_PWR_ERR_RSC_TIMEOUT);
    CHECK_POWER(power->ProxyVotedMask == UKE_PWR_ARC_CX && arb->ReleaseCalls == before + 3U);
    CHECK_POWER(arb->Agg.Arc[1].ClientVlvl[arb->Client] == UKE_ARC_VLVL_TURBO);
    CHECK_POWER(UkePowerProxyArcOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 4U);
    CHECK_POWER(arb->Agg.Arc[1].HwVlvl == 0x100U && arb->Agg.Arc[2].HwVlvl == 0x40U);
    arb->FailAddress = power->Smpb3Addr;
    CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_ERR_RSC_TIMEOUT);
    CHECK_POWER(power->VrmVotedMask == UKE_PWR_VRM_SMPB3 && arb->ReleaseCalls == before + 7U);
    CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_ERR_BUSY);
    CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 8U);
    CHECK_POWER(arb->Agg.Vrm[2].HwVoltageMv == 984U && arb->Agg.Vrm[2].Votes[other].Active);
    CheckReleased(arb);
    CHECK_POWER(UkeRpmhUnregisterClient(&arb->Agg, other) == UKE_STATUS_OK);

    /* Every acquisition failure must unwind exactly the successful prefix. */
    for (UINT32 i = 0U; i < 6U; ++i) {
        before = arb->ReleaseCalls;
        arb->FailAddress = order[i];
        CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_ERR_RSC_TIMEOUT);
        CHECK_POWER(!UkePowerHasVotes(power) && arb->ReleaseCalls == before + i);
        CheckReleased(arb);
    }

    arb->FailAddress = power->MxAddr;
    arb->FailRelease = power->CxAddr;
    CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_ERR_RSC_TIMEOUT);
    CHECK_POWER(power->ProxyVotedMask == UKE_PWR_ARC_CX && !power->VrmVotedMask && !power->QmpLoadStateOn);
    CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_ERR_BUSY);
    before = arb->ReleaseCalls;
    CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 1U);
    CheckReleased(arb);

    /* Missing handover or failed PAS authentication: shutdown owns all votes. */
    CHECK_POWER(UkePowerWpssOn(power) == UKE_PWR_OK);
    before = arb->ReleaseCalls;
    CHECK_POWER(UkePowerWpssOff(power) == UKE_PWR_OK && arb->ReleaseCalls == before + 6U);
    CheckReleased(arb);
}
