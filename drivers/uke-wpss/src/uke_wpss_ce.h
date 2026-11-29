// SPDX-License-Identifier: MIT
#pragma once

/*
 * Xiaomi Pad 7 (SM7675 / xiaomi-uke) WCN6750 Copy Engine (CE0..CE3) HAL SRNG
 * & HTC READY Decoder.
 *
 * Pure C11, compilable on BOTH x64 host unit tests and ARM64 KMDF (/W4 /WX).
 *
 * Hardware layout verified directly from Pad 7 qca_cld3_qca6750.ko (Spec 03 Sec.2):
 *   - Static 3-window BAR remap (hal_get_window_address_6750, bar_size >= 2 MiB):
 *       offset < 0x80000          -> bar + offset
 *       win 0x14 (UMAC 0x00A00000)-> bar + 0x080000 + (offset & 0x7FFFF)
 *       win 0x37 (CE   0x01B80000)-> bar + 0x100000 + (offset & 0x7FFFF)
 *       win 0x02 (CMEM 0x00100000)-> bar + 0x180000 + (offset & 0x7FFFF)
 *   - CE SRNG registers (stride 0x2000 per CE):
 *       CE_SRC        (id 0x40+ce, 4 dwords = 16 B, SRC): reg0=0x01B80000, reg1=0x01B80400
 *       CE_DST        (id 0x51+ce, 2 dwords =  8 B, SRC): reg0=0x01B81000, reg1=0x01B81400
 *                     (+0xB0 bits[15:0] = max_buffer_length, hal_srng_setup_idx)
 *       CE_DST_STATUS (id 0x64+ce, 4 dwords = 16 B, DST): reg0=0x01B81058, reg1=0x01B81408
 *   - MSI1 configuration:
 *       MSI1_BASE_LSB (+0x48) = msi_iova[31:0]  (0xC0000040 -> PA 0x17110040)
 *       MSI1_BASE_MSB (+0x4C) = msi_iova[39:32] | 0x100 (bit 8 = MSI1 enable)
 *       MSI1_DATA     (+0x50) = 800 + ce_id     (GICv3 GSI 800..809)
 *   - Gate F2b rings:
 *       CE0 SRC        : 16 x 2048 B  (HTC_CTRL_RSVD_SVC TX, GSI 800)
 *       CE1 DST/STATUS : 64 x 2048 B  (HTT_DATA_MSG_SVC RX,  GSI 801)
 *       CE2 DST/STATUS : 32 x 3520 B  (HTC/WMI RX,           GSI 802)
 *       CE3 SRC        : 32 x 3520 B  (WMI TX,               GSI 803)
 */

#include "uke_wpss_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Dynamic BAR minimum size & static window decode (hal_get_window_address_6750) */
#define UKE_CE_BAR_MIN_SIZE             0x00200000U /* 2 MiB */
#define UKE_CE_DIRECT_LIMIT             0x00080000U
#define UKE_CE_WIN_SHIFT                19U
#define UKE_CE_WIN_MASK                 0x3FU
#define UKE_CE_WIN_OFF_MASK             0x7FFFFU

#define UKE_CE_WIN_ID_CMEM              0x02U       /* 0x00100000 -> bar + 0x180000 */
#define UKE_CE_WIN_ID_UMAC              0x14U       /* 0x00A00000 -> bar + 0x080000 */
#define UKE_CE_WIN_ID_WFSS_CE           0x37U       /* 0x01B80000 -> bar + 0x100000 */

#define UKE_CE_BAR_SLOT_UMAC            0x080000U
#define UKE_CE_BAR_SLOT_WFSS_CE         0x100000U
#define UKE_CE_BAR_SLOT_CMEM            0x180000U

/* Internal WCN6750 register bases (before static window mapping) */
#define UKE_CE_SRNG_STRIDE              0x00002000U
#define UKE_CE_SRC_INT_REG0             0x01B80000U
#define UKE_CE_SRC_INT_REG1             0x01B80400U
#define UKE_CE_DST_INT_REG0             0x01B81000U
#define UKE_CE_DST_INT_REG1             0x01B81400U
#define UKE_CE_DST_STATUS_INT_REG0      0x01B81058U
#define UKE_CE_DST_STATUS_INT_REG1      0x01B81408U

