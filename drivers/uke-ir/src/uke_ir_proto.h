// SPDX-License-Identifier: MIT
#pragma once

#if defined(_KERNEL_MODE) || defined(UKE_KERNEL_BUILD)
#include <ntddk.h>
#else
#include <stdint.h>
#ifndef UKE_BASIC_TYPES_DEFINED
#define UKE_BASIC_TYPES_DEFINED
typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
#endif
#ifndef CTL_CODE
#define FILE_DEVICE_UNKNOWN 0x00000022U
#define METHOD_BUFFERED     0U
#define FILE_ANY_ACCESS     0U
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_IR_DEVICE_NAME_W        L"\\Device\\UkeIr"
#define UKE_IR_SYMLINK_NAME_W       L"\\DosDevices\\UkeIr"
#define UKE_IR_USER_PATH_W          L"\\\\.\\UkeIr"

#define UKE_IR_DEFAULT_CARRIER_HZ   38000U
#define UKE_IR_DEFAULT_DUTY_PCT     33U
#define UKE_IR_BITS_PER_PULSE       16U
#define UKE_IR_MAX_PULSES           256U
#define UKE_IR_MAX_SPI_WORDS        8192U

#define IOCTL_UKE_IR_GET_STATUS     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x820, METHOD_BUFFERED, FILE_READ_DATA)
#define IOCTL_UKE_IR_TX_NEC         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x821, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define IOCTL_UKE_IR_TX_RAW         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x822, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)

typedef struct _UKE_IR_STATUS {
    UINT32 ClocksReady;
    UINT32 EngineProto;
    UINT32 TxCount;
    UINT32 LastWords;
    UINT32 LastError;
} UKE_IR_STATUS;

typedef struct _UKE_IR_NEC_REQ {
    UINT8  Address;
    UINT8  Command;
    UINT16 Reserved;
    UINT32 CarrierHz;   /* 0 = default 38000 Hz */
    UINT32 DutyPct;     /* 0 = default 33% */
} UKE_IR_NEC_REQ;

typedef struct _UKE_IR_RAW_REQ {
    UINT32 CarrierHz;
    UINT32 DutyPct;
    UINT32 Count;
    UINT32 PulsesUs[UKE_IR_MAX_PULSES];
} UKE_IR_RAW_REQ;

UINT16 UkeIrDutyToPulseWord(UINT32 dutyPct, UINT32 negated);
UINT32 UkeIrBuildNecPulses(UINT8 addr, UINT8 cmd, UINT32 *outUs, UINT32 cap);
UINT32 UkeIrEncodeSpiWords(
    const UINT32 *pulsesUs,
    UINT32 count,
    UINT32 carrierHz,
    UINT32 dutyPct,
    UINT32 negated,
    UINT16 *outWords,
    UINT32 capWords
);

#ifdef __cplusplus
}
#endif
