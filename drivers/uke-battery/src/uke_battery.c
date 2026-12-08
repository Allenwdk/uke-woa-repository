// SPDX-License-Identifier: MIT
#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <ntddk.h>
#include <wdf.h>
#include <wdmsec.h>
#include <wmistr.h>
#include <wmilib.h>
#include <batclass.h>
#include <initguid.h>
#include <wdmguid.h>
#pragma warning(pop)

#include <uke/spmi_bus_if.h>
#include "uke_battery_hw.h"
#include "uke_batt_glink.h"
#include <uke/adsp_ioctl.h>
#include "../../common/tier3_km/uke_km_trace.h"

UKE_TRACE_DEFINE_PROVIDER(g_UkeBattTrace, "UkeWoA.Battery", UKE_ETW_GUID_BATTERY);

#define UKE_BATT_POOL_TAG           'taBU'
#define UKE_BATT_POLL_INTERVAL_MS   3000U
#define UKE_BATT_STALE_100NS        30000000ULL
#define UKE_BATT_REG_MAX_CHARS      191U

typedef struct _UKE_BATT_CTX {
    WDFDEVICE              Device;
    WDFWAITLOCK            DataLock;
    WDFTIMER               PollTimer;
    WDFWORKITEM            PollWorkItem;
    volatile LONG          PollingActive;

    UKE_SPMI_BUS_INTERFACE SpmiIf;
    BOOLEAN                HasSpmiIf;

    PVOID                  ClassData;
    WMILIB_CONTEXT         WmiLibContext;
    BOOLEAN                WmiRegistered;

    ULONG                  BatteryTag;
    ULONG                  LearnedFullMwh;
    ULONG                  LearnedDesignMwh;
    ULONG                  LastNotifiedTag;
    ULONG                  LastNotifiedPower;
    ULONG                  LastNotifiedCapacity;
    BOOLEAN                NotifyActive;
    BATTERY_NOTIFY         NotifyState;

    BOOLEAN                HasValidVbat;
    BOOLEAN                HasValidSample;
    ULONGLONG              LastSampleTime100ns;
    ULONG                  DiagStep;
    ULONGLONG              PollCount;
    UKE_BATT_FILTER_STATE  FilterState;
    UKE_BATTERY_DIAG       Diag;

    /* Stage 5 PMIC GLINK (PMIC_RTR_ADSP_APPS) client & fast-charge handshake state */
    PFILE_OBJECT           AdspFileObj;
    PDEVICE_OBJECT         AdspDevObj;
    PVOID                  AdspPnpNotify;
    volatile LONG          AdspTargetRemoved;
    BOOLEAN                PmicGlinkOk;
    BOOLEAN                PmicNotifyEnabled;
    BOOLEAN                PanNotifyEnabled;
    ULONG                  UcsiInitAttempts;
    BOOLEAN                UcsiReady;
    BOOLEAN                UcsiRefreshPending;
    ULONG                  UcsiFailStep;
    ULONG                  UcsiLastWrRc;
    ULONG                  DpAltModeNotifyCount;
    ULONG                  UcsiBufBytes;
    ULONG                  UcsiVersion;
    ULONG                  UcsiLastCci;
    ULONG                  UcsiConnStatus;
    ULONG                  UcsiRdo;
    ULONG                  UcsiCurrentCam;
    ULONG                  UcsiPartnerSvid0;
    ULONG                  UcsiPartnerMid0;
    ULONG                  UcsiPartnerSvid1;
    ULONG                  UcsiNotifyCount;
    ULONG                  UcsiErrors;
    PCALLBACK_OBJECT       DpAltModeCbObj;
    PCALLBACK_OBJECT       DpAltModeReqCbObj;
    PVOID                  DpAltModeReqReg;
    volatile LONG          LastDpAltModePacked;
    ULONG                  PanRxCount;
    ULONG                  PanAckCount;
    ULONG                  PanAnyRxCount;
    ULONG                  PanWriteRespCount;
    ULONG                  PanLastLen;
    ULONG                  PanLastOp;
    ULONG                  PanLastW3;
    ULONG                  PanLastW5;
    ULONG                  OtherOwnerRxCount;
    ULONG                  LastOtherOwner;
    uke_u32                LastAppliedThermalLevel;
    uke_u32                PrevUsbOnline;
    uke_u32                ChargeSpeedMode;
    uke_u32                ChargeLimitPct;
    uke_u32                ChargeLimitPaused;
    uke_u32                LastAppliedNightChg;
    uke_u32                LastAppliedChgCtrlEn;
    uke_u32                LastPubUsbRealType;
    uke_u32                LastPubApdoMaxWatts;
    uke_u32                LastPubFastchgMode;
    uke_u32                LastPubPdVerified;
    uke_u32                LastPubSocPct;
    uke_u32                LastPubSocDecimal;
    uke_u32                LastPubAdapterWatts;
    uke_u32                LastPubLimitPaused;
    UKE_PMIC_BATT_DATA     PmicData;
    /* Atomic v1 volatile dock snapshot + legacy compat change detection */
    uke_u64                PenDockSequence;
    uke_u32                LastPenValidMask;
    uke_u32                LastPenMacLo;
    uke_u32                LastPenMacHi;
    uke_u32                LastPenSoc;
    uke_u32                LastPenHall3;
    uke_u32                LastPenHall4;
    uke_u32                LastPenTxValidMask;
    uke_u32                LastPenTxState;
    uke_u8                 LastPenCharging;
} UKE_BATT_CTX, *PUKE_BATT_CTX;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(UKE_BATT_CTX, UkeBattGetCtx);

static WCHAR g_UkeBattSvcPathBuf[UKE_BATT_REG_MAX_CHARS + 1U];
static UNICODE_STRING g_UkeBattSvcPath = { 0, 0, NULL };

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD UkeBattEvtDeviceAdd;
static EVT_WDF_DEVICE_PREPARE_HARDWARE UkeBattEvtPrepareHardware;
static EVT_WDF_DEVICE_RELEASE_HARDWARE UkeBattEvtReleaseHardware;
static EVT_WDF_DEVICE_D0_ENTRY UkeBattEvtD0Entry;
static EVT_WDF_DEVICE_D0_EXIT UkeBattEvtD0Exit;
static EVT_WDF_TIMER UkeBattEvtPollTimer;
static EVT_WDF_WORKITEM UkeBattEvtPollWorkItem;
static EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL UkeBattEvtIoDeviceControl;
static EVT_WDFDEVICE_WDM_IRP_PREPROCESS UkeBattEvtWdmDeviceControl;
static EVT_WDFDEVICE_WDM_IRP_PREPROCESS UkeBattEvtWdmSystemControl;

static BCLASS_QUERY_TAG_CALLBACK UkeBattQueryTag;
static BCLASS_QUERY_INFORMATION_CALLBACK UkeBattQueryInformation;
static BCLASS_SET_INFORMATION_CALLBACK UkeBattSetInformation;
static BCLASS_QUERY_STATUS_CALLBACK UkeBattQueryStatus;
static BCLASS_SET_STATUS_NOTIFY_CALLBACK UkeBattSetStatusNotify;
static BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK UkeBattDisableStatusNotify;

static WMI_QUERY_REGINFO_CALLBACK UkeBattQueryWmiRegInfo;
static WMI_QUERY_DATABLOCK_CALLBACK UkeBattQueryWmiDataBlock;

static VOID UkeBattInitSvcPath(_In_opt_ PUNICODE_STRING RegistryPath)
{
    ULONG charCount;
    ULONG i;

    if (RegistryPath == NULL || RegistryPath->Buffer == NULL || RegistryPath->Length == 0) {
        return;
    }
    charCount = (ULONG)RegistryPath->Length / (ULONG)sizeof(WCHAR);
    if (charCount == 0U || charCount > UKE_BATT_REG_MAX_CHARS) {
        return;
    }
    for (i = 0U; i < charCount; ++i) {
        g_UkeBattSvcPathBuf[i] = RegistryPath->Buffer[i];
    }
    g_UkeBattSvcPathBuf[charCount] = L'\0';
    g_UkeBattSvcPath.Buffer = g_UkeBattSvcPathBuf;
    g_UkeBattSvcPath.Length = (USHORT)(charCount * (ULONG)sizeof(WCHAR));
    g_UkeBattSvcPath.MaximumLength = (USHORT)((charCount + 1U) * (ULONG)sizeof(WCHAR));
}

typedef struct _UKE_BATT_PARAM_ENTRY {
    PCWSTR Name;
    ULONG  Value;
} UKE_BATT_PARAM_ENTRY;