/* HAL SRNG ring start IDs & descriptor sizes (in 32-bit DWORDs) */
#define UKE_CE_SRC_START_ID             0x40U
#define UKE_CE_DST_START_ID             0x51U
#define UKE_CE_DST_STATUS_START_ID      0x64U

#define UKE_CE_SRC_ENTRY_DWORDS         4U          /* 16 bytes */
#define UKE_CE_DST_ENTRY_DWORDS         2U          /* 8 bytes */
#define UKE_CE_DST_STATUS_ENTRY_DWORDS  4U          /* 16 bytes */

/* Per-SRNG register field offsets relative to reg0 (hal_qca6750_attach) */
#define UKE_SRNG_REG_BASE_LSB           0x00U
#define UKE_SRNG_REG_BASE_MSB           0x04U
#define UKE_SRNG_REG_ID                 0x08U
#define UKE_SRNG_REG_MISC               0x10U
#define UKE_SRNG_DST_HP_ADDR_LSB        0x14U
#define UKE_SRNG_DST_HP_ADDR_MSB        0x18U
#define UKE_SRNG_SRC_TP_ADDR_LSB        0x1CU
#define UKE_SRNG_SRC_TP_ADDR_MSB        0x20U
#define UKE_SRNG_DST_INT_SETUP          0x24U
#define UKE_SRNG_SRC_INT_SETUP          0x30U
#define UKE_SRNG_SRC_INT2_SETUP         0x34U
#define UKE_SRNG_REG_MSI1_BASE_LSB      0x48U
#define UKE_SRNG_REG_MSI1_BASE_MSB      0x4CU
#define UKE_SRNG_REG_MSI1_DATA          0x50U
#define UKE_SRNG_CE_DST_MAX_BUF_LEN     0xB0U       /* CE_DST reg0 + 0xB0 bits[15:0] */

/* Per-SRNG HP/TP doorbell register offsets relative to reg1 */
#define UKE_SRNG_REG1_HP                0x00U
#define UKE_SRNG_REG1_TP                0x04U

/* SRNG control bits (verified from hal_srng_{src,dst}_hw_init_generic) */
#define UKE_SRNG_MISC_RING_ENABLE       0x00000040U /* bit 6 */
#define UKE_SRNG_MISC_SRC_ENABLE        0x00000042U /* RING_ENABLE | SRC TP update */
#define UKE_SRNG_MISC_DST_ENABLE        0x00000040U /* RING_ENABLE */
#define UKE_SRNG_MISC_IDLE_BIT          0x00000080U /* bit 7 */
#define UKE_SRNG_MSI1_BASE_MSB_ENABLE   0x00000100U /* bit 8 */
#define UKE_SRNG_BASE_MSB_SIZE_SHIFT    8U

/* WCN6750 CE MSI base data = GICv3 GSI 800 (SPI 0x300 + 32) */
#define UKE_CE_MSI_BASE_DATA            800U        /* 0x320 */
#define UKE_CE_MSI_VECTOR_COUNT         10U         /* CE0..CE9 -> GSI 800..809 */

/* Gate F2b/F3 active CE pipe geometry (Spec 03 Sec.2.5 & Spec 04 Sec.1.5) */
#define UKE_CE_MAX_PIPES                8U          /* Slots CE0..CE7 (CE5..CE6 unused) */
#define UKE_CE_COUNT_ACTIVE             5U          /* Core CE0..CE4 (+ defensive CE7) */
#define UKE_CE_FLAG_DISABLE_INTR        0x00000008U /* Polled CE pipe (CE4 DIS_INTR) */
#define UKE_CE0_ENTRIES                 16U
#define UKE_CE0_BUF_SIZE                2048U
#define UKE_CE0_BUF_STRIDE              2048U
#define UKE_CE1_ENTRIES                 64U
#define UKE_CE1_BUF_SIZE                2048U
#define UKE_CE1_BUF_STRIDE              2048U
#define UKE_CE2_ENTRIES                 32U
#define UKE_CE2_BUF_SIZE                3520U
#define UKE_CE2_BUF_STRIDE              3584U       /* 64-byte aligned >= 3520 */
#define UKE_CE3_ENTRIES                 32U
#define UKE_CE3_BUF_SIZE                3520U
#define UKE_CE3_BUF_STRIDE              3584U
#define UKE_CE4_ENTRIES                 256U
#define UKE_CE4_BUF_SIZE                256U
#define UKE_CE4_BUF_STRIDE              256U        /* 64-byte aligned */
#define UKE_CE4_RING_ID                 (UKE_CE_SRC_START_ID + 4U) /* 0x44 */
#define UKE_CE7_ENTRIES                 32U
#define UKE_CE7_BUF_SIZE                2048U
#define UKE_CE7_BUF_STRIDE              2048U

