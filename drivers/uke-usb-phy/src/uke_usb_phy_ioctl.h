// SPDX-License-Identifier: MIT
#pragma once

#ifdef UKE_KERNEL_BUILD
#include <ntddk.h>
#else
#include <stdint.h>
#endif

/* {7C4E91B0-3A62-4F8D-A2E1-91B4C6D8E501} */
#ifdef DEFINE_GUID
DEFINE_GUID(
    GUID_DEVINTERFACE_UKE_USB_PHY,
    0x7C4E91B0U, 0x3A62U, 0x4F8DU, 0xA2U, 0xE1U, 0x91U, 0xB4U, 0xC6U, 0xD8U, 0xE5U, 0x01U
);
#endif

#ifndef CTL_CODE
#define FILE_DEVICE_UNKNOWN 0x00000022U
#define METHOD_BUFFERED     0U
#define FILE_ANY_ACCESS     0U
#define FILE_READ_DATA      0x0001U
#define FILE_WRITE_DATA     0x0002U
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#endif

#define IOCTL_UKE_USB_PHY_GET_STATUS \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x840, METHOD_BUFFERED, FILE_READ_DATA)

#define IOCTL_UKE_USB_PHY_REAPPLY_HOST \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x841, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)

#define IOCTL_UKE_USB_PHY_SET_DP_AUX \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x842, METHOD_BUFFERED, FILE_WRITE_DATA)

#define UKE_USB_PHY_ABI_VERSION 1U

typedef struct _UKE_USB_PHY_STATUS {
    unsigned int StructSize;
    unsigned int AbiVersion;
    unsigned int ApplyCount;
    unsigned int Flags;

    /* APPS SMMU SID 0x40 bypass state */
    unsigned int SmmuStatus;
    unsigned int SmmuSlot;
    unsigned int SmmuBank;
    unsigned int SmmuSmr;
    unsigned int SmmuS2cr;

    /* PM7550BA eUSB2 repeater (SPMI PPID 0x7FD) state */
    unsigned int RepeaterStatus;
    unsigned int RepeaterApid;
    unsigned int RepeaterOwner;
    unsigned int RepeaterReg08;
    unsigned int RepeaterReg46;
    unsigned int RepeaterRegE8;
    unsigned int RepeaterRegED;

    /* WCD939x USB-C D+/D- switch (I2C0 0x0E) state */
    unsigned int WcdStatus;
    unsigned int WcdChipId1;
    unsigned int WcdReg403;
    unsigned int WcdReg404;
    unsigned int WcdReg415;
    unsigned int WcdReg419;

    /* TCSR / TLMM / QMP USB3 PHY state */
    unsigned int TcsrUsb2ClkRef;
    unsigned int TcsrUsb3ClkRef;
    unsigned int Gpio122Cfg;
    unsigned int QmpPcsStatus;
    unsigned int QmpTypecStatus;

    /* Live read-only DWC3 / xHCI snapshot */
    unsigned int Dwc3Gctl;
    unsigned int Dwc3Gusb2PhyCfg;
    unsigned int Dwc3Gusb3PipeCtl;
    unsigned int QscratchGenCfg;
    unsigned int XhciUsbCmd;
    unsigned int XhciUsbSts;
    unsigned int XhciPortSc1;
    unsigned int XhciPortSc2;
} UKE_USB_PHY_STATUS;