static VOID UkeBattPublishTelemetry(_In_ const UKE_BATT_CTX *Ctx)
{
    const UKE_BATT_PARAM_ENTRY entries[] = {
        { L"DiagStep",      Ctx->DiagStep },
        { L"BclApid",       Ctx->Diag.BclApid },
        { L"BclOwner",      Ctx->Diag.BclOwner },
        { L"DigMajor",      Ctx->Diag.DigMajor },
        { L"DigMinor",      Ctx->Diag.DigMinor },
        { L"Subtype",       Ctx->Diag.Subtype },
        { L"Param1",        Ctx->Diag.Param1 },
        { L"Param2",        Ctx->Diag.Param2 },
        { L"RawVbat",       Ctx->Diag.RawVbat },
        { L"RawIbat",       (ULONG)Ctx->Diag.RawIbat },
        { L"VbatMv",        Ctx->Diag.VbatMv },
        { L"IbatMa",        (ULONG)Ctx->Diag.IbatMa },
        { L"OcvMv",         Ctx->Diag.OcvMv },
        { L"SocPercent",    Ctx->Diag.SocPercent },
        { L"PowerState",    Ctx->Diag.PowerState },
        { L"CapacityMwh",   Ctx->Diag.CapacityMwh },
        { L"FullCapacityMwh", Ctx->LearnedFullMwh != 0U ? Ctx->LearnedFullMwh : UKE_BATT_FULL_CAP_MWH },
        { L"BatteryTag",    Ctx->BatteryTag },
        { L"RateMw",        (ULONG)Ctx->Diag.RateMw },
        { L"PollCount",     Ctx->Diag.PollCount },
        { L"ReadErrors",    Ctx->Diag.ReadErrors },
        { L"BattcReady",    Ctx->Diag.BattcReady },
        { L"WmiRegistered", Ctx->Diag.WmiRegistered },
        { L"TypecSnkSts",      Ctx->Diag.TypecSnkSts },
        { L"TypecMiscSts",     Ctx->Diag.TypecMiscSts },
        { L"UsbinRtSts",       Ctx->Diag.UsbinRtSts },
        { L"ChgrSts1",         Ctx->Diag.ChgrSts1 },
        { L"UsbPresent",       Ctx->Diag.UsbPresent },
        { L"PmicGlinkOk",        Ctx->PmicGlinkOk ? 1U : 0U },
        { L"PmicValidMask",      Ctx->PmicData.ValidMask },
        { L"PmicNotifyEnabled",  Ctx->PmicNotifyEnabled ? 1U : 0U },
        { L"PanNotifyEnabled",   Ctx->PanNotifyEnabled ? 1U : 0U },
        { L"PanRxCount",         Ctx->PanRxCount },
        { L"PanAckCount",        Ctx->PanAckCount },
        { L"PanWriteRespCount",  Ctx->PanWriteRespCount },
        { L"PanAnyRxCount",      Ctx->PanAnyRxCount },
        { L"PanLastLen",         Ctx->PanLastLen },
        { L"PanLastOp",          Ctx->PanLastOp },
        { L"PanLastW3",          Ctx->PanLastW3 },
        { L"PanLastW5",          Ctx->PanLastW5 },
        { L"OtherOwnerRxCount",  Ctx->OtherOwnerRxCount },
        { L"LastOtherOwner",     Ctx->LastOtherOwner },
        { L"LastDpAltModePacked",(ULONG)InterlockedCompareExchange((volatile LONG *)&Ctx->LastDpAltModePacked, 0L, 0L) },
        { L"DpAltModeCbReady",   (Ctx->DpAltModeCbObj != NULL) ? 1U : 0U },
        { L"DpAltModeNotifyCount", Ctx->DpAltModeNotifyCount },
        { L"UcsiReady",          Ctx->UcsiReady ? 1U : 0U },
        { L"UcsiInitAttempts",   Ctx->UcsiInitAttempts },
        { L"UcsiFailStep",       Ctx->UcsiFailStep },
        { L"UcsiLastWrRc",       Ctx->UcsiLastWrRc },
        { L"UcsiBufBytes",       Ctx->UcsiBufBytes },
        { L"UcsiVersion",        Ctx->UcsiVersion },
        { L"UcsiLastCci",        Ctx->UcsiLastCci },
        { L"UcsiConnStatus",     Ctx->UcsiConnStatus },
        { L"UcsiRdo",            Ctx->UcsiRdo },
        { L"UcsiCurrentCam",     Ctx->UcsiCurrentCam },
        { L"UcsiPartnerSvid0",   Ctx->UcsiPartnerSvid0 },
        { L"UcsiPartnerMid0",    Ctx->UcsiPartnerMid0 },
        { L"UcsiPartnerSvid1",   Ctx->UcsiPartnerSvid1 },
        { L"UcsiNotifyCount",    Ctx->UcsiNotifyCount },
        { L"UcsiErrors",         Ctx->UcsiErrors },
        { L"PmicSocPct",         Ctx->PmicData.SocPercent },
        { L"PmicSocCentiPct",    Ctx->PmicData.SocCentiPct },
        { L"PmicSocDecimal",     Ctx->PmicData.SocDecimal },
        { L"PmicSocDecimalRate", Ctx->PmicData.SocDecimalRate },
        { L"PmicShutdownDelay",  Ctx->PmicData.ShutdownDelay },
        { L"PmicCcOrientation",  Ctx->PmicData.CcOrientation },
        { L"PmicAdapterSvid",    Ctx->PmicData.AdapterSvid },
        { L"PmicAdapterId",      Ctx->PmicData.AdapterId },
        { L"PmicCurrentState",   Ctx->PmicData.CurrentState },
        { L"PmicNightCharging",  Ctx->PmicData.NightCharging },
        { L"PmicInputSuspend",   Ctx->PmicData.InputSuspend },
        { L"PmicChargeControlEn",Ctx->PmicData.ChargeControlEn },
        { L"PmicXmRealType",     Ctx->PmicData.XmRealType },
        { L"PmicExtValidMask",   Ctx->PmicData.ExtValidMask },
        { L"ChargeSpeedMode",    Ctx->ChargeSpeedMode },
        { L"ChargeLimitPct",     Ctx->ChargeLimitPct },
        { L"ChargeLimitPaused",  Ctx->ChargeLimitPaused },
        { L"PmicFg1Rsoc",        Ctx->PmicData.Fg1RsocCentiPct },
        { L"PmicSohPct",         Ctx->PmicData.SohPercent },
        { L"PmicOcvMv",          Ctx->PmicData.OcvMv },
        { L"PmicTempCentiC",     (ULONG)Ctx->PmicData.TempCentiC },
        { L"PmicCycles",         Ctx->PmicData.Cycles },
        { L"PmicDesignMah",      Ctx->PmicData.DesignMah },
        { L"PmicFullMah",        Ctx->PmicData.FullMah },
        { L"PmicChargeMah",      Ctx->PmicData.ChargeMah },
        { L"PmicChargeType",     Ctx->PmicData.ChargeType },
        { L"PmicTimeToEmpty",    (ULONG)Ctx->PmicData.TimeToEmptySec },
        { L"PmicTimeToFull",     (ULONG)Ctx->PmicData.TimeToFullSec },
        { L"PmicThermalLevel",   Ctx->PmicData.ThermalLevel },
        { L"PmicChgCtrlLimMa",   Ctx->PmicData.ChgCtrlLimMa },
        { L"PmicAdapterMv",      Ctx->PmicData.AdapterMv },
        { L"PmicAdapterMa",      Ctx->PmicData.AdapterMa },
        { L"PmicAdapterMaxMv",   Ctx->PmicData.AdapterMaxMv },
        { L"PmicAdapterMaxMa",   Ctx->PmicData.AdapterMaxMa },
        { L"PmicInputLimitMa",   Ctx->PmicData.InputLimitMa },
        { L"PmicUsbInputMw",     UkePmicGetAdapterInputMw(&Ctx->PmicData) },
        { L"PmicAdapterWatts",   Ctx->PmicData.AdapterWatts },
        { L"PmicUsbType",        Ctx->PmicData.UsbType },
        { L"PmicUsbRealType",    Ctx->PmicData.UsbRealType },
        { L"PmicFastchgMode",    Ctx->PmicData.FastchgMode },
        { L"PmicFastchgActive",  UkePmicIsFastChargeActive(&Ctx->PmicData) },
        { L"PmicApdoMaxWatts",   Ctx->PmicData.ApdoMaxWatts },
        { L"PmicPdVerified",     Ctx->PmicData.PdVerified },
        { L"PmicFg1Fastcharge",  Ctx->PmicData.Fg1Fastcharge },
        { L"PmicPdo2",           Ctx->PmicData.Pdo2 },
        { L"PmicChargePumpValidMask", Ctx->PmicData.ChargePumpValidMask },
        { L"PmicChargePumpMode", Ctx->PmicData.ChargePumpMode },
        { L"PmicChargePumpMainCurrentRaw", Ctx->PmicData.ChargePumpMainCurrentRaw },
        { L"PmicChargePumpSlaveCurrentRaw", Ctx->PmicData.ChargePumpSlaveCurrentRaw },
        { L"PmicChargePumpBusVoltageRaw", Ctx->PmicData.ChargePumpBusVoltageRaw }
    };
    OBJECT_ATTRIBUTES oaSvc, oaParams;
    HANDLE svcKey = NULL, paramsKey = NULL;
    UNICODE_STRING paramsSubkey, uVal;
    ULONG i;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL || g_UkeBattSvcPath.Length == 0) {
        return;
    }
    InitializeObjectAttributes(&oaSvc, &g_UkeBattSvcPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&svcKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaSvc))) {
        return;
    }
    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    if (NT_SUCCESS(ZwCreateKey(&paramsKey, KEY_SET_VALUE, &oaParams, 0, NULL, REG_OPTION_NON_VOLATILE, NULL))) {
        for (i = 0U; i < ARRAYSIZE(entries); ++i) {
            ULONG val = entries[i].Value;
            RtlInitUnicodeString(&uVal, entries[i].Name);
            (void)ZwSetValueKey(paramsKey, &uVal, 0, REG_DWORD, &val, (ULONG)sizeof(val));
        }
        /* Advertise atomic v1 volatile dock publisher and keep legacy compat keys. */
        {
            const UKE_PMIC_BATT_DATA *pen = &Ctx->PmicData;
            ULONG pubVer = UKE_PEN_DOCK_PUBLISHER_VERSION;
            struct {
                PCWSTR Name;
                ULONG  Present;
                ULONG  Value;
            } penDwords[] = {
                { L"PenMacLo",      (pen->PenValidMask & UKE_PEN_VALID_MAC_LO) ? 1U : 0U, pen->PenMacLo },
                { L"PenMacHi",      (pen->PenValidMask & UKE_PEN_VALID_MAC_HI) ? 1U : 0U, pen->PenMacHi },
                { L"PenSoc",        (pen->PenValidMask & UKE_PEN_VALID_SOC) ? 1U : 0U,    pen->PenSoc },
                { L"PenHall3",      (pen->PenValidMask & UKE_PEN_VALID_HALL3) ? 1U : 0U,  pen->PenHall3 },
                { L"PenHall4",      (pen->PenValidMask & UKE_PEN_VALID_HALL4) ? 1U : 0U,  pen->PenHall4 },
                { L"PenPropsValid", 1U,                                                   pen->PenValidMask },
                { L"PenCharging",   1U,                                                   (ULONG)pen->PenCharging },
                { L"PenTxState",    (pen->PenTxValidMask & UKE_PEN_VALID_TX_STATE) ? 1U : 0U, pen->PenTxState },
                { L"PenTxVoltage",  (pen->PenTxValidMask & UKE_PEN_VALID_TX_VOLTAGE) ? 1U : 0U, pen->PenTxVoltage },
                { L"PenTxCurrent",  (pen->PenTxValidMask & UKE_PEN_VALID_TX_CURRENT) ? 1U : 0U, (ULONG)pen->PenTxCurrent }
            };
            uke_u64 penMac = 0ULL;
            uke_wchar macText[18];
            int macLen = 0;
            ULONG k;

            RtlInitUnicodeString(&uVal, L"PenDockPublisherVersion");
            (void)ZwSetValueKey(paramsKey, &uVal, 0, REG_DWORD, &pubVer, (ULONG)sizeof(pubVer));

            for (k = 0U; k < ARRAYSIZE(penDwords); ++k) {
                RtlInitUnicodeString(&uVal, penDwords[k].Name);
                if (penDwords[k].Present != 0U) {
                    ULONG val = penDwords[k].Value;
                    (void)ZwSetValueKey(paramsKey, &uVal, 0, REG_DWORD, &val, (ULONG)sizeof(val));
                } else {
                    (void)ZwDeleteValueKey(paramsKey, &uVal);
                }
            }

            RtlInitUnicodeString(&uVal, L"PenMac");
            if (UkePmicGetPenMac(pen, &penMac) != 0) {
                macLen = UkePmicFormatPenMac(penMac, macText);
            }
            if (macLen > 0) {
                (void)ZwSetValueKey(paramsKey, &uVal, 0, REG_SZ, macText,
                                    (ULONG)((macLen + 1) * (int)sizeof(uke_wchar)));
            } else {
                (void)ZwDeleteValueKey(paramsKey, &uVal);
            }
        }
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static VOID UkeBattPublishPenDockSnapshot(
    _In_ const UKE_PEN_DOCK_SNAPSHOT *Snapshot,
    _In_opt_ const UKE_PMIC_BATT_DATA *PenData
)
{
    OBJECT_ATTRIBUTES oaSvc, oaParams, oaLive;
    HANDLE svcKey = NULL, paramsKey = NULL, liveKey = NULL;
    UNICODE_STRING paramsSubkey, liveSubkey, uVal;
    ULONG pubVer = UKE_PEN_DOCK_PUBLISHER_VERSION;

    if (Snapshot == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL || g_UkeBattSvcPath.Length == 0) {
        return;
    }
    InitializeObjectAttributes(&oaSvc, &g_UkeBattSvcPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&svcKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaSvc))) {
        return;
    }
    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    if (NT_SUCCESS(ZwCreateKey(&paramsKey, KEY_CREATE_SUB_KEY | KEY_SET_VALUE, &oaParams, 0, NULL, REG_OPTION_NON_VOLATILE, NULL))) {
        RtlInitUnicodeString(&uVal, L"PenDockPublisherVersion");
        (void)ZwSetValueKey(paramsKey, &uVal, 0, REG_DWORD, &pubVer, (ULONG)sizeof(pubVer));

        RtlInitUnicodeString(&liveSubkey, L"PenDockLive");
        InitializeObjectAttributes(&oaLive, &liveSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, paramsKey, NULL);
        if (NT_SUCCESS(ZwCreateKey(&liveKey, KEY_SET_VALUE, &oaLive, 0, NULL, REG_OPTION_VOLATILE, NULL))) {
            ULONG chg = (PenData != NULL) ? (ULONG)PenData->PenCharging : 0UL;
            ULONG txSt = (PenData != NULL && (PenData->PenTxValidMask & UKE_PEN_VALID_TX_STATE) != 0U) ? PenData->PenTxState : 0UL;
            ULONG txV = (PenData != NULL && (PenData->PenTxValidMask & UKE_PEN_VALID_TX_VOLTAGE) != 0U) ? PenData->PenTxVoltage : 0UL;
            ULONG txI = (PenData != NULL && (PenData->PenTxValidMask & UKE_PEN_VALID_TX_CURRENT) != 0U) ? (ULONG)PenData->PenTxCurrent : 0UL;

            RtlInitUnicodeString(&uVal, L"PenDockSnapshot");
            (void)ZwSetValueKey(liveKey, &uVal, 0, REG_BINARY, (PVOID)Snapshot, (ULONG)sizeof(*Snapshot));
            RtlInitUnicodeString(&uVal, L"PenCharging");
            (void)ZwSetValueKey(liveKey, &uVal, 0, REG_DWORD, &chg, (ULONG)sizeof(chg));
            RtlInitUnicodeString(&uVal, L"PenTxState");
            (void)ZwSetValueKey(liveKey, &uVal, 0, REG_DWORD, &txSt, (ULONG)sizeof(txSt));
            RtlInitUnicodeString(&uVal, L"PenTxVoltage");
            (void)ZwSetValueKey(liveKey, &uVal, 0, REG_DWORD, &txV, (ULONG)sizeof(txV));
            RtlInitUnicodeString(&uVal, L"PenTxCurrent");
            (void)ZwSetValueKey(liveKey, &uVal, 0, REG_DWORD, &txI, (ULONG)sizeof(txI));
            ZwClose(liveKey);
        }
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static VOID UkeBattLoadPolicy(_Inout_ UKE_BATT_CTX *Ctx)
{
    OBJECT_ATTRIBUTES oaSvc, oaParams;
    HANDLE svcKey = NULL, paramsKey = NULL;
    UNICODE_STRING paramsSubkey, uVal;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    ULONG retLen = 0U;

    Ctx->ChargeSpeedMode = UKE_CHG_SPEED_OEM;
    Ctx->ChargeLimitPct = 0U;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || g_UkeBattSvcPath.Length == 0) {
        return;
    }
    InitializeObjectAttributes(&oaSvc, &g_UkeBattSvcPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&svcKey, KEY_READ, &oaSvc))) {
        return;
    }
    RtlInitUnicodeString(&paramsSubkey, L"Parameters");
    InitializeObjectAttributes(&oaParams, &paramsSubkey, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, svcKey, NULL);
    if (NT_SUCCESS(ZwOpenKey(&paramsKey, KEY_READ, &oaParams))) {
        KEY_VALUE_PARTIAL_INFORMATION *kv = (KEY_VALUE_PARTIAL_INFORMATION *)buf;
        RtlInitUnicodeString(&uVal, L"ChargeSpeedMode");
        if (NT_SUCCESS(ZwQueryValueKey(paramsKey, &uVal, KeyValuePartialInformation, kv, sizeof(buf), &retLen)) &&
            kv->Type == REG_DWORD && kv->DataLength == sizeof(ULONG)) {
            ULONG v = *(ULONG *)kv->Data;
            if (v <= UKE_CHG_SPEED_TURBO) {
                Ctx->ChargeSpeedMode = v;
            }
        }
        RtlInitUnicodeString(&uVal, L"ChargeLimitPct");
        if (NT_SUCCESS(ZwQueryValueKey(paramsKey, &uVal, KeyValuePartialInformation, kv, sizeof(buf), &retLen)) &&
            kv->Type == REG_DWORD && kv->DataLength == sizeof(ULONG)) {
            ULONG v = *(ULONG *)kv->Data;
            if (v == 0U || (v >= 60U && v <= 95U)) {
                Ctx->ChargeLimitPct = v;
            }
        }
        ZwClose(paramsKey);
    }
    ZwClose(svcKey);
}

