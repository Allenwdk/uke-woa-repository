// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
typedef UINT8  uke_u8;
typedef UINT16 uke_u16;
typedef UINT32 uke_u32;
typedef UINT64 uke_u64;
#else
#include <stdint.h>
typedef uint8_t  uke_u8;
typedef uint16_t uke_u16;
typedef uint32_t uke_u32;
typedef uint64_t uke_u64;
#endif

/*
 * SM7675 SPMI PMIC Arbiter v7 hardware definitions (verified from uefi 48 SPMI DXE
 * and uke-cliffs7-board.dts qcom,spmi@c42d000).
 */
#define UKE_SPMI_PHYS_CORE                  0x0C400000ULL
#define UKE_SPMI_SPAN_CORE                  0x00003000U
#define UKE_SPMI_PHYS_CNFG                  0x0C42D000ULL
#define UKE_SPMI_SPAN_CNFG                  0x00004000U
#define UKE_SPMI_PHYS_OBSRVR                0x0C440000ULL
#define UKE_SPMI_SPAN_OBSRVR                0x00080000U
#define UKE_SPMI_SPAN_OBSRVR_EE             0x00008000U
#define UKE_SPMI_PHYS_INTR                  0x0C4C0000ULL
#define UKE_SPMI_SPAN_INTR                  0x00010000U
#define UKE_SPMI_PHYS_CHNLS                 0x0C500000ULL
#define UKE_SPMI_SPAN_CHNLS                 0x00400000U

#define UKE_SPMI_DEFAULT_EE                 0U
#define UKE_SPMI_MAX_EE                     16U

/* Core / Cnfg registers & APID mapping table */
#define UKE_SPMI_CORE_VERSION_REG           0x0000U
#define UKE_SPMI_CORE_FEATURES_REG          0x0004U
#define UKE_SPMI_CORE_VERSION_MAJOR_SHIFT   28U
#define UKE_SPMI_CORE_VERSION_V7            7U
#define UKE_SPMI_FEATURES_APID_MASK         0x07FFU /* spmi-pmic-arb.ko 0x5d0 */
#define UKE_SPMI_CORE_APID_MAP_OFF          0x2000U
#define UKE_SPMI_UEFI_MAX_APIDS             896U    /* 48 SPMI pTargetInfo @ 0x7124 (0x0380) */
#define UKE_SPMI_HW_MAX_APIDS               1024U   /* 0x1000B core map / 4B per APID */
#define UKE_SPMI_APID_PPID_VALID_MASK       0x000FFF00U
#define UKE_SPMI_APID_IRQ_OWNER_BIT         0x01000000U

#define UKE_SPMI_CNFG_EE_STRIDE             0x5000U /* 48 SPMI 0x32b8 */
#define UKE_SPMI_CNFG_OWNER_MASK            0x07U   /* spmi-pmic-arb.ko 0xd5c (EE < 6) */

/* PMIC Arbiter v7 per-APID strides (48 SPMI 0x35d8..0x38f8 + DT sizes) */
#define UKE_SPMI_V7_CHNLS_STRIDE            0x1000U /* chnls + apid * 0x1000 (writes) */
#define UKE_SPMI_V7_OBSRVR_EE_STRIDE        0x8000U /* obsrvr + ee * 0x8000 */
#define UKE_SPMI_V7_OBSRVR_APID_STRIDE      0x0020U /* + apid * 0x20 (reads) */

/* Per-APID channel / observer registers */
#define UKE_SPMI_REG_CMD                    0x00U
#define UKE_SPMI_REG_CONFIG                 0x04U
#define UKE_SPMI_REG_STATUS                 0x08U
#define UKE_SPMI_REG_WDATA0                 0x10U
#define UKE_SPMI_REG_WDATA1                 0x14U
#define UKE_SPMI_REG_RDATA0                 0x18U
#define UKE_SPMI_REG_RDATA1                 0x1CU
#define UKE_SPMI_CHNL_REG_WINDOW            0x20U

/* CMD register fields (48 SPMI 0x36a8..0x3804) */
#define UKE_SPMI_OP_EXT_WRITEL              0U
#define UKE_SPMI_OP_EXT_READL               1U
#define UKE_SPMI_CMD_PRIO_LOW               0U
#define UKE_SPMI_CMD_PRIO_HIGH              1U
#define UKE_SPMI_MAX_CHUNK_BYTES            8U

