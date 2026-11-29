// SPDX-License-Identifier: MIT
#include "uke_ufs.h"

DRIVER_INITIALIZE DriverEntry;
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
    PVOID raw = StorPortGetUncachedExtension(Ext, ConfigInfo, UFS_UNCACHED_POOL_BYTES);
    STOR_PHYSICAL_ADDRESS phys;
    ULONG physLen = 0;
    ULONG_PTR rawVirt;
    ULONG_PTR alignDelta;
    if (raw == NULL) {
        return FALSE;
    }
    phys = StorPortGetPhysicalAddress(Ext, NULL, raw, &physLen);
    if (phys.QuadPart == 0 || physLen < UFS_UNCACHED_POOL_BYTES) {
        return FALSE;
    }
    rawVirt = (ULONG_PTR)raw;
    alignDelta = ((rawVirt + 4095u) & ~(ULONG_PTR)4095u) - rawVirt;
    Ext->RawUncachedBase = raw;
    Ext->PoolVirt = (PUCHAR)(rawVirt + alignDelta);
    Ext->PoolPhys.QuadPart = phys.QuadPart + (LONGLONG)alignDelta;
    RtlZeroMemory(Ext->PoolVirt, UFS_UNCACHED_POOL_BYTES - (ULONG)alignDelta);

    Ext->Utrl = (UKE_UFSHCI_UTRD*)Ext->PoolVirt;
    Ext->Utmrl = (UKE_UFSHCI_UTMRD*)(Ext->PoolVirt + 1024u);
    Ext->Ucds = (UKE_UFS_UCD_SLOT*)(Ext->PoolVirt + 4096u);
    Ext->UcdsPhysBase = (UINT64)Ext->PoolPhys.QuadPart + 4096ull;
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
        RtlZeroMemory(sense, senseLen);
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

    Ext->SlotSrbs[Slot] = NULL;
    Ext->ActiveSlotMask &= ~(1u << Slot);
    if (srb == NULL) {
        return;
    }

    srbExt = (PUKE_UFS_SRB_EXT)SrbGetMiniportContext(srb);
    if (srbExt != NULL) {
        srbExt->Active = FALSE;
    }

    UkeUfsDecodeResponse(&Ext->Utrl[Slot], &Ext->Ucds[Slot], &res);
    if (res.Ocs != UFS_TRD_OCS_SUCCESS) {
        SrbSetSrbStatus(srb, SRB_STATUS_INTERNAL_ERROR);
        StorPortNotification(RequestComplete, Ext, srb);
        return;
    }

    if (srbExt != NULL && srbExt->UsedBounce && res.ScsiStatus == 0u) {
        ULONG srbFlags = SrbGetSrbFlags(srb);
        PVOID dataBuf = SrbGetDataBuffer(srb);
        if ((srbFlags & SRB_FLAGS_DATA_IN) != 0u && dataBuf != NULL && srbExt->BounceBytes > 0u) {
            RtlCopyMemory(dataBuf, Ext->Ucds[Slot].TailPad, srbExt->BounceBytes);
        }
    }

    if (res.ScsiStatus == 0u && srbExt != NULL) {
        BOOLEAN markWp = (Ext->Config.ReadOnlyMode != 0u) ||
            (Ext->Config.WriteAllowEndLba > Ext->Config.WriteAllowStartLba &&
             srbExt->Lun != (UCHAR)Ext->Config.WriteAllowLun);
        if (markWp) {
            PVOID dataBuf = SrbGetDataBuffer(srb);
            ULONG xferLen = SrbGetDataTransferLength(srb);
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
            RtlCopyMemory(senseBuf, res.SenseData, copy);
            srbStatus |= SRB_STATUS_AUTOSENSE_VALID;
        }
    } else if (res.ScsiStatus == 0x08u) { /* BUSY */
        srbStatus = SRB_STATUS_BUSY;
    }

    SrbSetSrbStatus(srb, srbStatus);
    StorPortNotification(RequestComplete, Ext, srb);
}

