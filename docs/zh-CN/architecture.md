[English](../architecture.md) | 中文

# 架构

## 栈

| 层 | 组件 |
|---|---|
| 固件 | `uke` 的 UEFI 镜像（不在本仓库） |
| 引导 | Windows Boot Manager / `bootmgfw.efi`（ARM64） |
| 系统 | Windows 11 ARM64 25H2 / Build 26200 |
| 驱动 | `drivers/`（MIT）与 `gpl/uke-touch-thp/`（GPL-3.0-or-later） |

当前开发镜像使用的 UEFI 镜像为 `Mu-uke-rev57-sensor-acpi-detachable.img`（SHA-256 `9829034a17616d89de392bdfcbf324248009d167410e2d10f73e2ef6f3fc8f87`）。UEFI 由维护者单独分发；本仓库不发布 UEFI/ACPI 源码。

## ACPI 与设备 ID

| 驱动 | 设备 ID | 类别 |
|---|---|---|
| `uke-ufs` | `ACPI\UKE0001`, `ACPI\QCOM24A5` | 存储 |
| `uke-gpio` | `ACPI\UKEG0001` | GPIO |
| `uke-qup-i2c` | `ACPI\UKEI0000/0003/0009/000A` | I2C |
| `uke-qup-spi` | `ACPI\UKES0004` | SPI |
| `uke-qup-uart` | `ACPI\UKEU0006` | UART |
| `uke-usb-phy` | `ACPI\UKEU0001` | USB PHY |
| `uke-spmi` | `ACPI\UKEM0001` | SPMI |
| `uke-spmi-buttons` | `ACPI\UKEB0001` | HID |
| `uke-pmic-rtc` | `UKE\SPMI_RTC` | RTC |
| `uke-battery` | `UKE\SPMI_BATTERY` | 电池 |
| `uke-backlight` | `ACPI\UKEL0001` | 显示辅助 |
| `uke-tsens` | `ACPI\UKET0002` | 温度 |
| `uke-wpss` | `ACPI\UKEW6750` | 网络 |
| `uke-bt` | `ACPI\UKEB0002` | 蓝牙 |
| `uke-kbd` | `ACPI\UKEK0001` | HID |
| `uke-ir` | `ACPI\UKEI0001` | 红外 |
| `uke-sensors` | `ACPI\UKES0005` | 传感器 |
| `uke-touch-hid` | `ACPI\UKET0001` | HID |
| `uke-hall` | `ACPI\UKEH0001` | HID |
| `uke-audio` | `ROOT\UKEAUDIO0`, `ACPI\UKEA0001` | 音频 |
| `uke-adsp` | `ROOT\UKEADSP0`, `ACPI\UKEA0000` | ADSP |

## 启动存储

`uke-ufs` 是启动存储 miniport，替代 inbox `storufs`，通过 Critical Device Database 绑定。驱动只允许写 Windows 分区；GPT、ESP、boot 与厂商分区不在写窗口内。

## 总线

- QUPv3 GENI I2C、SPI、UART。
- SPMI 仲裁器及 PMIC 子设备。
- TLMM GPIO。
- USB Type-C PHY companion。

## 无线

- Wi-Fi：QCA6750，经 WPSS（PIL、QMI、SMMU、WifiCx）。
- 蓝牙：WCN6750，经 QUP UART（BTHX）。

两者都需要用户从自有设备提取固件；仓库不提供固件。

## 音频与传感器

- ADSP：PIL、GLINK、GPR、QRTR。
- 音频：AudioReach PCM、四路 FS19xx 功放、WCD939x codec 配置。
- 传感器：ADSP SSC hub，经 QMI/TFTP/FastRPC。

## 输入

- 触摸：Novatek NT36532，SPI + VHF HID 多点触控。
- 笔：不在首版。
- Hall：两路 GPIO 中断，HID 上报翻盖/平板模式。
- Pogo 键盘：Nanosic，I2C + HID。
- 红外：QUP0 SE1 SPI。

## 固件边界

本仓库不包含固件、校准或设备相关二进制。所需文件名与获取规则见 `docs/firmware.md`。
