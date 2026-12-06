[English](../firmware.md) | 中文

# 固件

本仓库不分发固件、校准或设备相关二进制。

## 运行时文件

以下驱动会在运行时加载固件。文件名仅用于识别；请从用户自有设备或有权使用的厂商包中获取。

| 驱动 | 运行时位置 | 文件 |
|---|---|---|
| `uke-adsp` | `%SystemRoot%\System32\drivers\uke_adsp\` | `adsp.mdt`、`adsp.b00`...`adsp.b52`、`adsp_dtb.mdt`、`adsp_dtb.b00`...`adsp_dtb.b02`、`adspr.jsn`、`adspua.jsn` |
| `uke-audio` | `%SystemRoot%\System32\drivers\uke_audio\` | `fs19xx.fsm` |
| `uke-bt` | `%SystemRoot%\System32\drivers\` | `msbtfw12.mbn`（或 `msbtfw12.tlv`）、`msnv12.bin` |
| `uke-kbd` | `%SystemRoot%\System32\drivers\` | `uke_nanosic_fw.bin`（来自 Nanosic MCU 包） |
| `uke-qtee` | `%SystemRoot%\System32\drivers\uke_qtee\` | `devauth.mbn`（从自有设备原厂固件提取的 QTEE TA 镜像，供 `uke-kbd` 5 步双向认证使用） |
| `uke-touch-hid` | `%SystemRoot%\System32\drivers\` | `novatek_nt36532_o82_fw_csot.bin`、`novatek_nt36532_o82_fw_tm.bin` |
| `uke-wpss` | `%SystemRoot%\UkeDrivers\uke_wpss\firmware\` | `wpss.mdt`、`wpss.b00`...`wpss.b12`、`regdb_xiaomi.bin`、`bd_o82.elf` |

`uke-sensors` 从设备固件分区读取传感器配置；本仓库不额外 staging 文件。

## 获取规则

- 从用户自有设备或有权使用的厂商包中提取。
- 不要把固件上传到本仓库、Issue、Release 或 PR。
- 不要修改或重签名固件以绕过认证。
- 使用前校验文件哈希。
- 校准数据与设备采样不是源码，不接受提交。

## ACPI 依赖

部分驱动需要平台 UEFI 镜像提供的 ACPI 节点与资源。UEFI 镜像与 ASL 不在本仓库。缺少节点时驱动会处于已 staging 但未绑定状态，这不是构建失败。
