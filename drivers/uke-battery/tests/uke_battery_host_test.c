/* SPDX-License-Identifier: MIT */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "uke_battery_hw.h"
#include "uke_batt_glink.h"

static int g_AssertCount = 0;

#define CHECK(cond, msg) do { \
    g_AssertCount++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL (%d): %s\n", __LINE__, (msg)); \
        exit(1); \
    } \
} while (0)

int main(void)
{
    uke_u8 raw2[2] = { 0, 0 };
    uke_u32 mv = 0;
    uke_i32 ma = 0;
    uke_u32 ocv = 0;
    uke_u32 soc = 0;
    uke_u32 st = 0;
    uke_u32 cap = 0;
    uke_i32 rate = 0;

    /* 1. VBAT v4 (live match: raw 78 -> 3886 mV, 0x7F -> invalid) */
    raw2[0] = 78U; raw2[1] = 0U;
    CHECK(UkeBclDecodeVbatMv(4U, raw2, &mv) == 1, "v4 vbat decode");
    CHECK(mv == 3886U, "v4 vbat 78 == 3886 mV");
    raw2[0] = 0x7FU;
    CHECK(UkeBclDecodeVbatMv(4U, raw2, &mv) == 0, "v4 vbat 0x7F invalid");

    /* 2. VBAT v5 (20000 -> 3892 mV, 0x7FFF -> invalid) */
    raw2[0] = (uke_u8)(20000U & 0xFFU);
    raw2[1] = (uke_u8)(20000U >> 8U);
    CHECK(UkeBclDecodeVbatMv(5U, raw2, &mv) == 1, "v5 vbat decode");
    CHECK(mv == 3892U, "v5 vbat 20000 == 3892 mV");
    raw2[0] = 0xFFU; raw2[1] = 0x7FU;
    CHECK(UkeBclDecodeVbatMv(5U, raw2, &mv) == 0, "v5 vbat 0x7FFF invalid");

    /* 3. IBAT v4 (live matches: -5 -> -468 mA, -10 -> -937 mA, +10 -> +937 mA) */
    raw2[0] = (uke_u8)(signed char)(-5); raw2[1] = 0U;
    CHECK(UkeBclDecodeIbatMa(4U, 0U, 10U, raw2, &ma) == 1, "v4 ibat -5");
    CHECK(ma == -468, "v4 ibat -5 == -468 mA");
    raw2[0] = (uke_u8)(signed char)(-10);
    CHECK(UkeBclDecodeIbatMa(4U, 0U, 10U, raw2, &ma) == 1, "v4 ibat -10");
    CHECK(ma == -937, "v4 ibat -10 == -937 mA");
    raw2[0] = 10U;
    CHECK(UkeBclDecodeIbatMa(4U, 0U, 10U, raw2, &ma) == 1, "v4 ibat +10");
    CHECK(ma == 937, "v4 ibat +10 == +937 mA");

    /* 4. IBAT v3 & v5 (subtype < 3 vs >= 3) */
    raw2[0] = 10U;
    CHECK(UkeBclDecodeIbatMa(3U, 0U, 10U, raw2, &ma) == 1, "v3 ibat +10");
    CHECK(ma == 781, "v3 ibat +10 == 781 mA");
    raw2[0] = (uke_u8)(10000U & 0xFFU);
    raw2[1] = (uke_u8)(10000U >> 8U);
    CHECK(UkeBclDecodeIbatMa(5U, 2U, 10U, raw2, &ma) == 1, "v5 sub2");
    CHECK(ma == 3662, "v5 sub<3 scaling 366220");
    CHECK(UkeBclDecodeIbatMa(5U, 3U, 10U, raw2, &ma) == 1, "v5 sub3");
    CHECK(ma == 610, "v5 sub>=3 scaling 61037");

    /* 5. OCV IR compensation (live match: 3927 mV / -929 mA charging -> 3862 mV) */
    ocv = UkeBattEstimateOcvMv(3927U, -929);
    CHECK(ocv == 3862U, "charging OCV IR compensation == 3862 mV");
    ocv = UkeBattEstimateOcvMv(3750U, 1000);
    CHECK(ocv == 3820U, "discharging OCV IR compensation == 3820 mV");

    /* 6. OCV->SOC monotonicity and anchor points */
    CHECK(UkeBattOcvToSocPercent(3300U) == 0U, "low clamp 0%");
    CHECK(UkeBattOcvToSocPercent(3400U) == 0U, "3400 mV == 0%");
    CHECK(UkeBattOcvToSocPercent(3863U) == 41U, "3863 mV == 41%");
    CHECK(UkeBattOcvToSocPercent(3882U) == 49U, "3882 mV == 49%");
    CHECK(UkeBattOcvToSocPercent(4430U) == 100U, "4430 mV == 100%");
    CHECK(UkeBattOcvToSocPercent(4500U) == 100U, "high clamp 100%");
    {
        uke_u32 prev = 0U;
        uke_u32 v;
        for (v = 3400U; v <= 4450U; v += 5U) {
            soc = UkeBattOcvToSocPercent(v);
            CHECK(soc >= prev && soc <= 100U, "OCV->SOC monotonic");
            prev = soc;
        }
    }

    /* 7. Windows BATTERY_STATUS sign inversion and mutually exclusive flags */
    UkeBattComputeWinStatus(3916U, -468, 49U, &st, &cap, &rate);
    CHECK((st & UKE_BATT_POWER_ON_LINE) != 0U && (st & UKE_BATT_CHARGING) != 0U, "charging flags");
    CHECK((st & UKE_BATT_DISCHARGING) == 0U, "not discharging while charging");
    CHECK(rate > 0, "positive Rate when charging");
    CHECK(cap == (49U * UKE_BATT_FULL_CAP_MWH + 99U) / 100U, "capacity mWh match");
    CHECK(UkeBattCapacityMwh(33590U, 8400U) * 100U / 33590U == 84U,
          "Windows truncation preserves the gauge's whole-percent capacity");
    CHECK(UkeBattCapacityMwh(33000U, 8925U) == 29453U, "capacity includes fuel gauge sub-percent changes");
    CHECK(UkeBattCapacityMwh(33000U, 10001U) == 33000U, "capacity cannot exceed the learned full charge");
    CHECK(UkeBattEstimateRuntimeSeconds(28000U, UKE_BATT_DISCHARGING, -4000, 0, 36000) == 25200U,
          "runtime uses current capacity and net discharge rate");
    CHECK(UkeBattEstimateRuntimeSeconds(27000U, UKE_BATT_POWER_ON_LINE | UKE_BATT_DISCHARGING, -3000, 0, 36000) == 32400U,
          "runtime follows the net battery draw after connecting weak USB");
    CHECK(UkeBattEstimateRuntimeSeconds(27000U, UKE_BATT_POWER_ON_LINE | UKE_BATT_CHARGING, 8000, 0, 36000) == 0xFFFFFFFFU,
          "positive charging has no default time-to-empty estimate");
    CHECK(UkeBattEstimateRuntimeSeconds(27000U, UKE_BATT_POWER_ON_LINE | UKE_BATT_CHARGING, 8000, -6000, 36000) == 16200U,
          "a caller may query a hypothetical discharge rate while charging");

    UkeBattComputeWinStatus(3780U, 800, 35U, &st, &cap, &rate);
    CHECK((st & UKE_BATT_DISCHARGING) != 0U && (st & UKE_BATT_CHARGING) == 0U, "discharging flags");
    CHECK((st & UKE_BATT_POWER_ON_LINE) == 0U && rate < 0, "negative Rate when discharging");

    UkeBattComputeWinStatus(3420U, 300, 3U, &st, &cap, &rate);
    CHECK((st & UKE_BATT_CRITICAL) != 0U, "critical flag <= 5%");

    /* 8. EMA filter + PowerState hysteresis + SOC deadband */
    {
        UKE_BATT_FILTER_STATE fs;
        uke_u32 fOcv = 0, fSoc = 0, fSt = 0, fCap = 0;
        uke_i32 fRate = 0;
        int k;
        for (k = 0; k < (int)sizeof(fs); ++k) ((unsigned char *)&fs)[k] = 0;

        /* Initial discharging sample: 4285 mV, +468 mA -> OCV 4317 mV -> 95% on calibrated 4.41V HV curve */
        UkeBattFilterUpdate(&fs, 4285U, 468, 0U, 0U, 0U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK(fSoc == 95U, "initial filter SOC == 95%");
        CHECK((fSt & UKE_BATT_DISCHARGING) != 0U, "initial discharging");

        /* Transient 1-sample current dip to -20 mA at 4360 mV must NOT flip to POWER_ON_LINE or jump SOC */
        UkeBattFilterUpdate(&fs, 4360U, -20, 0U, 0U, 0U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK((fSt & UKE_BATT_DISCHARGING) != 0U, "deadband preserves discharging");
        CHECK(fSoc == 95U, "1-sample spike does not bounce SOC");

        /* Sustained charging (-900 mA for 2 samples) flips cleanly to CHARGING */
        UkeBattFilterUpdate(&fs, 4360U, -900, 0U, 0U, 0U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        UkeBattFilterUpdate(&fs, 4360U, -900, 0U, 0U, 0U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK((fSt & UKE_BATT_POWER_ON_LINE) != 0U && (fSt & UKE_BATT_CHARGING) != 0U, "sustained charge flips state");

        /* Authoritative PM7550BA USB-C charger present + active overrides noisy BCL IBAT */
        UkeBattFilterUpdate(&fs, 4235U, 1200, 1U, 1U, 1U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK((fSt & UKE_BATT_POWER_ON_LINE) != 0U && (fSt & UKE_BATT_CHARGING) != 0U, "hw charger online+charging");
        CHECK(fRate >= 0, "charging rate non-negative");

        /* A weak source can leave the charger online while the pack supplies the deficit. */
        UkeBattFilterUpdate(&fs, 4235U, 1200, 1U, 1U, 1U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK((fSt & UKE_BATT_POWER_ON_LINE) != 0U && (fSt & UKE_BATT_DISCHARGING) != 0U &&
              (fSt & UKE_BATT_CHARGING) == 0U && fRate < 0, "weak USB reports net battery discharge");

        /* Hardware unplug immediately returns to discharging */
        UkeBattFilterUpdate(&fs, 4235U, 500, 1U, 0U, 0U, &fOcv, &fSoc, &fSt, &fCap, &fRate);
        CHECK((fSt & UKE_BATT_DISCHARGING) != 0U && (fSt & UKE_BATT_POWER_ON_LINE) == 0U, "hw unplug discharging");
    }

    /* 9. PMIC GLINK PMIC_RTR_ADSP_APPS battery & USB PD codec */
    {
        uke_u8 req[UKE_PMIC_REQ_BYTES];
        uke_u8 enReq[UKE_PMIC_NOTIFY_REQ_BYTES];
        uke_u8 rsp[24];
        uke_i32 val = 0;
        UKE_PMIC_BATT_DATA pd;

        memset(&pd, 0, sizeof(pd));
        CHECK(UkePmicBuildGetPropReq(UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CAPACITY, req) == 24U, "pmic req len");
        CHECK(UkePmicBuildEnableNotifyReq(enReq) == 28U, "pmic enable notify len");

        /* Mock response: owner=32778, type=1, op=0x30, prop=4 (capacity), val=8350 (83.50% -> OEM truncated 83%), rc=0 */
        memset(rsp, 0, sizeof(rsp));
        rsp[0] = (uke_u8)(UKE_PMIC_GLINK_OWNER_BATTMGR & 0xFFU);
        rsp[1] = (uke_u8)((UKE_PMIC_GLINK_OWNER_BATTMGR >> 8U) & 0xFFU);
        rsp[4] = 1U;
        rsp[8] = UKE_PMIC_OP_BATTERY_GET;
        rsp[12] = UKE_PMIC_BATT_PROP_CAPACITY;
        rsp[16] = (uke_u8)(8350U & 0xFFU);
        rsp[17] = (uke_u8)((8350U >> 8U) & 0xFFU);
        CHECK(UkePmicParsePropRsp(rsp, sizeof(rsp), UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CAPACITY, &val) == 1, "parse pmic cap rsp");
        CHECK(val == 8350, "pmic cap raw 8350");

        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_VOLTAGE_NOW, 4125000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CAPACITY, val);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CURRENT_NOW, -2500000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_TEMP, 3126);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_CHARGE_COUNTER, 6911);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_FULL_DESIGN, 8850000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_BATTERY_GET, UKE_PMIC_BATT_PROP_FULL_CHARGE, 8635000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_ONLINE, 1);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_VOLTAGE_NOW, 9000000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_CURRENT_NOW, 3000000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_REAL_TYPE, UKE_USB_REAL_TYPE_PD_PPS);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_FASTCHG_MODE, 2);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_APDO_MAX, 45);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_FG1_RSOC, 7905);
        CHECK(pd.SocPercent == 83U && pd.SocCentiPct == 8350U, "OEM truncated UI SoC == 83%");
        CHECK(pd.VoltageMv == 4125U && pd.CurrentMa == 2500, "pmic volt/curr");
        CHECK(pd.ChargeMah == 6911U && pd.DesignMah == 8850U && pd.FullMah == 8635U, "pmic mAh fields");
        CHECK(pd.TempValid == 1U && UkePmicCentiCToTenthsKelvin(pd.TempCentiC) == 3045U, "OEM rounded temp K/10");
        CHECK(pd.AdapterMv == 9000U && pd.AdapterMa == 3000U && pd.AdapterWatts == 27U, "pmic PD 27W");
        CHECK(UkePmicIsFastChargeActive(&pd) == 1U && pd.ApdoMaxWatts == 45U && pd.Fg1RsocCentiPct == 7905U, "fastchg PPS 45W");
        CHECK(pd.ChargePumpValidMask == 0U, "missing charge-pump replies are distinguishable from zero values");
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CP_MODE, 1);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CP_BUS_CURRENT, 1234);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CP_SLAVE_CURRENT, 0);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CP_BUS_VOLTAGE, 8900);
        CHECK(pd.ChargePumpValidMask == 15U && pd.ChargePumpMode == 1U &&
              pd.ChargePumpMainCurrentRaw == 1234U && pd.ChargePumpSlaveCurrentRaw == 0U &&
              pd.ChargePumpBusVoltageRaw == 8900U, "raw charge-pump telemetry and validity");

        memset(&pd, 0, sizeof(pd));
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_ONLINE, 1);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_VOLTAGE_NOW, 5035000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_CURRENT_NOW, (-2147483647 - 1));
        CHECK(pd.AdapterMa == 0U && (pd.ValidMask & (1U << 14)) == 0U, "reject invalid USB current sample");
        CHECK(UkePmicGetAdapterInputMw(&pd) == 0U, "input power requires a valid current sample");
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_CURRENT_NOW, 356000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_INPUT_CURR_LIMIT, 500000);
        CHECK(UkePmicGetAdapterInputMw(&pd) == 1792U, "report 5.035 V x 356 mA precisely");
        CHECK(pd.InputLimitMa == 500U && (pd.ValidMask & (1U << 31)) != 0U, "USB input limit is separate from measured current");
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_USB_GET, UKE_PMIC_USB_PROP_ONLINE, 0);
        CHECK(UkePmicGetAdapterInputMw(&pd) == 0U, "disconnected input power is zero");

        /* OEM 3200 mV shutdown-voltage guard (exact ARM64 battery_psy_get_prop semantics):
         * fresh raw < 100 reports 0%; timed-out raw < 100 holds last SOC iff Vbat > 3200 mV (fallback 3700 mV). */
        CHECK(UkePmicComputeOemSocPercent(50U, 3450U, 2U) == 2U, "shutdown guard holds last SOC above 3200 mV");
        CHECK(UkePmicComputeOemSocPercent(50U, 3120U, 2U) == 0U, "allows 0% below 3200 mV");
        CHECK(UkePmicComputeOemSocPercentEx(50U, 3450U, 2U, 0U) == 0U, "fresh raw < 100 reports 0% directly");
        CHECK(UkePmicComputeOemSocPercentEx(50U, 3200U, 2U, 1U) == 0U, "strictly > 3200 mV required (3200 -> 0%)");
        CHECK(UkePmicComputeOemSocPercentEx(50U, 3201U, 2U, 1U) == 2U, "3201 mV holds last SOC on timeout");
        CHECK(UkePmicComputeOemSocPercentEx(50U, 0U, 3U, 1U) == 3U, "voltage read fallback 3700 mV holds last SOC");

        /* OEM mi,thermal fast-charge current tier selection across all 3 speed modes */
        CHECK(UkePmicSelectThermalLevel(3400, 1U) == 0U, "cool -> level 0 (8200 mA)");
        CHECK(UkePmicSelectThermalLevel(4100, 1U) == 2U, "warm -> level 2 (6800 mA)");
        CHECK(UkePmicSelectThermalLevel(4300, 1U) == 6U, "hot -> level 6 (5200 mA)");
        CHECK(UkePmicSelectThermalLevel(4550, 1U) == 10U, "very hot -> level 10 (2600 mA)");
        CHECK(UkePmicSelectThermalLevelEx(3400, 1U, UKE_CHG_SPEED_COOL) == 8U, "cool mode caps at level 8");
        CHECK(UkePmicSelectThermalLevelEx(3900, 1U, UKE_CHG_SPEED_COOL) == 10U, "cool mode warm -> level 10");
        CHECK(UkePmicSelectThermalLevelEx(4100, 1U, UKE_CHG_SPEED_TURBO) == 0U, "turbo mode keeps level 0 at 41C");
        CHECK(UkePmicSelectThermalLevelEx(4560, 1U, UKE_CHG_SPEED_TURBO) == 10U, "turbo mode hard ceiling >=45.5C");

        /* Charge limit hysteresis & unplug safety */
        {
            uke_u32 pause = 9U, night = 9U;
            UkePmicComputeChargeLimitAction(1U, 79U, 80U, 0U, &pause, &night);
            CHECK(pause == 0U && night == 1U, "79% < 80% keeps charging with OEM night_charging");
            UkePmicComputeChargeLimitAction(1U, 80U, 80U, 0U, &pause, &night);
            CHECK(pause == 1U && night == 1U, "80% hits limit and pauses charging");
            UkePmicComputeChargeLimitAction(1U, 78U, 80U, 1U, &pause, &night);
            CHECK(pause == 1U && night == 1U, "78% stays paused within 3% hysteresis");
            UkePmicComputeChargeLimitAction(1U, 77U, 80U, 1U, &pause, &night);
            CHECK(pause == 0U && night == 1U, "77% resumes charging cleanly");
            UkePmicComputeChargeLimitAction(0U, 85U, 80U, 1U, &pause, &night);
            CHECK(pause == 0U && night == 0U, "unplugging clears pause and night_charging");
            UkePmicComputeChargeLimitAction(1U, 95U, 0U, 1U, &pause, &night);
            CHECK(pause == 0U && night == 0U, "limit off clears pause and night_charging");
        }

        /* Extended OEM fast-charge & handshake properties */
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_SOC_DECIMAL_RATE, 33);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CC_ORIENTATION, 2);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_ADAPTER_SVID, 0x2717);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_NIGHT_CHARGING, 1);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_CHARGE_CONTROL_EN, 1);
        CHECK(pd.SocDecimalRate == 33U && pd.CcOrientation == 2U && pd.AdapterSvid == 0x2717U &&
              pd.NightCharging == 1U && pd.ChargeControlEn == 1U, "extended XM_GET props");

        /* SET_PROPERTY builder & parser */
        CHECK(UkePmicBuildSetPropReq(UKE_PMIC_OP_BATTERY_SET, UKE_PMIC_BATT_PROP_THERMAL_LEVEL, 0U, req) == 24U, "set req len");
        memset(rsp, 0, sizeof(rsp));
        rsp[0] = (uke_u8)(UKE_PMIC_GLINK_OWNER_BATTMGR & 0xFFU);
        rsp[1] = (uke_u8)((UKE_PMIC_GLINK_OWNER_BATTMGR >> 8U) & 0xFFU);
        rsp[4] = 1U;
        rsp[8] = UKE_PMIC_OP_BATTERY_SET;
        rsp[12] = UKE_PMIC_BATT_PROP_THERMAL_LEVEL;
        CHECK(UkePmicParseSetRsp(rsp, sizeof(rsp), UKE_PMIC_OP_BATTERY_SET, UKE_PMIC_BATT_PROP_THERMAL_LEVEL) == 1, "parse set rsp");
    }

    /* 10. Pen dock XM_GET (0x50) properties & atomic 48B v1 volatile dock snapshot */
    {
        UKE_PMIC_BATT_DATA pd;
        UKE_PEN_DOCK_SNAPSHOT snap;
        uke_u64 seq = 0ULL;
        uke_u64 mac = 0ULL;
        uke_wchar macText[18];
        /* Exact 16-byte stray notification captured in pen-pmic-attached.json */
        const uke_u8 stray16[16] = {
            0x0AU, 0x80U, 0x00U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U,
            0x07U, 0x00U, 0x00U, 0x00U, 0x50U, 0x00U, 0x00U, 0x00U
        };
        /* Exact 24-byte PEN_MAC_LO response captured in pen-pmic-attached.json */
        const uke_u8 macLoRsp[24] = {
            0x0AU, 0x80U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U,
            0x50U, 0x00U, 0x00U, 0x00U, 0x5FU, 0x00U, 0x00U, 0x00U,
            0x32U, 0x50U, 0xDDU, 0xEEU, 0x00U, 0x00U, 0x00U, 0x00U
        };
        uke_i32 val = 0;

        CHECK(sizeof(UKE_PEN_DOCK_SNAPSHOT) == UKE_PEN_DOCK_SNAPSHOT_BYTES, "dock snapshot is exactly 48 bytes");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Version) == 0U, "snap Version @ 0");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Size) == 4U, "snap Size @ 4");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, ValidMask) == 8U, "snap ValidMask @ 8");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, MacLo) == 12U, "snap MacLo @ 12");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, MacHi) == 16U, "snap MacHi @ 16");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Soc) == 20U, "snap Soc @ 20");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Hall3) == 24U, "snap Hall3 @ 24");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Hall4) == 28U, "snap Hall4 @ 28");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, Sequence) == 32U, "snap Sequence @ 32");
        CHECK(offsetof(UKE_PEN_DOCK_SNAPSHOT, InterruptTime100ns) == 40U, "snap InterruptTime100ns @ 40");

        /* Stray 16B notification rejected; real 24B PEN_MAC_LO response accepted */
        CHECK(UkePmicParsePropRsp(stray16, sizeof(stray16), UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_LO, &val) == 0,
              "reject 16B stray notification");
        CHECK(UkePmicParsePropRsp(macLoRsp, sizeof(macLoRsp), UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_LO, &val) == 1,
              "accept live PEN_MAC_LO response");
        CHECK((uke_u32)val == 0xEEDD5032U, "live PEN_MAC_LO == 0xEEDD5032");

        /* Apply all 5 attached-pen properties from pen-pmic-attached.json */
        memset(&pd, 0, sizeof(pd));
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_LO, (uke_i32)0xEEDD5032U);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_HI, 0x7061);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_SOC, 97);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL3, 0);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL4, 1);
        CHECK(pd.PenValidMask == UKE_PEN_VALID_ALL, "all 5 pen props valid");
        CHECK(UkePmicGetPenMac(&pd, &mac) == 1 && mac == 0x7061EEDD5032ULL, "combined pen MAC");
        CHECK(UkePmicFormatPenMac(mac, macText) == 17 && wcscmp(macText, L"70:61:EE:DD:50:32") == 0, "canonical MAC format");

        /* Build atomic 48B snapshot & verify freshness bounds (10s window) */
        UkePmicBuildPenDockSnapshot(&pd, &seq, 500000000ULL, &snap);
        CHECK(snap.Version == 1U && snap.Size == 48U && snap.ValidMask == UKE_PEN_VALID_ALL, "snap header");
        CHECK(snap.MacLo == 0xEEDD5032U && snap.MacHi == 0x7061U && snap.Soc == 97U && snap.Hall3 == 0U && snap.Hall4 == 1U, "snap payload");
        CHECK(snap.Sequence == 1ULL && seq == 1ULL && snap.InterruptTime100ns == 500000000ULL, "snap seq & time");
        CHECK(UkePmicValidatePenDockSnapshot(&snap, 500000000ULL) == 1, "fresh at t=0");
        CHECK(UkePmicValidatePenDockSnapshot(&snap, 500000000ULL + UKE_PEN_DOCK_MAX_AGE_100NS) == 1, "fresh at exact 10s");
        CHECK(UkePmicValidatePenDockSnapshot(&snap, 500000000ULL + UKE_PEN_DOCK_MAX_AGE_100NS + 1ULL) == 0, "stale at 10s+100ns");
        CHECK(UkePmicValidatePenDockSnapshot(&snap, 499999999ULL) == 0, "future timestamp rejected");

        /* Sequence wrap skips 0 */
        seq = 0xFFFFFFFFFFFFFFFFULL;
        UkePmicBuildPenDockSnapshot(&pd, &seq, 600000000ULL, &snap);
        CHECK(snap.Sequence == 1ULL && seq == 1ULL, "64-bit wrap skips zero sequence");

        /* D0Exit/ReleaseHardware cleared snapshot has sequence=0 and fails validation */
        UkePmicClearPenDockSnapshot(&snap);
        CHECK(snap.Version == 1U && snap.Size == 48U && snap.Sequence == 0ULL && snap.ValidMask == 0U, "cleared snap");
        CHECK(UkePmicValidatePenDockSnapshot(&snap, 600000000ULL) == 0, "cleared snap invalid");

        /* Out-of-range pen properties are rejected and never set their valid bit */
        memset(&pd, 0, sizeof(pd));
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_HI, 0x10000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_SOC, 101);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL3, 2);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL4, -1);
        CHECK(pd.PenValidMask == 0U, "out-of-range pen props rejected");
        CHECK(UkePmicIsValidPenMac(0ULL) == 0 && UkePmicIsValidPenMac(0xFFFFFF123456ULL) == 0, "placeholder MACs rejected");

        /* Wireless TX charging detection & dock MAC rearm on Hall3 detach */
        memset(&pd, 0, sizeof(pd));
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_LO, (uke_i32)0xEEDD5032U);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_MAC_HI, 0x7061);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL3, 0);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_TX_STATE, (uke_i32)UKE_PMIC_PEN_TX_STATE_CHARGING);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_TX_VOLTAGE, 5000);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_TX_CURRENT, 120);
        CHECK(UkePmicIsPenCharging(&pd) == 1U, "docked + TX 201 + V>0 + I>0 => charging=1");
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_TX_CURRENT, 0);
        CHECK(UkePmicIsPenCharging(&pd) == 0U, "zero TX current => charging=0");
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_TX_CURRENT, 120);
        UkePmicApplyPropValue(&pd, UKE_PMIC_OP_XM_GET, UKE_PMIC_XM_PROP_PEN_HALL3, 1);
        CHECK(UkePmicIsPenCharging(&pd) == 0U, "detached Hall3=1 => charging=0");
        CHECK((pd.PenValidMask & UKE_PEN_VALID_MAC) == 0U && pd.PenMacLo == 0U && pd.PenMacHi == 0U,
              "Hall3=1 detach clears cached MAC for dock rearm");
    }

    /* PMIC GLINK PAN Alt-Mode protocol (owner 32780 -> A740_DP_ALTMODE_EVENT) */
    {
        uke_u8 req[UKE_PMIC_PAN_REQ_BYTES];
        uke_u8 notif[UKE_PMIC_PAN_NOTIFY_BYTES];
        UKE_PMIC_PAN_EVENT pev;
        uke_u32 packed;

        CHECK(UkePmicBuildPanReq(UKE_PMIC_PAN_CMD_ENABLE, req) == 24U, "PAN enable req 24B");
        CHECK(req[0] == (32780U & 0xFFU) && req[8] == 0x15U && req[12] == 0x10U && req[16] == 0U, "PAN enable wire bytes");
        CHECK(UkePmicBuildPanReq(UKE_PMIC_PAN_CMD_ACK, req) == 24U && req[12] == 0x11U, "PAN ack req bytes");

        /* Normal CC1, 2-lane DP Pin D (4), HPD=1 */
        memset(notif, 0, sizeof(notif));
        notif[0] = (32780U & 0xFFU); notif[1] = (32780U >> 8U) & 0xFFU;
        notif[4] = 2U; /* kNotification */
        notif[8] = 0x16U; notif[9] = 0x00U; notif[10] = 0x01U; notif[11] = 0xFFU; /* (0xFF01<<16)|0x16 */
        notif[12] = 0U; notif[13] = 0U; notif[14] = 3U; notif[20] = 0x44U; /* HPD=1 | pin=4 */
        CHECK(UkePmicParsePanNotify(notif, sizeof(notif), &pev) == 1, "parse DP 2-lane normal");
        CHECK(pev.svid == 0xFF01U && pev.rawOrient == 0U && pev.mux == 3U && pev.pin == 4U && pev.hpd == 1U && pev.irq == 0U, "PAN 2-lane fields");
        packed = UkePmicPackDpAltModeEvent(&pev);
        CHECK(((packed >> 24U) & 0xFFU) == 0x5AU && ((packed >> 4U) & 3U) == 1U && ((packed >> 6U) & 0xFU) == 3U &&
              ((packed >> 10U) & 0x3FU) == 4U && ((packed >> 16U) & 1U) == 1U && ((packed >> 17U) & 1U) == 0U, "packed DP normal");

        /* Reverse CC2, 4-lane DP Pin C (3), short HPD IRQ=1 */
        notif[13] = 1U; notif[14] = 2U; notif[20] = 0xC3U; /* IRQ|HPD|pin=3 */
        CHECK(UkePmicParsePanNotify(notif, sizeof(notif), &pev) == 1, "parse DP 4-lane reverse irq");
        packed = UkePmicPackDpAltModeEvent(&pev);
        CHECK(((packed >> 4U) & 3U) == 2U && ((packed >> 6U) & 0xFU) == 2U && ((packed >> 10U) & 0x3FU) == 3U &&
              ((packed >> 16U) & 1U) == 1U && ((packed >> 17U) & 1U) == 1U, "packed DP reverse irq");

        /* USB-only disconnect (non-DP SVID, orient=2, mux=1) */
        notif[10] = 0U; notif[11] = 0U; notif[13] = 2U; notif[14] = 1U; notif[20] = 0xFFU;
        CHECK(UkePmicParsePanNotify(notif, sizeof(notif), &pev) == 1 && pev.pin == 0U && pev.hpd == 0U, "parse USB-only clears DP fields");
        packed = UkePmicPackDpAltModeEvent(&pev);
        CHECK(((packed >> 4U) & 3U) == 0U && ((packed >> 6U) & 0xFU) == 1U && ((packed >> 16U) & 1U) == 0U, "packed disconnect");
    }

    /* 11. PMIC GLINK UCSI (owner 32779) builder & parser */
    {
        uke_u8 ucsiReadReq[UKE_PMIC_UCSI_READ_REQ_BYTES];
        uke_u8 ucsiMsg[UKE_PMIC_UCSI_MAX_MSG_BYTES];
        uke_u8 msgIn[16];
        uke_u32 bufBytes = 0U, ver = 0U, cci = 0U, rc = 99U;

        CHECK(UkePmicBuildUcsiReadReq(ucsiReadReq) == 12U, "UCSI read req 12B");
        CHECK(ucsiReadReq[0] == (32779U & 0xFFU) && ucsiReadReq[1] == ((32779U >> 8U) & 0xFFU) &&
              ucsiReadReq[4] == 1U && ucsiReadReq[8] == 0x11U, "UCSI read req wire bytes");

        CHECK(UkePmicBuildUcsiWriteReq(32U, UKE_UCSI_CMD_PPM_RESET, ucsiMsg) == 0U, "UCSI reject invalid bufBytes");
        CHECK(UkePmicBuildUcsiWriteReq(UKE_PMIC_UCSI_BUF_V1, UKE_UCSI_CMD_ENABLE_ALL, ucsiMsg) == 64U, "UCSI v1 write 64B");
        CHECK(ucsiMsg[0] == (32779U & 0xFFU) && ucsiMsg[8] == 0x12U &&
              ucsiMsg[20] == 0x05U && ucsiMsg[22] == 0xE7U && ucsiMsg[23] == 0xDBU, "UCSI v1 write enable_all control");

        CHECK(UkePmicBuildUcsiWriteReq(UKE_PMIC_UCSI_BUF_V2, UKE_UCSI_CMD_GET_ALTMODES_SOP, ucsiMsg) == 544U, "UCSI v2 write 544B");
        CHECK(ucsiMsg[20] == 0x0CU && ucsiMsg[22] == 0x01U && ucsiMsg[23] == 0x01U && ucsiMsg[25] == 0x01U, "UCSI v2 write altmodes control");

        /* Parse 64B read response */
        memset(ucsiMsg, 0, sizeof(ucsiMsg));
        ucsiMsg[0] = (32779U & 0xFFU); ucsiMsg[1] = (32779U >> 8U) & 0xFFU;
        ucsiMsg[4] = 1U; ucsiMsg[8] = 0x11U;
        ucsiMsg[12] = 0x20U; ucsiMsg[13] = 0x01U; /* version 0x0120 */
        ucsiMsg[16] = 0x02U; ucsiMsg[19] = 0x80U; /* CCI = 0x80000002 */
        ucsiMsg[28] = 0xAAU; ucsiMsg[43] = 0x55U; /* msgIn[0], msgIn[15] */
        CHECK(UkePmicParseUcsiReadRsp(ucsiMsg, 64U, &bufBytes, &ver, &cci, msgIn) == 1, "UCSI v1 read rsp ok");
        CHECK(bufBytes == 48U && ver == 0x0120U && cci == 0x80000002U && msgIn[0] == 0xAAU && msgIn[15] == 0x55U, "UCSI v1 read rsp fields");

        /* rc != 0 rejected */
        ucsiMsg[60] = 1U;
        CHECK(UkePmicParseUcsiReadRsp(ucsiMsg, 64U, &bufBytes, &ver, &cci, msgIn) == 0, "UCSI v1 rc!=0 rejected");

        /* Parse 544B read response */
        memset(ucsiMsg, 0, sizeof(ucsiMsg));
        ucsiMsg[0] = (32779U & 0xFFU); ucsiMsg[1] = (32779U >> 8U) & 0xFFU;
        ucsiMsg[4] = 1U; ucsiMsg[8] = 0x11U;
        ucsiMsg[12] = 0x00U; ucsiMsg[13] = 0x02U; /* version 0x0200 */
        ucsiMsg[19] = 0x20U; /* CCI = 0x20000000 (ACK_COMPLETE) */
        ucsiMsg[28] = 0x04U;
        CHECK(UkePmicParseUcsiReadRsp(ucsiMsg, 544U, &bufBytes, &ver, &cci, msgIn) == 1, "UCSI v2 read rsp ok");
        CHECK(bufBytes == 528U && ver == 0x0200U && cci == 0x20000000U && msgIn[0] == 0x04U, "UCSI v2 read rsp fields");

        /* Write response */
        memset(ucsiMsg, 0, 16U);
        ucsiMsg[0] = (32779U & 0xFFU); ucsiMsg[1] = (32779U >> 8U) & 0xFFU;
        ucsiMsg[4] = 1U; ucsiMsg[8] = 0x12U; ucsiMsg[12] = 0U;
        CHECK(UkePmicParseUcsiWriteRsp(ucsiMsg, 16U, &rc) == 1 && rc == 0U, "UCSI write rsp rc=0");
        ucsiMsg[12] = 5U;
        CHECK(UkePmicParseUcsiWriteRsp(ucsiMsg, 16U, &rc) == 1 && rc == 5U, "UCSI write rsp rc=5");

        /* Notify */
        memset(ucsiMsg, 0, 24U);
        ucsiMsg[0] = (32779U & 0xFFU); ucsiMsg[1] = (32779U >> 8U) & 0xFFU;
        ucsiMsg[4] = 2U; ucsiMsg[8] = 0x13U;
        ucsiMsg[12] = 0x02U; ucsiMsg[15] = 0x80U;
        CHECK(UkePmicIsUcsiNotify(ucsiMsg, 24U, &cci) == 1 && cci == 0x80000002U, "UCSI notify parsed");
    }

    printf("UKE_BATTERY_HOST_TEST=PASS (%d assertions passed)\n", g_AssertCount);
    return 0;
}