/* Contiguous DMA pool required for CE0..CE4 + CE7 rings + writebacks + buffers (1 MiB, ~521 KiB used) */
#define UKE_CE_DMA_POOL_MIN_SIZE        0x00100000U

/* HTC frame header & READY message constants (verified in qca_cld3_qca6750.ko htc_wait_target) */
#define UKE_HTC_FRAME_HDR_SIZE          8U
#define UKE_HTC_ENDPOINT_CTRL           0U
#define UKE_HTC_MSG_READY_ID            0x0001U
#define UKE_HTC_MSG_READY_EXT_ID        0x0006U
#define UKE_HTC_READY_MIN_PAYLOAD       8U
#define UKE_HTC_READY_EXT_MIN_PAYLOAD   12U

/* Status codes */
#define UKE_CE_OK                       0U
#define UKE_CE_ERR_INVALID_ARG          1U
#define UKE_CE_ERR_BAR_TOO_SMALL        2U
#define UKE_CE_ERR_POOL_TOO_SMALL       3U
#define UKE_CE_ERR_BAD_WINDOW           4U
#define UKE_CE_ERR_BAD_CE_ID            5U
#define UKE_CE_ERR_RING_FULL            6U
#define UKE_CE_ERR_EMPTY                7U
#define UKE_CE_ERR_PKT_TOO_LARGE        8U
#define UKE_CE_ERR_NOT_INIT             9U

typedef struct _UKE_SRNG_RING {
    UINT32          CeId;
    UINT32          RingId;
    UINT32          IsDst;              /* 0 = SRC (host writes HP), 1 = DST (host writes TP) */
    UINT32          NumEntries;
    UINT32          EntrySizeDwords;    /* 2 or 4 */
    UINT32          RingSizeDwords;     /* NumEntries * EntrySizeDwords */
    UINT32          Reg0BarOff;         /* Mapped BAR offset for config regs */
    UINT32          Reg1BarOff;         /* Mapped BAR offset for HP/TP doorbell */

    UINT32         *RingVa;
    UINT64          RingIova;
    volatile UINT32 *WbPtrVa;           /* Hardware DMA writeback HP (DST) or TP (SRC) */
    UINT64          WbPtrIova;

    UINT32          SwHpDwords;         /* Cached HP in DWORDs */
    UINT32          SwTpDwords;         /* Cached TP in DWORDs */
    UINT32          MsiEnabled;
    UINT32          MsiData;
    UINT64          MsiBaseIova;
} UKE_SRNG_RING;

typedef struct _UKE_CE_PIPE {
    UINT32          CeId;
    UINT32          IsRx;               /* 0 = Host->Target (SRC), 1 = Target->Host (DST+STATUS) */
    UINT32          PipeFlags;          /* UKE_CE_FLAG_* (e.g. 0x8 polled DIS_INTR for CE4) */
    UINT32          NumEntries;
    UINT32          MaxBufSize;
    UINT32          BufStride;
    UINT32          BufWriteIdx;
    UINT32          BufReadIdx;
    UINT32          PostedCount;

    UINT8          *BufPoolVa;
    UINT64          BufPoolIova;

    UKE_SRNG_RING   PrimaryRing;        /* CE_SRC (TX) or CE_DST (RX buffer supply) */
    UKE_SRNG_RING   StatusRing;         /* CE_DST_STATUS (RX completions, only when IsRx==1) */
} UKE_CE_PIPE;

