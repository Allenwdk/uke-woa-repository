// SPDX-License-Identifier: MIT
#include "uke_ufs.h"

static VOID UkeUfsDelayMs(_In_ ULONG Milliseconds, _In_ BOOLEAN AtPassive) {
    ULONG ms;
    ULONG step;
    UNREFERENCED_PARAMETER(AtPassive);
    /* Pure Storport stall (100 us chunks): zero ntoskrnl/HAL imports, safe in dump mode & DIRQL. */
    for (ms = 0u; ms < Milliseconds; ++ms) {
        for (step = 0u; step < 10u; ++step) {
            StorPortStallExecution(100u);
        }
    }
}

static BOOLEAN UkeUfsPollReg(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Offset,
    _In_ ULONG Mask,
    _In_ ULONG Expected,
    _In_ ULONG TimeoutMs,
    _Out_opt_ PULONG OutLast,
    _In_ BOOLEAN AtPassive
) {
    ULONG elapsed = 0;
    ULONG val = 0;
    for (;;) {
        val = UkeUfsRegRead(Ext, Offset);
        if ((val & Mask) == Expected) {
            if (OutLast != NULL) {
                *OutLast = val;
            }
            return TRUE;
        }
        if (elapsed >= TimeoutMs) {
            if (OutLast != NULL) {
                *OutLast = val;
            }
            return FALSE;
        }
        UkeUfsDelayMs(1, AtPassive);
        ++elapsed;
    }
}

static ULONG UkeUfsReadDwordParam(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ PUCHAR Name,
    _In_ ULONG DefaultValue
) {
    ULONG len = sizeof(ULONG);
    ULONG* buf = (ULONG*)StorPortAllocateRegistryBuffer(Ext, &len);
    ULONG val = DefaultValue;
    if (buf != NULL && len >= sizeof(ULONG)) {
        ULONG readLen = sizeof(ULONG);
        if (StorPortRegistryRead(Ext, Name, 1, REG_DWORD, (PUCHAR)buf, &readLen) &&
            readLen == sizeof(ULONG)) {
            val = *buf;
        } else {
            readLen = sizeof(ULONG);
            if (StorPortRegistryRead(Ext, Name, 0, REG_DWORD, (PUCHAR)buf, &readLen) &&
                readLen == sizeof(ULONG)) {
                val = *buf;
            }
        }
    }
    if (buf != NULL) {
        StorPortFreeRegistryBuffer(Ext, (PUCHAR)buf);
    }
    return val;
}

VOID UkeUfsInitDefaultConfig(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN IsDumpMode) {
    UNREFERENCED_PARAMETER(IsDumpMode);
    Ext->Config.HighSpeedGearMode = 3u;
    Ext->Config.HSSeries = 2u;
    Ext->Config.NumLanes = 2u;
    /*
     * F1: Always default fail-safe ReadOnlyMode=1 (including dump mode if
     * MiniportDumpData is missing/corrupt). Validated MiniportDumpData from the
     * normal driver transfers the active write policy & LBA window into dump mode.
     */
    Ext->Config.ReadOnlyMode = 1u;
    Ext->Config.SkipHsInit = 0u;
    Ext->Config.TimeoutMs = 250u;
    Ext->Config.WriteAllowLun = 0u;
    Ext->Config.WriteAllowStartLba = 0u;
    Ext->Config.WriteAllowEndLba = 0u;
}

VOID UkeUfsSanitizeConfig(_In_ PUKE_UFS_EXTENSION Ext) {
    if (Ext->Config.HighSpeedGearMode < 1u || Ext->Config.HighSpeedGearMode > 4u) {
        Ext->Config.HighSpeedGearMode = 3u;
    }
    if (Ext->Config.HSSeries != 1u && Ext->Config.HSSeries != 2u) {
        Ext->Config.HSSeries = 2u;
    }
    if (Ext->Config.NumLanes != 1u && Ext->Config.NumLanes != 2u) {
        Ext->Config.NumLanes = 2u;
    }
    if (Ext->Config.TimeoutMs < 50u || Ext->Config.TimeoutMs > 5000u) {
        Ext->Config.TimeoutMs = 250u;
    }
    if (Ext->Config.WriteAllowLun >= 8u) {
        Ext->Config.WriteAllowLun = 0u;
    }
    if (Ext->Config.WriteAllowEndLba <= Ext->Config.WriteAllowStartLba) {
        Ext->Config.WriteAllowStartLba = 0u;
        Ext->Config.WriteAllowEndLba = 0u;
    }
}

