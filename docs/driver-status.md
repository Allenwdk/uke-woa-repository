[中文](zh-CN/driver-status.md) | English

# Driver status

Status values: `ACCEPTED` (hardware-verified baseline), `PARTIAL` (some paths verified, some open),
`DEPLOYED` (bound on device, no dedicated acceptance matrix), `OFFLINE` (host/offline only).

## Published drivers - MIT

| Driver | Status | Role | Device IDs | Verified |
|---|---|---|---|---|
| `uke-ufs` | ACCEPTED | UFS StorPort miniport | `ACPI\UKE0001`<br>`ACPI\QCOM24A5` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-gpio` | ACCEPTED | GPIOClx client driver | `ACPI\UKEG0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-qup-i2c` | ACCEPTED | QUPv3 GENI I2C controller | `ACPI\UKEI0000`<br>`ACPI\UKEI0003`<br>`ACPI\UKEI0009`<br>`ACPI\UKEI000A` | Host tests pass; bus instances enumerate with PnP status 0 in the golden baseline. |
| `uke-qup-spi` | ACCEPTED | QUPv3 GENI SPI controller | `ACPI\UKES0004` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-qup-uart` | ACCEPTED | QUPv3 GENI UART controller | `ACPI\UKEU0006` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-usb-phy` | ACCEPTED | USB Type-C PHY and switch companion | `ACPI\UKEU0001` | Host tests pass; USB host gate passed; PnP status 0 in the golden baseline. |
| `uke-spmi` | ACCEPTED | SPMI PMIC arbiter v7 bus | `ACPI\UKEM0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-spmi-buttons` | ACCEPTED | SPMI hardware buttons | `ACPI\UKEB0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-pmic-rtc` | ACCEPTED | PMK8550 SPMI PMIC RTC | `UKE\SPMI_RTC` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-battery` | PARTIAL | PM7550BA BCL battery | `UKE\SPMI_BATTERY` | Host tests pass; PnP status 0; capacity/SOC read back. Independent VBUS/current verification is still open. |
| `uke-backlight` | ACCEPTED | Dual KTZ8866 I2C backlight controller | `ACPI\UKEL0001` | Host tests pass; WMI brightness control verified on device (68 -> 40 -> 68); PnP status 0. |
| `uke-tsens` | ACCEPTED | TSENS v2 thermal sensor | `ACPI\UKET0002` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-wpss` | PARTIAL | QCA6750 Wi-Fi 6E | `ACPI\UKEW6750` | Host tests pass; PnP status 0; 5 GHz bidirectional throughput measured. 2.4 GHz A/B and long-run tests remain open. |
| `uke-bt` | PARTIAL | WCN6750 Bluetooth UART BTHX bus | `ACPI\UKEB0002` | Host tests pass; PnP status 0; a Bluetooth headset enumerated. Audio latency and input stability remain open. |
| `uke-kbd` | PARTIAL | Nanosic Pogo keyboard and touchpad | `ACPI\UKEK0001` | Host tests pass; PnP status 0; Pogo hot-plug works. The ~32 ms low-pulse recovery path is still under test. |
| `uke-ir` | DEPLOYED | SPI infrared blaster (QUP0 SE1) | `ACPI\UKEI0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-sensors` | PARTIAL | ADSP SSC sensor hub | `ACPI\UKES0005` | Host tests pass; PnP status 0; accelerometer/gyro and front ALS report data. Rear SIP1328 has no independent SUID; dynamic response is open. |
| `uke-touch-hid` | ACCEPTED | Novatek NT36532 touchscreen (SPI + VHF) | `ACPI\UKET0001` | Host tests pass; PnP status 0; multi-touch input works in the golden session. |
| `uke-hall` | ACCEPTED | Dual hall sensor HID | `ACPI\UKEH0001` | Host tests pass (47 assertions); PnP status 0 and problem CM_PROB_NONE in the golden baseline (device-resources.log:95). |
| `uke-audio` | PARTIAL | AudioReach + 4x FS19xx + WCD939x | `ROOT\UKEAUDIO0`<br>`ACPI\UKEA0001` | Host tests pass; PnP status 0; playback through the four speakers works. Microphone capture is silent and remains under investigation. |
| `uke-adsp` | PARTIAL | ADSP core subsystem (PIL/GLINK/GPR/QRTR) | `ROOT\UKEADSP0`<br>`ACPI\UKEA0000` | Host tests pass; PnP status 0; GLINK, QRTR, and FastRPC paths are up. Firmware version/hash reporting is still open. |

## GPL component

| Component | License | Status | Role | Verified |
|---|---|---|---|---|
| `uke-touch-thp` | GPL-3.0-or-later | OFFLINE | Offline THP frame decoder / replay component | Host self-tests and offline replay checks. No physical touch validation. |

## Excluded from the first release

| Driver | Status | Reason |
|---|---|---|
| `uke-display` | FAILED_POST_START | KMDOD install failed with Problem 43; based on the Microsoft MS-PL KMDOD sample. Excluded from the first release; if published later, use a separate MS-PL directory and keep its notice. |
| `uke-gpu` | RESEARCHING | Active GPU bring-up with large offline research and Mesa reference material. Not hardware-validated. Excluded from the first release. |
| `uke-pen` | OFFLINE_BUILT/PHYSICAL_TEST_DEFERRED | Signed package built on the VM but not hardware-validated (host 103 assertions). Not in the first release or image. If added later, use experimental/uke-pen with this status. |
| `uke-camera` | HARDWARE_BLOCKED_RAILS_MCLK | Signed package built on the VM but blocked at rails/MCLK (host 90 assertions). Not in the first release or image. If added later, use experimental/uke-camera with this status. |
