// SPDX-License-Identifier: MIT
#include "uke_qup_i2c_hw.h"

/* Verified from gcc-cliffs.c, pinctrl-cliffs.c, uke-cliffs7-board.dts & dtbo_0 */
static const UKE_I2C_HW_CONFIG g_UkeI2cInstances[] = {
    /* I2C0: QUPv3_0 SE0 @ 0x00A80000, GPIO 52/53 func 1 pull-up */
    {
        0x00A80000ULL, 0x52008U,
        (1U << 18) | (1U << 19) | (1U << 20) | (1U << 21) | (1U << 22),
        0x18004U, 0x18010U,
        { { 52U, 1U, 3U, 0U }, { 53U, 1U, 3U, 0U } }
    },
    /* I2C3: QUPv3_0 SE3 @ 0x00A8C000 (Nanosic KBD @ 0x4c), GPIO 12/13 func 2 bias-disable */
    {
        UKE_I2C_POGO_BASE, 0x52008U,
        (1U << 18) | (1U << 19) | (1U << 20) | (1U << 21) | (1U << 25),
        0x18284U, 0x18290U,
        { { 12U, 2U, 0U, 0U }, { 13U, 2U, 0U, 0U } }
    },
    /* I2C8: QUPv3_1 SE0 @ 0x00880000, front camera, GPIO 0/1 func 1 bias-disable. */
    {
        0x00880000ULL, 0x52010U,
        (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 4),
        0x1E004U, 0x1E010U,
        { { 0U, 1U, 0U, 0U }, { 1U, 1U, 0U, 0U } }
    },
    /* I2C9 is queried by uke-audio, the sole owner under ADR-001. */
    {
        0x0088C000ULL, 0x52010U,
        (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 7),
        0x1E3ACU, 0x1E3B8U,
        { { 44U, 1U, 3U, 0U }, { 45U, 1U, 3U, 0U } }
    },
    /* I2CA: QUPv3_1 SE4 @ 0x00890000, GPIO 176/177 func 1 pull-up */
    {
        0x00890000ULL, 0x52010U,
        (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 8),
        0x1E4E4U, 0x1E4F0U,
        { { 176U, 1U, 3U, 0U }, { 177U, 1U, 3U, 0U } }
    }
};

static uke_u16 ReadLe16(const uke_u8 *p)
{
    return (uke_u16)((uke_u16)p[0] | ((uke_u16)p[1] << 8));
}

static uke_u32 ReadLe32(const uke_u8 *p)
{
    return (uke_u32)p[0] |
           ((uke_u32)p[1] << 8) |
           ((uke_u32)p[2] << 16) |
           ((uke_u32)p[3] << 24);
}

/* Retrying a timed-out Pogo transaction can consume the next report or
 * duplicate a firmware command. Let the protocol owner handle the timeout. */
int UkeI2cCanRetryPolled(uke_u64 sePhysBase, uke_u32 startIsr, uke_u32 currentIsr, uke_u32 pending)
{
    return sePhysBase != UKE_I2C_POGO_BASE && startIsr == currentIsr &&
           (pending & UkeI2cSelectMIrqMask(0)) != 0U;
}

int UkeI2cLookupHardwareConfig(uke_u64 sePhysBase, UKE_I2C_HW_CONFIG *outCfg)
{
    uke_u32 i;

    if (outCfg == 0) {
        return 0;
    }
    for (i = 0U; i < (uke_u32)(sizeof(g_UkeI2cInstances) / sizeof(g_UkeI2cInstances[0])); ++i) {
        if (g_UkeI2cInstances[i].SePhysBase == sePhysBase) {
            *outCfg = g_UkeI2cInstances[i];
            return 1;
        }
    }
    return 0;
}

void UkeI2cSelectTiming(uke_u32 speedHz, UKE_I2C_TIMING_SPEC *outTiming)
{
    if (outTiming == 0) {
        return;
    }
    /* Verified from i2c-msm-geni.ko .rodata timing map for 19.2 MHz XO source */
    if (speedHz <= 100000U) {
        outTiming->ClkDiv = 7U;
        outTiming->THigh = 10U;
        outTiming->TLow = 11U;
        outTiming->TCycle = 26U;
    } else if (speedHz <= 400000U) {
        outTiming->ClkDiv = 2U;
        outTiming->THigh = 7U;
        outTiming->TLow = 10U;
        outTiming->TCycle = 24U;
    } else {
        outTiming->ClkDiv = 1U;
        outTiming->THigh = 2U;
        outTiming->TLow = 8U;
        outTiming->TCycle = 18U;
    }
}

uke_u32 UkeI2cBuildSerClkCfg(const UKE_I2C_TIMING_SPEC *t)
{
    return ((t->ClkDiv & 0xFFFU) << 4) | 1U;
}