VOID UkeUfsReadConfig(_In_ PUKE_UFS_EXTENSION Ext) {
    /* Microsoft boot-drive restriction: NEVER access the registry in dump/hiber mode. */
    if (Ext->DumpMode != 0u) {
        UkeUfsInitDefaultConfig(Ext, TRUE);
        return;
    }

    Ext->Config.HighSpeedGearMode = UkeUfsReadDwordParam(Ext, (PUCHAR)"HighSpeedGearMode", 3u);
    Ext->Config.HSSeries = UkeUfsReadDwordParam(Ext, (PUCHAR)"HSSeries", 2u);
    Ext->Config.NumLanes = UkeUfsReadDwordParam(Ext, (PUCHAR)"NumLanes", 2u);
    /* Fail-safe default during bring-up: require explicit ReadOnlyMode=0 to permit writes. */
    Ext->Config.ReadOnlyMode = UkeUfsReadDwordParam(Ext, (PUCHAR)"ReadOnlyMode", 1u);
    Ext->Config.SkipHsInit = UkeUfsReadDwordParam(Ext, (PUCHAR)"SkipHsInit", 0u);
    Ext->Config.TimeoutMs = UkeUfsReadDwordParam(Ext, (PUCHAR)"TimeoutMs", 250u);
    Ext->Config.WriteAllowLun = UkeUfsReadDwordParam(Ext, (PUCHAR)"WriteAllowLun", 0u);
    Ext->Config.WriteAllowStartLba = UkeUfsReadDwordParam(Ext, (PUCHAR)"WriteAllowStartLba", 0u);
    Ext->Config.WriteAllowEndLba = UkeUfsReadDwordParam(Ext, (PUCHAR)"WriteAllowEndLba", 0u);

    UkeUfsSanitizeConfig(Ext);
}

VOID UkeUfsSaveTelemetry(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    ULONG len = sizeof(UKE_UFS_TELEMETRY);
    PUCHAR buf;
    /* Microsoft boot-drive restriction: NEVER access the registry in dump/hiber mode or above PASSIVE_LEVEL. */
    if (Ext->DumpMode != 0u || !AtPassive) {
        return;
    }
    buf = StorPortAllocateRegistryBuffer(Ext, &len);
    if (buf != NULL) {
        if (len >= sizeof(UKE_UFS_TELEMETRY)) {
            StorPortCopyMemory(buf, &Ext->Telemetry, sizeof(UKE_UFS_TELEMETRY));
            (VOID)StorPortRegistryWrite(
                Ext,
                (PUCHAR)"UkeUfsTelemetry",
                0,
                REG_BINARY,
                buf,
                sizeof(UKE_UFS_TELEMETRY)
            );
            (VOID)StorPortRegistryWrite(
                Ext,
                (PUCHAR)"UkeUfsTelemetry",
                1,
                REG_BINARY,
                buf,
                sizeof(UKE_UFS_TELEMETRY)
            );
        }
        StorPortFreeRegistryBuffer(Ext, buf);
    }
}

BOOLEAN UkeUfsSendUic(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Cmd,
    _In_ ULONG Arg1,
    _In_ ULONG Arg2,
    _In_ ULONG Arg3,
    _Out_opt_ PULONG OutResult,
    _Out_opt_ PULONG OutValue,
    _In_ BOOLEAN AtPassive
) {
    ULONG res = 0xFFFFFFFFu;
    if (!UkeUfsPollReg(Ext, UFS_REG_HCS, UFS_HCS_UCRDY, UFS_HCS_UCRDY, Ext->Config.TimeoutMs, NULL, AtPassive)) {
        if (OutResult != NULL) {
            *OutResult = res;
        }
        return FALSE;
    }
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UCCS);
    UkeUfsRegWrite(Ext, UFS_REG_UICCMDARG1, Arg1);
    UkeUfsRegWrite(Ext, UFS_REG_UICCMDARG2, Arg2);
    UkeUfsRegWrite(Ext, UFS_REG_UICCMDARG3, Arg3);
    UkeUfsRegWrite(Ext, UFS_REG_UICCMD, Cmd);
    if (!UkeUfsPollReg(Ext, UFS_REG_IS, UFS_IS_UCCS, UFS_IS_UCCS, Ext->Config.TimeoutMs, NULL, AtPassive)) {
        if (OutResult != NULL) {
            *OutResult = res;
        }
        return FALSE;
    }
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UCCS);
    res = UkeUfsRegRead(Ext, UFS_REG_UICCMDARG2) & 0xFFu;
    if (OutResult != NULL) {
        *OutResult = res;
    }
    if (OutValue != NULL) {
        *OutValue = UkeUfsRegRead(Ext, UFS_REG_UICCMDARG3);
    }
    return (res == 0u);
}

