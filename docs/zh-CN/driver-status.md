[English](../driver-status.md) | 中文

# 驱动状态

状态：`ACCEPTED` 已有真机基线验证；`PARTIAL` 部分路径已验证；`DEPLOYED` 已在真机绑定但无专项验收矩阵；`OFFLINE` 仅主机/离线验证。

## 已发布驱动 - MIT

| 驱动 | 状态 | 说明 | 设备 ID | 验证 |
|---|---|---|---|---|
| `uke-ufs` | ACCEPTED | SM7675 UFS 主机控制器 miniport，Windows 启动存储路径。 | `ACPI\UKE0001`<br>`ACPI\QCOM24A5` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-gpio` | ACCEPTED | SM7675 TLMM GPIO 控制器驱动。 | `ACPI\UKEG0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-qup-i2c` | ACCEPTED | QUPv3 GENI I2C 主机控制器驱动。 | `ACPI\UKEI0000`<br>`ACPI\UKEI0003`<br>`ACPI\UKEI0009`<br>`ACPI\UKEI000A` | Host tests pass; bus instances enumerate with PnP status 0 in the golden baseline. |
| `uke-qup-spi` | ACCEPTED | QUPv3 GENI SPI 主机控制器驱动。 | `ACPI\UKES0004` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-qup-uart` | ACCEPTED | QUPv3 GENI UART 主机控制器驱动。 | `ACPI\UKEU0006` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-usb-phy` | ACCEPTED | SM7675 USB Type-C PHY 与切换 companion 驱动。 | `ACPI\UKEU0001` | Host tests pass; USB host gate passed; PnP status 0 in the golden baseline. |
| `uke-spmi` | ACCEPTED | SM7675 SPMI PMIC 仲裁器总线驱动。 | `ACPI\UKEM0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-spmi-buttons` | ACCEPTED | PMIC SPMI 硬件按键驱动。 | `ACPI\UKEB0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-pmic-rtc` | ACCEPTED | PMK8550 SPMI PMIC 实时时钟驱动。 | `UKE\SPMI_RTC` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-battery` | PARTIAL | PM7550BA 电池类驱动，使用 SPMI 与 GLINK 电源数据。 | `UKE\SPMI_BATTERY` | Host tests pass; PnP status 0; capacity/SOC read back. Independent VBUS/current verification is still open. |
| `uke-backlight` | ACCEPTED | 双 KTZ8866 I2C 背光驱动，提供 WMI 亮度控制。 | `ACPI\UKEL0001` | Host tests pass; WMI brightness control verified on device (68 -> 40 -> 68); PnP status 0. |
| `uke-tsens` | ACCEPTED | SM7675 TSENS v2 35 通道温度传感器驱动。 | `ACPI\UKET0002` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-wpss` | PARTIAL | QCA6750 Wi-Fi 6E WLAN 驱动（PIL、QMI、SMMU、WifiCx）。 | `ACPI\UKEW6750` | Host tests pass; PnP status 0; 5 GHz bidirectional throughput measured. 2.4 GHz A/B and long-run tests remain open. |
| `uke-bt` | PARTIAL | WCN6750 蓝牙 UART 传输驱动。 | `ACPI\UKEB0002` | Host tests pass; PnP status 0; a Bluetooth headset enumerated. Audio latency and input stability remain open. |
| `uke-kbd` | PARTIAL | Nanosic Pogo 键盘/触控板 VHF 驱动。 | `ACPI\UKEK0001` | Host tests pass; PnP status 0; Pogo hot-plug works. The ~32 ms low-pulse recovery path is still under test. |
| `uke-ir` | DEPLOYED | QUP0 SE1 SPI 红外发射驱动。 | `ACPI\UKEI0001` | Host tests pass; PnP status 0 in the golden baseline. |
| `uke-sensors` | PARTIAL | ADSP SSC 传感器中枢驱动（QMI、TFTP、FastRPC）。 | `ACPI\UKES0005` | Host tests pass; PnP status 0; accelerometer/gyro and front ALS report data. Rear SIP1328 has no independent SUID; dynamic response is open. |
| `uke-touch-hid` | ACCEPTED | Novatek NT36532 SPI 触摸屏驱动，提供 VHF HID 上报。 | `ACPI\UKET0001` | Host tests pass; PnP status 0; multi-touch input works in the golden session. |
| `uke-hall` | ACCEPTED | 双霍尔传感器驱动，上报翻盖与平板模式状态（HID）。 | `ACPI\UKEH0001` | Host tests pass (47 assertions); PnP status 0 and problem CM_PROB_NONE in the golden baseline (device-resources.log:95). |
| `uke-audio` | PARTIAL | AudioReach 播放/采集驱动，含四路 FS19xx 功放与 WCD939x codec 配置。 | `ROOT\UKEAUDIO0`<br>`ACPI\UKEA0001` | Host tests pass; PnP status 0; playback through the four speakers works. Microphone capture is silent and remains under investigation. |
| `uke-adsp` | PARTIAL | ADSP PIL/GLINK/GPR/QRTR 核心子系统驱动。 | `ROOT\UKEADSP0`<br>`ACPI\UKEA0000` | Host tests pass; PnP status 0; GLINK, QRTR, and FastRPC paths are up. Firmware version/hash reporting is still open. |

## GPL 组件

| 组件 | 许可证 | 状态 | 说明 | 验证 |
|---|---|---|---|---|
| `uke-touch-thp` | GPL-3.0-or-later | OFFLINE | 离线 Novatek THP 帧解码组件（5432 字节帧、60x40 矩阵、几何校验、触点跟踪）。 | Host self-tests and offline replay checks. No physical touch validation. |

## 首版排除

| 驱动 | 状态 | 原因 |
|---|---|---|
| `uke-display` | FAILED_POST_START | KMDOD install failed with Problem 43; based on the Microsoft MS-PL KMDOD sample. Excluded from the first release; if published later, use a separate MS-PL directory and keep its notice. |
| `uke-gpu` | RESEARCHING | Active GPU bring-up with large offline research and Mesa reference material. Not hardware-validated. Excluded from the first release. |
| `uke-pen` | OFFLINE_BUILT/PHYSICAL_TEST_DEFERRED | Signed package built on the VM but not hardware-validated (host 103 assertions). Not in the first release or image. If added later, use experimental/uke-pen with this status. |
| `uke-camera` | HARDWARE_BLOCKED_RAILS_MCLK | Signed package built on the VM but blocked at rails/MCLK (host 90 assertions). Not in the first release or image. If added later, use experimental/uke-camera with this status. |