/* STATUS register bits (48 SPMI 0x3824..0x3838) */
#define UKE_SPMI_STATUS_DONE                (1U << 0)
#define UKE_SPMI_STATUS_FAILURE             (1U << 1)
#define UKE_SPMI_STATUS_DENIED              (1U << 2)
#define UKE_SPMI_STATUS_DROPPED             (1U << 3)

#define UKE_SPMI_POLL_TIMEOUT_US            1000U   /* 48 SPMI 0x36d4 (-0x3E9 * 1us) */
#define UKE_SPMI_INVALID_APID               0xFFFFFFFFU

/* Hardware button SPMI targets (PMK8550 PON + PMXR2230 GPIO6) */
#define UKE_SPMI_PON_SID                    0U
#define UKE_SPMI_PON_PERIPH                 0x13U
#define UKE_SPMI_PON_PPID                   0x0013U
#define UKE_SPMI_PON_RT_STS_REG             0x10U
#define UKE_SPMI_PON_PWRKEY_BIT             0x80U   /* bit 7, active-high */
#define UKE_SPMI_PON_RESIN_BIT              0x40U   /* bit 6, active-high (Vol-) */

#define UKE_SPMI_VOL_UP_SID                 1U
#define UKE_SPMI_VOL_UP_PERIPH              0x8DU   /* GPIO6: 0x8800 + 5 * 0x100 = 0x8D00 */
#define UKE_SPMI_VOL_UP_PPID                0x018DU
#define UKE_SPMI_GPIO_RT_STS_REG            0x10U
#define UKE_SPMI_VOL_UP_BIT                 0x01U   /* bit 0, active-low */

/* Logical button state bitmask */
#define UKE_BTN_BIT_POWER                   0x01U
#define UKE_BTN_BIT_VOL_UP                  0x02U
#define UKE_BTN_BIT_VOL_DOWN                0x04U
#define UKE_BTN_MASK_ALL                    (UKE_BTN_BIT_POWER | UKE_BTN_BIT_VOL_UP | UKE_BTN_BIT_VOL_DOWN)

/* Windows HID descriptor & report constants (verified against buttonconverter.sys) */
#define UKE_SPMI_BTN_HID_DESC_LEN           52U
#define UKE_SPMI_BTN_REPORT_ID_CONSUMER     0x01U
#define UKE_SPMI_BTN_REPORT_ID_POWER        0x02U
#define UKE_SPMI_BTN_REPORT_LEN             2U

typedef enum _UKE_SPMI_REGION {
    UkeSpmiRegionCore   = 0,
    UkeSpmiRegionCnfg   = 1,
    UkeSpmiRegionObsrvr = 2,
    UkeSpmiRegionChnls  = 3
} UKE_SPMI_REGION;

typedef enum _UKE_SPMI_STATUS {
    UKE_SPMI_OK            = 0,
    UKE_SPMI_ERR_INVALID   = 1,
    UKE_SPMI_ERR_NOT_FOUND = 2,
    UKE_SPMI_ERR_TIMEOUT   = 3,
    UKE_SPMI_ERR_FAILED    = 4,
    UKE_SPMI_ERR_DENIED    = 5,
    UKE_SPMI_ERR_DROPPED   = 6,
    UKE_SPMI_ERR_NO_CHNLS  = 7,
    UKE_SPMI_ERR_NOT_OWNER = 8,
    UKE_SPMI_ERR_BOUNDS    = 9
} UKE_SPMI_STATUS;

typedef uke_u32 (*UKE_SPMI_READ32_FN)(void *Ctx, UKE_SPMI_REGION Region, uke_u32 Offset);
typedef void    (*UKE_SPMI_WRITE32_FN)(void *Ctx, UKE_SPMI_REGION Region, uke_u32 Offset, uke_u32 Value);
typedef void    (*UKE_SPMI_DELAY_US_FN)(void *Ctx, uke_u32 Microseconds);

typedef struct _UKE_SPMI_BUS_OPS {
    UKE_SPMI_READ32_FN  Read32;
    UKE_SPMI_WRITE32_FN Write32;
    UKE_SPMI_DELAY_US_FN DelayUs;
} UKE_SPMI_BUS_OPS;

typedef struct _UKE_SPMI_APID_INFO {
    uke_u16 Ppid;
    uke_u8  Owner;
    uke_u8  Valid;
} UKE_SPMI_APID_INFO;