BOOLEAN UkeUfsDmeGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive) {
    ULONG arg1 = (Attr > 0xFFFFu) ? Attr : ((Attr << 16) | (Sel & 0xFFFFu));
    return UkeUfsSendUic(Ext, UFS_UIC_DME_GET, arg1, 0u, 0u, NULL, Val, AtPassive);
}

BOOLEAN UkeUfsDmeSet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _In_ ULONG Val, _In_ BOOLEAN AtPassive) {
    ULONG arg1 = (Attr > 0xFFFFu) ? Attr : ((Attr << 16) | (Sel & 0xFFFFu));
    return UkeUfsSendUic(Ext, UFS_UIC_DME_SET, arg1, 0u, Val, NULL, NULL, AtPassive);
}

BOOLEAN UkeUfsDmePeerGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive) {
    ULONG arg1 = (Attr > 0xFFFFu) ? Attr : ((Attr << 16) | (Sel & 0xFFFFu));
    return UkeUfsSendUic(Ext, UFS_UIC_DME_PEER_GET, arg1, 0u, 0u, NULL, Val, AtPassive);
}

static BOOLEAN UkeUfsSubmitSlotAndPoll(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Slot,
    _In_ ULONG TimeoutMs,
    _In_ BOOLEAN AtPassive
) {
    ULONG bit = 1u << Slot;
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UTRCS);
    UkeUfsMemBarrier();
    UkeUfsRegWrite(Ext, UFS_REG_UTRLDBR, bit);
    if (!UkeUfsPollReg(Ext, UFS_REG_UTRLDBR, bit, 0u, TimeoutMs, NULL, AtPassive)) {
        /* F3: UFSHCI UTRLCLR is write-0-to-clear; write ~bit to clear only this slot */
        UkeUfsRegWrite(Ext, UFS_REG_UTRLCLR, ~bit);
        return FALSE;
    }
    /* F2: ARM64 barrier after UTRLDBR clears before reading DMA-written OCS & RespBytes */
    UkeUfsMemBarrier();
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UTRCS);
    return ((Ext->Utrl[Slot].Dw2 & 0xFFu) == UFS_TRD_OCS_SUCCESS);
}