static NTSTATUS UkeBattReadPeriphRegBytes(
    _In_ const UKE_BATT_CTX *Ctx,
    _In_ uke_u8 PeriphId,
    _In_ uke_u8 RegOff,
    _Out_writes_bytes_(Len) uke_u8 *OutBuf,
    _In_ ULONG Len
)
{
    if (!Ctx->HasSpmiIf || Ctx->SpmiIf.ReadBytes == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    return Ctx->SpmiIf.ReadBytes(
        Ctx->SpmiIf.InterfaceHeader.Context,
        UKE_BCL_SID,
        PeriphId,
        RegOff,
        OutBuf,
        Len
    );
}

static NTSTATUS UkeBattReadRegBytes(
    _In_ const UKE_BATT_CTX *Ctx,
    _In_ uke_u8 RegOff,
    _Out_writes_bytes_(Len) uke_u8 *OutBuf,
    _In_ ULONG Len
)
{
    return UkeBattReadPeriphRegBytes(Ctx, UKE_BCL_PERIPH, RegOff, OutBuf, Len);
}

static NTSTATUS UkeBattAdspTargetChangeCb(
    _In_ PVOID NotificationStructure,
    _In_opt_ PVOID Context
)
{
    PTARGET_DEVICE_REMOVAL_NOTIFICATION notif = (PTARGET_DEVICE_REMOVAL_NOTIFICATION)NotificationStructure;
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;

    if (ctx == NULL || notif == NULL) {
        return STATUS_SUCCESS;
    }
    if (IsEqualGUID(&notif->Event, &GUID_TARGET_DEVICE_QUERY_REMOVE) ||
        IsEqualGUID(&notif->Event, &GUID_TARGET_DEVICE_REMOVE_COMPLETE)) {
        PVOID notifyEntry = NULL;
        PFILE_OBJECT fileObj = NULL;
        InterlockedExchange(&ctx->AdspTargetRemoved, 1L);
        WdfWaitLockAcquire(ctx->DataLock, NULL);
        notifyEntry = ctx->AdspPnpNotify;
        ctx->AdspPnpNotify = NULL;
        fileObj = ctx->AdspFileObj;
        ctx->AdspFileObj = NULL;
        ctx->AdspDevObj = NULL;
        ctx->PmicGlinkOk = FALSE;
        ctx->PmicNotifyEnabled = FALSE;
        ctx->PanNotifyEnabled = FALSE;
        ctx->UcsiInitAttempts = 0U;
        ctx->UcsiReady = FALSE;
        ctx->UcsiRefreshPending = FALSE;
        WdfWaitLockRelease(ctx->DataLock);
        if (notifyEntry != NULL) {
            (void)IoUnregisterPlugPlayNotification(notifyEntry);
        }
        if (fileObj != NULL) {
            ObDereferenceObject(fileObj);
        }
        UKE_TRACE_LIFECYCLE(g_UkeBattTrace, "AdspTargetRemove", STATUS_SUCCESS, 0U);
    }
    return STATUS_SUCCESS;
}

static VOID UkeBattCloseAdspTarget(_Inout_ UKE_BATT_CTX *Ctx)
{
    PVOID notifyEntry = NULL;
    PFILE_OBJECT fileObj = NULL;

    WdfWaitLockAcquire(Ctx->DataLock, NULL);
    notifyEntry = Ctx->AdspPnpNotify;
    Ctx->AdspPnpNotify = NULL;
    fileObj = Ctx->AdspFileObj;
    Ctx->AdspFileObj = NULL;
    Ctx->AdspDevObj = NULL;
    Ctx->PmicGlinkOk = FALSE;
    Ctx->PmicNotifyEnabled = FALSE;
    Ctx->PanNotifyEnabled = FALSE;
    Ctx->UcsiInitAttempts = 0U;
    Ctx->UcsiReady = FALSE;
    Ctx->UcsiRefreshPending = FALSE;
    WdfWaitLockRelease(Ctx->DataLock);

    if (notifyEntry != NULL) {
        (void)IoUnregisterPlugPlayNotificationEx(notifyEntry);
    }
    if (fileObj != NULL) {
        ObDereferenceObject(fileObj);
    }
}

static BOOLEAN UkeBattEnsureAdspOpenLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    UNICODE_STRING sym;
    PFILE_OBJECT fileObj = NULL;
    PDEVICE_OBJECT devObj = NULL;
    PVOID notifyEntry = NULL;
    NTSTATUS st;

    if (Ctx->AdspDevObj != NULL) {
        return TRUE;
    }
    RtlInitUnicodeString(&sym, UKE_ADSP_SYMLINK_NAME_W);
    st = IoGetDeviceObjectPointer(&sym, FILE_ALL_ACCESS, &fileObj, &devObj);
    if (!NT_SUCCESS(st)) {
        return FALSE;
    }
    st = IoRegisterPlugPlayNotification(
        EventCategoryTargetDeviceChange,
        0U,
        fileObj,
        WdfDriverWdmGetDriverObject(WdfDeviceGetDriver(Ctx->Device)),
        UkeBattAdspTargetChangeCb,
        Ctx,
        &notifyEntry
    );
    if (!NT_SUCCESS(st)) {
        ObDereferenceObject(fileObj);
        return FALSE;
    }
    InterlockedExchange(&Ctx->AdspTargetRemoved, 0L);
    Ctx->AdspFileObj = fileObj;
    Ctx->AdspDevObj = devObj;
    Ctx->AdspPnpNotify = notifyEntry;
    return TRUE;
}

static NTSTATUS UkeBattCallAdspIoctlBounded(
    _In_ PDEVICE_OBJECT DevObj,
    _In_ ULONG IoControlCode,
    _In_reads_bytes_opt_(InLen) PVOID InBuf,
    _In_ ULONG InLen,
    _Out_writes_bytes_opt_(OutLen) PVOID OutBuf,
    _In_ ULONG OutLen,
    _In_ ULONG TimeoutMs
)
{
    KEVENT ev;
    IO_STATUS_BLOCK iosb;
    PIRP irp;
    NTSTATUS st;

    if (DevObj == NULL) {
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    RtlZeroMemory(&iosb, sizeof(iosb));
    irp = IoBuildDeviceIoControlRequest(IoControlCode, DevObj, InBuf, InLen, OutBuf, OutLen, FALSE, &ev, &iosb);
    if (irp == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    st = IoCallDriver(DevObj, irp);
    if (st == STATUS_PENDING) {
        LARGE_INTEGER waitTo;
        waitTo.QuadPart = -((LONGLONG)TimeoutMs * 10000LL);
        st = KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &waitTo);
        if (st == STATUS_TIMEOUT) {
            (void)IoCancelIrp(irp);
            (void)KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
            return STATUS_IO_TIMEOUT;
        }
        st = iosb.Status;
    }
    return st;
}

static BOOLEAN UkeBattSendPmicGlinkRaw(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_reads_bytes_(Len) const uke_u8 *Payload,
    _In_ uke_u32 Len
);

static VOID UkeBattDpAltModeReqCb(
    _In_opt_ PVOID CallbackContext,
    _In_opt_ PVOID Argument1,
    _In_opt_ PVOID Argument2
)
{
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)CallbackContext;
    UNREFERENCED_PARAMETER(Argument2);
    if (ctx == NULL) {
        return;
    }
    if ((ULONG)(ULONG_PTR)Argument1 == UKE_DP_ALTMODE_REQ_RESYNC) {
        LONG packed = InterlockedCompareExchange(&ctx->LastDpAltModePacked, 0L, 0L);
        if (packed != 0L && ctx->DpAltModeCbObj != NULL) {
            (void)InterlockedIncrement((volatile LONG *)&ctx->DpAltModeNotifyCount);
            ExNotifyCallback(ctx->DpAltModeCbObj, (PVOID)(ULONG_PTR)(ULONG)packed, NULL);
        }
    }
}

static uke_u32 UkeBattReadLe32(_In_reads_bytes_(4) const uke_u8 *p)
{
    return ((uke_u32)p[0]) | (((uke_u32)p[1]) << 8U) |
           (((uke_u32)p[2]) << 16U) | (((uke_u32)p[3]) << 24U);
}

static BOOLEAN UkeBattHandlePanRxLocked(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_reads_bytes_(Len) const uke_u8 *Data,
    _In_ uke_u32 Len
)
{
    UKE_PMIC_PAN_EVENT pev;
    uke_u8 ackBuf[UKE_PMIC_PAN_REQ_BYTES];
    uke_u32 packed;

    if (Data != NULL && Len >= 12U) {
        uke_u32 owner = UkeBattReadLe32(Data + 0U);
        uke_u32 type  = UkeBattReadLe32(Data + 4U);
        uke_u32 op    = UkeBattReadLe32(Data + 8U);
        if (owner != UKE_PMIC_GLINK_OWNER_BATTMGR) {
            Ctx->OtherOwnerRxCount++;
            Ctx->LastOtherOwner = owner;
        }
        if (owner == UKE_PMIC_GLINK_OWNER_USBC) {
            uke_u32 cci = 0U;
            if (UkePmicIsUcsiNotify(Data, Len, &cci) != 0) {
                Ctx->UcsiNotifyCount++;
                Ctx->UcsiLastCci = cci;
                if (UKE_UCSI_CCI_CONN_CHG(cci) != 0U) {
                    Ctx->UcsiRefreshPending = TRUE;
                }
                return TRUE;
            }
        }
        if (owner == UKE_PMIC_GLINK_OWNER_PAN) {
            Ctx->PanAnyRxCount++;
            Ctx->PanLastLen = Len;
            Ctx->PanLastOp  = op;
            Ctx->PanLastW3  = (Len >= 16U) ? UkeBattReadLe32(Data + 12U) : 0U;
            Ctx->PanLastW5  = (Len >= 24U) ? UkeBattReadLe32(Data + 20U) : 0U;
            if (type == UKE_PMIC_GLINK_TYPE_REQ && (op & 0xFFFFU) == UKE_PMIC_PAN_OP_WRITE) {
                Ctx->PanWriteRespCount++;
                return TRUE;
            }
        }
    }

    if (!UkePmicParsePanNotify(Data, Len, &pev)) {
        return FALSE;
    }
    Ctx->PanRxCount++;
    (void)UkePmicBuildPanReq(UKE_PMIC_PAN_CMD_ACK, ackBuf);
    if (UkeBattSendPmicGlinkRaw(Ctx, ackBuf, sizeof(ackBuf))) {
        Ctx->PanAckCount++;
    }
    packed = UkePmicPackDpAltModeEvent(&pev);
    if (packed != 0U) {
        InterlockedExchange(&Ctx->LastDpAltModePacked, (LONG)packed);
        if (Ctx->DpAltModeCbObj != NULL) {
            (void)InterlockedIncrement((volatile LONG *)&Ctx->DpAltModeNotifyCount);
            ExNotifyCallback(Ctx->DpAltModeCbObj, (PVOID)(ULONG_PTR)packed, NULL);
        }
    }
    return TRUE;
}

static VOID UkeBattDrainPanRxLocked(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_ ULONG MaxMsgs,
    _In_ ULONG FirstTimeoutMs,
    _In_ ULONG NextTimeoutMs
)
{
    UKE_ADSP_GLINK_MSG *rxReq;
    UKE_ADSP_GLINK_MSG *rxRsp;
    ULONG i;

    if (Ctx->AdspDevObj == NULL || MaxMsgs == 0U) {
        return;
    }
    rxReq = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxReq), UKE_BATT_POOL_TAG);
    rxRsp = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxRsp), UKE_BATT_POOL_TAG);
    if (rxReq != NULL && rxRsp != NULL) {
        for (i = 0U; i < MaxMsgs; ++i) {
            ULONG tmo = (i == 0U) ? FirstTimeoutMs : NextTimeoutMs;
            NTSTATUS rxSt;
            RtlZeroMemory(rxReq, sizeof(*rxReq));
            rxReq->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
            rxReq->TimeoutMs    = tmo;
            rxSt = UkeBattCallAdspIoctlBounded(
                Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_RECV,
                rxReq, sizeof(*rxReq), rxRsp, sizeof(*rxRsp), tmo + 100U);
            if (!NT_SUCCESS(rxSt)) {
                break;
            }
            (void)UkeBattHandlePanRxLocked(Ctx, rxRsp->Data, rxRsp->Length);
        }
    }
    if (rxReq != NULL) ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
    if (rxRsp != NULL) ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
}

static BOOLEAN UkeBattQueryPmicGlinkPropEx(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_ uke_u32 Opcode,
    _In_ uke_u32 PropId,
    _Out_ uke_i32 *OutVal,
    _Out_opt_ BOOLEAN *OutTimedOut
)
{
    UKE_ADSP_GLINK_MSG *txMsg, *rxReq, *rxRsp;
    NTSTATUS st;
    BOOLEAN ok = FALSE;
    BOOLEAN timedOut = FALSE;
    UINT32 tries;

    if (OutTimedOut != NULL) {
        *OutTimedOut = FALSE;
    }
    if (!UkeBattEnsureAdspOpenLocked(Ctx)) {
        if (OutTimedOut != NULL) {
            *OutTimedOut = TRUE;
        }
        return FALSE;
    }

    txMsg = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*txMsg), UKE_BATT_POOL_TAG);
    rxReq = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxReq), UKE_BATT_POOL_TAG);
    rxRsp = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxRsp), UKE_BATT_POOL_TAG);
    if (txMsg == NULL || rxReq == NULL || rxRsp == NULL) {
        if (txMsg) ExFreePoolWithTag(txMsg, UKE_BATT_POOL_TAG);
        if (rxReq) ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
        if (rxRsp) ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
        return FALSE;
    }

    txMsg->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
    txMsg->TimeoutMs    = 200U;
    txMsg->Length       = UkePmicBuildGetPropReq(Opcode, PropId, txMsg->Data);

    st = UkeBattCallAdspIoctlBounded(Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_SEND,
                                     txMsg, sizeof(*txMsg), NULL, 0U, 500U);
    if (!NT_SUCCESS(st)) {
        timedOut = TRUE;
    } else {
        for (tries = 0U; tries < 6U && !ok; ++tries) {
            RtlZeroMemory(rxReq, sizeof(*rxReq));
            rxReq->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
            rxReq->TimeoutMs    = 150U;
            st = UkeBattCallAdspIoctlBounded(Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_RECV,
                                             rxReq, sizeof(*rxReq), rxRsp, sizeof(*rxRsp), 500U);
            if (!NT_SUCCESS(st)) {
                if (tries == 0U || st == STATUS_IO_TIMEOUT) {
                    timedOut = TRUE;
                }
                break;
            }
            if (UkePmicParsePropRsp(rxRsp->Data, rxRsp->Length, Opcode, PropId, OutVal) != 0) {
                ok = TRUE;
            } else {
                (void)UkeBattHandlePanRxLocked(Ctx, rxRsp->Data, rxRsp->Length);
            }
        }
    }

    ExFreePoolWithTag(txMsg, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
    if (OutTimedOut != NULL) {
        *OutTimedOut = timedOut;
    }
    return ok;
}

static BOOLEAN UkeBattQueryPmicGlinkProp(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_ uke_u32 Opcode,
    _In_ uke_u32 PropId,
    _Out_ uke_i32 *OutVal
)
{
    return UkeBattQueryPmicGlinkPropEx(Ctx, Opcode, PropId, OutVal, NULL);
}

static uke_u32 UkeBattGetEffectiveFullMwh(_In_ const UKE_BATT_CTX *Ctx)
{
    return Ctx->LearnedFullMwh != 0U ? Ctx->LearnedFullMwh : UKE_BATT_FULL_CAP_MWH;
}

static uke_u32 UkeBattGetEffectiveDesignMwh(_In_ const UKE_BATT_CTX *Ctx)
{
    return Ctx->LearnedDesignMwh != 0U ? Ctx->LearnedDesignMwh : UKE_BATT_DESIGN_CAP_MWH;
}

static VOID UkeBattUpdateCapacityInfoLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    uke_u32 previousFull = UkeBattGetEffectiveFullMwh(Ctx);
    uke_u32 previousDesign = UkeBattGetEffectiveDesignMwh(Ctx);
    const UKE_PMIC_BATT_DATA *sample = &Ctx->PmicData;

    if ((sample->ValidMask & (1U << 9)) != 0U && sample->FullMah >= 2000U && sample->FullMah <= 20000U) {
        Ctx->LearnedFullMwh = (sample->FullMah * UKE_BATT_NOMINAL_MV + 500U) / 1000U;
    }
    if ((sample->ValidMask & (1U << 8)) != 0U && sample->DesignMah >= 2000U && sample->DesignMah <= 20000U) {
        Ctx->LearnedDesignMwh = (sample->DesignMah * UKE_BATT_NOMINAL_MV + 500U) / 1000U;
    }
    if (UkeBattGetEffectiveFullMwh(Ctx) != previousFull || UkeBattGetEffectiveDesignMwh(Ctx) != previousDesign) {
        /* The battery class caches static capacity information under this tag. */
        if (++Ctx->BatteryTag == BATTERY_TAG_INVALID) {
            Ctx->BatteryTag = 1U;
        }
        Ctx->NotifyActive = FALSE;
    }
}

static BOOLEAN UkeBattSendPmicGlinkRaw(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_reads_bytes_(Len) const uke_u8 *Payload,
    _In_ uke_u32 Len
)
{
    UKE_ADSP_GLINK_MSG *txMsg;
    NTSTATUS st;
    BOOLEAN ok = FALSE;

    if (Ctx->AdspDevObj == NULL || Len > sizeof(txMsg->Data)) {
        return FALSE;
    }
    txMsg = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*txMsg), UKE_BATT_POOL_TAG);
    if (txMsg == NULL) {
        return FALSE;
    }
    txMsg->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
    txMsg->TimeoutMs    = 300U;
    txMsg->Length       = Len;
    RtlCopyMemory(txMsg->Data, Payload, Len);

    st = UkeBattCallAdspIoctlBounded(Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_SEND,
                                     txMsg, sizeof(*txMsg), NULL, 0U, 2000U);
    ok = NT_SUCCESS(st);
    ExFreePoolWithTag(txMsg, UKE_BATT_POOL_TAG);
    return ok;
}

static BOOLEAN UkeBattSetPmicGlinkProp(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_ uke_u32 Opcode,
    _In_ uke_u32 PropId,
    _In_ uke_u32 Value
)
{
    uke_u8 reqBuf[UKE_PMIC_REQ_BYTES];
    UKE_ADSP_GLINK_MSG *rxReq, *rxRsp;
    NTSTATUS st;
    BOOLEAN ok = FALSE;
    UINT32 tries;

    if (Ctx->AdspDevObj == NULL) {
        return FALSE;
    }
    (void)UkePmicBuildSetPropReq(Opcode, PropId, Value, reqBuf);
    if (!UkeBattSendPmicGlinkRaw(Ctx, reqBuf, sizeof(reqBuf))) {
        return FALSE;
    }

    rxReq = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxReq), UKE_BATT_POOL_TAG);
    rxRsp = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxRsp), UKE_BATT_POOL_TAG);
    if (rxReq == NULL || rxRsp == NULL) {
        if (rxReq) ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
        if (rxRsp) ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
        return FALSE;
    }

    for (tries = 0U; tries < 3U && !ok; ++tries) {
        RtlZeroMemory(rxReq, sizeof(*rxReq));
        rxReq->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
        rxReq->TimeoutMs    = 250U;
        st = UkeBattCallAdspIoctlBounded(Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_RECV,
                                         rxReq, sizeof(*rxReq), rxRsp, sizeof(*rxRsp), 2000U);
        if (!NT_SUCCESS(st)) break;
        if (UkePmicParseSetRsp(rxRsp->Data, rxRsp->Length, Opcode, PropId) != 0) {
            ok = TRUE;
        } else {
            (void)UkeBattHandlePanRxLocked(Ctx, rxRsp->Data, rxRsp->Length);
        }
    }

    ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
    return ok;
}

static VOID UkeBattDelayMs(_In_ ULONG Ms)
{
    LARGE_INTEGER interval;
    interval.QuadPart = -((LONGLONG)Ms * 10000LL);
    (void)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

static uke_u16 UkeBattReadLe16(_In_reads_bytes_(2) const uke_u8 *p)
{
    return (uke_u16)(((uke_u16)p[0]) | (((uke_u16)p[1]) << 8U));
}

static BOOLEAN UkeBattUcsiReadLocked(
    _Inout_ UKE_BATT_CTX *Ctx,
    _Out_ uke_u32 *OutCci,
    _Out_writes_bytes_opt_(16) uke_u8 *OutMsgIn
)
{
    uke_u8 reqBuf[UKE_PMIC_UCSI_READ_REQ_BYTES];
    UKE_ADSP_GLINK_MSG *rxReq;
    UKE_ADSP_GLINK_MSG *rxRsp;
    BOOLEAN ok = FALSE;
    UINT32 tries;

    *OutCci = 0U;
    if (Ctx->AdspDevObj == NULL) {
        return FALSE;
    }
    (void)UkePmicBuildUcsiReadReq(reqBuf);
    if (!UkeBattSendPmicGlinkRaw(Ctx, reqBuf, sizeof(reqBuf))) {
        return FALSE;
    }

    rxReq = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxReq), UKE_BATT_POOL_TAG);
    rxRsp = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxRsp), UKE_BATT_POOL_TAG);
    if (rxReq == NULL || rxRsp == NULL) {
        if (rxReq) ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
        if (rxRsp) ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
        return FALSE;
    }

    for (tries = 0U; tries < 8U && !ok; ++tries) {
        NTSTATUS st;
        uke_u32 bufBytes = 0U, ver = 0U, cci = 0U;
        RtlZeroMemory(rxReq, sizeof(*rxReq));
        rxReq->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
        rxReq->TimeoutMs    = 200U;
        st = UkeBattCallAdspIoctlBounded(
            Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_RECV,
            rxReq, sizeof(*rxReq), rxRsp, sizeof(*rxRsp), 500U);
        if (!NT_SUCCESS(st)) {
            break;
        }
        if (UkePmicParseUcsiReadRsp(rxRsp->Data, rxRsp->Length, &bufBytes, &ver, &cci, OutMsgIn) != 0) {
            Ctx->UcsiBufBytes = bufBytes;
            if (ver != 0U) {
                Ctx->UcsiVersion = ver;
            }
            Ctx->UcsiLastCci = cci;
            *OutCci = cci;
            ok = TRUE;
        } else {
            (void)UkeBattHandlePanRxLocked(Ctx, rxRsp->Data, rxRsp->Length);
        }
    }

    ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
    return ok;
}

static BOOLEAN UkeBattUcsiExecCmdLocked(
    _Inout_ UKE_BATT_CTX *Ctx,
    _In_ uke_u64 Control,
    _In_ uke_u32 ExpectCciMask,
    _In_ ULONG MaxPolls,
    _In_ ULONG PollDelayMs,
    _Out_ uke_u32 *OutCci,
    _Out_writes_bytes_opt_(16) uke_u8 *OutMsgIn
)
{
    UKE_ADSP_GLINK_MSG *txMsg;
    UKE_ADSP_GLINK_MSG *rxReq;
    UKE_ADSP_GLINK_MSG *rxRsp;
    uke_u32 bufBytes = (Ctx->UcsiBufBytes == UKE_PMIC_UCSI_BUF_V2)
        ? UKE_PMIC_UCSI_BUF_V2
        : UKE_PMIC_UCSI_BUF_V1;
    uke_u32 msgLen;
    BOOLEAN wrOk = FALSE;
    UINT32 tries;

    *OutCci = 0U;
    if (Ctx->AdspDevObj == NULL) {
        return FALSE;
    }

    txMsg = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*txMsg), UKE_BATT_POOL_TAG);
    rxReq = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxReq), UKE_BATT_POOL_TAG);
    rxRsp = (UKE_ADSP_GLINK_MSG *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*rxRsp), UKE_BATT_POOL_TAG);
    if (txMsg == NULL || rxReq == NULL || rxRsp == NULL) {
        if (txMsg) ExFreePoolWithTag(txMsg, UKE_BATT_POOL_TAG);
        if (rxReq) ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
        if (rxRsp) ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);
        return FALSE;
    }

    msgLen = UkePmicBuildUcsiWriteReq(bufBytes, Control, txMsg->Data);
    txMsg->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
    txMsg->TimeoutMs    = 300U;
    txMsg->Length       = msgLen;
    if (msgLen > 0U &&
        NT_SUCCESS(UkeBattCallAdspIoctlBounded(
            Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_SEND,
            txMsg, sizeof(*txMsg), NULL, 0U, 2000U))) {
        for (tries = 0U; tries < 8U && !wrOk; ++tries) {
            NTSTATUS st;
            uke_u32 rc = 1U;
            RtlZeroMemory(rxReq, sizeof(*rxReq));
            rxReq->ChannelIndex = UKE_ADSP_CH_PMIC_RTR;
            rxReq->TimeoutMs    = 200U;
            st = UkeBattCallAdspIoctlBounded(
                Ctx->AdspDevObj, IOCTL_UKE_ADSP_GLINK_RECV,
                rxReq, sizeof(*rxReq), rxRsp, sizeof(*rxRsp), 500U);
            if (!NT_SUCCESS(st)) {
                break;
            }
            if (UkePmicParseUcsiWriteRsp(rxRsp->Data, rxRsp->Length, &rc) != 0) {
                Ctx->UcsiLastWrRc = rc;
                if (rc == 0U) {
                    wrOk = TRUE;
                }
                break;
            }
            (void)UkeBattHandlePanRxLocked(Ctx, rxRsp->Data, rxRsp->Length);
        }
    }

    ExFreePoolWithTag(txMsg, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxReq, UKE_BATT_POOL_TAG);
    ExFreePoolWithTag(rxRsp, UKE_BATT_POOL_TAG);

    if (!wrOk) {
        return FALSE;
    }

    for (tries = 0U; tries < MaxPolls; ++tries) {
        uke_u32 cci = 0U;
        if (!UkeBattUcsiReadLocked(Ctx, &cci, OutMsgIn)) {
            return FALSE;
        }
        if ((cci & UKE_UCSI_CCI_BUSY) == 0U && (cci & ExpectCciMask) != 0U) {
            *OutCci = cci;
            return TRUE;
        }
        UkeBattDelayMs(PollDelayMs);
    }
    return FALSE;
}

static BOOLEAN UkeBattUcsiQueryStatusLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    uke_u32 cci = 0U;
    uke_u8 msgIn[16];
    uke_u32 connStatus;

    RtlZeroMemory(msgIn, sizeof(msgIn));
    if (!UkeBattUcsiExecCmdLocked(
            Ctx, UKE_UCSI_CMD_GET_CONN_STATUS,
            UKE_UCSI_CCI_CMD_COMPLETE | UKE_UCSI_CCI_ERROR, 40U, 25U, &cci, msgIn)) {
        Ctx->UcsiErrors++;
        return FALSE;
    }
    if ((cci & UKE_UCSI_CCI_ERROR) != 0U) {
        Ctx->UcsiErrors++;
        (void)UkeBattUcsiExecCmdLocked(Ctx, UKE_UCSI_CMD_ACK_CMD, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL);
        return FALSE;
    }

    connStatus = UkeBattReadLe32(msgIn + 0U);
    Ctx->UcsiConnStatus = connStatus;
    Ctx->UcsiRdo        = UkeBattReadLe32(msgIn + 4U);

    if (!UkeBattUcsiExecCmdLocked(Ctx, UKE_UCSI_CMD_ACK_CMD, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL)) {
        Ctx->UcsiErrors++;
        return FALSE;
    }
    if (UKE_UCSI_CCI_CONN_CHG(cci) != 0U || (connStatus & (1U << 14U)) != 0U) {
        (void)UkeBattUcsiExecCmdLocked(Ctx, UKE_UCSI_CMD_ACK_CHG, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL);
    }

    if ((connStatus & (1U << 19U)) != 0U) {
        RtlZeroMemory(msgIn, sizeof(msgIn));
        if (UkeBattUcsiExecCmdLocked(
                Ctx, UKE_UCSI_CMD_GET_CURRENT_CAM,
                UKE_UCSI_CCI_CMD_COMPLETE | UKE_UCSI_CCI_ERROR, 40U, 25U, &cci, msgIn)) {
            if ((cci & UKE_UCSI_CCI_ERROR) == 0U && UKE_UCSI_CCI_DATA_LEN(cci) >= 1U) {
                Ctx->UcsiCurrentCam = msgIn[0];
            } else {
                Ctx->UcsiCurrentCam = 0xFFU;
            }
            (void)UkeBattUcsiExecCmdLocked(Ctx, UKE_UCSI_CMD_ACK_CMD, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL);
        }

        RtlZeroMemory(msgIn, sizeof(msgIn));
        if (UkeBattUcsiExecCmdLocked(
                Ctx, UKE_UCSI_CMD_GET_ALTMODES_SOP,
                UKE_UCSI_CCI_CMD_COMPLETE | UKE_UCSI_CCI_ERROR, 40U, 25U, &cci, msgIn)) {
            if ((cci & UKE_UCSI_CCI_ERROR) == 0U) {
                uke_u32 dataLen = UKE_UCSI_CCI_DATA_LEN(cci);
                if (dataLen >= 6U) {
                    Ctx->UcsiPartnerSvid0 = UkeBattReadLe16(msgIn + 0U);
                    Ctx->UcsiPartnerMid0  = UkeBattReadLe32(msgIn + 2U);
                }
                if (dataLen >= 12U) {
                    Ctx->UcsiPartnerSvid1 = UkeBattReadLe16(msgIn + 6U);
                }
            }
            (void)UkeBattUcsiExecCmdLocked(Ctx, UKE_UCSI_CMD_ACK_CMD, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL);
        }
    } else {
        Ctx->UcsiCurrentCam   = 0xFFU;
        Ctx->UcsiPartnerSvid0 = 0U;
        Ctx->UcsiPartnerMid0  = 0U;
        Ctx->UcsiPartnerSvid1 = 0U;
    }

    return TRUE;
}

