// SPDX-License-Identifier: MIT
#pragma once

/*
 * Public versioned kernel DRIVER_INTERFACEs exposed by uke-soc-arb.sys
 * for shared SM7675 SoC resources (RPMh/VRM/ARC/BCM, apps_smmu, GCC APCS
 * branch/PLL votes, AOSS QMP mailbox, TCSR HW Spinlock 3).
 *
 * Governance invariants:
 *   - uke-ufs NEVER depends on or calls uke-soc-arb.sys (ADR-003).
 *   - Global lock order: QMP(1) -> RSC(2) -> SMMU(3) -> CLK(4) -> TCSR3(5).
 *   - QMP / RSC / SMMU require PASSIVE_LEVEL; CLK / TCSR3 support <= DISPATCH_LEVEL.
 *   - UnregisterClient automatically unwinds VRM/ARC/BCM/CLK votes (respecting
 *     AlwaysOnProxy) and enforces ADR-005 DMA quarantine on unconfirmed SMMU stops.
 */

#include <ntddk.h>

/* Device interface published by uke-soc-arb.sys */
/* {554B4501-534F-4341-5242-000000000001} */
DEFINE_GUID(
    GUID_DEVINTERFACE_UKE_SOC_ARB,
    0x554B4501U, 0x534FU, 0x4341U, 0x52U, 0x42U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x01U
);

/* Direct kernel QUERY_INTERFACE GUIDs */
/* {554B4501-534F-4341-5242-000000000010} */
DEFINE_GUID(
    GUID_UKE_SOC_ARB_INTERFACE,
    0x554B4501U, 0x534FU, 0x4341U, 0x52U, 0x42U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x10U
);

#define UKE_SOC_ARB_INTERFACE_VERSION 1U

typedef UINT32 UKE_ARB_CLIENT_HANDLE;
typedef UINT32 UKE_ARB_SMMU_HANDLE;

#define UKE_ARB_INVALID_CLIENT 0U
#define UKE_ARB_INVALID_SMMU   0U

/* Typed GCC APCS vote register domains */
typedef enum _UKE_GCC_VOTE_REG {
    UKE_GCC_VOTE_REG_BRANCH_1 = 0, /* 0x00152008 GCC_APCS_CLOCK_BRANCH_ENA_VOTE_1 */
    UKE_GCC_VOTE_REG_BRANCH_2 = 1, /* 0x00152010 GCC_APCS_CLOCK_BRANCH_ENA_VOTE_2 */
    UKE_GCC_VOTE_REG_PLL      = 2  /* 0x00152020 GCC_APCS_GPLL_ENA_VOTE */
} UKE_GCC_VOTE_REG;

/* SMMU translation modes for 7-invariant sharing validation (ADR-006) */
typedef enum _UKE_SMMU_TRANS_MODE {
    UKE_SMMU_MODE_BYPASS_S1_OFF = 0, /* Stage-1 disabled (SCTLR.M=0) bypass CB */
    UKE_SMMU_MODE_STAGE1_LPAE   = 1  /* Stage-1 ARMv8 LPAE translation CB */
} UKE_SMMU_TRANS_MODE;

typedef struct _UKE_ARB_VRM_VOTE {
    const char *RailName;     /* CmdDb VRM name (e.g. "smpb2", "ldob7", "bobb1") */
    UINT32      VoltageMv;    /* Unsigned mV, validated against rail [MinMv, MaxMv] */
    UINT8       HasMode;      /* 1 if requesting mode, 0 to omit */
    UINT8       Mode;         /* PMIC5 HW mode code (allowlisted per PMIC class!) */
    UINT8       Enable;       /* 1=ON, 0=OFF (AlwaysOnProxy rails never emit EN=0) */
    UINT8       Reserved;
} UKE_ARB_VRM_VOTE;