uke_u32 UkeI2cBuildSclCounters(const UKE_I2C_TIMING_SPEC *t)
{
    return ((t->THigh & 0x3FFU) << 20) |
           ((t->TLow & 0x3FFU) << 10) |
           (t->TCycle & 0x3FFU);
}

uke_u32 UkeI2cBuildMCmd0(uke_u8 mCmd, uke_u16 addr7, uke_u8 stretch)
{
    uke_u32 param = (((uke_u32)addr7 & 0x7FU) << 9) |
                    (stretch ? UKE_I2C_M_PARAM_STOP_STRETCH : 0U);
    return (((uke_u32)(mCmd & 0x1FU)) << 27) | param;
}

uke_u32 UkeI2cPackFifoWord(const uke_u8 *buf, uke_u32 availBytes)
{
    uke_u32 w = 0U;
    uke_u32 i;
    uke_u32 n = (availBytes < 4U) ? availBytes : 4U;

    for (i = 0U; i < n; ++i) {
        w |= ((uke_u32)buf[i]) << (i * 8U);
    }
    return w;
}

void UkeI2cUnpackFifoWord(uke_u32 word, uke_u8 *buf, uke_u32 wantBytes)
{
    uke_u32 i;
    uke_u32 n = (wantBytes < 4U) ? wantBytes : 4U;

    for (i = 0U; i < n; ++i) {
        buf[i] = (uke_u8)((word >> (i * 8U)) & 0xFFU);
    }
}

uke_u32 UkeI2cBuildTlmmCtl(uke_u32 oldCtl, const UKE_I2C_PIN_SPEC *pin)
{
    uke_u32 ctl = oldCtl;

    ctl &= ~((0x3U << 0) | (0xFU << 2) | (0x7U << 6) | (1U << 9));
    ctl |= ((uke_u32)(pin->Pull & 0x3U) << 0);
    ctl |= ((uke_u32)(pin->Func & 0xFU) << 2);
    ctl |= ((uke_u32)(pin->DriveIdx & 0x7U) << 6);
    if ((ctl & (1U << 11)) != 0U) {
        ctl |= (1U << 12);
    }
    return ctl;
}

int UkeI2cParseAcpiConnectionDescriptor(
    const uke_u8 *buf,
    uke_u32 len,
    UKE_I2C_TARGET_PARAMS *outParams
)
{
    uke_u16 typeFlags;
    uke_u16 typeDataLen;

    if (buf == 0 || outParams == 0 || len < 18U) {
        return 0;
    }
    if (buf[0] != UKE_ACPI_SERIAL_BUS_TAG || buf[5] != UKE_ACPI_SERIAL_BUS_I2C) {
        return 0;
    }

    typeFlags = ReadLe16(buf + 7);
    typeDataLen = ReadLe16(buf + 10);
    if (typeDataLen < 6U || len < (uke_u32)(12U + typeDataLen)) {
        return 0;
    }

    outParams->ConnectionSpeed = ReadLe32(buf + 12);
    outParams->SlaveAddress = ReadLe16(buf + 16);
    outParams->TenBitAddressing = (uke_u8)(typeFlags & 0x1U);

    if (outParams->ConnectionSpeed == 0U) {
        outParams->ConnectionSpeed = 400000U;
    }
    if (outParams->TenBitAddressing != 0U) {
        return 0;
    }
    return 1;
}

/* Unwrap SpbCx RH_QUERY_CONNECTION_PROPERTIES_OUTPUT_BUFFER (Version + PropertiesLength + ConnectionProperties[]). */
int UkeI2cParseRhConnectionProperties(
    const uke_u8 *rhBuf,
    uke_u32 rhBufBytes,
    UKE_I2C_TARGET_PARAMS *outParams
)
{
    uke_u32 version;
    uke_u32 propLen;

    if (rhBuf == 0 || outParams == 0 || rhBufBytes < 20U) {
        return 0;
    }

    version = ReadLe32(rhBuf);
    propLen = ReadLe32(rhBuf + 4U);
    if (version < 1U || propLen < 12U || propLen > (rhBufBytes - 8U)) {
        return 0;
    }

    return UkeI2cParseAcpiConnectionDescriptor(rhBuf + 8U, propLen, outParams);
}

uke_u32 UkeI2cDecodeFifoDepth(uke_u32 qupHwVer, uke_u32 hwParamVal)
{
    uke_u32 major = (qupHwVer >> 28) & 0xFU;
    uke_u32 stepField = (qupHwVer >> 17) & 0x7FFU;
    uke_u32 mask = 0x3FU;
    uke_u32 depth;

    if ((major > 3U && (stepField == 0x48U || (qupHwVer >> 30) != 0U)) || (qupHwVer >= 0x30900000U)) {
        mask = 0xFFU;
    }
    depth = (hwParamVal >> 16) & mask;
    if (depth < 4U) {
        depth = 16U;
    }
    return depth;
}