static VOID UkeBattInitUcsiLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    uke_u32 cci = 0U;
    uke_u8 msgIn[16];

    Ctx->UcsiInitAttempts++;
    Ctx->UcsiCurrentCam = 0xFFU;
    RtlZeroMemory(msgIn, sizeof(msgIn));

    if (!UkeBattUcsiReadLocked(Ctx, &cci, msgIn)) {
        Ctx->UcsiFailStep = 1U;
        Ctx->UcsiErrors++;
        return;
    }
    if ((cci & UKE_UCSI_CCI_RESET_COMPLETE) != 0U) {
        if (!UkeBattUcsiExecCmdLocked(
                Ctx, UKE_UCSI_CMD_CLEAR_RESET,
                UKE_UCSI_CCI_CMD_COMPLETE | UKE_UCSI_CCI_ERROR, 40U, 25U, &cci, NULL)) {
            Ctx->UcsiFailStep = 2U;
            Ctx->UcsiErrors++;
            return;
        }
    }
    if (!UkeBattUcsiExecCmdLocked(
            Ctx, UKE_UCSI_CMD_PPM_RESET,
            UKE_UCSI_CCI_RESET_COMPLETE | UKE_UCSI_CCI_ERROR, 100U, 30U, &cci, NULL) ||
        (cci & UKE_UCSI_CCI_RESET_COMPLETE) == 0U) {
        Ctx->UcsiFailStep = 3U;
        Ctx->UcsiErrors++;
        return;
    }
    if (!UkeBattUcsiExecCmdLocked(
            Ctx, UKE_UCSI_CMD_ENABLE_ALL,
            UKE_UCSI_CCI_CMD_COMPLETE | UKE_UCSI_CCI_ERROR, 40U, 25U, &cci, NULL)) {
        Ctx->UcsiFailStep = 4U;
        Ctx->UcsiErrors++;
        return;
    }
    if (!UkeBattUcsiExecCmdLocked(
            Ctx, UKE_UCSI_CMD_ACK_CMD, UKE_UCSI_CCI_ACK_COMPLETE, 40U, 25U, &cci, NULL)) {
        Ctx->UcsiFailStep = 5U;
        Ctx->UcsiErrors++;
        return;
    }
    if (!UkeBattUcsiQueryStatusLocked(Ctx)) {
        Ctx->UcsiFailStep = 6U;
        return;
    }
    Ctx->UcsiFailStep = 0U;
    Ctx->UcsiReady = TRUE;
}

static VOID UkeBattPollPmicGlinkLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    static const struct { uke_u32 Op; uke_u32 Prop; } kProps[] = {
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_STATUS },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CHARGE_TYPE },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_VOLTAGE_NOW },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CAPACITY },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_SOH },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_VOLTAGE_OCV },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CURRENT_NOW },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_THERMAL_LEVEL },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CHG_CTRL_LIM },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_TEMP },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CHARGE_COUNTER },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CYCLE_COUNT },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_FULL_DESIGN },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_FULL_CHARGE },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_TIME_TO_FULL },
        { UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_TIME_TO_EMPTY },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_ONLINE },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_VOLTAGE_NOW },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_VOLTAGE_MAX },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_CURRENT_NOW },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_CURRENT_MAX },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_INPUT_CURR_LIMIT },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_TYPE },
        { UKE_PMIC_OP_USB_GET,     UKE_PMIC_USB_PROP_REAL_TYPE },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_FASTCHG_MODE },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_APDO_MAX },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PD_VERIFED },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_FG1_FASTCHARGE },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_FG1_RSOC },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_SOC_DECIMAL },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_SOC_DECIMAL_RATE },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_SHUTDOWN_DELAY },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_CC_ORIENTATION },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_NIGHT_CHARGING },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_CHARGE_CONTROL_EN },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PDO2 },
        /* Pen dock identity/presence (XM_GET 0x50, verified live in pen-pmic-attached.json) */
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PEN_MAC_LO },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PEN_MAC_HI },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PEN_SOC },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PEN_HALL3 },
        { UKE_PMIC_OP_XM_GET,      UKE_PMIC_XM_PROP_PEN_HALL4 }
    };
    ULONG i, hits = 0U, consecFail = 0U;
    UKE_PMIC_BATT_DATA sample = { 0 };

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        return;
    }
    sample.LastNonZeroSoc = Ctx->PmicData.LastNonZeroSoc;
    for (i = 0U; i < ARRAYSIZE(kProps); ++i) {
        uke_i32 v = 0;
        BOOLEAN timedOut = FALSE;
        if (UkeBattQueryPmicGlinkPropEx(Ctx, kProps[i].Op, kProps[i].Prop, &v, &timedOut)) {
            UkePmicApplyPropValue(&sample, kProps[i].Op, kProps[i].Prop, v);
            hits++;
            consecFail = 0U;
        } else if (timedOut) {
            consecFail++;
            if (i == 0U || consecFail >= 2U) {
                /* ADSP transport timed out; abort remaining props to keep DataLock bounded */
                break;
            }
        }
    }
    if (sample.UsbOnline != 0U) {
        static const ULONG usbExtProps[] = {
            UKE_PMIC_XM_PROP_ADAPTER_SVID,
            UKE_PMIC_XM_PROP_ADAPTER_ID,
            UKE_PMIC_XM_PROP_CURRENT_STATE,
            UKE_PMIC_XM_PROP_INPUT_SUSPEND,
            UKE_PMIC_XM_PROP_REAL_TYPE
        };
        for (i = 0U; i < ARRAYSIZE(usbExtProps); ++i) {
            uke_i32 value;
            if (UkeBattQueryPmicGlinkProp(Ctx, UKE_PMIC_OP_XM_GET, usbExtProps[i], &value)) {
                UkePmicApplyPropValue(&sample, UKE_PMIC_OP_XM_GET, usbExtProps[i], value);
            }
        }
    }
    if (sample.UsbOnline != 0U && sample.UsbRealType == UKE_USB_REAL_TYPE_PD_PPS) {
        static const ULONG chargePumpProps[] = {
            UKE_PMIC_XM_PROP_CP_MODE,
            UKE_PMIC_XM_PROP_CP_BUS_CURRENT,
            UKE_PMIC_XM_PROP_CP_SLAVE_CURRENT,
            UKE_PMIC_XM_PROP_CP_BUS_VOLTAGE
        };
        for (i = 0U; i < ARRAYSIZE(chargePumpProps); ++i) {
            uke_i32 value;
            if (UkeBattQueryPmicGlinkProp(Ctx, UKE_PMIC_OP_XM_GET, chargePumpProps[i], &value)) {
                UkePmicApplyPropValue(&sample, UKE_PMIC_OP_XM_GET, chargePumpProps[i], value);
            }
        }
    }
    if ((sample.PenValidMask & UKE_PEN_VALID_HALL3) != 0U && sample.PenHall3 == 0U) {
        static const ULONG penTxProps[] = {
            UKE_PMIC_XM_PROP_PEN_TX_STATE,
            UKE_PMIC_XM_PROP_PEN_TX_VOLTAGE,
            UKE_PMIC_XM_PROP_PEN_TX_CURRENT
        };
        for (i = 0U; i < ARRAYSIZE(penTxProps); ++i) {
            uke_i32 value;
            if (UkeBattQueryPmicGlinkProp(Ctx, UKE_PMIC_OP_XM_GET, penTxProps[i], &value)) {
                UkePmicApplyPropValue(&sample, UKE_PMIC_OP_XM_GET, penTxProps[i], value);
            }
        }
    }
    sample.PenCharging = (uke_u8)UkePmicIsPenCharging(&sample);
    if ((sample.ValidMask & (1U << 2)) == 0U && (Ctx->PmicData.ValidMask & (1U << 2)) != 0U && hits >= 2U) {
        uke_u32 vbat = ((sample.ValidMask & (1U << 3)) != 0U) ? sample.VoltageMv : Ctx->PmicData.VoltageMv;
        sample.SocCentiPct = Ctx->PmicData.SocCentiPct;
        sample.SocPercent = UkePmicComputeOemSocPercentEx(sample.SocCentiPct, vbat, sample.LastNonZeroSoc, 1U);
        sample.ValidMask |= (1U << 2);
    }
    Ctx->PmicData = sample;
    Ctx->PmicGlinkOk = (hits >= 3U);
    if (Ctx->PmicGlinkOk) {
        uke_u32 desiredTherm;
        uke_u32 wantPause = 0U, wantNight = 0U;
        uke_u32 wantChgEn;

        UkeBattUpdateCapacityInfoLocked(Ctx);
        /* 1. One-shot ADSP charger_pd notification enable handshake (matches battery_chg_notify_enable) */
        if (!Ctx->PmicNotifyEnabled) {
            uke_u8 enBuf[UKE_PMIC_NOTIFY_REQ_BYTES];
            (void)UkePmicBuildEnableNotifyReq(enBuf);
            if (UkeBattSendPmicGlinkRaw(Ctx, enBuf, sizeof(enBuf))) {
                Ctx->PmicNotifyEnabled = TRUE;
                Ctx->LastAppliedThermalLevel = 0xFFFFFFFFU;
                Ctx->LastAppliedNightChg = 0U;
                Ctx->LastAppliedChgCtrlEn = 1U;
            }
        }

        /* 1a. PMIC GLINK PAN Alt-Mode notification enable BEFORE UCSI PPM_RESET so reset-triggered PAN events are captured */
        if (!Ctx->PanNotifyEnabled) {
            uke_u8 panBuf[UKE_PMIC_PAN_REQ_BYTES];
            (void)UkePmicBuildPanReq(UKE_PMIC_PAN_CMD_ENABLE, panBuf);
            if (UkeBattSendPmicGlinkRaw(Ctx, panBuf, sizeof(panBuf))) {
                Ctx->PanNotifyEnabled = TRUE;
                UkeBattDrainPanRxLocked(Ctx, 8U, 150U, 20U);
            }
        }

        /* 1b. Retryable PMIC GLINK UCSI (owner 32779) PPM reset & notification enable */
        if (!Ctx->UcsiReady && Ctx->UcsiInitAttempts < 10U) {
            UkeBattInitUcsiLocked(Ctx);
            if (Ctx->UcsiReady && Ctx->PanNotifyEnabled && Ctx->AdspDevObj != NULL) {
                UkeBattDrainPanRxLocked(Ctx, 16U, 250U, 25U);
            }
        }

        desiredTherm = UkePmicSelectThermalLevelEx(
            Ctx->PmicData.TempCentiC, Ctx->PmicData.TempValid, Ctx->ChargeSpeedMode);
        if (Ctx->PmicData.UsbOnline != 0U && Ctx->PmicData.TempValid != 0U &&
            (Ctx->PmicData.ValidMask & (1U << 19)) != 0U &&
            (Ctx->PrevUsbOnline == 0U || desiredTherm != Ctx->LastAppliedThermalLevel ||
             Ctx->PmicData.ThermalLevel != desiredTherm)) {
            if (UkeBattSetPmicGlinkProp(Ctx, UKE_PMIC_OP_BATTERY_SET, UKE_PMIC_BATT_PROP_THERMAL_LEVEL, desiredTherm)) {
                Ctx->LastAppliedThermalLevel = desiredTherm;
            }
        }

        UkePmicComputeChargeLimitAction(
            Ctx->PmicData.UsbOnline,
            Ctx->PmicData.SocPercent,
            Ctx->ChargeLimitPct,
            Ctx->ChargeLimitPaused,
            &wantPause,
            &wantNight
        );
        Ctx->ChargeLimitPaused = wantPause;
        wantChgEn = wantPause ? 0U : 1U;
        if (wantNight != 0U || Ctx->LastAppliedNightChg == 1U) {
            if (wantNight != Ctx->LastAppliedNightChg) {
                if (UkeBattSetPmicGlinkProp(Ctx, UKE_PMIC_OP_XM_SET, UKE_PMIC_XM_PROP_NIGHT_CHARGING, wantNight)) {
                    Ctx->LastAppliedNightChg = wantNight;
                }
            }
        }
        if (wantChgEn == 0U || Ctx->LastAppliedChgCtrlEn == 0U) {
            if (wantChgEn != Ctx->LastAppliedChgCtrlEn) {
                if (UkeBattSetPmicGlinkProp(Ctx, UKE_PMIC_OP_XM_SET, UKE_PMIC_XM_PROP_CHARGE_CONTROL_EN, wantChgEn)) {
                    Ctx->LastAppliedChgCtrlEn = wantChgEn;
                }
            }
        }
        Ctx->PrevUsbOnline = Ctx->PmicData.UsbOnline;

        if ((Ctx->PmicData.ValidMask & (1U << 17)) != 0U) {
            Ctx->Diag.OcvMv = Ctx->PmicData.OcvMv;
        }
        if ((Ctx->PmicData.ValidMask & (1U << 3)) != 0U) {
            Ctx->Diag.VbatMv = Ctx->PmicData.VoltageMv;
        }
        if ((Ctx->PmicData.ValidMask & (1U << 4)) != 0U) {
            Ctx->Diag.IbatMa = -Ctx->PmicData.CurrentMa; /* Diag.IbatMa uses discharge-positive */
        }
        /* Match HyperOS/Android battery percentage 1:1 (exact OEM truncated UI SoC + 3200 mV guard) */
        if ((Ctx->PmicData.ValidMask & (1U << 2)) != 0U) {
            Ctx->Diag.SocPercent = Ctx->PmicData.SocPercent;
            /* Keep fallback filter anchored to live OEM SoC so zero jump if ADSP ever restarts */
            Ctx->FilterState.StableSocPercent = Ctx->PmicData.SocPercent;
        }
        if ((Ctx->PmicData.ValidMask & (1U << 12)) != 0U) {
            Ctx->Diag.UsbPresent = Ctx->PmicData.UsbOnline;
        }
        if ((Ctx->PmicData.ValidMask & (1U << 4)) != 0U) {
            uke_u32 ps = 0U;
            uke_i32 chgMa = Ctx->PmicData.CurrentMa; /* >0 charging, <0 discharging */
            if (Ctx->Diag.UsbPresent != 0U) {
                ps |= UKE_BATT_POWER_ON_LINE;
                if (chgMa > 20 && Ctx->Diag.SocPercent < 100U) {
                    ps |= UKE_BATT_CHARGING;
                } else if (chgMa < -50) {
                    /* Weak USB source where system load exceeds input current: net battery discharge */
                    ps |= UKE_BATT_DISCHARGING;
                    if (Ctx->Diag.SocPercent <= 5U) {
                        ps |= UKE_BATT_CRITICAL;
                    }
                }
            } else {
                ps |= UKE_BATT_DISCHARGING;
                if (Ctx->Diag.SocPercent <= 5U) {
                    ps |= UKE_BATT_CRITICAL;
                }
            }
            Ctx->Diag.PowerState = ps;
            Ctx->Diag.RateMw = (uke_i32)(((uke_i64)chgMa * (uke_i64)Ctx->Diag.VbatMv) / 1000LL);
        }
    }

    /* Drain pending unsolicited PMIC GLINK PAN/UCSI notifications on PMIC_RTR_ADSP_APPS */
    if (Ctx->PanNotifyEnabled && Ctx->AdspDevObj != NULL) {
        UkeBattDrainPanRxLocked(Ctx, 8U, 15U, 10U);
    }
    if (Ctx->UcsiReady && Ctx->UcsiRefreshPending) {
        Ctx->UcsiRefreshPending = FALSE;
        (void)UkeBattUcsiQueryStatusLocked(Ctx);
        if (Ctx->PanNotifyEnabled && Ctx->AdspDevObj != NULL) {
            UkeBattDrainPanRxLocked(Ctx, 8U, 15U, 10U);
        }
    }
}

