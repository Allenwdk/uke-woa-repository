// SPDX-License-Identifier: MIT
#pragma once

#include "uke_wpss_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Gate F2b WPSS Power / APPS RSC v3.2 AMC / CmdDb ARC+VRM / AOSS QMP module.
 * Pure-C implementation compilable in both x64 host-test (/std:c11 /W4 /WX)
 * and ARM64 KMDF (/kernel /W4 /WX) builds.
 *
 * Backed by Xiaomi Pad 7 (SM7675 / xiaomi-uke):
 *   - Spec 01 Sec 1.1..1.4 & Sec 4.4
 *   - Live Gate F2a silicon telemetry (gate-f2a-live-verified.json)
 */

/* APPS RSC v3.x register constants (drv-2 @ 0x17A20000) */
#define UKE_RSC_REG_IRQ_CLEAR           0x0D08U
#define UKE_RSC_ACTIVE_TCS_FIRST        3U
#define UKE_RSC_ACTIVE_TCS_SECOND       4U
#define UKE_RSC_MAX_CMDS_PER_TCS        16U
#define UKE_RSC_CMD_STRIDE              0x0018U
#define UKE_RSC_V3_CMD_MSGID_OFF        0x0034U
#define UKE_RSC_V3_CMD_ADDR_OFF         0x0038U
#define UKE_RSC_V3_CMD_DATA_OFF         0x003CU
#define UKE_RSC_V3_CMD_STATUS_OFF       0x0040U
#define UKE_RSC_V3_CMD_RESP_DATA_OFF    0x0044U

#define UKE_RSC_AMC_MODE_ENABLE         (1U << 16)
#define UKE_RSC_AMC_MODE_TRIGGER        (1U << 24)
#define UKE_RSC_STATUS_IDLE_BIT         (1U << 0)
#define UKE_RSC_CMD_MSGID_WRITE_RESP    0x00010108U /* write + MSGID_RESP_REQ + 8B */

/* VRM parameter offsets from CmdDb VRM base address (Spec 01 Sec 1.3B) */
#define UKE_VRM_REG_VOLTAGE_MV          0x0000U
#define UKE_VRM_REG_ENABLE              0x0004U
#define UKE_VRM_REG_MODE                0x0008U
#define UKE_VRM_REG_HEADROOM_MV         0x000CU

/* Pad 7 WCN6750 VRM & ARC target parameters (Spec 01 Sec 1.3 + live Gate F2a) */
#define UKE_VRM_SMPB1_MV                1856U       /* vdd-1.8-xo  (0x740, need_unvote=0) */
#define UKE_VRM_SMPB2_MV                1256U       /* vdd-1.3-rfa (0x4E8, mode=3, need_unvote=0) */
#define UKE_VRM_SMPB2_MODE_RET          3U          /* PMIC5 FTSMPS RET mode */
#define UKE_VRM_SMPB2_MODE_HPM          7U          /* PMIC5 FTSMPS HPM (fast, DT qcom,init-mode=1) */
#define UKE_VRM_SMPB3_MV                968U        /* vdd-cx-mx   (0x3C8, need_unvote=1) */
#define UKE_ARC_VLVL_TURBO              0x0180U     /* cx.lvl -> hlvl 7, mx.lvl -> hlvl 8 */
#define UKE_ARC_VLVL_XO_ON              0x0080U     /* xo.lvl -> hlvl 3 */
#define UKE_CPR_S3B_MIN_MV              950U        /* icnss_update_cpr_info floor (0x3B6) */

/* AOSS QMP constants (0x0C300000, IPCC client=0, sig=0 -> doorbell 0x00000000) */
#define UKE_QMP_STATE_CONNECTED         0x0000FFFFU
#define UKE_QMP_STATE_DISCONNECTED      0xFFFF0000U
#define UKE_QMP_MSG_LEN_BYTES           64U         /* 0x40 zero-padded JSON */
#define UKE_QMP_MIN_MBOX_SIZE           (UKE_QMP_MSG_LEN_BYTES + 4U)
#define UKE_QMP_IPCC_CLIENT_AOP         0x0000U
#define UKE_QMP_IPCC_SIG_AOP            0x0000U
#define UKE_IPCC_REG_SEND_ID            0x000CU

/* Strict bounded poll timeouts (Spec 01 Sec 1.4 & 4.3; NEVER spin unbounded) */
#define UKE_PWR_RSC_TIMEOUT_MS          1000U
#define UKE_PWR_QMP_TIMEOUT_MS          1000U
#define UKE_PWR_POLL_STEP_US            50U