typedef struct _UKE_ARB_SMMU_REQ {
    UINT16              Sid;           /* 15-bit Stream ID */
    UINT16              SidMask;       /* SMR mask bits (exact match required for sharing) */
    UKE_SMMU_TRANS_MODE TransMode;     /* Invariant 1 */
    UINT64              IovaBase;      /* Invariant 2: IOVA window base */
    UINT64              IovaSize;      /* Invariant 2: IOVA window length */
    UINT32              CbarAttr;      /* Invariant 3: CBAR type/VMID/security attr */
    UINT32              MairAttr;      /* Invariant 5: MAIR cache coherency attr */
    UINT32              TlbDomain;     /* Invariant 6: TLB invalidation domain */
    UINT8               AllowShare;    /* 1 to share CB if all 7 invariants match */
    UINT8               PreferCbHint;  /* 0xFF = auto; else hint (never steals active CB!) */
    UINT8               AllowReuseExisting; /* 1 to adopt pre-existing UEFI SMR/CB */
    UINT8               Reserved;
} UKE_ARB_SMMU_REQ;

typedef struct _UKE_ARB_SMMU_GRANT {
    UKE_ARB_SMMU_HANDLE Handle;
    UINT32              SmrIdx;
    UINT32              CbIdx;
    UINT64              CbPhysBase;    /* Physical base of CB register bank */
    UINT8               Shared;        /* 1 if joined existing compatible CB */
    UINT8               Reserved[3];
} UKE_ARB_SMMU_GRANT;

typedef struct _UKE_ARB_DIAG_STATS {
    UINT32 ActiveClients;
    UINT32 VrmVoteOps;
    UINT32 ArcVoteOps;
    UINT32 BcmVoteOps;
    UINT32 SmmuActiveHandles;
    UINT32 SmmuQuarantinedCbs;
    UINT64 SmmuQuarantinedBytes;
    UINT32 ClkVoteMask[3];
    UINT32 QmpMsgCount;
    UINT32 Tcsr3AcquireCount;
} UKE_ARB_DIAG_STATS;

/* --- Client registration & lifecycle --- */
typedef NTSTATUS (*PFN_UKE_ARB_REGISTER_CLIENT)(
    _In_ PVOID Context,
    _In_ const GUID *ClientGuid,
    _In_z_ const char *ClientName,
    _In_ UINT32 RequestedVersion,
    _Out_ UKE_ARB_CLIENT_HANDLE *OutClient
);

typedef NTSTATUS (*PFN_UKE_ARB_UNREGISTER_CLIENT)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ BOOLEAN DmaConfirmedStopped
);

/* --- RPMh (VRM / ARC / BCM / raw CmdDb lookup) -- PASSIVE_LEVEL --- */
typedef NTSTATUS (*PFN_UKE_ARB_VOTE_VRM)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ const UKE_ARB_VRM_VOTE *Vote
);

typedef NTSTATUS (*PFN_UKE_ARB_VOTE_ARC)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_z_ const char *ArcName,
    _In_ UINT32 MinVlvl
);

typedef NTSTATUS (*PFN_UKE_ARB_VOTE_BCM)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_z_ const char *BcmName,
    _In_ UINT32 VoteX,
    _In_ UINT32 VoteY
);

typedef NTSTATUS (*PFN_UKE_ARB_CMDDB_LOOKUP)(
    _In_ PVOID Context,
    _In_z_ const char *Name,
    _Out_ PUINT32 OutAddr,
    _Out_ PUINT32 OutSlvId
);

typedef NTSTATUS (*PFN_UKE_ARB_VOTE_VRM_BY_ADDR)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UINT32 CmdDbAddr,
    _In_ UINT32 VoltageMv,
    _In_ UINT8 HasMode,
    _In_ UINT8 Mode,
    _In_ UINT8 Enable
);

typedef NTSTATUS (*PFN_UKE_ARB_VOTE_ARC_HLVL_BY_ADDR)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UINT32 CmdDbAddr,
    _In_ UINT32 MinHlvl
);

typedef NTSTATUS (*PFN_UKE_ARB_VOTE_BCM_BY_ADDR)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UINT32 CmdDbAddr,
    _In_ UINT32 VoteX,
    _In_ UINT32 VoteY
);

/* --- apps_smmu (0x15000000) -- PASSIVE_LEVEL --- */
typedef NTSTATUS (*PFN_UKE_ARB_SMMU_ACQUIRE)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ const UKE_ARB_SMMU_REQ *Req,
    _Out_ UKE_ARB_SMMU_GRANT *OutGrant
);