static BOOLEAN UkeUfsWaitNopAndDeviceInit(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    ULONG intSlot = Ext->InternalSlot;
    UKE_UFS_UCD_SLOT* slot = &Ext->Ucds[intSlot];
    uint64_t slotPhys = Ext->UcdsPhysBase + (uint64_t)intSlot * UFS_UCD_SLOT_STRIDE_BYTES;
    UKE_UFSHCI_UTRD* utrd = &Ext->Utrl[intSlot];
    ULONG tries;
    BOOLEAN nopOk = FALSE;
    BOOLEAN initOk = FALSE;

    for (tries = 0; tries < 30u; ++tries) {
        UkeUfsEncodeNopOut(slot, (uint8_t)(0xE0u + (tries & 0x0Fu)));
        UkeUfsEncodeUtrd(
            utrd,
            slotPhys,
            UFS_TRD_DD_NONE,
            UFS_UCD_RESP_OFFSET_BYTES,
            UFS_UCD_RESP_MAX_BYTES,
            UFS_UCD_PRDT_OFFSET_BYTES,
            0u
        );
        if (UkeUfsSubmitSlotAndPoll(Ext, intSlot, 100u, AtPassive)) {
            const UKE_UFSHCI_UPIU_HEADER* rh = (const UKE_UFSHCI_UPIU_HEADER*)slot->RespBytes;
            if ((rh->TransType & 0x3Fu) == UFS_UPIU_TX_NOP_IN && rh->Response == 0u) {
                nopOk = TRUE;
                break;
            }
        }
        UkeUfsDelayMs(5u, AtPassive);
    }
    Ext->Telemetry.NopResult = nopOk ? 1u : 2u;
    if (!nopOk) {
        return FALSE;
    }

    UkeUfsEncodeQueryFlag(slot, 0xF0u, 1u, UFS_QUERY_OP_SET_FLAG, UFS_QUERY_FLAG_DEVICE_INIT);
    UkeUfsEncodeUtrd(
        utrd,
        slotPhys,
        UFS_TRD_DD_NONE,
        UFS_UCD_RESP_OFFSET_BYTES,
        UFS_UCD_RESP_MAX_BYTES,
        UFS_UCD_PRDT_OFFSET_BYTES,
        0u
    );
    if (!UkeUfsSubmitSlotAndPoll(Ext, intSlot, 200u, AtPassive)) {
        Ext->Telemetry.DeviceInitResult = 3u;
        return FALSE;
    }

    for (tries = 0; tries < 100u; ++tries) {
        const UKE_UFSHCI_QUERY_UPIU* qr;
        UkeUfsEncodeQueryFlag(slot, 0xF1u, 0u, UFS_QUERY_OP_READ_FLAG, UFS_QUERY_FLAG_DEVICE_INIT);
        UkeUfsEncodeUtrd(
            utrd,
            slotPhys,
            UFS_TRD_DD_NONE,
            UFS_UCD_RESP_OFFSET_BYTES,
            UFS_UCD_RESP_MAX_BYTES,
            UFS_UCD_PRDT_OFFSET_BYTES,
            0u
        );
        if (!UkeUfsSubmitSlotAndPoll(Ext, intSlot, 100u, AtPassive)) {
            Ext->Telemetry.DeviceInitResult = 4u;
            return FALSE;
        }
        qr = (const UKE_UFSHCI_QUERY_UPIU*)slot->RespBytes;
        if ((qr->Hdr.TransType & 0x3Fu) == UFS_UPIU_TX_QUERY_RESP &&
            qr->Hdr.Response == 0u &&
            (*((const uint8_t*)&qr->ValueBe + 3) & 0x1u) == 0u) {
            initOk = TRUE;
            break;
        }
        UkeUfsDelayMs(5u, AtPassive);
    }
    Ext->Telemetry.DeviceInitResult = initOk ? 1u : 5u;
    return initOk;
}

BOOLEAN UkeUfsSyncCacheLun(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun) {
    ULONG intSlot;
    UKE_UFS_UCD_SLOT* slot;
    uint64_t slotPhys;
    UKE_UFSHCI_UTRD* utrd;
    uint8_t cdb[10];

    if (!Ext->AdapterReady || Ext->MmioBase == NULL || Ext->Ucds == NULL || Ext->Utrl == NULL || Lun >= 8u) {
        return FALSE;
    }
    intSlot = Ext->InternalSlot;
    if ((Ext->ActiveSlotMask & (1u << intSlot)) != 0u) {
        return FALSE;
    }
    slot = &Ext->Ucds[intSlot];
    slotPhys = Ext->UcdsPhysBase + (uint64_t)intSlot * UFS_UCD_SLOT_STRIDE_BYTES;
    utrd = &Ext->Utrl[intSlot];
    UkeUfsMemZero(cdb, sizeof(cdb));
    cdb[0] = 0x35u; /* SYNCHRONIZE CACHE(10) */
    UkeUfsEncodeCommand(slot, (uint8_t)(0xD0u | (Lun & 0x07u)), Lun, UFS_TRD_DD_NONE, 0u, cdb, sizeof(cdb));
    UkeUfsEncodeUtrd(
        utrd,
        slotPhys,
        UFS_TRD_DD_NONE,
        UFS_UCD_RESP_OFFSET_BYTES,
        UFS_UCD_RESP_MAX_BYTES,
        UFS_UCD_PRDT_OFFSET_BYTES,
        0u
    );
    return UkeUfsSubmitSlotAndPoll(Ext, intSlot, 500u, FALSE);
}

