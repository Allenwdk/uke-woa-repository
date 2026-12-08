// SPDX-License-Identifier: MIT
#include "uke_ufs.h"
#include <ntddscsi.h>

ULONG DriverEntry(_In_ PVOID DriverObject, _In_ PVOID RegistryPath);
HW_FIND_ADAPTER UkeUfsFindAdapter;
HW_INITIALIZE UkeUfsHwInitialize;
HW_PASSIVE_INITIALIZE_ROUTINE UkeUfsPassiveInitialize;
HW_BUILDIO UkeUfsBuildIo;
HW_STARTIO UkeUfsStartIo;
HW_INTERRUPT UkeUfsInterrupt;
HW_RESET_BUS UkeUfsResetBus;
HW_ADAPTER_CONTROL UkeUfsAdapterControl;

static BOOLEAN UkeUfsMapRange(
    _In_ PUKE_UFS_EXTENSION Ext,
    _Inout_ PPORT_CONFIGURATION_INFORMATION ConfigInfo
) {
    ULONG i;
    ULONG count = ConfigInfo->NumberOfAccessRanges;
    if (ConfigInfo->AccessRanges == NULL) {
        return FALSE;
    }
    for (i = 0; i < count; ++i) {
        ACCESS_RANGE r = (*ConfigInfo->AccessRanges)[i];
        if (r.RangeInMemory && r.RangeLength >= UFS_SM7675_BAR_MIN_LEN && r.RangeStart.QuadPart != 0) {
            PVOID mapped = StorPortGetDeviceBase(
                Ext,
                ConfigInfo->AdapterInterfaceType,
                ConfigInfo->SystemIoBusNumber,
                r.RangeStart,
                r.RangeLength,
                FALSE
            );
            if (mapped != NULL) {
                Ext->MmioBase = mapped;
                Ext->MmioLength = r.RangeLength;
                return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOLEAN UkeUfsAllocatePool(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ PPORT_CONFIGURATION_INFORMATION ConfigInfo
) {
    ULONG poolBytes = Ext->PoolBytes;
    PVOID raw = StorPortGetUncachedExtension(Ext, ConfigInfo, poolBytes);
    STOR_PHYSICAL_ADDRESS phys;
    ULONG physLen = 0;
    ULONG_PTR rawVirt;
    ULONG_PTR alignDelta;
    if (raw == NULL) {
        return FALSE;
    }
    phys = StorPortGetPhysicalAddress(Ext, NULL, raw, &physLen);
    if (phys.QuadPart == 0 || physLen < poolBytes) {
        return FALSE;
    }
    rawVirt = (ULONG_PTR)raw;
    alignDelta = ((rawVirt + 4095u) & ~(ULONG_PTR)4095u) - rawVirt;
    Ext->RawUncachedBase = raw;
    Ext->PoolVirt = (PUCHAR)(rawVirt + alignDelta);
    Ext->PoolPhys.QuadPart = phys.QuadPart + (LONGLONG)alignDelta;
    UkeUfsMemZero(Ext->PoolVirt, poolBytes - (ULONG)alignDelta);

    Ext->Utrl = (UKE_UFSHCI_UTRD*)Ext->PoolVirt;
    Ext->Utmrl = (UKE_UFSHCI_UTMRD*)(Ext->PoolVirt + 1024u);
    Ext->Ucds = (UKE_UFS_UCD_SLOT*)(Ext->PoolVirt + 4096u);
    Ext->UcdsPhysBase = (UINT64)Ext->PoolPhys.QuadPart + 4096ull;
    if (Ext->DumpMode == 0u) {
        ULONG rpmbOff = 4096u + (UFS_MAX_TRD_SLOTS * UFS_UCD_SLOT_STRIDE_BYTES);
        Ext->RpmbBounceVirt = Ext->PoolVirt + rpmbOff;
        Ext->RpmbBouncePhys = (UINT64)Ext->PoolPhys.QuadPart + (UINT64)rpmbOff;
    } else {
        Ext->RpmbBounceVirt = NULL;
        Ext->RpmbBouncePhys = 0ull;
    }
    return TRUE;
}

static VOID UkeUfsCompleteWithSense(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ PVOID Srb,
    _In_ UCHAR SrbStatus,
    _In_ UCHAR ScsiStatus,
    _In_ UCHAR SenseKey,
    _In_ UCHAR Asc,
    _In_ UCHAR Ascq
) {
    UCHAR* sense = (UCHAR*)SrbGetSenseInfoBuffer(Srb);
    UCHAR senseLen = SrbGetSenseInfoBufferLength(Srb);
    if (sense != NULL && senseLen >= 14u) {
        UkeUfsMemZero(sense, senseLen);
        sense[0] = 0x70u;
        sense[2] = SenseKey;
        sense[7] = 10u;
        sense[12] = Asc;
        sense[13] = Ascq;
        SrbStatus |= SRB_STATUS_AUTOSENSE_VALID;
    }
    SrbSetScsiStatus(Srb, ScsiStatus);
    SrbSetSrbStatus(Srb, SrbStatus);
    StorPortNotification(RequestComplete, Ext, Srb);
}

static VOID UkeUfsCompleteSlot(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Slot
) {
    PVOID srb = Ext->SlotSrbs[Slot];
    PUKE_UFS_SRB_EXT srbExt;
    UKE_UFS_DECODED_RESULT res;
    UCHAR srbStatus = SRB_STATUS_ERROR;

    if (srb == NULL) {
        Ext->ActiveSlotMask &= ~(1u << Slot);
        return;
    }

    srbExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(srb);
    UkeUfsDecodeResponse(&Ext->Utrl[Slot], &Ext->Ucds[Slot], &res);
    if (res.Ocs != UFS_TRD_OCS_SUCCESS) {
        if (srbExt != NULL) {
            srbExt->Active = FALSE;
        }
        SrbSetSrbStatus(srb, SRB_STATUS_INTERNAL_ERROR);
        UkeUfsMemBarrier();
        Ext->SlotSrbs[Slot] = NULL;
        Ext->ActiveSlotMask &= ~(1u << Slot);
        StorPortNotification(RequestComplete, Ext, srb);
        return;
    }

    if (srbExt != NULL && srbExt->UsedBounce && res.ScsiStatus == 0u) {
        ULONG srbFlags = SrbGetSrbFlags(srb);
        PVOID dataBuf = NULL;
        if ((srbFlags & SRB_FLAGS_DATA_IN) != 0u && srbExt->BounceBytes > 0u) {
            if (StorPortGetSystemAddress(Ext, (PSCSI_REQUEST_BLOCK)srb, &dataBuf) == STOR_STATUS_SUCCESS &&
                dataBuf != NULL) {
                StorPortCopyMemory(dataBuf, Ext->Ucds[Slot].TailPad, srbExt->BounceBytes);
            }
        }
    }

    if (res.ScsiStatus == 0u && srbExt != NULL) {
        BOOLEAN markWp = (Ext->Config.ReadOnlyMode != 0u) ||
            (Ext->Config.WriteAllowEndLba > Ext->Config.WriteAllowStartLba &&
             srbExt->Lun != (UCHAR)Ext->Config.WriteAllowLun);
        if (markWp && (srbExt->CdbOpcode == 0x1Au || srbExt->CdbOpcode == 0x5Au)) {
            PVOID dataBuf = NULL;
            ULONG xferLen = SrbGetDataTransferLength(srb);
            if (StorPortGetSystemAddress(Ext, (PSCSI_REQUEST_BLOCK)srb, &dataBuf) != STOR_STATUS_SUCCESS) {
                dataBuf = SrbGetDataBuffer(srb);
            }
            if (dataBuf != NULL) {
                if (srbExt->CdbOpcode == 0x1Au && xferLen >= 4u) {
                    ((UCHAR*)dataBuf)[2] |= 0x80u; /* MODE SENSE(6) WP */
                } else if (srbExt->CdbOpcode == 0x5Au && xferLen >= 8u) {
                    ((UCHAR*)dataBuf)[3] |= 0x80u; /* MODE SENSE(10) WP */
                }
            }
        }
    }

    if (res.ResidualCount > 0u) {
        ULONG reqLen = SrbGetDataTransferLength(srb);
        if (res.ResidualCount <= reqLen) {
            SrbSetDataTransferLength(srb, reqLen - res.ResidualCount);
        }
    }

    SrbSetScsiStatus(srb, res.ScsiStatus);
    if (res.UpiuResponse == 0u && res.ScsiStatus == 0u) {
        srbStatus = SRB_STATUS_SUCCESS;
    } else if (res.ScsiStatus == SCSISTAT_CHECK_CONDITION) {
        UCHAR* senseBuf = (UCHAR*)SrbGetSenseInfoBuffer(srb);
        UCHAR senseMax = SrbGetSenseInfoBufferLength(srb);
        srbStatus = SRB_STATUS_ERROR;
        if (senseBuf != NULL && senseMax > 0u && res.SenseLength > 0u) {
            ULONG copy = (res.SenseLength < senseMax) ? res.SenseLength : senseMax;
            StorPortCopyMemory(senseBuf, res.SenseData, copy);
            srbStatus |= SRB_STATUS_AUTOSENSE_VALID;
        }
    } else if (res.ScsiStatus == 0x08u) { /* BUSY */
        srbStatus = SRB_STATUS_BUSY;
    }

    SrbSetSrbStatus(srb, srbStatus);
    if (srbExt != NULL) {
        srbExt->Active = FALSE;
    }
    UkeUfsMemBarrier();
    Ext->SlotSrbs[Slot] = NULL;
    Ext->ActiveSlotMask &= ~(1u << Slot);
    StorPortNotification(RequestComplete, Ext, srb);
}

typedef struct _UKE_UFS_SUBMIT_CTX {
    ULONG Slot;
    PVOID Srb;
} UKE_UFS_SUBMIT_CTX, *PUKE_UFS_SUBMIT_CTX;

static STOR_SYNCHRONIZED_ACCESS UkeUfsSubmitSlotSynced;
static BOOLEAN UkeUfsSubmitSlotSynced(_In_ PVOID HwDeviceExtension, _In_ PVOID Context) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)HwDeviceExtension;
    PUKE_UFS_SUBMIT_CTX ctx = (PUKE_UFS_SUBMIT_CTX)Context;
    ULONG bit = (1u << ctx->Slot);
    ext->SlotSrbs[ctx->Slot] = ctx->Srb;
    ext->ActiveSlotMask |= bit;
    UkeUfsMemBarrier();
    UkeUfsRegWrite(ext, UFS_REG_UTRLDBR, bit);
    return TRUE;
}

static VOID UkeUfsSubmitSlot(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Slot, _In_ PVOID Srb) {
    UKE_UFS_SUBMIT_CTX ctx;
    ctx.Slot = Slot;
    ctx.Srb = Srb;
    if (Ext->DumpMode != 0u) {
        (VOID)UkeUfsSubmitSlotSynced(Ext, &ctx);
    } else {
        (VOID)StorPortSynchronizeAccess(Ext, UkeUfsSubmitSlotSynced, &ctx);
    }
}

typedef struct _UKE_UFS_CLEAR_SLOT_CTX {
    ULONG Slot;
    PVOID CapturedSrb;
} UKE_UFS_CLEAR_SLOT_CTX, *PUKE_UFS_CLEAR_SLOT_CTX;

static STOR_SYNCHRONIZED_ACCESS UkeUfsClearSlotSynced;
static BOOLEAN UkeUfsClearSlotSynced(_In_ PVOID HwDeviceExtension, _In_ PVOID Context) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)HwDeviceExtension;
    PUKE_UFS_CLEAR_SLOT_CTX ctx = (PUKE_UFS_CLEAR_SLOT_CTX)Context;
    ULONG slot = ctx->Slot;
    ctx->CapturedSrb = ext->SlotSrbs[slot];
    if (slot < UFS_MAX_TRD_SLOTS) {
        UkeUfsRegWrite(ext, UFS_REG_UTRLCLR, ~(1u << slot));
        ext->SlotSrbs[slot] = NULL;
        ext->ActiveSlotMask &= ~(1u << slot);
    }
    return TRUE;
}