static ULONG UkeUfsAllocSlot(_In_ PUKE_UFS_EXTENSION Ext) {
    ULONG slot;
    for (slot = 0u; slot < UFS_MAX_SCSI_SLOTS; ++slot) {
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
    UNREFERENCED_PARAMETER(HwContext);
    UNREFERENCED_PARAMETER(BusInformation);
    UNREFERENCED_PARAMETER(ArgumentString);
    *Again = FALSE;

    RtlZeroMemory(ext, sizeof(*ext));
    UkeUfsReadConfig(ext);

    if (!UkeUfsMapRange(ext, ConfigInfo)) {
        return SP_RETURN_NOT_FOUND;
    }

    ConfigInfo->MaximumTransferLength = UFS_MAX_XFER_BYTES;
    ConfigInfo->NumberOfPhysicalBreaks = UFS_MAX_PRDT_ENTRIES - 1u;
    ConfigInfo->AlignmentMask = 3u; /* DWORD alignment for UFSHCI PRDT */
    ConfigInfo->NumberOfBuses = 1u;
    ConfigInfo->InitiatorBusId[0] = 0xFFu;
    ConfigInfo->MaximumNumberOfTargets = 1u;
    ConfigInfo->MaximumNumberOfLogicalUnits = 8u;
    ConfigInfo->ScatterGather = TRUE;
    ConfigInfo->Master = TRUE;
    ConfigInfo->CachesData = FALSE;
    ConfigInfo->WmiDataProvider = FALSE;
    ConfigInfo->MapBuffers = STOR_MAP_NON_READ_WRITE_BUFFERS;
    ConfigInfo->Dma64BitAddresses = SCSI_DMA64_MINIPORT_SUPPORTED;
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
    if (!StorPortEnablePassiveInitialization(ext, UkeUfsPassiveInitialize)) {
        ext->AdapterReady = UkeUfsInitController(ext, (BOOLEAN)(KeGetCurrentIrql() == PASSIVE_LEVEL));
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

    if (func == SRB_FUNCTION_FLUSH || func == SRB_FUNCTION_SHUTDOWN) {
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }
    if (func == SRB_FUNCTION_RESET_BUS || func == SRB_FUNCTION_RESET_DEVICE) {
        UkeUfsResetBus(ext, pathId);
        SrbSetSrbStatus(req, SRB_STATUS_SUCCESS);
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
    if (slot >= UFS_MAX_SCSI_SLOTS) {
        SrbSetSrbStatus(req, SRB_STATUS_BUSY);
        StorPortNotification(RequestComplete, ext, req);
        return TRUE;
    }

    srbFlags = SrbGetSrbFlags(req);
    xferLen = SrbGetDataTransferLength(req);
    if (xferLen > UFS_MAX_XFER_BYTES) {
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
        UKE_UFS_SG_FRAGMENT frags[UFS_MAX_PRDT_ENTRIES];
        BOOLEAN unaligned = FALSE;
        ULONG k;

        if (sgl != NULL && sgl->NumberOfElements > 0u && sgl->NumberOfElements <= UFS_MAX_PRDT_ENTRIES) {
            for (k = 0u; k < sgl->NumberOfElements; ++k) {
                frags[k].PhysAddr = (uint64_t)sgl->List[k].PhysicalAddress.QuadPart;
                frags[k].Length = sgl->List[k].Length;
                if ((frags[k].PhysAddr & 3ull) != 0ull || (frags[k].Length & 3u) != 0u) {
                    unaligned = TRUE;
                }
            }
            if (!unaligned) {
                prdtCount = UkeUfsEncodePrdtFromFragments(
                    ucd->Prdt, UFS_MAX_PRDT_ENTRIES, frags, sgl->NumberOfElements, NULL
                );
            }
        } else {
            unaligned = TRUE;
        }

        if (unaligned) {
            PVOID dataBuf = SrbGetDataBuffer(req);
            if (dataBuf != NULL && xferLen <= sizeof(ucd->TailPad)) {
                UKE_UFS_SG_FRAGMENT bounceFrag;
                RtlZeroMemory(ucd->TailPad, sizeof(ucd->TailPad));
                if (dd == UFS_TRD_DD_WRITE) {
                    RtlCopyMemory(ucd->TailPad, dataBuf, xferLen);
                }
                bounceFrag.PhysAddr = ucdPhys + offsetof(UKE_UFS_UCD_SLOT, TailPad);
                bounceFrag.Length = xferLen;
                prdtCount = UkeUfsEncodePrdtFromFragments(ucd->Prdt, UFS_MAX_PRDT_ENTRIES, &bounceFrag, 1u, NULL);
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

    ext->SlotSrbs[slot] = req;
    ext->ActiveSlotMask |= (1u << slot);
    KeMemoryBarrier();
    UkeUfsRegWrite(ext, UFS_REG_UTRLDBR, 1u << slot);
    return TRUE;
}

_Use_decl_annotations_
BOOLEAN UkeUfsInterrupt(PVOID DeviceExtension) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    ULONG isVal = UkeUfsRegRead(ext, UFS_REG_IS);
    ULONG active;
    ULONG dbr;
    ULONG completed;
    ULONG slot;

    if ((isVal & UFS_IE_RUNTIME_MASK) == 0u) {
        return FALSE;
    }
    UkeUfsRegWrite(ext, UFS_REG_IS, isVal & UFS_IE_RUNTIME_MASK);

    active = ext->ActiveSlotMask;
    dbr = UkeUfsRegRead(ext, UFS_REG_UTRLDBR);
    completed = active & ~dbr;
    KeMemoryBarrier();

    for (slot = 0u; slot < UFS_MAX_SCSI_SLOTS; ++slot) {
        if ((completed & (1u << slot)) != 0u) {
            UkeUfsCompleteSlot(ext, slot);
        }
    }

    if ((isVal & UFS_IS_FATAL_ERRORS) != 0u) {
        StorPortNotification(ResetDetected, ext, 0);
    }
    return TRUE;
}

_Use_decl_annotations_
BOOLEAN UkeUfsResetBus(PVOID DeviceExtension, ULONG PathId) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)DeviceExtension;
    ULONG slot;
    UNREFERENCED_PARAMETER(PathId);

    ext->InReset = TRUE;
    UkeUfsRegWrite(ext, UFS_REG_UTRLCLR, 0u);
    for (slot = 0u; slot < UFS_MAX_SCSI_SLOTS; ++slot) {
        PVOID srb = ext->SlotSrbs[slot];
        if (srb != NULL) {
            ext->SlotSrbs[slot] = NULL;
            ext->ActiveSlotMask &= ~(1u << slot);
            SrbSetSrbStatus(srb, SRB_STATUS_BUS_RESET);
            StorPortNotification(RequestComplete, ext, srb);
        }
    }
    ext->AdapterReady = UkeUfsInitController(ext, (BOOLEAN)(KeGetCurrentIrql() == PASSIVE_LEVEL));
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
        if (ctlList->MaxControlType >= ScsiStopAdapter) {
            ctlList->SupportedTypeList[ScsiStopAdapter] = TRUE;
        }
        if (ctlList->MaxControlType >= ScsiRestartAdapter) {
            ctlList->SupportedTypeList[ScsiRestartAdapter] = TRUE;
        }
        return ScsiAdapterControlSuccess;

    case ScsiStopAdapter:
        UkeUfsRegWrite(ext, UFS_REG_IE, 0u);
        ext->AdapterReady = FALSE;
        if (ext->MmioBase != NULL) {
            StorPortFreeDeviceBase(ext, ext->MmioBase);
            ext->MmioBase = NULL;
        }
        return ScsiAdapterControlSuccess;

    case ScsiRestartAdapter:
        ext->AdapterReady = (ext->MmioBase != NULL) ? UkeUfsInitController(ext, TRUE) : FALSE;
        return ext->AdapterReady ? ScsiAdapterControlSuccess : ScsiAdapterControlUnsuccessful;

    default:
        return ScsiAdapterControlUnsuccessful;
    }
}

_Use_decl_annotations_
NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
    HW_INITIALIZATION_DATA init;
    RtlZeroMemory(&init, sizeof(init));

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
                          STOR_FEATURE_FULL_PNP_DEVICE_CAPABILITIES;
    init.SrbTypeFlags = SRB_TYPE_FLAG_SCSI_REQUEST_BLOCK |
                        SRB_TYPE_FLAG_STORAGE_REQUEST_BLOCK;

    return (NTSTATUS)StorPortInitialize(DriverObject, RegistryPath, &init, NULL);
}