BOOLEAN UkeUfsSendTaskMgmt(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ UCHAR Lun,
    _In_ UCHAR TmFunc,
    _In_ UCHAR TargetTaskTag
) {
    uint8_t ocs = 0xFFu;
    uint8_t svc = 0xFFu;
    UCHAR tag;

    if (!Ext->AdapterReady || Ext->MmioBase == NULL || Ext->Utmrl == NULL || Lun >= 8u) {
        return FALSE;
    }
    if ((UkeUfsRegRead(Ext, UFS_REG_UTMRLDBR) & 1u) != 0u) {
        return FALSE;
    }
    tag = (UCHAR)(0xC0u | (Ext->NextTaskTag++ & 0x1Fu));
    UkeUfsEncodeTmRequest(&Ext->Utmrl[0], tag, Lun, TmFunc, TargetTaskTag);
    UkeUfsMemBarrier();
    UkeUfsRegWrite(Ext, UFS_REG_UTMRLDBR, 1u);
    if (!UkeUfsPollReg(Ext, UFS_REG_UTMRLDBR, 1u, 0u, 500u, NULL, FALSE)) {
        UkeUfsRegWrite(Ext, UFS_REG_UTMRLCLR, ~1u);
        return FALSE;
    }
    UkeUfsMemBarrier();
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UTMRCS);
    UkeUfsDecodeTmResponse(&Ext->Utmrl[0], &ocs, &svc);
    return (ocs == UFS_TRD_OCS_SUCCESS && (svc == UFS_TM_RESP_COMPLETE || svc == UFS_TM_RESP_SUCCEEDED));
}

static VOID UkeUfsConfigureVendorClocks(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    ULONG coreClk = 0u;
    ULONG val9007 = 0u;
    ULONG desired9007 = 0x10u; /* 403 MHz * 40ns = 16 cycles per UFSDxe 0x1ed88 table */
    ULONG res9007 = 0xFFFFFFFFu;

    if (UkeUfsDmeGet(Ext, UFS_MIB_QCOM_VS_CORECLKCTRL, 0u, &coreClk, AtPassive)) {
        ULONG desired = (coreClk & ~0x0FFF0000u) | (UFS_SM7675_SYS1CLK_1US_VAL << 16);
        Ext->Telemetry.CoreClkBefore = coreClk;
        if (desired != coreClk) {
            (VOID)UkeUfsDmeSet(Ext, UFS_MIB_QCOM_VS_CORECLKCTRL, 0u, desired, AtPassive);
        }
        (VOID)UkeUfsDmeGet(Ext, UFS_MIB_QCOM_VS_CORECLKCTRL, 0u, &Ext->Telemetry.CoreClkAfter, AtPassive);
    }
    if (UkeUfsDmeGet(Ext, UFS_MIB_QCOM_VS_CLKDIV_9007, 0u, &val9007, AtPassive)) {
        desired9007 = (val9007 & ~0x7Fu) | 0x10u;
    }
    (VOID)UkeUfsSendUic(
        Ext,
        UFS_UIC_DME_SET,
        UFS_MIB_QCOM_VS_CLKDIV_9007,
        0u,
        desired9007,
        &res9007,
        NULL,
        AtPassive
    );
    Ext->Telemetry.Vendor9007Result = res9007;

    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_LOCAL_TX_LCC_ENABLE, 0u, 0u, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PEER_TX_LCC_ENABLE, 0u, 0u, AtPassive);
}