typedef struct _UKE_HTC_READY_INFO {
    UINT32 Valid;
    UINT32 IsExtended;
    UINT16 MessageId;
    UINT16 CreditCount;
    UINT16 CreditSize;
    UINT8  MaxEndpoints;
    UINT8  EndpointId;
    UINT8  HtcVersion;
    UINT8  MaxMsgsPerBundle;
    UINT16 PayloadLen;
    UINT32 RawPacketBytes;
} UKE_HTC_READY_INFO;

typedef struct _UKE_CE_STATE {
    volatile UINT8    *BarVa;
    UINT32             BarSize;
    UINT32             Initialized;
    UINT8             *DmaPoolVa;
    UINT64             DmaPoolIova;
    UINT32             DmaPoolSize;
    UINT32             DmaPoolUsed;
    UINT64             MsiDoorbellIova;

    UKE_CE_PIPE        Pipes[UKE_CE_MAX_PIPES]; /* CE0..CE4 + CE7 active; CE5..CE6 unused */

    UINT32             Ce0TxCount;
    UINT32             Ce1RxCount;
    UINT32             Ce2RxCount;
    UINT32             Ce3TxCount;
    UINT32             Ce4TxCount;
    UINT32             Ce7RxCount;
    UINT32             HtcReadyReceived;
    UKE_HTC_READY_INFO LastHtcReady;
} UKE_CE_STATE;

/* Static 3-window BAR remap (hal_get_window_address_6750): returns 1 on valid window, 0 otherwise */
int UkeCeMapRegOffset(UINT32 internalRegOffset, UINT32 *outBarOffset);

/* Decode HTC_MSG_READY_ID (0x0001) / HTC_MSG_READY_EXT_ID (0x0006) from raw CE2 RX packet */
int UkeCeDecodeHtcReady(
    const UINT8 *pkt,
    UINT32 pktLen,
    UKE_HTC_READY_INFO *outInfo
);

/* Initialize CE0..CE3 SRNGs in BAR window 0x37 and pre-post RX buffers on CE1 & CE2 */
UINT32 UkeCeInit(
    UKE_CE_STATE *ce,
    volatile UINT8 *barVa,
    UINT32 barSize,
    UINT8 *dmaPoolVa,
    UINT64 dmaPoolIova,
    UINT32 dmaPoolSize,
    UINT64 msiDoorbellIova
);

/* Enqueue one TX packet on CE0 (HTC ctrl), CE3 (WMI), or CE4 (HTT H2T) */
UINT32 UkeCeSend(
    UKE_CE_STATE *ce,
    UINT32 ceId,
    const UINT8 *payload,
    UINT32 payloadLen,
    UINT16 transferId
);

/* Enqueue one TX packet on CE4 (HTT_DATA_MSG_SVC H2T, 256 x 256 B polled) */
UINT32 UkeCe4Send(
    UKE_CE_STATE *ce,
    const UINT8 *payload,
    UINT32 payloadLen,
    UINT16 transferId
);

/* Dequeue one completed RX packet from CE1, CE2, or CE7 and immediately replenish CE_DST */
UINT32 UkeCePollRx(
    UKE_CE_STATE *ce,
    UINT32 ceId,
    UINT8 *outBuf,
    UINT32 outBufCap,
    UINT32 *outBytes,
    UINT16 *outMeta
);

/* Dequeue one completed RX packet from CE1 (HTT_DATA_MSG_SVC T2H, 64 x 2048 B) */
UINT32 UkeCe1PollRx(
    UKE_CE_STATE *ce,
    UINT8 *outBuf,
    UINT32 outBufCap,
    UINT32 *outBytes,
    UINT16 *outMeta
);

/* Drain CE2 RX completions searching for HTC_MSG_READY / HTC_MSG_READY_EXT */
UINT32 UkeCePollCe2ForHtcReady(
    UKE_CE_STATE *ce,
    UKE_HTC_READY_INFO *outReady,
    UINT8 *rawOut,
    UINT32 rawCap,
    UINT32 *outRawLen
);

/* Clean stop and disable all CE0..CE3 SRNG rings & MSI1 enables */
void UkeCeTeardown(UKE_CE_STATE *ce);

#ifdef __cplusplus
}
#endif