typedef struct _UKE_UFS_CLEAR_ALL_CTX {
    PVOID CapturedSrbs[UFS_MAX_TRD_SLOTS];
    ULONG Count;
} UKE_UFS_CLEAR_ALL_CTX, *PUKE_UFS_CLEAR_ALL_CTX;

static STOR_SYNCHRONIZED_ACCESS UkeUfsClearAllSlotsSynced;
static BOOLEAN UkeUfsClearAllSlotsSynced(_In_ PVOID HwDeviceExtension, _In_ PVOID Context) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)HwDeviceExtension;
    PUKE_UFS_CLEAR_ALL_CTX ctx = (PUKE_UFS_CLEAR_ALL_CTX)Context;
    ULONG slot;
    ctx->Count = 0u;
    UkeUfsRegWrite(ext, UFS_REG_IE, 0u);
    UkeUfsRegWrite(ext, UFS_REG_UTRLCLR, 0u);
    for (slot = 0u; slot < ext->MaxScsiSlots; ++slot) {
        if (ext->SlotSrbs[slot] != NULL) {
            ctx->CapturedSrbs[ctx->Count++] = ext->SlotSrbs[slot];
            ext->SlotSrbs[slot] = NULL;
        }
    }
    ext->ActiveSlotMask = 0u;
    return TRUE;
}