static ULONG UkeUfsTryHsGear(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Gear,
    _In_ BOOLEAN AtPassive
) {
    ULONG adapt009F = 0u;
    ULONG hcs = 0u;
    ULONG upmsPoll = 0u;
    ULONG txG = 0u, rxG = 0u;

    if (!UkeUfsDmeSet(Ext, UFS_MIB_PA_HSSERIES, 0u, Ext->Config.HSSeries, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_ACTIVETXDATALANES, 0u, Ext->Config.NumLanes, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_ACTIVERXDATALANES, 0u, Ext->Config.NumLanes, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_TXTERMINATION, 0u, 1u, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_RXTERMINATION, 0u, 1u, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_TXGEAR, 0u, Gear, AtPassive) ||
        !UkeUfsDmeSet(Ext, UFS_MIB_PA_RXGEAR, 0u, Gear, AtPassive)) {
        Ext->Telemetry.HsUpmsHcs = UkeUfsRegRead(Ext, UFS_REG_HCS);
        return 10u;
    }

    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA0, 0u, 0x1FFFu, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA1, 0u, 0xFFFFu, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA2, 0u, 0x7FFFu, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA3, 0u, 0x1FFFu, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA4, 0u, 0xFFFFu, AtPassive);
    (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODEUSERDATA5, 0u, 0xFFFFu, AtPassive);

    if (Gear >= 4u) {
        if (UkeUfsDmePeerGet(Ext, UFS_MIB_MPHY_RX_ADAPT_CAP, 4u, &adapt009F, AtPassive)) {
            Ext->Telemetry.PeerAdapt009F = adapt009F;
            (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_TXHSADAPTTYPE_L1, 0u, adapt009F, AtPassive);
        }
        (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_TXHSADAPTTYPE, 0u, UFS_ADAPT_INITIAL, AtPassive);
    } else {
        (VOID)UkeUfsDmeSet(Ext, UFS_MIB_PA_TXHSADAPTTYPE, 0u, UFS_ADAPT_NO_ADAPT, AtPassive);
    }

    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UPMS | UFS_IS_UE);
    if (!UkeUfsDmeSet(Ext, UFS_MIB_PA_PWRMODE, 0u, UFS_PWRMODE_FAST_RX_TX, AtPassive)) {
        Ext->Telemetry.HsUpmsHcs = UkeUfsRegRead(Ext, UFS_REG_HCS);
        return 11u;
    }

    if (!UkeUfsPollReg(Ext, UFS_REG_IS, UFS_IS_UPMS, UFS_IS_UPMS, 500u, &upmsPoll, AtPassive)) {
        Ext->Telemetry.HsUpmsHcs = UkeUfsRegRead(Ext, UFS_REG_HCS);
        return 12u;
    }
    UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UPMS);
    hcs = UkeUfsRegRead(Ext, UFS_REG_HCS);
    Ext->Telemetry.HsUpmsHcs = hcs;
    if ((hcs & UFS_HCS_UPMCRS_MASK) != UFS_HCS_UPMCRS_LOCAL) {
        return 13u;
    }
    if (UkeUfsDmeGet(Ext, UFS_MIB_PA_TXGEAR, 0u, &txG, AtPassive) &&
        UkeUfsDmeGet(Ext, UFS_MIB_PA_RXGEAR, 0u, &rxG, AtPassive)) {
        if (txG != Gear || rxG != Gear) {
            return 14u;
        }
    }
    return 1u;
}

static VOID UkeUfsNegotiateHs(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    ULONG localMax = 0u, peerMax = 0u;
    ULONG targetGear = Ext->Config.HighSpeedGearMode;
    ULONG st;

    if (Ext->Config.SkipHsInit != 0u) {
        Ext->Telemetry.HsInitStatus = 2u;
        return;
    }

    if (UkeUfsDmeGet(Ext, UFS_MIB_PA_MAXRXHSGEAR, 0u, &localMax, AtPassive)) {
        Ext->Telemetry.LocalMaxHsGear = localMax;
        if (localMax >= 1u && localMax <= 4u && localMax < targetGear) {
            targetGear = localMax;
        }
    }
    if (UkeUfsDmePeerGet(Ext, UFS_MIB_PA_MAXRXHSGEAR, 0u, &peerMax, AtPassive)) {
        Ext->Telemetry.PeerMaxHsGear = peerMax;
        if (peerMax >= 1u && peerMax <= 4u && peerMax < targetGear) {
            targetGear = peerMax;
        }
    }

    st = UkeUfsTryHsGear(Ext, targetGear, AtPassive);
    if (targetGear >= 4u) {
        Ext->Telemetry.G4AttemptStatus = st;
        if (st != 1u) {
            ULONG hcsNow;
            Ext->Telemetry.G4UpmsHcs = Ext->Telemetry.HsUpmsHcs;
            Ext->Telemetry.G4Uecpa = UkeUfsRegRead(Ext, UFS_REG_UECPA);

            /* Recover link state if needed, restore vendor clocks, and fall back to HS-G3. */
            UkeUfsRegWrite(Ext, UFS_REG_IS, UFS_IS_UPMS | UFS_IS_UE | UFS_IS_ULLS | UFS_IS_ULSS);
            hcsNow = UkeUfsRegRead(Ext, UFS_REG_HCS);
            if ((hcsNow & UFS_HCS_DP) == 0u) {
                ULONG tries;
                for (tries = 0u; tries < 3u; ++tries) {
                    (VOID)UkeUfsSendUic(Ext, UFS_UIC_DME_LINKSTARTUP, 0u, 0u, 0u, NULL, NULL, AtPassive);
                    UkeUfsDelayMs(2u, AtPassive);
                    if ((UkeUfsRegRead(Ext, UFS_REG_HCS) & UFS_HCS_DP) != 0u) {
                        break;
                    }
                    UkeUfsDelayMs(10u, AtPassive);
                }
            }
            UkeUfsConfigureVendorClocks(Ext, AtPassive);
            st = UkeUfsTryHsGear(Ext, 3u, AtPassive);
        }
    }
    Ext->Telemetry.HsInitStatus = st;
}

