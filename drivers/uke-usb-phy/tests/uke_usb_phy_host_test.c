// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uke_usb_phy_hw.h"
#include "uke_usb_phy_ioctl.h"

static unsigned int g_Checks = 0U;

#define CHECK(cond) do { \
    g_Checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static void TestSmmuGeometryAndSid40(void)
{
    uke_u32 numSmrg = 0U, numCb = 0U, pageSize = 0U, globalSize = 0U;

    /* Real SM7675 apps_smmu IDR0/IDR1 values observed on Pad 7: numSmrg=0x80 (128), numCb=0x47 (71), 4 KiB pages, numPageEndx=4 */
    CHECK(UkeUsbSmmuDecodeGeometry(0x18800080U, 0x40000047U, &numSmrg, &numCb, &pageSize, &globalSize) == 1);
    CHECK(numSmrg == 128U);
    CHECK(numCb == 71U);
    CHECK(pageSize == 4096U);
    CHECK(globalSize == (32U * 4096U));

    /* 64 KiB page variant */
    CHECK(UkeUsbSmmuDecodeGeometry(0x00000040U, 0xA0000020U, &numSmrg, &numCb, &pageSize, &globalSize) == 1);
    CHECK(pageSize == 65536U);
    CHECK(globalSize == (8U * 65536U));

    /* Invalid / bus-faulted IDRs */
    CHECK(UkeUsbSmmuDecodeGeometry(0U, 0x40000047U, &numSmrg, &numCb, &pageSize, &globalSize) == 0);
    CHECK(UkeUsbSmmuDecodeGeometry(0xFFFFFFFFU, 0x40000047U, &numSmrg, &numCb, &pageSize, &globalSize) == 0);
    CHECK(UkeUsbSmmuDecodeGeometry(0x18800000U, 0x40000047U, &numSmrg, &numCb, &pageSize, &globalSize) == 0);

    /* SID 0x40 SMR + Bank 70 S2CR encoding */
    CHECK(UkeUsbSmmuBuildSmr(UKE_USB_SMMU_SID) == 0x80000040U);
    CHECK(UkeUsbSmmuBuildS2crTranslate(70U) == 0x00000046U);
}

static void TestSpmiAndEusb2Repeater(void)
{
    const UKE_USB_REG_PAIR8 *hostTbl;
    const UKE_USB_REG_PAIR8 *devTbl;
    uke_u32 hostCount = 0U, devCount = 0U;
    uke_u32 i;

    /* PPID decode for PM7550BA (SID 7, Periph 0xFD -> 0x7FD) */
    CHECK(UkeUsbSpmiDecodePpid(0x0007FD00U) == UKE_USB_EUSB2_PPID);
    CHECK(UkeUsbSpmiDecodePpid(0xFFF7FDFFU) == 0x07FDU);

    /* Command encoding: EXT_READL (1) / EXT_WRITEL (0) */
    CHECK(UkeUsbSpmiBuildCmd(UKE_USB_SPMI_OP_EXT_READL, 0x08U, 1U) == ((1U << 27U) | (0x08U << 4U)));
    CHECK(UkeUsbSpmiBuildCmd(UKE_USB_SPMI_OP_EXT_WRITEL, 0x46U, 1U) == (0x46U << 4U));
    CHECK(UkeUsbSpmiBuildCmd(UKE_USB_SPMI_OP_EXT_READL, 0x50U, 4U) == ((1U << 27U) | (0x50U << 4U) | 3U));

    /* Observer & Channel offsets */
    CHECK(UkeUsbSpmiObsOffset(0U, 10U) == (10U * 0x20U));
    CHECK(UkeUsbSpmiObsOffset(1U, 10U) == (0x8000U + 10U * 0x20U));
    CHECK(UkeUsbSpmiChnlOffset(10U) == (10U * 0x1000U));

    /* Tuning tables match uke-cliffs7-board.dts eusb2-repeater@fd00 */
    hostTbl = UkeUsbGetEusb2TuneTable(1, &hostCount);
    devTbl = UkeUsbGetEusb2TuneTable(0, &devCount);
    CHECK(hostCount == 12U);
    CHECK(devCount == 12U);
    for (i = 0U; i < 12U; ++i) {
        CHECK(hostTbl[i].Offset == (uke_u8)(0x50U + i));
        CHECK(devTbl[i].Offset == (uke_u8)(0x50U + i));
    }
    CHECK(hostTbl[1].Value == 0x08U); /* 0x51 host */
    CHECK(devTbl[1].Value == 0x0CU);  /* 0x51 dev */
    CHECK(hostTbl[2].Value == 0x05U); /* 0x52 host */
    CHECK(hostTbl[5].Value == 0x01U); /* 0x55 host */
    CHECK(hostTbl[7].Value == 0x06U); /* 0x57 host */
    CHECK(hostTbl[11].Value == 0x02U); /* 0x5B host */
}