static ULONG UkeUfsAllocSlot(_In_ PUKE_UFS_EXTENSION Ext) {
    ULONG slot;
    for (slot = 0u; slot < Ext->MaxScsiSlots; ++slot) {
        if ((Ext->ActiveSlotMask & (1u << slot)) == 0u && Ext->SlotSrbs[slot] == NULL) {
            return slot;
        }
    }
    return UFS_MAX_TRD_SLOTS;
}

_Use_decl_annotations_
ULONG UkeUfsFindAdapter(
    PVOID DeviceExtension,
    PVOID HwContext,
    PVOID BusInformation,
    PCHAR ArgumentString,
    PPORT_CONFIGURATION_INFORMATION ConfigInfo,
    PBOOLEAN Again
) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    UCHAR argDumpMode;
    UNREFERENCED_PARAMETER(HwContext);
    UNREFERENCED_PARAMETER(BusInformation);
    *Again = FALSE;

    UkeUfsMemZero(ext, sizeof(*ext));

    /*
     * Detect crash-dump / hibernation / mark-memory / resume mode via BOTH
     * ConfigInfo->DumpMode and HwStorFindAdapter ArgumentString ("dump=1", "hiber=1", etc.).
     */
    argDumpMode = UkeUfsParseDumpArgumentString((const char*)ArgumentString);
    if (ConfigInfo->DumpMode != 0u) {
        ext->DumpMode = ConfigInfo->DumpMode;
    } else {
        ext->DumpMode = argDumpMode;
    }

    if (ext->DumpMode != 0u) {
        /* Dump/Hiber mode: NEVER access registry; cap pool <= 32 KiB and use single slot 0. */
        ext->MaxScsiSlots = UFS_DUMP_MAX_SCSI_SLOTS;
        ext->InternalSlot = UFS_DUMP_INTERNAL_SLOT;
        ext->PoolBytes = UFS_DUMP_UNCACHED_POOL_BYTES;
        ext->MaxTransferLength = UFS_DUMP_MAX_XFER_BYTES;

        UkeUfsInitDefaultConfig(ext, TRUE);
        if (ConfigInfo->MiniportDumpData != NULL) {
            const UKE_UFS_DUMP_PRIVATE_DATA* priv = (const UKE_UFS_DUMP_PRIVATE_DATA*)ConfigInfo->MiniportDumpData;
            if (priv->Magic == UKE_UFS_DUMP_DATA_MAGIC &&
                priv->Version == UKE_UFS_DUMP_DATA_VERSION &&
                priv->Size == sizeof(UKE_UFS_DUMP_PRIVATE_DATA)) {
                ext->Config = priv->Config;
                UkeUfsSanitizeConfig(ext);
            }
        }
    } else {
        ext->MaxScsiSlots = UFS_MAX_SCSI_SLOTS;
        ext->InternalSlot = UFS_MAX_INTERNAL_SLOT;
        ext->PoolBytes = UFS_UNCACHED_POOL_BYTES;
        ext->MaxTransferLength = UFS_MAX_XFER_BYTES;
        UkeUfsReadConfig(ext);

        ext->DumpData.Magic = UKE_UFS_DUMP_DATA_MAGIC;
        ext->DumpData.Version = UKE_UFS_DUMP_DATA_VERSION;
        ext->DumpData.Size = sizeof(UKE_UFS_DUMP_PRIVATE_DATA);
        ext->DumpData.Config = ext->Config;
    }

    if (!UkeUfsMapRange(ext, ConfigInfo)) {
        return SP_RETURN_NOT_FOUND;
    }

    ConfigInfo->MaximumTransferLength = ext->MaxTransferLength;
    ConfigInfo->NumberOfPhysicalBreaks =
        (ext->DumpMode != 0u) ? UFS_DUMP_MAX_PRDT_BREAKS : (UFS_MAX_PRDT_ENTRIES - 1u);
    ConfigInfo->AlignmentMask = 3u; /* DWORD alignment for UFSHCI PRDT */
    ConfigInfo->NumberOfBuses = 1u;
    ConfigInfo->InitiatorBusId[0] = 0xFFu;
    ConfigInfo->MaximumNumberOfTargets = 1u;
    ConfigInfo->MaximumNumberOfLogicalUnits = 8u;
    ConfigInfo->MaxNumberOfIO = ext->MaxScsiSlots;
    ConfigInfo->MaxIOsPerLun = ext->MaxScsiSlots;
    ConfigInfo->InitialLunQueueDepth = (USHORT)ext->MaxScsiSlots;
    ConfigInfo->ScatterGather = TRUE;
    ConfigInfo->Master = TRUE;
    ConfigInfo->CachesData = FALSE;
    ConfigInfo->WmiDataProvider = FALSE;
    ConfigInfo->MultipleRequestPerLu = (ext->DumpMode == 0u) ? TRUE : FALSE;
    ConfigInfo->TaggedQueuing = (ext->DumpMode == 0u) ? TRUE : FALSE;
    ConfigInfo->MapBuffers = STOR_MAP_NON_READ_WRITE_BUFFERS;
    ConfigInfo->Dma64BitAddresses = SCSI_DMA64_MINIPORT_FULL64BIT_SUPPORTED;
    ConfigInfo->SynchronizationModel = StorSynchronizeHalfDuplex;

    if (!UkeUfsAllocatePool(ext, ConfigInfo)) {
        StorPortFreeDeviceBase(ext, ext->MmioBase);
        ext->MmioBase = NULL;
        return SP_RETURN_ERROR;
    }

    return SP_RETURN_FOUND;
}