/* Status codes returned by UkePower* APIs (0 = success) */
#define UKE_PWR_OK                      0U
#define UKE_PWR_ERR_INVALID_PARAM       1U
#define UKE_PWR_ERR_CMDDB_INVALID       2U
#define UKE_PWR_ERR_CMDDB_MISSING_KEY   3U
#define UKE_PWR_ERR_CMDDB_BAD_SLV       4U
#define UKE_PWR_ERR_ARC_VLVL_NOT_FOUND  5U
#define UKE_PWR_ERR_RSC_NOT_MAPPED      6U
#define UKE_PWR_ERR_RSC_BAD_VERSION     7U
#define UKE_PWR_ERR_RSC_BUSY            8U
#define UKE_PWR_ERR_RSC_TIMEOUT         9U
#define UKE_PWR_ERR_QMP_NOT_MAPPED      10U
#define UKE_PWR_ERR_QMP_BAD_DESC        11U
#define UKE_PWR_ERR_QMP_LINK_TIMEOUT    12U
#define UKE_PWR_ERR_QMP_CH_TIMEOUT      13U
#define UKE_PWR_ERR_QMP_BUSY            14U
#define UKE_PWR_ERR_QMP_TX_TIMEOUT      15U
#define UKE_PWR_ERR_QMP_BAD_JSON        16U
#define UKE_PWR_ERR_IPCC_NOT_MAPPED     17U
#define UKE_PWR_ERR_BUSY                18U

/* Bit positions match UKE_WPSS_F2B_POWER_REPORT. */
#define UKE_PWR_ARC_XO                  (1U << 0)
#define UKE_PWR_ARC_CX                  (1U << 1)
#define UKE_PWR_ARC_MX                  (1U << 2)
#define UKE_PWR_ARC_ALL                 (UKE_PWR_ARC_XO | UKE_PWR_ARC_CX | UKE_PWR_ARC_MX)
#define UKE_PWR_VRM_SMPB3               (1U << 0)
#define UKE_PWR_VRM_SMPB1               (1U << 1)
#define UKE_PWR_VRM_SMPB2               (1U << 2)
#define UKE_PWR_VRM_ALL                 (UKE_PWR_VRM_SMPB3 | UKE_PWR_VRM_SMPB1 | UKE_PWR_VRM_SMPB2)

typedef struct _UKE_RSC_CMD {
    UINT32 Addr;
    UINT32 Data;
} UKE_RSC_CMD;

/*
 * Platform callbacks for testable pure-C execution.
 *   DelayUs   : busy-wait or sleep for at least Microseconds (required for live HW;
 *               if NULL in host tests, virtual time advances by UKE_PWR_POLL_STEP_US).
 *   GetTimeUs : optional monotonic microsecond clock; if NULL, elapsed time is
 *               tracked strictly via DelayUs increments so timeouts ALWAYS fire.
 *   IpccKick  : optional IPCC doorbell override; if NULL, writes directly to
 *               IpccBase + 0x0C ((ClientId << 16) | SignalId).
 */
typedef struct _UKE_POWER_OPS {
    void   (*DelayUs)(void *UserCtx, UINT32 Microseconds);
    UINT64 (*GetTimeUs)(void *UserCtx);
    void   (*IpccKick)(void *UserCtx, UINT16 ClientId, UINT16 SignalId);
    void   *UserCtx;
} UKE_POWER_OPS;

typedef struct _UKE_POWER_DIAG {
    UINT32 LastError;
    UINT32 LastStep;
    UINT32 RscId;
    UINT32 RscTcsUsed;
    UINT32 RscCmdCount;
    UINT32 RscIrqStatusRead;
    UINT32 RscTcsStatusRead;
    UINT32 RscCmdStatus[4];
    UINT32 QmpMboxOffset;
    UINT32 QmpMboxSize;
    UINT32 QmpUcoreLink;
    UINT32 QmpUcoreLinkAck;
    UINT32 QmpUcoreCh;
    UINT32 QmpUcoreChAck;
    UINT32 CprEffectiveMv;
} UKE_POWER_DIAG;

typedef struct _UKE_POWER_CTX {
    const volatile UINT8 *CmdDbBase;
    UINT32                CmdDbSize;
    volatile UINT8       *RscBase;
    UINT32                RscSize;
    volatile UINT8       *QmpBase;
    UINT32                QmpSize;
    volatile UINT8       *IpccBase;
    UINT32                IpccSize;

    UKE_POWER_OPS         Ops;
    UINT32                PreferredTcsIdx; /* 3 or 4 (default 3) */
    UINT32                RscTimeoutMs;    /* clamped to [1..1000] */
    UINT32                QmpTimeoutMs;    /* clamped to [1..1000] */

    /* Resolved CmdDb addresses & ARC hardware levels */
    UINT32                CmdDbResolved;
    UINT32                CxAddr;
    UINT32                MxAddr;
    UINT32                XoAddr;
    UINT32                CxTurboHlvl;
    UINT32                MxTurboHlvl;
    UINT32                XoOnHlvl;
    UINT32                Smpb1Addr;
    UINT32                Smpb2Addr;
    UINT32                Smpb3Addr;

    /* Resolved QMP mailbox geometry & state */
    UINT32                QmpOpened;
    UINT32                QmpMboxOffset;
    UINT32                QmpMboxSize;

    /* Live vote tracking for safe unwind/handover/shutdown */
    UINT32                VrmVotedMask;
    UINT32                ProxyVotedMask;
    UINT32                QmpLoadStateOn;

    void                 *ArbSession; /* Kernel-mode PUKE_ARB_CLIENT_SESSION */

    UKE_POWER_DIAG        Diag;
} UKE_POWER_CTX;