typedef struct _UKE_SPMI_BUS {
    uke_u8              Ee;
    uke_u8              Scanned;
    uke_u8              EnforceWriteOwner;
    uke_u8              Reserved0;
    uke_u32             CoreId;
    uke_u32             MaxApids;
    uke_u32             HwApidCount;
    uke_u32             CoreSpanBytes;
    uke_u32             CnfgSpanBytes;
    uke_u32             ObsrvrSpanBytes;
    uke_u32             ChnlsSpanBytes;
    uke_u32             TimeoutUs;
    uke_u32             LastRawStatus;
    UKE_SPMI_STATUS     LastOpStatus;
    UKE_SPMI_BUS_OPS    Ops;
    void               *OpsCtx;
    UKE_SPMI_APID_INFO  Apids[UKE_SPMI_HW_MAX_APIDS];
} UKE_SPMI_BUS;

extern const uke_u8 g_UkeSpmiButtonsHidDescriptor[UKE_SPMI_BTN_HID_DESC_LEN];

static __inline int UkeSpmiIsV7CoreId(uke_u32 coreId)
{
    if (coreId == 0U || coreId == 0xFFFFFFFFU) {
        return 0;
    }
    return ((coreId >> UKE_SPMI_CORE_VERSION_MAJOR_SHIFT) == UKE_SPMI_CORE_VERSION_V7) ? 1 : 0;
}

static __inline uke_u16 UkeSpmiBuildPpid(uke_u8 sid, uke_u8 periphId)
{
    return (uke_u16)((((uke_u16)(sid & 0x0FU)) << 8U) | ((uke_u16)periphId));
}

static __inline uke_u16 UkeSpmiDecodePpidFromMapEntry(uke_u32 mapEntry)
{
    return (uke_u16)((mapEntry >> 8U) & 0x0FFFU);
}

uke_u32 UkeSpmiBuildCmd(uke_u8 op, uke_u8 prio, uke_u8 regOff, uke_u32 byteLen);

UKE_SPMI_STATUS UkeSpmiBusInit(
    UKE_SPMI_BUS *bus,
    uke_u8 ee,
    uke_u32 maxApids,
    uke_u32 coreSpanBytes,
    uke_u32 cnfgSpanBytes,
    uke_u32 obsrvrSpanBytes,
    uke_u32 chnlsSpanBytes,
    const UKE_SPMI_BUS_OPS *ops,
    void *opsCtx
);

uke_u32 UkeSpmiReadCoreId(UKE_SPMI_BUS *bus);

UKE_SPMI_STATUS UkeSpmiScanApids(UKE_SPMI_BUS *bus);

UKE_SPMI_STATUS UkeSpmiFindApid(
    UKE_SPMI_BUS *bus,
    uke_u8 sid,
    uke_u8 periphId,
    uke_u32 *outApid,
    uke_u8 *outOwner
);

UKE_SPMI_STATUS UkeSpmiReadBytesApid(
    UKE_SPMI_BUS *bus,
    uke_u32 apid,
    uke_u8 regOff,
    uke_u8 *outBuf,
    uke_u32 len
);

UKE_SPMI_STATUS UkeSpmiWriteBytesApid(
    UKE_SPMI_BUS *bus,
    uke_u32 apid,
    uke_u8 regOff,
    const uke_u8 *buf,
    uke_u32 len
);

UKE_SPMI_STATUS UkeSpmiReadBytes(
    UKE_SPMI_BUS *bus,
    uke_u8 sid,
    uke_u8 periphId,
    uke_u8 regOff,
    uke_u8 *outBuf,
    uke_u32 len
);

UKE_SPMI_STATUS UkeSpmiWriteBytes(
    UKE_SPMI_BUS *bus,
    uke_u8 sid,
    uke_u8 periphId,
    uke_u8 regOff,
    const uke_u8 *buf,
    uke_u32 len
);

uke_u8 UkeSpmiButtonsDecode(
    uke_u8 ponRtSts,
    int havePon,
    uke_u8 gpio6RtSts,
    int haveGpio6
);

uke_u32 UkeSpmiButtonsCountPressEdges(uke_u8 prevState, uke_u8 curState);

void UkeSpmiButtonsBuildConsumerReport(uke_u8 btnState, uke_u8 outReport[UKE_SPMI_BTN_REPORT_LEN]);

void UkeSpmiButtonsBuildPowerReport(uke_u8 btnState, uke_u8 outReport[UKE_SPMI_BTN_REPORT_LEN]);