_Use_decl_annotations_
BOOLEAN UkeUfsHwInitialize(PVOID DeviceExtension) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    /*
     * Microsoft boot-drive restriction: in dump/hiber mode the boot device MUST be
     * completely accessible before HwStorInitialize returns (do not defer to PassiveInit).
     */
    if (ext->DumpMode != 0u) {
        ext->AdapterReady = UkeUfsInitController(ext, FALSE);
        return ext->AdapterReady;
    }
    if (!StorPortEnablePassiveInitialization(ext, UkeUfsPassiveInitialize)) {
        ext->AdapterReady = UkeUfsInitController(ext, FALSE);
        return ext->AdapterReady;
    }
    return TRUE;
}

_Use_decl_annotations_
BOOLEAN UkeUfsPassiveInitialize(PVOID DeviceExtension) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    BOOLEAN ok = UkeUfsInitController(ext, TRUE);
    ext->AdapterReady = ok;
    return ok;
}

_Use_decl_annotations_
BOOLEAN UkeUfsBuildIo(PVOID DeviceExtension, PSCSI_REQUEST_BLOCK Srb) {
    UNREFERENCED_PARAMETER(DeviceExtension);
    UNREFERENCED_PARAMETER(Srb);
    return TRUE;
}

_Use_decl_annotations_
BOOLEAN UkeUfsStartIo(PVOID DeviceExtension, PSCSI_REQUEST_BLOCK Srb) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    PVOID req = (PVOID)Srb;
    ULONG func = SrbGetSrbFunction(req);
    UCHAR pathId = SrbGetPathId(req);
    UCHAR targetId = SrbGetTargetId(req);
    UCHAR lun = SrbGetLun(req);
    PUKE_UFS_SRB_EXT srbExt;
    ULONG slot;
    ULONG srbFlags;
    ULONG xferLen;
    uint32_t dd = UFS_TRD_DD_NONE;
    uint16_t prdtCount = 0u;
    UKE_UFS_UCD_SLOT* ucd;
    uint64_t ucdPhys;
    const UCHAR* cdb;
    UCHAR cdbLen;

    if (func == SRB_FUNCTION_DUMP_POINTERS) {
        PMINIPORT_DUMP_POINTERS dp = (PMINIPORT_DUMP_POINTERS)SrbGetDataBuffer(req);
        ULONG dpLen = SrbGetDataTransferLength(req);
        if (dp != NULL && dpLen >= sizeof(MINIPORT_DUMP_POINTERS)) {
            dp->Version = DUMP_MINIPORT_VERSION_1;
            dp->MappedRegisterBase = ext->MmioBase;
            dp->MiniportPrivateDumpData = &ext->DumpData;
            dp->CommonBufferSize = UFS_DUMP_UNCACHED_POOL_BYTES;
            SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        } else {
            SrbSetSrbStatus(req, SRB_STATUS_INVALID_REQUEST);
        }
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_FREE_DUMP_POINTERS) {
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_PNP || func == SRB_FUNCTION_POWER) {
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_FLUSH || func == SRB_FUNCTION_SHUTDOWN) {
        UCHAR flushLun = (lun < 8u) ? lun : 0u;
        BOOLEAN skipFlush = (!ext->AdapterReady) ||
            (ext->Config.ReadOnlyMode != 0u) ||
            (ext->Config.WriteAllowEndLba > ext->Config.WriteAllowStartLba &&
             flushLun != (UCHAR)ext->Config.WriteAllowLun);
        if (skipFlush) {
            SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
            StorPortNotification(RequestComplete, ext, req);
            return TRUE;
        }
        if (ext->DumpMode != 0u) {
            BOOLEAN ok = UkeUfsSyncCacheLun(ext, flushLun);
            SrbSetSrbStatus(req, ok ? SRB_STATUS_SUCCESS : SRB_STATUS_ERROR);
            StorPortNotification(RequestComplete, ext, req);
            return TRUE;
        }
        /* F4: Normal mode submits SYNCHRONIZE CACHE(10) asynchronously on a regular SCSI slot */
        slot = UkeUfsAllocSlot(ext);
        if (slot >= ext->MaxScsiSlots) {
            SrbSetSrbStatus(req, SRB_STATUS_BUSY);
            StorPortNotification(RequestComplete, ext, req);
            return TRUE;
        }
        {
            uint8_t syncCdb[10];
            UkeUfsMemZero(syncCdb, sizeof(syncCdb));
            syncCdb[0] = 0x35u;
            ucd = &ext->Ucds[slot];
            ucdPhys = ext->UcdsPhysBase + (uint64_t)slot * UFS_UCD_SLOT_STRIDE_BYTES;
            srbExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(req);
            if (srbExt != NULL) {
                srbExt->Slot = (UCHAR)slot;
                srbExt->Active = TRUE;
                srbExt->UsedBounce = FALSE;
                srbExt->CdbOpcode = 0x35u;
                srbExt->Lun = flushLun;
                srbExt->BounceBytes = 0u;
            }
            UkeUfsEncodeCommand(ucd, (uint8_t)slot, flushLun, UFS_TRD_DD_NONE, 0u, syncCdb, sizeof(syncCdb));
            UkeUfsEncodeUtrd(
                &ext->Utrl[slot],
                ucdPhys,
                UFS_TRD_DD_NONE,
                UFS_UCD_RESP_OFFSET_BYTES,
                UFS_UCD_RESP_MAX_BYTES,
                UFS_UCD_PRDT_OFFSET_BYTES,
                0u
            );
            UkeUfsSubmitSlot(ext, slot, req);
        }
        return TRUE;
    }
    if (func == SRB_FUNCTION_ABORT_COMMAND) {
        if (ext->DumpMode != 0u) {
            SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
            StorPortNotification(RequestComplete, ext, req);
            return TRUE;
        }
        {
            PVOID targetSrb = SrbGetNextSrb(req);
            ULONG foundSlot = UFS_MAX_TRD_SLOTS;
            ULONG s;
            for (s = 0u; s < ext->MaxScsiSlots; ++s) {
                if (ext->SlotSrbs[s] != NULL && ext->SlotSrbs[s] == targetSrb) {
                    foundSlot = s;
                    break;
                }
            }
            if (foundSlot < ext->MaxScsiSlots) {
                BOOLEAN tmOk = UkeUfsSendTaskMgmt(ext, lun, UFS_TM_FUNC_ABORT_TASK, (UCHAR)foundSlot);
                if (tmOk) {
                    UKE_UFS_CLEAR_SLOT_CTX clrCtx;
                    clrCtx.Slot = foundSlot;
                    clrCtx.CapturedSrb = NULL;
                    (VOID)StorPortSynchronizeAccess(ext, UkeUfsClearSlotSynced, &clrCtx);
                    if (clrCtx.CapturedSrb != NULL) {
                        PUKE_UFS_SRB_EXT capExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(clrCtx.CapturedSrb);
                        if (capExt != NULL) {
                            capExt->Active = FALSE;
                        }
                        SrbSetSrbStatus(clrCtx.CapturedSrb, SRB_STATUS_ABORTED);
                        StorPortNotification(RequestComplete, ext, clrCtx.CapturedSrb);
                    }
                } else {
                    (VOID)UkeUfsResetBus(ext, pathId);
                }
            }
        }
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_RESET_LOGICAL_UNIT) {
        if (ext->DumpMode == 0u) {
            BOOLEAN tmOk = UkeUfsSendTaskMgmt(ext, lun, UFS_TM_FUNC_LOGICAL_UNIT_RESET, 0u);
            if (tmOk) {
                ULONG s;
                for (s = 0u; s < ext->MaxScsiSlots; ++s) {
                    PVOID activeSrb = ext->SlotSrbs[s];
                    if (activeSrb != NULL && SrbGetLun(activeSrb) == lun) {
                        UKE_UFS_CLEAR_SLOT_CTX clrCtx;
                        clrCtx.Slot = s;
                        clrCtx.CapturedSrb = NULL;
                        (VOID)StorPortSynchronizeAccess(ext, UkeUfsClearSlotSynced, &clrCtx);
                        if (clrCtx.CapturedSrb != NULL) {
                            PUKE_UFS_SRB_EXT capExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(clrCtx.CapturedSrb);
                            if (capExt != NULL) {
                                capExt->Active = FALSE;
                            }
                            SrbSetSrbStatus(clrCtx.CapturedSrb, SRB_STATUS_BUS_RESET);
                            StorPortNotification(RequestComplete, ext, clrCtx.CapturedSrb);
                        }
                    }
                }
            } else {
                (VOID)UkeUfsResetBus(ext, pathId);
            }
        }
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_RESET_BUS || func == SRB_FUNCTION_RESET_DEVICE) {
        /* Microsoft boot-drive restriction: disregard bus reset requests in dump mode. */
        if (ext->DumpMode == 0u) {
            UkeUfsResetBus(ext, pathId);
        }
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_IO_CONTROL) {
        PVOID dataBuf = NULL;
        ULONG bufLen = SrbGetDataTransferLength(req);
        PSRB_IO_CONTROL sic;
        UCHAR srbSt = SRB_STATUS_INVALID_REQUEST;

        if (StorPortGetSystemAddress(ext, (PSCSI_REQUEST_BLOCK)req, &dataBuf) != STOR_STATUS_SUCCESS ||
            dataBuf == NULL) {
            dataBuf = SrbGetDataBuffer(req);
        }
        if (dataBuf != NULL && bufLen >= sizeof(SRB_IO_CONTROL)) {
            sic = (PSRB_IO_CONTROL)dataBuf;
            if (sic->HeaderLength >= sizeof(SRB_IO_CONTROL) &&
                sic->Signature[0] == 'U' && sic->Signature[1] == 'K' &&
                sic->Signature[2] == 'E' && sic->Signature[3] == 'R' &&
                sic->Signature[4] == 'P' && sic->Signature[5] == 'M' &&
                sic->Signature[6] == 'B' && sic->Signature[7] == '0') {
                ULONG hdrLen = sic->HeaderLength;
                ULONG payloadAvail = (bufLen >= hdrLen) ? (bufLen - hdrLen) : 0u;
                PUCHAR payload = (PUCHAR)dataBuf + hdrLen;
                if (sic->ControlCode == UKE_UFS_RPMB_CTL_GET_INFO &&
                    payloadAvail >= sizeof(UKE_UFS_RPMB_INFO_DATA)) {
                    sic->ReturnCode = UkeUfsRpmbGetInfo(ext, (UKE_UFS_RPMB_INFO_DATA*)payload);
                    srbSt = SRB_STATUS_SUCCESS;
                } else if (sic->ControlCode == UKE_UFS_RPMB_CTL_READ_FRAMES &&
                           payloadAvail >= sizeof(UKE_UFS_RPMB_READ_HDR)) {
                    UKE_UFS_RPMB_READ_HDR* rh = (UKE_UFS_RPMB_READ_HDR*)payload;
                    PUCHAR rspPtr = payload + sizeof(UKE_UFS_RPMB_READ_HDR);
                    ULONG rspCap = payloadAvail - (ULONG)sizeof(UKE_UFS_RPMB_READ_HDR);
                    sic->ReturnCode = UkeUfsRpmbReadFrames(ext, rh, rspPtr, rspCap);
                    srbSt = SRB_STATUS_SUCCESS;
                } else {
                    sic->ReturnCode = UKE_UFS_RPMB_ERR_INVALID;
                    srbSt = SRB_STATUS_SUCCESS;
                }
            } else if (sic->HeaderLength >= sizeof(SRB_IO_CONTROL) &&
                       sic->Signature[0] == 'U' && sic->Signature[1] == 'K' &&
                       sic->Signature[2] == 'E' && sic->Signature[3] == 'G' &&
                       sic->Signature[4] == 'P' && sic->Signature[5] == 'T' &&
                       sic->Signature[6] == '0' && sic->Signature[7] == '0') {
                ULONG hdrLen = sic->HeaderLength;
                ULONG payloadAvail = (bufLen >= hdrLen) ? (bufLen - hdrLen) : 0u;
                PUCHAR payload = (PUCHAR)dataBuf + hdrLen;
                if (sic->ControlCode == UKE_UFS_GPT_CTL_WRITE_LBA &&
                    payloadAvail >= sizeof(UKE_UFS_GPT_WRITE_HDR)) {
                    UKE_UFS_GPT_WRITE_HDR* gh = (UKE_UFS_GPT_WRITE_HDR*)payload;
                    const UCHAR* dataPtr = payload + sizeof(UKE_UFS_GPT_WRITE_HDR);
                    ULONG dataLen = payloadAvail - (ULONG)sizeof(UKE_UFS_GPT_WRITE_HDR);
                    sic->ReturnCode = UkeUfsGptWriteLbas(ext, gh, dataPtr, dataLen);
                    srbSt = SRB_STATUS_SUCCESS;
                } else if (sic->ControlCode == UKE_UFS_GPT_CTL_SET_BOOT_LUN &&
                           payloadAvail >= sizeof(UKE_UFS_GPT_BOOTLUN_REQ)) {
                    UKE_UFS_GPT_BOOTLUN_REQ* br = (UKE_UFS_GPT_BOOTLUN_REQ*)payload;
                    sic->ReturnCode = UkeUfsSetBootLunEn(ext, br->BootLunEn);
                    srbSt = SRB_STATUS_SUCCESS;
                } else {
                    sic->ReturnCode = UKE_UFS_GPT_ERR_INVALID;
                    srbSt = SRB_STATUS_SUCCESS;
                }
            }
        }
        SrbSetSrbStatus(req, srbSt);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func != SRB_FUNCTION_EXECUTE_SCSI) {
        SrbSetSrbStatus(req, SRB_STATUS_INVALID_REQUEST);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    if (!ext->AdapterReady || pathId != 0u || targetId != 0u || lun >= 8u) {
        SrbSetSrbStatus(req, SRB_STATUS_NO_DEVICE);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    cdb = (const UCHAR*)SrbGetCdb(req);
    cdbLen = SrbGetCdbLength(req);
    if (cdb == NULL || cdbLen == 0u) {
        SrbSetSrbStatus(req, SRB_STATUS_INVALID_REQUEST);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    if (UkeUfsIsWriteCommand(cdb[0])) {
        if (cdb[0] == 0x35u || cdb[0] == 0x91u) {
            if (ext->Config.ReadOnlyMode != 0u ||
                (ext->Config.WriteAllowEndLba > ext->Config.WriteAllowStartLba &&
                 lun != (UCHAR)ext->Config.WriteAllowLun)) {
                SrbSetScsiStatus(req, SCSISTAT_GOOD);
                SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
                StorPortNotification(RequestComplete, ext, req);
                return TRUE;
            }
        } else if (cdb[0] == 0x42u) {
            PVOID unmapBuf = NULL;
            ULONG unmapLen = SrbGetDataTransferLength(req);
            if (StorPortGetSystemAddress(ext, (PSCSI_REQUEST_BLOCK)req, &unmapBuf) != STOR_STATUS_SUCCESS) {
                unmapBuf = NULL;
            }
            if (!UkeUfsIsUnmapPayloadAllowed(
                    (uint8_t)ext->Config.ReadOnlyMode,
                    lun,
                    cdb,
                    cdbLen,
                    (const uint8_t*)unmapBuf,
                    unmapLen,
                    (uint8_t)ext->Config.WriteAllowLun,
                    (uint64_t)ext->Config.WriteAllowStartLba,
                    (uint64_t)ext->Config.WriteAllowEndLba)) {
                UkeUfsCompleteWithSense(ext, req, SRB_STATUS_ERROR, SCSISTAT_CHECK_CONDITION,
                                        SCSI_SENSE_DATA_PROTECT, 0x27u, 0x00u);
                return TRUE;
            }
        } else if (!UkeUfsIsWriteAllowed(
                (uint8_t)ext->Config.ReadOnlyMode,
                lun,
                cdb,
                cdbLen,
                (uint8_t)ext->Config.WriteAllowLun,
                (uint64_t)ext->Config.WriteAllowStartLba,
                (uint64_t)ext->Config.WriteAllowEndLba)) {
            UkeUfsCompleteWithSense(ext, req, SRB_STATUS_ERROR, SCSISTAT_CHECK_CONDITION,
                                    SCSI_SENSE_DATA_PROTECT, 0x27u, 0x00u);
            return TRUE;
        }
    }

    slot = UkeUfsAllocSlot(ext);
    if (slot >= ext->MaxScsiSlots) {
        SrbSetSrbStatus(req, SRB_STATUS_BUSY);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    srbFlags = SrbGetSrbFlags(req);
    xferLen = SrbGetDataTransferLength(req);
    if (xferLen > ext->MaxTransferLength) {
        SrbSetSrbStatus(req, SRB_STATUS_INVALID_REQUEST);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    if (xferLen > 0u) {
        if ((srbFlags & SRB_FLAGS_DATA_OUT) != 0u) {
            dd = UFS_TRD_DD_WRITE;
        } else if ((srbFlags & SRB_FLAGS_DATA_IN) != 0u) {
            dd = UFS_TRD_DD_READ;
        }
    }

    ucd = &ext->Ucds[slot];
    ucdPhys = ext->UcdsPhysBase + (uint64_t)slot * UFS_UCD_SLOT_STRIDE_BYTES;
    srbExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(req);
    if (srbExt != NULL) {
        srbExt->Slot = (UCHAR)slot;
        srbExt->Active = TRUE;
        srbExt->UsedBounce = FALSE;
        srbExt->CdbOpcode = cdb[0];
        srbExt->Lun = lun;
        srbExt->BounceBytes = 0u;
    }

    UkeUfsEncodeCommand(ucd, (uint8_t)slot, lun, dd, xferLen, cdb, cdbLen);

    if (dd != UFS_TRD_DD_NONE && xferLen > 0u) {
        PSTOR_SCATTER_GATHER_LIST sgl = StorPortGetScatterGatherList(ext, (PSCSI_REQUEST_BLOCK)req);
        uint16_t maxPrdt = (ext->DumpMode != 0u) ? (uint16_t)UFS_DUMP_MAX_PRDT_ENTRIES : (uint16_t)UFS_MAX_PRDT_ENTRIES;
        BOOLEAN unaligned = FALSE;
        ULONG k;

        if (sgl != NULL && sgl->NumberOfElements > 0u && sgl->NumberOfElements <= maxPrdt) {
            for (k = 0u; k < sgl->NumberOfElements; ++k) {
                uint64_t pa = (uint64_t)sgl->List[k].PhysicalAddress.QuadPart;
                uint32_t segLen = sgl->List[k].Length;
                if ((pa & 3ull) != 0ull || (segLen & 3u) != 0u) {
                    unaligned = TRUE;
                    prdtCount = 0u;
                    break;
                }
                prdtCount = UkeUfsAppendPrdtSegment(ucd->Prdt, maxPrdt, prdtCount, pa, segLen);
                if (prdtCount == 0u) {
                    unaligned = TRUE;
                    break;
                }
            }
        } else {
            unaligned = TRUE;
        }

        if (unaligned) {
            PVOID dataBuf = NULL;
            if (xferLen <= sizeof(ucd->TailPad) &&
                StorPortGetSystemAddress(ext, (PSCSI_REQUEST_BLOCK)req, &dataBuf) == STOR_STATUS_SUCCESS &&
                dataBuf != NULL) {
                UkeUfsMemZero(ucd->TailPad, sizeof(ucd->TailPad));
                if (dd == UFS_TRD_DD_WRITE) {
                    StorPortCopyMemory(ucd->TailPad, dataBuf, xferLen);
                }
                prdtCount = UkeUfsAppendPrdtSegment(
                    ucd->Prdt, maxPrdt, 0u,
                    ucdPhys + offsetof(UKE_UFS_UCD_SLOT, TailPad),
                    xferLen
                );
                if (srbExt != NULL && prdtCount > 0u) {
                    srbExt->UsedBounce = TRUE;
                    srbExt->BounceBytes = xferLen;
                }
            }
        }

        if (prdtCount == 0u) {
            if (srbExt != NULL) {
                srbExt->Active = FALSE;
            }
            SrbSetSrbStatus(req, SRB_STATUS_INVALID_REQUEST);
            StorPortNotification(RequestComplete, ext, req);
            return TRUE;
        }
    }

    UkeUfsEncodeUtrd(
        &ext->Utrl[slot],
        ucdPhys,
        dd,
        UFS_UCD_RESP_OFFSET_BYTES,
        UFS_UCD_RESP_MAX_BYTES,
        UFS_UCD_PRDT_OFFSET_BYTES,
        prdtCount
    );

    UkeUfsSubmitSlot(ext, slot, req);
    return TRUE;
}

_Use_decl_annotations_
BOOLEAN UkeUfsInterrupt(PVOID DeviceExtension) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    BOOLEAN handled = FALSE;
    ULONG fatalMask = 0u;
    ULONG pass;
    ULONG slot;

    for (pass = 0u; pass < 8u; ++pass) {
        ULONG isVal = UkeUfsRegRead(ext, UFS_REG_IS);
        ULONG runtimeIs = isVal & UFS_IE_RUNTIME_MASK;
        ULONG active;
        ULONG dbr;
        ULONG completed;

        if (runtimeIs != 0u) {
            /* Clear interrupt status (W1C) BEFORE sampling UTRLDBR so completions
             * arriving concurrently cannot have their newly asserted UTRCS wiped
             * without being observed in UTRLDBR on this or the next pass. */
            UkeUfsRegWrite(ext, UFS_REG_IS, runtimeIs);
            UkeUfsMemBarrier();
            handled = TRUE;
            fatalMask |= (isVal & UFS_IS_FATAL_ERRORS);
        }

        active = ext->ActiveSlotMask;
        dbr = UkeUfsRegRead(ext, UFS_REG_UTRLDBR);
        completed = active & ~dbr;
        if (completed == 0u) {
            break;
        }

        handled = TRUE;
        UkeUfsMemBarrier();
        for (slot = 0u; slot < ext->MaxScsiSlots; ++slot) {
            if ((completed & (1u << slot)) != 0u) {
                UkeUfsCompleteSlot(ext, slot);
            }
        }
    }

    if (fatalMask != 0u) {
        if (ext->DumpMode != 0u) {
            /* In dump mode, complete any stuck active slot with error instead of triggering bus reset. */
            for (slot = 0u; slot < ext->MaxScsiSlots; ++slot) {
                PVOID srb = ext->SlotSrbs[slot];
                if (srb != NULL) {
                    ext->SlotSrbs[slot] = NULL;
                    ext->ActiveSlotMask &= ~(1u << slot);
                    SrbSetSrbStatus(srb, SRB_STATUS_ERROR);
                    StorPortNotification(RequestComplete, ext, srb);
                }
            }
        } else {
            StorPortNotification(ResetDetected, ext, 0);
        }
    }
    return handled;
}

_Use_decl_annotations_
BOOLEAN UkeUfsResetBus(PVOID DeviceExtension, ULONG PathId) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    UKE_UFS_CLEAR_ALL_CTX clrCtx;
    ULONG i;
    UNREFERENCED_PARAMETER(PathId);

    /* Microsoft boot-drive restriction: disregard bus reset requests in dump/hiber mode. */
    if (ext->DumpMode != 0u) {
        return TRUE;
    }

    ext->InReset = TRUE;
    UkeUfsMemZero(&clrCtx, sizeof(clrCtx));
    (VOID)StorPortSynchronizeAccess(ext, UkeUfsClearAllSlotsSynced, &clrCtx);
    for (i = 0u; i < clrCtx.Count; ++i) {
        PVOID srb = clrCtx.CapturedSrbs[i];
        if (srb != NULL) {
            PUKE_UFS_SRB_EXT srbExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(srb);
            if (srbExt != NULL) {
                srbExt->Active = FALSE;
            }
            SrbSetSrbStatus(srb, SRB_STATUS_BUS_RESET);
            StorPortNotification(RequestComplete, ext, srb);
        }
    }
    ext->AdapterReady = UkeUfsInitController(ext, FALSE);
    ext->InReset = FALSE;
    return ext->AdapterReady;
}

_Use_decl_annotations_
SCSI_ADAPTER_CONTROL_STATUS UkeUfsAdapterControl(
    PVOID DeviceExtension,
    SCSI_ADAPTER_CONTROL_TYPE ControlType,
    PVOID Parameters
) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    PSCSI_SUPPORTED_CONTROL_TYPE_LIST ctlList;

    switch (ControlType) {
    case ScsiQuerySupportedControlTypes:
        ctlList = (PSCSI_SUPPORTED_CONTROL_TYPE_LIST)Parameters;
        if (ctlList->MaxControlType > ScsiStopAdapter) {
            ctlList->SupportedTypeList[ScsiStopAdapter] = TRUE;
        }
        if (ctlList->MaxControlType > ScsiRestartAdapter) {
            ctlList->SupportedTypeList[ScsiRestartAdapter] = TRUE;
        }
        return ScsiAdapterControlSuccess;

    case ScsiStopAdapter:
        /* Keep MmioBase mapped across ScsiStopAdapter so ScsiRestartAdapter succeeds on S3/S4 resume. */
        if (ext->MmioBase != NULL) {
            ULONG waitLoops;
            ULONG s;
            UkeUfsRegWrite(ext, UFS_REG_IE, 0u);
            for (waitLoops = 0u; waitLoops < 500u; ++waitLoops) {
                if (UkeUfsRegRead(ext, UFS_REG_UTRLDBR) == 0u &&
                    UkeUfsRegRead(ext, UFS_REG_UTMRLDBR) == 0u) {
                    break;
                }
                StorPortStallExecution(100u);
            }
            if (UkeUfsRegRead(ext, UFS_REG_UTRLDBR) != 0u) {
                UkeUfsRegWrite(ext, UFS_REG_UTRLCLR, 0u);
            }
            if (UkeUfsRegRead(ext, UFS_REG_UTMRLDBR) != 0u) {
                UkeUfsRegWrite(ext, UFS_REG_UTMRLCLR, 0u);
            }
            UkeUfsRegWrite(ext, UFS_REG_UTRLRSR, 0u);
            UkeUfsRegWrite(ext, UFS_REG_UTMRLRSR, 0u);
            for (s = 0u; s < ext->MaxScsiSlots; ++s) {
                PVOID srb = ext->SlotSrbs[s];
                if (srb != NULL) {
                    ext->SlotSrbs[s] = NULL;
                    ext->ActiveSlotMask &= ~(1u << s);
                    SrbSetSrbStatus(srb, SRB_STATUS_BUS_RESET);
                    StorPortNotification(RequestComplete, ext, srb);
                }
            }
        }
        ext->AdapterReady = FALSE;
        return ScsiAdapterControlSuccess;

    case ScsiRestartAdapter:
        /* ScsiRestartAdapter runs at DIRQL: NEVER pass AtPassive=TRUE. */
        ext->AdapterReady = (ext->MmioBase != NULL) ? UkeUfsInitController(ext, FALSE) : FALSE;
        return ext->AdapterReady ? ScsiAdapterControlSuccess : ScsiAdapterControlUnsuccessful;

    default:
        return ScsiAdapterControlUnsuccessful;
    }
}

ULONG DriverEntry(_In_ PVOID DriverObject, _In_ PVOID RegistryPath) {
    HW_INITIALIZATION_DATA init;
    UkeUfsMemZero(&init, sizeof(init));

    init.HwInitializationDataSize = sizeof(HW_INITIALIZATION_DATA);
    init.AdapterInterfaceType = (INTERFACE_TYPE)17; /* ACPIBus */
    init.HwInitialize = UkeUfsHwInitialize;
    init.HwStartIo = UkeUfsStartIo;
    init.HwInterrupt = UkeUfsInterrupt;
#pragma warning(push)
#pragma warning(disable: 4152)
    init.HwFindAdapter = UkeUfsFindAdapter;
#pragma warning(pop)
    init.HwResetBus = UkeUfsResetBus;
    init.HwAdapterControl = UkeUfsAdapterControl;
    init.HwBuildIo = UkeUfsBuildIo;

    init.DeviceExtensionSize = sizeof(UKE_UFS_EXTENSION);
    init.SpecificLuExtensionSize = 4u;
    init.SrbExtensionSize = sizeof(UKE_UFS_SRB_EXT);
    init.NumberOfAccessRanges = 6u;
    init.MapBuffers = STOR_MAP_NON_READ_WRITE_BUFFERS;
    init.NeedPhysicalAddresses = TRUE;
    init.TaggedQueuing = TRUE;
    init.AutoRequestSense = TRUE;
    init.MultipleRequestPerLu = TRUE;
    init.FeatureSupport = STOR_FEATURE_ADAPTER_NOT_REQUIRE_IO_PORT |
                          STOR_FEATURE_DUMP_RESUME_CAPABLE |
                          STOR_FEATURE_DUMP_16_BYTE_ALIGNMENT;
    init.SrbTypeFlags = SRB_TYPE_FLAG_SCSI_REQUEST_BLOCK |
                        SRB_TYPE_FLAG_STORAGE_REQUEST_BLOCK;

    return StorPortInitialize(DriverObject, RegistryPath, &init, NULL);
}