static VOID UkeBattSampleLocked(_Inout_ UKE_BATT_CTX *Ctx)
{
    uke_u8 vbatBuf[2] = { 0U, 0U };
    uke_u8 ibatBuf[2] = { 0U, 0U };
    ULONG readLen = (Ctx->Diag.DigMajor >= 5U) ? 2U : 1U;
    uke_u32 vbatMv = Ctx->HasValidVbat ? Ctx->Diag.VbatMv : UKE_BATT_DEFAULT_VBAT_MV;
    uke_i32 ibatMa = Ctx->HasValidSample ? Ctx->Diag.IbatMa : 0;
    NTSTATUS st;

    st = UkeBattReadRegBytes(Ctx, UKE_BCL_REG_VBAT_ADC, vbatBuf, readLen);
    if (NT_SUCCESS(st)) {
        uke_u32 rawV = (readLen == 2U) ? ((uke_u32)vbatBuf[0] | (((uke_u32)vbatBuf[1]) << 8U)) : (uke_u32)vbatBuf[0];
        uke_u32 decodedMv = 0U;
        Ctx->Diag.RawVbat = rawV;
        if (UkeBclDecodeVbatMv((uke_u8)Ctx->Diag.DigMajor, vbatBuf, &decodedMv) != 0 && decodedMv >= 2500U) {
            vbatMv = decodedMv;
            Ctx->HasValidVbat = TRUE;
        }
    } else {
        Ctx->Diag.ReadErrors++;
    }

    st = UkeBattReadRegBytes(Ctx, UKE_BCL_REG_IBAT_ADC, ibatBuf, readLen);
    if (NT_SUCCESS(st)) {
        uke_i32 rawI = (readLen == 2U)
            ? (uke_i32)(signed short)(uke_u16)(((uke_u16)ibatBuf[0]) | (((uke_u16)ibatBuf[1]) << 8U))
            : (uke_i32)(signed char)ibatBuf[0];
        uke_i32 decodedMa = 0;
        Ctx->Diag.RawIbat = rawI;
        if (UkeBclDecodeIbatMa(
                (uke_u8)Ctx->Diag.DigMajor,
                (uke_u8)Ctx->Diag.Subtype,
                UKE_BCL_DEFAULT_IBAT_SCALE_FACTOR,
                ibatBuf,
                &decodedMa) != 0) {
            ibatMa = decodedMa;
        }
    } else {
        Ctx->Diag.ReadErrors++;
    }

    {
        uke_u8 typecSnk = 0U, typecMisc = 0U, usbinRt = 0U, chgrSts1 = 0U;
        uke_u32 hwValid = 0U;
        uke_u32 hwUsbPresent = 0U;
        uke_u32 hwChgrActive = 0U;

        if (NT_SUCCESS(UkeBattReadPeriphRegBytes(Ctx, UKE_SCPQ_TYPEC_PERIPH, UKE_SCPQ_TYPEC_REG_SNK_STS, &typecSnk, 1U))) {
            hwValid = 1U;
            Ctx->Diag.TypecSnkSts = typecSnk;
            if ((typecSnk & UKE_SCPQ_TYPEC_SNK_ATTACHED_MASK) != 0U) {
                hwUsbPresent = 1U;
            }
        }
        if (NT_SUCCESS(UkeBattReadPeriphRegBytes(Ctx, UKE_SCPQ_TYPEC_PERIPH, UKE_SCPQ_TYPEC_REG_MISC_STS, &typecMisc, 1U))) {
            Ctx->Diag.TypecMiscSts = typecMisc;
        }
        if (NT_SUCCESS(UkeBattReadPeriphRegBytes(Ctx, UKE_SCPQ_USBIN_PERIPH, UKE_SCPQ_USBIN_REG_INT_RT_STS, &usbinRt, 1U))) {
            hwValid = 1U;
            Ctx->Diag.UsbinRtSts = usbinRt;
            if ((usbinRt & UKE_SCPQ_USBIN_PLUGIN_BIT) != 0U) {
                hwUsbPresent = 1U;
            }
        }
        if (NT_SUCCESS(UkeBattReadPeriphRegBytes(Ctx, UKE_SCPQ_CHGR_PERIPH, UKE_SCPQ_CHGR_REG_STS1, &chgrSts1, 1U))) {
            uke_u8 chgCode = chgrSts1 & 0x07U;
            Ctx->Diag.ChgrSts1 = chgrSts1;
            /* SCPQ CHGR_STATUS_1 [2:0]: 0=TRICKLE, 1=PRE, 2=FAST, 3=FULLON, 4=TAPER */
            if (hwUsbPresent != 0U && chgCode <= 4U) {
                hwChgrActive = 1U;
            }
        }
        Ctx->Diag.UsbPresent = hwUsbPresent;

        Ctx->Diag.VbatMv = vbatMv;
        Ctx->Diag.IbatMa = ibatMa;
        UkeBattFilterUpdate(
            &Ctx->FilterState,
            vbatMv,
            ibatMa,
            hwValid,
            hwUsbPresent,
            hwChgrActive,
            &Ctx->Diag.OcvMv,
            &Ctx->Diag.SocPercent,
            &Ctx->Diag.PowerState,
            &Ctx->Diag.CapacityMwh,
            &Ctx->Diag.RateMw
        );
    }

    /* Overlay authoritative ADSP PMIC GLINK fuel-gauge/PD telemetry when available */
    UkeBattPollPmicGlinkLocked(Ctx);
    {
        uke_u32 socCentiPct = Ctx->Diag.SocPercent * 100U;
        if (Ctx->PmicGlinkOk && (Ctx->PmicData.ValidMask & (1U << 2)) != 0U &&
            Ctx->PmicData.SocCentiPct > socCentiPct) {
            socCentiPct = Ctx->PmicData.SocCentiPct;
        }
        Ctx->Diag.CapacityMwh = UkeBattCapacityMwh(UkeBattGetEffectiveFullMwh(Ctx), socCentiPct);
    }

    Ctx->HasValidSample = TRUE;
    Ctx->LastSampleTime100ns = KeQueryInterruptTime();
    Ctx->PollCount += 1ULL;
    Ctx->Diag.PollCount = (uke_u32)Ctx->PollCount;
}