/* Initialize context with MMIO pointers and platform ops (zeroes state, sets defaults) */
void UkePowerCtxInit(
    UKE_POWER_CTX *ctx,
    const volatile UINT8 *cmdDbBase,
    UINT32 cmdDbSize,
    volatile UINT8 *rscBase,
    UINT32 rscSize,
    volatile UINT8 *qmpBase,
    UINT32 qmpSize,
    volatile UINT8 *ipccBase,
    UINT32 ipccSize,
    const UKE_POWER_OPS *ops
);

/* Dynamically resolve ARC hlvl index from a CmdDb entry's 16-entry UINT16 vlvl[] LUT */
UINT32 UkePowerLookupArcHlvl(
    const UKE_CMDDB_ENTRY *entry,
    UINT16 targetVlvl,
    UINT32 *outHlvl
);

/* Resolve cx.lvl, mx.lvl, xo.lvl, smpb1, smpb2, smpb3 dynamically from CmdDb */
UINT32 UkePowerInitFromCmdDb(UKE_POWER_CTX *ctx);

/*
 * Build ordered VRM RSC command batch:
 *   enable != 0 -> [mv, (optional mode), en=1] (en=1 strictly LAST!)
 *   enable == 0 -> [en=0, mv=0]                (en=0 strictly FIRST!)
 */
UINT32 UkePowerBuildVrmBatch(
    UINT32 vrmBaseAddr,
    UINT32 mv,
    UINT32 hasMode,
    UINT32 mode,
    UINT32 enable,
    UKE_RSC_CMD outCmds[3],
    UINT32 *outCount
);

/* Send synchronous AMC write batch on APPS RSC drv-2 (TCS 3 or 4, MSGID=0x00010108) */
UINT32 UkePowerRscSendAmcBatch(
    UKE_POWER_CTX *ctx,
    const UKE_RSC_CMD *cmds,
    UINT32 cmdCount
);

/* Synchronous arbiter transport. The host suite links the same RPMh
 * aggregator as uke-soc-arb to exercise vote withdrawal and rollback. */
UINT32 UkePowerRscVoteVrm(
    UKE_POWER_CTX *ctx,
    UINT32 vrmBaseAddr,
    UINT32 mv,
    UINT32 hasMode,
    UINT32 mode,
    UINT32 enable
);

/* Vote a single ARC rail to a hardware level (hlvl) */
UINT32 UkePowerRscVoteArc(
    UKE_POWER_CTX *ctx,
    UINT32 arcBaseAddr,
    UINT32 hlvl
);

static inline int UkePowerHasVotes(const UKE_POWER_CTX *ctx)
{
    return ctx->ProxyVotedMask != 0U || ctx->VrmVotedMask != 0U || ctx->QmpLoadStateOn != 0U;
}

/* Release PAS proxy votes at confirmed handover or during shutdown. */
UINT32 UkePowerProxyArcOff(UKE_POWER_CTX *ctx);

/* AOSS QMP channel open & 64-byte zero-padded JSON TX */
UINT32 UkePowerQmpOpen(UKE_POWER_CTX *ctx);
UINT32 UkePowerQmpSendJson(UKE_POWER_CTX *ctx, const char *jsonStr);
UINT32 UkePowerQmpLoadState(UKE_POWER_CTX *ctx, UINT32 enableOn);

/* Pure helper formatting "{class: wlan_pdc, res: s3b.v, upval: <max(mv,950)>}" into 64B */
UINT32 UkePowerFormatCprJson(
    UINT32 fwCprMv,
    char outBuf[UKE_QMP_MSG_LEN_BYTES],
    UINT32 *outEffectiveMv
);

/* Send AOSS QMP wlan_pdc s3b.v CPR update (clamping to >= 950 mV) */
UINT32 UkePowerQmpUpdateCpr(
    UKE_POWER_CTX *ctx,
    UINT32 fwCprMv,
    UINT32 *outEffectiveMv
);

/* Full Gate F2b pre-boot Power-ON & clean Power-OFF sequences (Spec 01 Sec 4.4) */
UINT32 UkePowerWpssOn(UKE_POWER_CTX *ctx);
UINT32 UkePowerWpssOff(UKE_POWER_CTX *ctx);

#ifdef __cplusplus
}
#endif