BOOLEAN UkeUfsInitController(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    ULONG cfg1;
    ULONG hcs;
    ULONG tries;
    ULONG pwr = 0u, txG = 0u, rxG = 0u, ser = 0u, txL = 0u, rxL = 0u;

    UkeUfsMemZero(&Ext->Telemetry, sizeof(Ext->Telemetry));
    Ext->Telemetry.Magic = UKE_UFS_TELEMETRY_MAGIC;
    Ext->Telemetry.Version = UKE_UFS_TELEMETRY_VERSION;
    Ext->Telemetry.Size = sizeof(Ext->Telemetry);
    Ext->Telemetry.ConfigFlags =
        ((Ext->Config.ReadOnlyMode != 0u) ? 1u : 0u) |
        ((Ext->Config.WriteAllowEndLba > Ext->Config.WriteAllowStartLba) ? 2u : 0u) |
        ((Ext->DumpMode != 0u) ? 4u : 0u);
    Ext->Telemetry.Cap = UkeUfsRegRead(Ext, UFS_REG_CAP);
    Ext->Telemetry.Ver = UkeUfsRegRead(Ext, UFS_REG_VER);

    UkeUfsRegWrite(Ext, UFS_REG_IE, 0u);
    UkeUfsRegWrite(Ext, UFS_REG_UTRLRSR, 0u);
    UkeUfsRegWrite(Ext, UFS_REG_UTMRLRSR, 0u);

    cfg1 = UkeUfsRegRead(Ext, UFS_QCOM_REG_UFS_CFG1);
    Ext->Telemetry.Cfg1Before = cfg1;
    /* Preserve UFSDxe REG_UFS_CFG1 QUNIPRO_SEL (bit0=1) and ensure G4_SEL (bit5) is cleared. */
    {
        ULONG desiredCfg1 = (cfg1 & ~UFS_QCOM_CFG1_G4_SEL) | UFS_QCOM_CFG1_QUNIPRO_SEL;
        if (desiredCfg1 != cfg1) {
            UkeUfsRegWrite(Ext, UFS_QCOM_REG_UFS_CFG1, desiredCfg1);
        }
    }
    Ext->Telemetry.Cfg1After = UkeUfsRegRead(Ext, UFS_QCOM_REG_UFS_CFG1);

    UkeUfsRegWrite(Ext, UFS_REG_HCE, 0u);
    if (!UkeUfsPollReg(Ext, UFS_REG_HCE, UFS_HCE_ENABLE, 0u, 100u, NULL, AtPassive)) {
        Ext->Telemetry.Reserved = 1001u;
        UkeUfsSaveTelemetry(Ext, AtPassive);
        return FALSE;
    }
    UkeUfsRegWrite(Ext, UFS_REG_HCE, UFS_HCE_ENABLE);
    if (!UkeUfsPollReg(Ext, UFS_REG_HCE, UFS_HCE_ENABLE, UFS_HCE_ENABLE, 100u, NULL, AtPassive)) {
        Ext->Telemetry.Reserved = 1002u;
        UkeUfsSaveTelemetry(Ext, AtPassive);
        return FALSE;
    }

    /* Program SM7675 SYS1CLK_1US = 403; never write invalid [0xC4]. */
    UkeUfsRegWrite(Ext, UFS_QCOM_REG_SYS1CLK_1US, UFS_SM7675_SYS1CLK_1US_VAL);
    Ext->Telemetry.Sys1ClkAfter = UkeUfsRegRead(Ext, UFS_QCOM_REG_SYS1CLK_1US);

    UkeUfsRegWrite(Ext, UFS_REG_UTRLBA, (ULONG)(Ext->PoolPhys.QuadPart & 0xFFFFFC00ull));
    UkeUfsRegWrite(Ext, UFS_REG_UTRLBAU, (ULONG)(Ext->PoolPhys.QuadPart >> 32));
    {
        uint64_t tmrlPhys = (uint64_t)Ext->PoolPhys.QuadPart + 1024ull;
        UkeUfsRegWrite(Ext, UFS_REG_UTMRLBA, (ULONG)(tmrlPhys & 0xFFFFFC00ull));
        UkeUfsRegWrite(Ext, UFS_REG_UTMRLBAU, (ULONG)(tmrlPhys >> 32));
    }

    for (tries = 1u; tries <= 3u; ++tries) {
        Ext->Telemetry.LinkStartupTries = tries;
        (VOID)UkeUfsSendUic(Ext, UFS_UIC_DME_LINKSTARTUP, 0u, 0u, 0u, NULL, NULL, AtPassive);
        UkeUfsDelayMs(2u, AtPassive);
        hcs = UkeUfsRegRead(Ext, UFS_REG_HCS);
        Ext->Telemetry.LinkHcs = hcs;
        if ((hcs & UFS_HCS_DP) != 0u) {
            break;
        }
        UkeUfsDelayMs(10u, AtPassive);
    }
    if ((Ext->Telemetry.LinkHcs & UFS_HCS_DP) == 0u) {
        UkeUfsSaveTelemetry(Ext, AtPassive);
        return FALSE;
    }

    UkeUfsRegWrite(Ext, UFS_REG_UTRLRSR, 1u);
    UkeUfsRegWrite(Ext, UFS_REG_UTMRLRSR, 1u);
    if (!UkeUfsPollReg(Ext, UFS_REG_HCS, UFS_HCS_UTRLRDY | UFS_HCS_UTMRLRDY,
                       UFS_HCS_UTRLRDY | UFS_HCS_UTMRLRDY, 100u, NULL, AtPassive)) {
        UkeUfsSaveTelemetry(Ext, AtPassive);
        return FALSE;
    }

    UkeUfsConfigureVendorClocks(Ext, AtPassive);

    if (!UkeUfsWaitNopAndDeviceInit(Ext, AtPassive)) {
        UkeUfsSaveTelemetry(Ext, AtPassive);
        return FALSE;
    }

    UkeUfsNegotiateHs(Ext, AtPassive);

    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_PWRMODE, 0u, &pwr, AtPassive);
    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_TXGEAR, 0u, &txG, AtPassive);
    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_RXGEAR, 0u, &rxG, AtPassive);
    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_HSSERIES, 0u, &ser, AtPassive);
    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_ACTIVETXDATALANES, 0u, &txL, AtPassive);
    (VOID)UkeUfsDmeGet(Ext, UFS_MIB_PA_ACTIVERXDATALANES, 0u, &rxL, AtPassive);
    Ext->Telemetry.NegotiatedPwrMode = pwr;
    Ext->Telemetry.NegotiatedTxGear = txG;
    Ext->Telemetry.NegotiatedRxGear = rxG;
    Ext->Telemetry.NegotiatedSeries = ser;
    Ext->Telemetry.ActiveTxLanes = txL;
    Ext->Telemetry.ActiveRxLanes = rxL;
    Ext->Telemetry.Uecpa = UkeUfsRegRead(Ext, UFS_REG_UECPA);

    /* Clear sticky interrupt status bits; keep GIC IRQs masked in dump mode (polled). */
    UkeUfsRegWrite(Ext, UFS_REG_IS, UkeUfsRegRead(Ext, UFS_REG_IS));
    UkeUfsRegWrite(Ext, UFS_REG_IE, (Ext->DumpMode != 0u) ? 0u : UFS_IE_RUNTIME_MASK);
    UkeUfsSaveTelemetry(Ext, AtPassive);
    return TRUE;
}
