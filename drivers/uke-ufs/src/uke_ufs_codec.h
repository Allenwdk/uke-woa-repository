// SPDX-License-Identifier: MIT
#pragma once

#include "uke_ufs_hw.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _UKE_UFS_SG_FRAGMENT {
    uint64_t PhysAddr;
    uint32_t Length;
} UKE_UFS_SG_FRAGMENT;

typedef struct _UKE_UFS_DECODED_RESULT {
    uint8_t  Ocs;
    uint8_t  UpiuTransType;
    uint8_t  UpiuResponse;
    uint8_t  ScsiStatus;
    uint32_t ResidualCount;
    uint16_t SenseLength;
    uint8_t  SenseData[18];
} UKE_UFS_DECODED_RESULT;

void UkeUfsEncodeUtrd(
    UKE_UFSHCI_UTRD* utrd,
    uint64_t ucdPhysAddr,
    uint32_t dataDirection,
    uint16_t respOffsetBytes,
    uint16_t respLenBytes,
    uint16_t prdtOffsetBytes,
    uint16_t prdtEntries
);

void UkeUfsEncodeNopOut(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag
);

void UkeUfsEncodeQueryFlag(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t isWrite,
    uint8_t opcode,
    uint8_t idn
);

void UkeUfsEncodeQueryDesc(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t idn,
    uint8_t index,
    uint16_t length
);

void UkeUfsEncodeQueryWriteAttr(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t idn,
    uint32_t value
);

uint64_t UkeUfsParseUnitLogicalBlockCount(const uint8_t* unitDesc, uint32_t unitDescLen);

int UkeUfsIsGptMetadataRangeAllowed(
    uint8_t lun,
    uint64_t startLba,
    uint32_t blockCount,
    uint64_t lunTotalBlocks
);

/* Strictly read-only RPMB helpers (WLUN 0xC4, blocks all write/program-key opcodes) */
int UkeUfsRpmbIsReadOnlyFrame(const uint8_t* frame512);
void UkeUfsRpmbBuildSecOutCdb(uint8_t cdb12[12], uint32_t xferBytes);
void UkeUfsRpmbBuildSecInCdb(uint8_t cdb12[12], uint32_t xferBytes);
uint32_t UkeUfsRpmbCalcNumSectors(uint8_t specVerHi, const uint8_t* unitDesc, uint32_t unitDescLen);

void UkeUfsEncodeCommand(
    UKE_UFS_UCD_SLOT* slot,
    uint8_t taskTag,
    uint8_t lun,
    uint32_t dataDirection,
    uint32_t dataTransferLength,
    const uint8_t* cdb,
    uint8_t cdbLength
);

void UkeUfsEncodeTmRequest(
    UKE_UFSHCI_UTMRD* utmrd,
    uint8_t taskTag,
    uint8_t lun,
    uint8_t tmFunc,
    uint8_t targetTaskTag
);

void UkeUfsDecodeTmResponse(
    const UKE_UFSHCI_UTMRD* utmrd,
    uint8_t* outOcs,
    uint8_t* outSvcResp
);

uint16_t UkeUfsAppendPrdtSegment(
    UKE_UFSHCI_PRDT_ENTRY* prdt,
    uint16_t maxEntries,
    uint16_t currentCount,
    uint64_t physAddr,
    uint32_t length
);

uint16_t UkeUfsEncodePrdtFromFragments(
    UKE_UFSHCI_PRDT_ENTRY* prdt,
    uint16_t maxEntries,
    const UKE_UFS_SG_FRAGMENT* fragments,
    uint32_t fragmentCount,
    uint32_t* outTotalBytes
);

/*
 * Parse Storport HwStorFindAdapter ArgumentString for boot/dump/hiber tokens
 * ("dump=1", "dump=2", "hiber=1", "markdump=1", case-insensitive).
 * Returns 0 if normal mode, or non-zero dump mode (1=crash, 2=hiber, 3=mark).
 */
uint8_t UkeUfsParseDumpArgumentString(const char* argString);

void UkeUfsDecodeResponse(
    const UKE_UFSHCI_UTRD* utrd,
    const UKE_UFS_UCD_SLOT* slot,
    UKE_UFS_DECODED_RESULT* outResult
);

int UkeUfsIsWriteCommand(uint8_t cdbOpcode);

int UkeUfsIsWriteAllowed(
    uint8_t readOnlyMode,
    uint8_t lun,
    const uint8_t* cdb,
    uint8_t cdbLength,
    uint8_t allowLun,
    uint64_t allowStartLba,
    uint64_t allowEndLba
);

int UkeUfsIsUnmapPayloadAllowed(
    uint8_t readOnlyMode,
    uint8_t lun,
    const uint8_t* cdb,
    uint8_t cdbLength,
    const uint8_t* payload,
    uint32_t payloadLen,
    uint8_t allowLun,
    uint64_t allowStartLba,
    uint64_t allowEndLba
);

#ifdef __cplusplus
}
#endif
