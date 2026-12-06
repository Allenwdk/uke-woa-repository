[English](../architecture.md) | 中文

# 架构

## 栈

| 层 | 组件 |
|---|---|
| 固件 | `uke` 的 UEFI 镜像（不在本仓库） |
| 引导 | Windows Boot Manager / `bootmgfw.efi`（ARM64） |
| 系统 | Windows 11 ARM64 25H2 / Build 26200 |
| 驱动 | `drivers/`（MIT）与 `gpl/uke-touch-thp/`（GPL-3.0-or-later） |

当前开发基线对应的 UEFI 与 ACPI ASL 源码发布于独立仓库 [MuxYang/Mu-Silicium-uke](https://github.com/MuxYang/Mu-Silicium-uke)（`BSD-2-Clause` / `BSD-2-Clause-Patent`，纯源码，专有 `Binaries/uke/` 与 `uke.dtb` 需从自有设备本地提取）；配套用户态工具发布于 [MuxYang/uke-woa-tools](https://github.com/MuxYang/uke-woa-tools)（`MIT`）。

## ACPI 与设备 ID

| 驱动 | 设备 ID | 类别 |
|---|---|---|
| `uke-ufs` | `ACPI\UKE0001`, `ACPI\QCOM24A5` | 存储 |
| `uke-gpio` | `ACPI\UKEG0001` | GPIO |
| `uke-qup-i2c` | `ACPI\UKEI0000/0003/0008/000A` | I2C |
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
| `uke-pen` | `ACPI\UKEP0001`, `ROOT\UKE_PEN` | 手写笔 HID |
| `uke-camera` | `ACPI\UKEC0001` | 相机（AVStream） |
| `uke-soc-arb` | `ACPI\UKEARB00`, `ROOT\UKE_SOC_ARB` | SoC 资源仲裁 |
| `uke-qtee` | `ACPI\UKEQTEE0`, `ROOT\UKE_QTEE` | TrustZone / QTEE |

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
- 笔：集成手写笔 HID 驱动，融合 Novatek 面板手笔帧（`0x1D`）与 `UkePenBridge` BLE 压感。
- Hall：两路 GPIO 中断，HID 上报翻盖/平板模式。
- Pogo 键盘：Nanosic，I2C + HID，经由 `uke-qtee` 完成 5 步双向认证。
- 红外：QUP0 SE1 SPI。

## TrustZone / QTEE

- `uke-qtee` 提供可复用的串行化 Qualcomm QTEE / Mink SMCInvoke + QSEECom 兼容 TA 服务（同时暴露设备接口 IOCTL 与内核 `QUERY_INTERFACE`）。
- 零 SMC 安全启动：`EvtPrepareHardware` 不执行任何 SMC；SHMBridge、`ClientEnv`、`CQSEEComCompatAppLoader` 与监听器 CBO 在首次 TA 请求时惰性初始化。
- 内置只读 RPMB 监听器（`0x2000`），经由 `uke-ufs` WLUN `0xC4`（`IOCTL_SCSI_MINIPORT` `"UKERPMB0"`，硬拦截所有写/烧录帧）提供只读访问；内置内存态 `FILE_SERVICE`（`0x000A`）监听器（零 NTFS 写入）。
- 在 TA 调用前自动通过 `TZ_OS_DEREGISTER_LISTENER_ID` 注销 UEFI 阶段遗留的 RPMB `0x2000` 监听器。

## 固件边界

本仓库不包含固件、校准或设备相关二进制。所需文件名与获取规则见 `docs/firmware.md`。