int UkeI2cDecodeRxFifoStatus(uke_u32 status, uke_u32 fifoDepth,
                            uke_u32 *wordCount, uke_u32 *lastWordBytes)
{
    const uke_u32 words = status & UKE_GENI_RX_FIFO_WORD_COUNT;
    uke_u32 last = 4U;

    if (wordCount == 0 || lastWordBytes == 0 || words > fifoDepth) {
        return 0;
    }
    if (words != 0U && (status & UKE_GENI_RX_FIFO_LAST) != 0U) {
        const uke_u32 bytes = (status & UKE_GENI_RX_FIFO_LAST_BYTES_MASK) >> UKE_GENI_RX_FIFO_LAST_BYTES_SHIFT;
        if (bytes > 4U) {
            return 0;
        }
        if (bytes != 0U) {
            last = bytes;
        }
    }
    *wordCount = words;
    *lastWordBytes = words != 0U ? last : 0U;
    return 1;
}

/* Always use CPU FIFO mode in WinPE: QUP0 SE_DMA sits behind SMMU SID 0xA3 without IOVA
 * mapping, and switching GENI_DMA_MODE_EN mid-stretch breaks multi-segment reads (e.g.
 * Nanosic I2C3 [W 1B stretch, R 68B]). RX_RFR_WATERMARK provides hardware SCL flow control
 * for arbitrary FIFO lengths up to UKE_I2C_DMA_BUF_BYTES (4096 B).
 */
int UkeI2cShouldUseDma(uke_u32 byteLen)
{
    (void)byteLen;
    return 0;
}

/* Select GENI_M_IRQ_EN mask for FIFO vs SE_DMA mode (matches geni_se_select_mode). */
uke_u32 UkeI2cSelectMIrqMask(int useDma)
{
    return (useDma != 0) ?
        UKE_I2C_M_IRQ_DMA_ENABLE :
        (UKE_I2C_M_IRQ_ENABLE_ALL | UKE_GENI_INIT_M_IRQ_EN);
}

/* Map SE physical base to its QUPv3 wrapper and GCC clock branch status offsets. */
int UkeI2cGetWrapClockSpec(uke_u64 sePhysBase, UKE_I2C_WRAP_CLOCK_SPEC *outSpec)
{
    UKE_I2C_HW_CONFIG cfg;

    if (outSpec == 0 || !UkeI2cLookupHardwareConfig(sePhysBase, &cfg)) {
        return 0;
    }

    if (cfg.VoteRegOffset == 0x52008U) {
        outSpec->WrapPhysBase = UKE_QUP_WRAP0_BASE;
        outSpec->MAhbCbcrOffset = UKE_GCC_QUPV3_WRAP0_M_AHB_CBCR;
        outSpec->SAhbCbcrOffset = UKE_GCC_QUPV3_WRAP0_S_AHB_CBCR;
        outSpec->CoreCbcrOffset = UKE_GCC_QUPV3_WRAP0_CORE_CBCR;
        outSpec->Core2xCbcrOffset = UKE_GCC_QUPV3_WRAP0_CORE_2X_CBCR;
        return 1;
    }

    if (cfg.VoteRegOffset == 0x52010U) {
        outSpec->WrapPhysBase = UKE_QUP_WRAP1_BASE;
        outSpec->MAhbCbcrOffset = UKE_GCC_QUPV3_WRAP1_M_AHB_CBCR;
        outSpec->SAhbCbcrOffset = UKE_GCC_QUPV3_WRAP1_S_AHB_CBCR;
        outSpec->CoreCbcrOffset = UKE_GCC_QUPV3_WRAP1_CORE_CBCR;
        outSpec->Core2xCbcrOffset = UKE_GCC_QUPV3_WRAP1_CORE_2X_CBCR;
        return 1;
    }

    return 0;
}

/*
 * Check GCC branch clock readiness matching Linux clk_branch2_check_halt:
 * non-HWCG branches require CLK_OFF == 0; HWCG branches (m-ahb/s-ahb) are also ready once HW_CTL is armed.
 */
int UkeI2cIsBranchClockReady(uke_u32 cbcrVal, int hasHwCtl)
{
    if ((cbcrVal & UKE_GCC_CBCR_CLK_OFF) == 0U) {
        return 1;
    }
    if (hasHwCtl != 0 && (cbcrVal & UKE_GCC_CBCR_HW_CTL) != 0U) {
        return 1;
    }
    return 0;
}

/* Check GENI_FW_REVISION_RO (0x0068 [15:8] proto) & GENI_DMA_IF_EN_RO (0x0064) before SE init. */
int UkeI2cIsEngineUsable(uke_u32 fwRevisionRo, uke_u32 dmaIfEnRo)
{
    uke_u32 proto = (fwRevisionRo >> 8) & 0xFFU;

    if (proto != UKE_GENI_PROTO_I2C) {
        return 0;
    }
    if ((dmaIfEnRo & 1U) != 0U) {
        return 0;
    }
    return 1;
}