static void TestWcd939xSwitchSequence(void)
{
    const UKE_USB_WCD_RMW_OP *seq;
    uke_u32 count = 0U;
    uke_u32 i;
    int sawSwEn = 0, sawSwSel0 = 0, sawEqBw = 0;

    CHECK(UkeUsbWcdPageOf(UKE_USB_WCD939X_REG_CHIP_ID1) == 0x04U);
    CHECK(UkeUsbWcdOffsetOf(UKE_USB_WCD939X_REG_CHIP_ID1) == 0x39U);
    CHECK(UkeUsbWcdPageOf(0x0025U) == 0x00U);
    CHECK(UkeUsbWcdOffsetOf(0x0025U) == 0x25U);

    seq = UkeUsbGetWcdHostSwitchSeq(&count);
    CHECK(count == 11U);
    for (i = 0U; i < count; ++i) {
        CHECK(seq[i].Mask != 0U);
        CHECK((seq[i].Value & (uke_u8)(~seq[i].Mask)) == 0U);
        if (seq[i].Reg == UKE_USB_WCD939X_REG_SW_EN && seq[i].Value == 0x98U) {
            sawSwEn = 1;
        }
        if (seq[i].Reg == UKE_USB_WCD939X_REG_SW_SEL0 && seq[i].Value == 0x14U) {
            sawSwSel0 = 1;
        }
        if (seq[i].Reg == UKE_USB_WCD939X_REG_EQ1 && seq[i].Mask == 0x78U && seq[i].Value == 0x40U) {
            sawEqBw = 1;
        }
    }
    CHECK(sawSwEn == 1);
    CHECK(sawSwSel0 == 1);
    CHECK(sawEqBw == 1);
}

static void TestQmpInitTableAndPortScDecode(void)
{
    const UKE_USB_REG_PAIR16 *qmp;
    uke_u32 qmpCount = 0U;
    uke_u32 i;
    UKE_USB_PORTSC_INFO info;

    qmp = UkeUsbGetQmpInitSeq(&qmpCount);
    CHECK(qmpCount == 167U);
    CHECK(qmp[0].Offset == 0x1000U && qmp[0].Value == 0xC0U);
    CHECK(qmp[166].Offset == 0x1D6CU && qmp[166].Value == 0x16U);
    for (i = 0U; i < qmpCount; ++i) {
        CHECK(qmp[i].Offset < UKE_USB_QMP_PHY_SPAN);
        CHECK((qmp[i].Offset & 0x03U) == 0U);
    }

    /* Decode powered RxDetect (0x000002A0): PP=1, PLS=5, CCS=0 */
    UkeUsbDecodePortSc(0x000002A0U, &info);
    CHECK(info.Connected == 0U);
    CHECK(info.Enabled == 0U);
    CHECK(info.PortPower == 1U);
    CHECK(info.LinkState == 5U);
    CHECK(info.Speed == 0U);

    /* Decode active High-Speed device (CCS=1, PED=1, PP=1, PLS=0, Speed=3 -> 0x00000E03) */
    UkeUsbDecodePortSc(0x00000E03U, &info);
    CHECK(info.Connected == 1U);
    CHECK(info.Enabled == 1U);
    CHECK(info.PortPower == 1U);
    CHECK(info.LinkState == 0U);
    CHECK(info.Speed == 3U);

    /* Decode SuperSpeed device (Speed=4 -> 0x00001203) */
    UkeUsbDecodePortSc(0x00001203U, &info);
    CHECK(info.Speed == 4U);

    /* Decode DWC3 GCTL role */
    CHECK(UkeUsbDecodeDwc3Role(0x30C11005U) == 1U); /* Host */
    CHECK(UkeUsbDecodeDwc3Role(0x30C12005U) == 2U); /* Device */

    /* Fixed IOCTL struct size sanity */
    CHECK(sizeof(UKE_USB_PHY_STATUS) == (35U * sizeof(unsigned int)));
}

int main(void)
{
    TestSmmuGeometryAndSid40();
    TestSpmiAndEusb2Repeater();
    TestWcd939xSwitchSequence();
    TestQmpInitTableAndPortScDecode();
    printf("UKE_USB_PHY_HOST_TEST=PASS (%u assertions passed)\n", g_Checks);
    return 0;
}