static NTSTATUS UkeBattQueryTag(_In_ PVOID Context, _Out_ PULONG BatteryTag)
{
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;
    if (ctx == NULL || BatteryTag == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    WdfWaitLockAcquire(ctx->DataLock, NULL);
    *BatteryTag = ctx->BatteryTag;
    WdfWaitLockRelease(ctx->DataLock);
    return (*BatteryTag != BATTERY_TAG_INVALID) ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static BOOLEAN UkeBattLockForTag(_Inout_ PUKE_BATT_CTX Ctx, _In_ ULONG BatteryTag)
{
    WdfWaitLockAcquire(Ctx->DataLock, NULL);
    if (BatteryTag == BATTERY_TAG_INVALID || BatteryTag != Ctx->BatteryTag) {
        WdfWaitLockRelease(Ctx->DataLock);
        return FALSE;
    }
    return TRUE;
}

static NTSTATUS UkeBattCopyWideResult(
    _In_z_ PCWSTR Str,
    _In_ ULONG ByteLenWithNull,
    _Out_writes_bytes_to_(BufferLength, *ReturnedLength) PVOID Buffer,
    _In_ ULONG BufferLength,
    _Out_ PULONG ReturnedLength
)
{
    *ReturnedLength = ByteLenWithNull;
    if (BufferLength < ByteLenWithNull) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (Buffer == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(Buffer, Str, ByteLenWithNull);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattQueryInformation(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ BATTERY_QUERY_INFORMATION_LEVEL Level,
    _In_ LONG AtRate,
    _Out_writes_bytes_to_(BufferLength, *ReturnedLength) PVOID Buffer,
    _In_ ULONG BufferLength,
    _Out_ PULONG ReturnedLength
)
{
    static const WCHAR kDeviceName[] = L"O82_8850mAh";
    static const WCHAR kMfgName[]    = L"Xiaomi";
    static const WCHAR kUniqueId[]   = L"UKE-PM7550BA-O82";
    static const WCHAR kSerial[]     = L"0001";

    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;

    if (ctx == NULL || ReturnedLength == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    *ReturnedLength = 0U;

    if (!UkeBattLockForTag(ctx, BatteryTag)) {
        return STATUS_NO_SUCH_DEVICE;
    }
    WdfWaitLockRelease(ctx->DataLock);

    switch (Level) {
    case BatteryInformation:
    {
        BATTERY_INFORMATION info;
        *ReturnedLength = (ULONG)sizeof(info);
        if (BufferLength < sizeof(info)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (Buffer == NULL) {
            return STATUS_INVALID_PARAMETER;
        }
        RtlZeroMemory(&info, sizeof(info));
        info.Capabilities = BATTERY_SYSTEM_BATTERY | BATTERY_SEALED;
        info.Technology = 1U;
        info.Chemistry[0] = 'L';
        info.Chemistry[1] = 'I';
        info.Chemistry[2] = 'P';
        info.Chemistry[3] = 0;
        if (!UkeBattLockForTag(ctx, BatteryTag)) {
            return STATUS_NO_SUCH_DEVICE;
        }
        {
            uke_u32 designMwh = UkeBattGetEffectiveDesignMwh(ctx);
            uke_u32 fullMwh   = UkeBattGetEffectiveFullMwh(ctx);
            uke_u32 cycles    = (ctx->PmicGlinkOk && (ctx->PmicData.ValidMask & (1U << 7)) != 0U)
                                ? ctx->PmicData.Cycles : UKE_BATT_CYCLE_COUNT;
            info.DesignedCapacity    = designMwh;
            info.FullChargedCapacity = fullMwh;
            info.DefaultAlert1       = (fullMwh * 5U) / 100U;
            info.DefaultAlert2       = (fullMwh * 10U) / 100U;
            info.CriticalBias        = 0U;
            info.CycleCount          = cycles;
        }
        WdfWaitLockRelease(ctx->DataLock);
        RtlCopyMemory(Buffer, &info, sizeof(info));
        status = STATUS_SUCCESS;
        break;
    }

    case BatteryGranularityInformation:
    {
        BATTERY_REPORTING_SCALE scale;
        uke_u32 fullMwh;
        *ReturnedLength = (ULONG)sizeof(scale);
        if (BufferLength < sizeof(scale)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (Buffer == NULL) {
            return STATUS_INVALID_PARAMETER;
        }
        if (!UkeBattLockForTag(ctx, BatteryTag)) {
            return STATUS_NO_SUCH_DEVICE;
        }
        fullMwh = UkeBattGetEffectiveFullMwh(ctx);
        WdfWaitLockRelease(ctx->DataLock);
        scale.Granularity = fullMwh / 1000U; /* 0.1% granularity matching OEM 0.01% fuel gauge */
        scale.Capacity = fullMwh;
        RtlCopyMemory(Buffer, &scale, sizeof(scale));
        status = STATUS_SUCCESS;
        break;
    }

    case BatteryEstimatedTime:
    {
        ULONG estSec = BATTERY_UNKNOWN_TIME;
        *ReturnedLength = (ULONG)sizeof(ULONG);
        if (BufferLength < sizeof(ULONG)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (Buffer == NULL) {
            return STATUS_INVALID_PARAMETER;
        }

        if (!UkeBattLockForTag(ctx, BatteryTag)) {
            return STATUS_NO_SUCH_DEVICE;
        }
        if ((KeQueryInterruptTime() - ctx->LastSampleTime100ns) >= UKE_BATT_STALE_100NS &&
            InterlockedCompareExchange(&ctx->PollingActive, 1L, 1L) == 1L) {
            UkeBattSampleLocked(ctx);
        }
        if (BatteryTag != ctx->BatteryTag) {
            WdfWaitLockRelease(ctx->DataLock);
            return STATUS_NO_SUCH_DEVICE;
        }
        estSec = UkeBattEstimateRuntimeSeconds(
            ctx->Diag.CapacityMwh, ctx->Diag.PowerState, ctx->Diag.RateMw,
            AtRate, ctx->PmicGlinkOk ? ctx->PmicData.TimeToEmptySec : 0);
        WdfWaitLockRelease(ctx->DataLock);

        RtlCopyMemory(Buffer, &estSec, sizeof(estSec));
        status = STATUS_SUCCESS;
        break;
    }

    case BatteryDeviceName:
        status = UkeBattCopyWideResult(kDeviceName, (ULONG)sizeof(kDeviceName), Buffer, BufferLength, ReturnedLength);
        break;

    case BatteryManufactureName:
        status = UkeBattCopyWideResult(kMfgName, (ULONG)sizeof(kMfgName), Buffer, BufferLength, ReturnedLength);
        break;

    case BatteryUniqueID:
        status = UkeBattCopyWideResult(kUniqueId, (ULONG)sizeof(kUniqueId), Buffer, BufferLength, ReturnedLength);
        break;

    case BatterySerialNumber:
        status = UkeBattCopyWideResult(kSerial, (ULONG)sizeof(kSerial), Buffer, BufferLength, ReturnedLength);
        break;

    case BatteryTemperature:
    {
        ULONG tempTenthsK = 0U;
        *ReturnedLength = (ULONG)sizeof(ULONG);
        if (BufferLength < sizeof(ULONG)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (Buffer == NULL) {
            return STATUS_INVALID_PARAMETER;
        }
        WdfWaitLockAcquire(ctx->DataLock, NULL);
        if (ctx->PmicGlinkOk && ctx->PmicData.TempValid != 0U) {
            tempTenthsK = UkePmicCentiCToTenthsKelvin(ctx->PmicData.TempCentiC);
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
        WdfWaitLockRelease(ctx->DataLock);
        if (NT_SUCCESS(status)) {
            RtlCopyMemory(Buffer, &tempTenthsK, sizeof(tempTenthsK));
        }
        break;
    }

    case BatteryManufactureDate:
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    return status;
}

static NTSTATUS UkeBattSetInformation(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ BATTERY_SET_INFORMATION_LEVEL Level,
    _In_opt_ PVOID Buffer
)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(Level);
    UNREFERENCED_PARAMETER(Buffer);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS UkeBattQueryStatus(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _Out_ PBATTERY_STATUS BatteryStatus
)
{
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;
    ULONGLONG now;

    if (ctx == NULL || BatteryStatus == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (!UkeBattLockForTag(ctx, BatteryTag)) {
        return STATUS_NO_SUCH_DEVICE;
    }

    now = KeQueryInterruptTime();
    if (!ctx->HasValidSample || (now - ctx->LastSampleTime100ns) >= UKE_BATT_STALE_100NS) {
        UkeBattSampleLocked(ctx);
    }
    if (BatteryTag != ctx->BatteryTag) {
        WdfWaitLockRelease(ctx->DataLock);
        return STATUS_NO_SUCH_DEVICE;
    }
    BatteryStatus->PowerState = ctx->Diag.PowerState;
    BatteryStatus->Capacity = ctx->Diag.CapacityMwh;
    BatteryStatus->Voltage = ctx->Diag.VbatMv;
    BatteryStatus->Rate = ctx->Diag.RateMw;
    WdfWaitLockRelease(ctx->DataLock);

    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattSetStatusNotify(
    _In_ PVOID Context,
    _In_ ULONG BatteryTag,
    _In_ PBATTERY_NOTIFY BatteryNotify
)
{
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;

    if (ctx == NULL || BatteryNotify == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (!UkeBattLockForTag(ctx, BatteryTag)) {
        return STATUS_NO_SUCH_DEVICE;
    }

    ctx->NotifyState = *BatteryNotify;
    ctx->NotifyActive = TRUE;
    WdfWaitLockRelease(ctx->DataLock);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattDisableStatusNotify(_In_ PVOID Context)
{
    PUKE_BATT_CTX ctx = (PUKE_BATT_CTX)Context;
    if (ctx == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    WdfWaitLockAcquire(ctx->DataLock, NULL);
    ctx->NotifyActive = FALSE;
    WdfWaitLockRelease(ctx->DataLock);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattQueryWmiRegInfo(
    _Inout_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PULONG RegFlags,
    _Inout_ PUNICODE_STRING InstanceName,
    _Outptr_result_maybenull_ PUNICODE_STRING *RegistryPath,
    _Inout_ PUNICODE_STRING MofResourceName,
    _Outptr_result_maybenull_ PDEVICE_OBJECT *Pdo
)
{
    WDFDEVICE wdfDev = WdfWdmDeviceGetWdfDeviceHandle(DeviceObject);
    PUKE_BATT_CTX ctx = (wdfDev != NULL) ? UkeBattGetCtx(wdfDev) : NULL;

    UNREFERENCED_PARAMETER(InstanceName);
    UNREFERENCED_PARAMETER(MofResourceName);

    if (ctx == NULL || RegFlags == NULL || RegistryPath == NULL || Pdo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    *RegFlags = WMIREG_FLAG_INSTANCE_PDO;
    *RegistryPath = &g_UkeBattSvcPath;
    *Pdo = WdfDeviceWdmGetPhysicalDevice(ctx->Device);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattQueryWmiDataBlock(
    _Inout_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp,
    _In_ ULONG GuidIndex,
    _In_ ULONG InstanceIndex,
    _In_ ULONG InstanceCount,
    _Out_writes_opt_(InstanceCount) PULONG InstanceLengthArray,
    _In_ ULONG BufferAvail,
    _Out_writes_bytes_opt_(BufferAvail) PUCHAR Buffer
)
{
    WDFDEVICE wdfDev = WdfWdmDeviceGetWdfDeviceHandle(DeviceObject);
    PUKE_BATT_CTX ctx = (wdfDev != NULL) ? UkeBattGetCtx(wdfDev) : NULL;
    NTSTATUS status = STATUS_WMI_GUID_NOT_FOUND;

    UNREFERENCED_PARAMETER(InstanceIndex);
    UNREFERENCED_PARAMETER(InstanceCount);

    if (ctx != NULL && ctx->ClassData != NULL) {
        status = BatteryClassQueryWmiDataBlock(
            ctx->ClassData,
            DeviceObject,
            Irp,
            GuidIndex,
            InstanceLengthArray,
            BufferAvail,
            Buffer
        );
    }

    if (status == STATUS_WMI_GUID_NOT_FOUND) {
        status = WmiCompleteRequest(
            DeviceObject,
            Irp,
            STATUS_WMI_GUID_NOT_FOUND,
            0U,
            IO_NO_INCREMENT
        );
    }
    return status;
}

static NTSTATUS UkeBattEvtWdmDeviceControl(_In_ WDFDEVICE Device, _Inout_ PIRP Irp)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);
    if (ctx->ClassData != NULL) {
        NTSTATUS status = BatteryClassIoctl(ctx->ClassData, Irp);
        if (status != STATUS_NOT_SUPPORTED) {
            return status;
        }
    }
    IoSkipCurrentIrpStackLocation(Irp);
    return WdfDeviceWdmDispatchPreprocessedIrp(Device, Irp);
}

static NTSTATUS UkeBattEvtWdmSystemControl(_In_ WDFDEVICE Device, _Inout_ PIRP Irp)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);
    if (ctx->ClassData != NULL && ctx->WmiRegistered) {
        SYSCTL_IRP_DISPOSITION disp = IrpForward;
        NTSTATUS status = BatteryClassSystemControl(
            ctx->ClassData,
            &ctx->WmiLibContext,
            WdfDeviceWdmGetDeviceObject(Device),
            Irp,
            &disp
        );
        if (disp == IrpProcessed) {
            return status;
        }
        if (disp == IrpNotCompleted) {
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return status;
        }
    }
    IoSkipCurrentIrpStackLocation(Irp);
    return WdfDeviceWdmDispatchPreprocessedIrp(Device, Irp);
}

static VOID UkeBattEvtIoDeviceControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode
)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(WdfIoQueueGetDevice(Queue));
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR info = 0;

    UNREFERENCED_PARAMETER(InputBufferLength);
    UNREFERENCED_PARAMETER(OutputBufferLength);

    if (IoControlCode == IOCTL_UKE_BATTERY_GET_DIAG) {
        UKE_BATTERY_DIAG *outDiag = NULL;
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(UKE_BATTERY_DIAG), (PVOID *)&outDiag, NULL);
        if (NT_SUCCESS(status)) {
            WdfWaitLockAcquire(ctx->DataLock, NULL);
            UkeBattSampleLocked(ctx);
            *outDiag = ctx->Diag;
            WdfWaitLockRelease(ctx->DataLock);
            info = sizeof(UKE_BATTERY_DIAG);
            status = STATUS_SUCCESS;
        }
    } else if (IoControlCode == IOCTL_UKE_BATTERY_SET_POLICY) {
        UKE_BATTERY_POLICY *inPol = NULL;
        status = WdfRequestRetrieveInputBuffer(Request, sizeof(UKE_BATTERY_POLICY), (PVOID *)&inPol, NULL);
        if (NT_SUCCESS(status)) {
            if (inPol->ChargeSpeedMode <= UKE_CHG_SPEED_TURBO &&
                (inPol->ChargeLimitPct == 0U || (inPol->ChargeLimitPct >= 60U && inPol->ChargeLimitPct <= 95U))) {
                WdfWaitLockAcquire(ctx->DataLock, NULL);
                ctx->ChargeSpeedMode = inPol->ChargeSpeedMode;
                ctx->ChargeLimitPct = inPol->ChargeLimitPct;
                ctx->LastAppliedThermalLevel = 0xFFFFFFFFU;
                WdfWaitLockRelease(ctx->DataLock);
                UkeBattPublishTelemetry(ctx);
                if (ctx->PollWorkItem != NULL) {
                    WdfWorkItemEnqueue(ctx->PollWorkItem);
                }
                status = STATUS_SUCCESS;
            } else {
                status = STATUS_INVALID_PARAMETER;
            }
        }
    } else if (IoControlCode == IOCTL_UKE_BATTERY_GET_POLICY) {
        UKE_BATTERY_POLICY *outPol = NULL;
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(UKE_BATTERY_POLICY), (PVOID *)&outPol, NULL);
        if (NT_SUCCESS(status)) {
            WdfWaitLockAcquire(ctx->DataLock, NULL);
            outPol->Version = 1U;
            outPol->ChargeSpeedMode = ctx->ChargeSpeedMode;
            outPol->ChargeLimitPct = ctx->ChargeLimitPct;
            outPol->LimitPaused = ctx->ChargeLimitPaused;
            WdfWaitLockRelease(ctx->DataLock);
            info = sizeof(UKE_BATTERY_POLICY);
            status = STATUS_SUCCESS;
        }
    }

    WdfRequestCompleteWithInformation(Request, status, info);
}

static NTSTATUS UkeBattEvtPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);
    BATTERY_MINIPORT_INFO_V1_1 bmi;
    PVOID classData = NULL;
    uke_u8 regByte = 0U;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    RtlZeroMemory(&ctx->Diag, sizeof(ctx->Diag));
    RtlZeroMemory(&ctx->FilterState, sizeof(ctx->FilterState));
    ctx->Diag.Version = UKE_BATTERY_DIAG_VERSION;
    ctx->Diag.BclApid = 0xFFFFFFFFU;
    ctx->Diag.BclOwner = 0xFFU;
    ctx->HasValidVbat = FALSE;
    ctx->HasValidSample = FALSE;
    ctx->BatteryTag = 1U;
    ctx->LearnedFullMwh = 0U;
    ctx->LearnedDesignMwh = 0U;
    ctx->LastNotifiedTag = BATTERY_TAG_INVALID;
    ctx->LastNotifiedPower = 0U;
    ctx->LastNotifiedCapacity = 0U;
    ctx->NotifyActive = FALSE;
    ctx->PollCount = 0ULL;

    status = WdfFdoQueryForInterface(
        Device,
        &GUID_UKE_SPMI_BUS_INTERFACE,
        (PINTERFACE)&ctx->SpmiIf,
        (USHORT)sizeof(ctx->SpmiIf),
        UKE_SPMI_BUS_INTERFACE_VERSION,
        NULL
    );
    if (!NT_SUCCESS(status)) {
        UkeBattPublishTelemetry(ctx);
        return status;
    }
    ctx->HasSpmiIf = TRUE;

    if (ctx->SpmiIf.FindApid != NULL) {
        ULONG apid = 0xFFFFFFFFU;
        UINT8 owner = 0xFFU;
        if (NT_SUCCESS(ctx->SpmiIf.FindApid(
                ctx->SpmiIf.InterfaceHeader.Context,
                UKE_BCL_SID,
                UKE_BCL_PERIPH,
                &apid,
                &owner))) {
            ctx->Diag.BclApid = apid;
            ctx->Diag.BclOwner = (uke_u32)owner;
        }
    }

    if (NT_SUCCESS(UkeBattReadRegBytes(ctx, UKE_BCL_REG_DIG_MINOR, &regByte, 1U))) {
        ctx->Diag.DigMinor = regByte;
    } else {
        ctx->Diag.ReadErrors++;
    }
    if (NT_SUCCESS(UkeBattReadRegBytes(ctx, UKE_BCL_REG_DIG_MAJOR, &regByte, 1U))) {
        ctx->Diag.DigMajor = regByte;
    } else {
        ctx->Diag.ReadErrors++;
    }
    if (NT_SUCCESS(UkeBattReadRegBytes(ctx, UKE_BCL_REG_SUBTYPE, &regByte, 1U))) {
        ctx->Diag.Subtype = regByte;
    } else {
        ctx->Diag.ReadErrors++;
    }
    if (ctx->Diag.DigMajor >= 4U) {
        if (NT_SUCCESS(UkeBattReadRegBytes(ctx, UKE_BCL_REG_PARAM_1, &regByte, 1U))) {
            ctx->Diag.Param1 = regByte;
        }
        if (NT_SUCCESS(UkeBattReadRegBytes(ctx, UKE_BCL_REG_PARAM_2, &regByte, 1U))) {
            ctx->Diag.Param2 = regByte;
        }
    }

    if (ctx->DpAltModeCbObj == NULL) {
        UNICODE_STRING cbName;
        OBJECT_ATTRIBUTES oa;
        RtlInitUnicodeString(&cbName, L"\\Callback\\WinShengDpAltMode");
        InitializeObjectAttributes(&oa, &cbName, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT, NULL, NULL);
        (void)ExCreateCallback(&ctx->DpAltModeCbObj, &oa, TRUE, TRUE);
    }
    if (ctx->DpAltModeReqCbObj == NULL) {
        UNICODE_STRING reqName;
        OBJECT_ATTRIBUTES oa;
        RtlInitUnicodeString(&reqName, L"\\Callback\\WinShengDpAltModeReq");
        InitializeObjectAttributes(&oa, &reqName, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT, NULL, NULL);
        if (NT_SUCCESS(ExCreateCallback(&ctx->DpAltModeReqCbObj, &oa, TRUE, TRUE)) &&
            ctx->DpAltModeReqCbObj != NULL) {
            ctx->DpAltModeReqReg = ExRegisterCallback(ctx->DpAltModeReqCbObj, UkeBattDpAltModeReqCb, ctx);
        }
    }

    WdfWaitLockAcquire(ctx->DataLock, NULL);
    UkeBattSampleLocked(ctx);
    ctx->DiagStep = 2U;
    WdfWaitLockRelease(ctx->DataLock);

    RtlZeroMemory(&ctx->WmiLibContext, sizeof(ctx->WmiLibContext));
    ctx->WmiLibContext.GuidCount = 0U;
    ctx->WmiLibContext.GuidList = NULL;
    ctx->WmiLibContext.QueryWmiRegInfo = UkeBattQueryWmiRegInfo;
    ctx->WmiLibContext.QueryWmiDataBlock = UkeBattQueryWmiDataBlock;

    RtlZeroMemory(&bmi, sizeof(bmi));
    bmi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
    bmi.MinorVersion = BATTERY_CLASS_MINOR_VERSION_1;
    bmi.Context = ctx;
    bmi.QueryTag = UkeBattQueryTag;
    bmi.QueryInformation = UkeBattQueryInformation;
    bmi.SetInformation = UkeBattSetInformation;
    bmi.QueryStatus = UkeBattQueryStatus;
    bmi.SetStatusNotify = UkeBattSetStatusNotify;
    bmi.DisableStatusNotify = UkeBattDisableStatusNotify;
    bmi.Pdo = WdfDeviceWdmGetPhysicalDevice(Device);
    bmi.DeviceName = NULL;
    bmi.Fdo = WdfDeviceWdmGetDeviceObject(Device);

    status = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&bmi, &classData);
    if (NT_SUCCESS(status)) {
        ctx->ClassData = classData;
        ctx->Diag.BattcReady = 1U;
        status = IoWMIRegistrationControl(WdfDeviceWdmGetDeviceObject(Device), WMIREG_ACTION_REGISTER);
        if (NT_SUCCESS(status)) {
            ctx->WmiRegistered = TRUE;
            ctx->Diag.WmiRegistered = 1U;
        }
    } else {
        UkeBattPublishTelemetry(ctx);
        if (ctx->HasSpmiIf && ctx->SpmiIf.InterfaceHeader.InterfaceDereference != NULL) {
            ctx->SpmiIf.InterfaceHeader.InterfaceDereference(ctx->SpmiIf.InterfaceHeader.Context);
        }
        ctx->HasSpmiIf = FALSE;
        return status;
    }

    ctx->DiagStep = 3U;
    UkeBattPublishTelemetry(ctx);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattEvtReleaseHardware(_In_ WDFDEVICE Device, _In_ WDFCMRESLIST ResourcesTranslated)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);
    UKE_PEN_DOCK_SNAPSHOT clearedSnap;
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    InterlockedExchange(&ctx->PollingActive, 0L);
    if (ctx->DpAltModeReqReg != NULL) {
        ExUnregisterCallback(ctx->DpAltModeReqReg);
        ctx->DpAltModeReqReg = NULL;
    }
    if (ctx->DpAltModeReqCbObj != NULL) {
        ObDereferenceObject(ctx->DpAltModeReqCbObj);
        ctx->DpAltModeReqCbObj = NULL;
    }
    if (ctx->DpAltModeCbObj != NULL) {
        ObDereferenceObject(ctx->DpAltModeCbObj);
        ctx->DpAltModeCbObj = NULL;
    }
    if (ctx->PollTimer != NULL) {
        (VOID)WdfTimerStop(ctx->PollTimer, TRUE);
    }
    if (ctx->PollWorkItem != NULL) {
        WdfWorkItemFlush(ctx->PollWorkItem);
    }

    if (ctx->WmiRegistered) {
        (VOID)IoWMIRegistrationControl(WdfDeviceWdmGetDeviceObject(Device), WMIREG_ACTION_DEREGISTER);
        ctx->WmiRegistered = FALSE;
        ctx->Diag.WmiRegistered = 0U;
    }
    if (ctx->ClassData != NULL) {
        (VOID)BatteryClassUnload(ctx->ClassData);
        ctx->ClassData = NULL;
        ctx->Diag.BattcReady = 0U;
    }
    if (ctx->HasSpmiIf) {
        if (ctx->SpmiIf.InterfaceHeader.InterfaceDereference != NULL) {
            ctx->SpmiIf.InterfaceHeader.InterfaceDereference(ctx->SpmiIf.InterfaceHeader.Context);
        }
        RtlZeroMemory(&ctx->SpmiIf, sizeof(ctx->SpmiIf));
        ctx->HasSpmiIf = FALSE;
    }
    UkeBattCloseAdspTarget(ctx);

    UkePmicClearPenDockSnapshot(&clearedSnap);
    UkeBattPublishPenDockSnapshot(&clearedSnap, NULL);
    UkeBattPublishTelemetry(ctx);
    UKE_TRACE_LIFECYCLE(g_UkeBattTrace, "ReleaseHardware", STATUS_SUCCESS, 0U);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattEvtD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);

    /* S9: Keep D0Entry non-blocking; trigger initial SPMI/ADSP sample asynchronously on PollWorkItem. */
    ctx->DiagStep = 4U;
    InterlockedExchange(&ctx->PollingActive, 1L);
    if (ctx->PollWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->PollWorkItem);
    }
    (VOID)WdfTimerStart(ctx->PollTimer, WDF_REL_TIMEOUT_IN_MS(UKE_BATT_POLL_INTERVAL_MS));
    UKE_TRACE_POWER(g_UkeBattTrace, "D0Entry", (ULONG)PreviousState, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}

static NTSTATUS UkeBattEvtD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(Device);
    UKE_PEN_DOCK_SNAPSHOT clearedSnap;

    InterlockedExchange(&ctx->PollingActive, 0L);
    if (ctx->PollTimer != NULL) {
        (VOID)WdfTimerStop(ctx->PollTimer, TRUE);
    }
    if (ctx->PollWorkItem != NULL) {
        WdfWorkItemFlush(ctx->PollWorkItem);
    }
    UkeBattCloseAdspTarget(ctx);
    UkePmicClearPenDockSnapshot(&clearedSnap);
    UkeBattPublishPenDockSnapshot(&clearedSnap, NULL);
    UkeBattPublishTelemetry(ctx);
    UKE_TRACE_POWER(g_UkeBattTrace, "D0Exit", (ULONG)TargetState, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}

static VOID UkeBattEvtPollTimer(_In_ WDFTIMER Timer)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(WdfTimerGetParentObject(Timer));
    if (InterlockedCompareExchange(&ctx->PollingActive, 1L, 1L) != 1L) {
        return;
    }
    if (ctx->PollWorkItem != NULL) {
        WdfWorkItemEnqueue(ctx->PollWorkItem);
    }
}

static VOID UkeBattEvtPollWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PUKE_BATT_CTX ctx = UkeBattGetCtx(WdfWorkItemGetParentObject(WorkItem));
    UKE_PEN_DOCK_SNAPSHOT dockSnap;
    uke_u32 newPower;
    uke_u32 newCap;
    BOOLEAN shouldNotify = FALSE;
    BOOLEAN stateChanged;
    BOOLEAN fastchgChanged;
    BOOLEAN penChanged;
    BOOLEAN panEventRx;
    ULONG prevPanAny;
    ULONG prevPanRx;
    ULONGLONG pc;

    if (InterlockedCompareExchange(&ctx->PollingActive, 1L, 1L) != 1L) {
        return;
    }

    WdfWaitLockAcquire(ctx->DataLock, NULL);
    if (InterlockedCompareExchange(&ctx->PollingActive, 1L, 1L) != 1L) {
        WdfWaitLockRelease(ctx->DataLock);
        return;
    }
    prevPanAny = ctx->PanAnyRxCount;
    prevPanRx = ctx->PanRxCount;
    UkeBattSampleLocked(ctx);
    panEventRx = (ctx->PanAnyRxCount != prevPanAny) || (ctx->PanRxCount != prevPanRx);
    newPower = ctx->Diag.PowerState;
    newCap = ctx->Diag.CapacityMwh;
    pc = ctx->PollCount;

    if (ctx->PmicGlinkOk) {
        UkePmicBuildPenDockSnapshot(&ctx->PmicData, &ctx->PenDockSequence, KeQueryInterruptTime(), &dockSnap);
    } else {
        UkePmicClearPenDockSnapshot(&dockSnap);
    }
    penChanged =
        ctx->PmicData.PenValidMask != ctx->LastPenValidMask ||
        ctx->PmicData.PenMacLo != ctx->LastPenMacLo ||
        ctx->PmicData.PenMacHi != ctx->LastPenMacHi ||
        ctx->PmicData.PenSoc != ctx->LastPenSoc ||
        ctx->PmicData.PenHall3 != ctx->LastPenHall3 ||
        ctx->PmicData.PenHall4 != ctx->LastPenHall4 ||
        ctx->PmicData.PenTxValidMask != ctx->LastPenTxValidMask ||
        ctx->PmicData.PenTxState != ctx->LastPenTxState ||
        ctx->PmicData.PenCharging != ctx->LastPenCharging;
    ctx->LastPenValidMask = ctx->PmicData.PenValidMask;
    ctx->LastPenMacLo = ctx->PmicData.PenMacLo;
    ctx->LastPenMacHi = ctx->PmicData.PenMacHi;
    ctx->LastPenSoc = ctx->PmicData.PenSoc;
    ctx->LastPenHall3 = ctx->PmicData.PenHall3;
    ctx->LastPenHall4 = ctx->PmicData.PenHall4;
    ctx->LastPenTxValidMask = ctx->PmicData.PenTxValidMask;
    ctx->LastPenTxState = ctx->PmicData.PenTxState;
    ctx->LastPenCharging = ctx->PmicData.PenCharging;

    fastchgChanged =
        ctx->PmicData.UsbRealType != ctx->LastPubUsbRealType ||
        ctx->PmicData.ApdoMaxWatts != ctx->LastPubApdoMaxWatts ||
        ctx->PmicData.FastchgMode != ctx->LastPubFastchgMode ||
        ctx->PmicData.PdVerified != ctx->LastPubPdVerified ||
        ctx->PmicData.SocPercent != ctx->LastPubSocPct ||
        ctx->PmicData.SocDecimal != ctx->LastPubSocDecimal ||
        ctx->ChargeLimitPaused != ctx->LastPubLimitPaused ||
        (ctx->PmicData.UsbOnline != 0U &&
         (ctx->PmicData.AdapterWatts > ctx->LastPubAdapterWatts + 1U ||
          ctx->LastPubAdapterWatts > ctx->PmicData.AdapterWatts + 1U));
    if (fastchgChanged || (ctx->PmicData.UsbOnline != 0U && (pc % 2ULL) == 0ULL)) {
        ctx->LastPubUsbRealType = ctx->PmicData.UsbRealType;
        ctx->LastPubApdoMaxWatts = ctx->PmicData.ApdoMaxWatts;
        ctx->LastPubFastchgMode = ctx->PmicData.FastchgMode;
        ctx->LastPubPdVerified = ctx->PmicData.PdVerified;
        ctx->LastPubSocPct = ctx->PmicData.SocPercent;
        ctx->LastPubSocDecimal = ctx->PmicData.SocDecimal;
        ctx->LastPubAdapterWatts = ctx->PmicData.AdapterWatts;
        ctx->LastPubLimitPaused = ctx->ChargeLimitPaused;
        fastchgChanged = TRUE;
    }

    stateChanged = newPower != ctx->LastNotifiedPower || ctx->BatteryTag != ctx->LastNotifiedTag;
    shouldNotify = stateChanged ||
        (ctx->NotifyActive &&
         (newPower != ctx->NotifyState.PowerState ||
          (newCap != ctx->LastNotifiedCapacity &&
           (newCap <= ctx->NotifyState.LowCapacity || newCap >= ctx->NotifyState.HighCapacity))));
    ctx->LastNotifiedTag = ctx->BatteryTag;
    ctx->LastNotifiedPower = newPower;
    ctx->LastNotifiedCapacity = newCap;
    WdfWaitLockRelease(ctx->DataLock);

    if (shouldNotify && ctx->ClassData != NULL) {
        (VOID)BatteryClassStatusNotify(ctx->ClassData);
    }

    /* Refresh volatile 48B dock snapshot every 3s poll so it never hits the 10s expiry. */
    {
        UKE_PMIC_BATT_DATA penCopy;
        WdfWaitLockAcquire(ctx->DataLock, NULL);
        penCopy = ctx->PmicData;
        WdfWaitLockRelease(ctx->DataLock);
        UkeBattPublishPenDockSnapshot(&dockSnap, ctx->PmicGlinkOk ? &penCopy : NULL);
    }

    if (pc <= 2ULL || (pc % 15ULL) == 0ULL || stateChanged || fastchgChanged || penChanged || panEventRx) {
        UkeBattPublishTelemetry(ctx);
    }
}

static NTSTATUS UkeBattEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnpCfg;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_TIMER_CONFIG timerCfg;
    WDF_WORKITEM_CONFIG wiCfg;
    WDF_IO_QUEUE_CONFIG qCfg;
    WDFDEVICE device;
    PUKE_BATT_CTX ctx;
    UNICODE_STRING symLink;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    status = WdfDeviceInitAssignWdmIrpPreprocessCallback(
        DeviceInit,
        UkeBattEvtWdmDeviceControl,
        IRP_MJ_DEVICE_CONTROL,
        NULL,
        0U
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = WdfDeviceInitAssignWdmIrpPreprocessCallback(
        DeviceInit,
        UkeBattEvtWdmSystemControl,
        IRP_MJ_SYSTEM_CONTROL,
        NULL,
        0U
    );
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpCfg);
    pnpCfg.EvtDevicePrepareHardware = UkeBattEvtPrepareHardware;
    pnpCfg.EvtDeviceReleaseHardware = UkeBattEvtReleaseHardware;
    pnpCfg.EvtDeviceD0Entry = UkeBattEvtD0Entry;
    pnpCfg.EvtDeviceD0Exit = UkeBattEvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpCfg);

    {
        UNICODE_STRING devName;
        RtlInitUnicodeString(&devName, L"\\Device\\UkeBattery");
        status = WdfDeviceInitAssignName(DeviceInit, &devName);
        if (!NT_SUCCESS(status)) {
            return status;
        }
        status = WdfDeviceInitAssignSDDLString(DeviceInit, &SDDL_DEVOBJ_SYS_ALL_ADM_RWX_WORLD_RW_RES_R);
        if (!NT_SUCCESS(status)) {
            return status;
        }
    }

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, UKE_BATT_CTX);
    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = UkeBattGetCtx(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->Device = device;
    ctx->DiagStep = 1U;
    ctx->BatteryTag = 1U;
    ctx->LastAppliedThermalLevel = 0xFFFFFFFFU;
    ctx->LastAppliedNightChg = 0U;
    ctx->LastAppliedChgCtrlEn = 1U;
    UkeBattLoadPolicy(ctx);

    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    status = WdfWaitLockCreate(&attrs, &ctx->DataLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_TIMER_CONFIG_INIT_PERIODIC(&timerCfg, UkeBattEvtPollTimer, UKE_BATT_POLL_INTERVAL_MS);
    timerCfg.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    attrs.ExecutionLevel = WdfExecutionLevelDispatch;
    status = WdfTimerCreate(&timerCfg, &attrs, &ctx->PollTimer);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_WORKITEM_CONFIG_INIT(&wiCfg, UkeBattEvtPollWorkItem);
    wiCfg.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = device;
    status = WdfWorkItemCreate(&wiCfg, &attrs, &ctx->PollWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qCfg, WdfIoQueueDispatchSequential);
    qCfg.EvtIoDeviceControl = UkeBattEvtIoDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfIoQueueCreate(device, &qCfg, &attrs, NULL);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    RtlInitUnicodeString(&symLink, L"\\DosDevices\\UkeBattery");
    (VOID)WdfDeviceCreateSymbolicLink(device, &symLink);

    UkeBattPublishTelemetry(ctx);
    return STATUS_SUCCESS;
}

static VOID UkeBattEvtDriverUnload(_In_ WDFDRIVER Driver)
{
    UNREFERENCED_PARAMETER(Driver);
    UKE_TRACE_UNREGISTER(g_UkeBattTrace);
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    NTSTATUS status;

    UKE_TRACE_REGISTER(g_UkeBattTrace);
    UkeBattInitSvcPath(RegistryPath);
    WDF_DRIVER_CONFIG_INIT(&config, UkeBattEvtDeviceAdd);
    config.EvtDriverUnload = UkeBattEvtDriverUnload;
    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        UKE_TRACE_UNREGISTER(g_UkeBattTrace);
    }
    return status;
}