typedef NTSTATUS (*PFN_UKE_ARB_SMMU_BIND_EXTRA_SID)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UKE_ARB_SMMU_HANDLE PrimaryHandle,
    _In_ UINT16 ExtraSid,
    _In_ UINT16 ExtraSidMask,
    _Out_ PUINT32 OutExtraSmrIdx
);

typedef NTSTATUS (*PFN_UKE_ARB_SMMU_RELEASE)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UKE_ARB_SMMU_HANDLE SmmuHandle,
    _In_ BOOLEAN DmaConfirmedStopped,
    _In_ UINT64 QuarantinedBytesIfUnstopped
);

typedef NTSTATUS (*PFN_UKE_ARB_SMMU_TLBI_SYNC)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UKE_ARB_SMMU_HANDLE SmmuHandle
);

/* --- GCC APCS Branch/PLL Votes -- <= DISPATCH_LEVEL --- */
typedef NTSTATUS (*PFN_UKE_ARB_CLK_VOTE)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UKE_GCC_VOTE_REG RegDomain,
    _In_ UINT32 BitMask,
    _In_ BOOLEAN Enable
);

/* --- AOSS QMP Mailbox (PASSIVE_LEVEL) & TCSR HW Spinlock 3 (<= DISPATCH_LEVEL) --- */
typedef NTSTATUS (*PFN_UKE_ARB_QMP_SEND)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_reads_bytes_(JsonLen) const char *JsonMsg,
    _In_ UINT32 JsonLen,
    _In_ UINT32 TimeoutMs
);

typedef NTSTATUS (*PFN_UKE_ARB_TCSR3_LOCK)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UINT32 TimeoutUs,
    _Out_ PUINT8 OutSavedIrql
);

typedef VOID (*PFN_UKE_ARB_TCSR3_UNLOCK)(
    _In_ PVOID Context,
    _In_ UKE_ARB_CLIENT_HANDLE Client,
    _In_ UINT8 SavedIrql
);

typedef NTSTATUS (*PFN_UKE_ARB_GET_STATS)(
    _In_ PVOID Context,
    _Out_ UKE_ARB_DIAG_STATS *OutStats
);

typedef struct _UKE_SOC_ARB_INTERFACE {
    INTERFACE                     InterfaceHeader;
    PFN_UKE_ARB_REGISTER_CLIENT   RegisterClient;
    PFN_UKE_ARB_UNREGISTER_CLIENT UnregisterClient;
    PFN_UKE_ARB_VOTE_VRM          VoteVrm;
    PFN_UKE_ARB_VOTE_ARC          VoteArc;
    PFN_UKE_ARB_VOTE_BCM          VoteBcm;
    PFN_UKE_ARB_CMDDB_LOOKUP           CmdDbLookup;
    PFN_UKE_ARB_VOTE_VRM_BY_ADDR       VoteVrmByAddr;
    PFN_UKE_ARB_VOTE_ARC_HLVL_BY_ADDR  VoteArcHlvlByAddr;
    PFN_UKE_ARB_VOTE_BCM_BY_ADDR       VoteBcmByAddr;
    PFN_UKE_ARB_SMMU_ACQUIRE           SmmuAcquire;
    PFN_UKE_ARB_SMMU_BIND_EXTRA_SID    SmmuBindExtraSid;
    PFN_UKE_ARB_SMMU_RELEASE           SmmuRelease;
    PFN_UKE_ARB_SMMU_TLBI_SYNC    SmmuTlbiSync;
    PFN_UKE_ARB_CLK_VOTE          ClkVote;
    PFN_UKE_ARB_QMP_SEND          QmpSend;
    PFN_UKE_ARB_TCSR3_LOCK        Tcsr3Lock;
    PFN_UKE_ARB_TCSR3_UNLOCK      Tcsr3Unlock;
    PFN_UKE_ARB_GET_STATS         GetStats;
} UKE_SOC_ARB_INTERFACE, *PUKE_SOC_ARB_INTERFACE;
