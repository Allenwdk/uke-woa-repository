[中文](zh-CN/architecture.md) | English

# Architecture

## Stack

| Layer | Component |
|---|---|
| Firmware | UEFI image for `uke` (not in this repository) |
| Boot | Windows Boot Manager / `bootmgfw.efi` (ARM64) |
| OS | Windows 11 ARM64 25H2 / build 26200 |
| Drivers | `drivers/` (MIT) and `gpl/uke-touch-thp/` (GPL-3.0-or-later) |

The UEFI image used for the current development baseline is built from [MuxYang/Mu-Silicium-uke](https://github.com/MuxYang/Mu-Silicium-uke) (`BSD-2-Clause` / `BSD-2-Clause-Patent`, source-only; proprietary `Binaries/uke/` and `uke.dtb` are extracted locally from the user's own device). Native user-mode companion tools are maintained separately in [MuxYang/uke-woa-tools](https://github.com/MuxYang/uke-woa-tools) (`MIT`).

## Device tree and ACPI

Windows binds the drivers through ACPI or root-enumerated device IDs. The ACPI tables and ASL are platform firmware, not part of this repository.

| Driver | Device ID | Class |
|---|---|---|
| `uke-ufs` | `ACPI\UKE0001`, `ACPI\QCOM24A5` | Storage |
| `uke-gpio` | `ACPI\UKEG0001` | GPIO |
| `uke-qup-i2c` | `ACPI\UKEI0000/0003/0008/000A` | I2C |
| `uke-qup-spi` | `ACPI\UKES0004` | SPI |
| `uke-qup-uart` | `ACPI\UKEU0006` | UART |
| `uke-usb-phy` | `ACPI\UKEU0001` | USB PHY |
| `uke-spmi` | `ACPI\UKEM0001` | SPMI |
| `uke-spmi-buttons` | `ACPI\UKEB0001` | HID |
| `uke-pmic-rtc` | `UKE\SPMI_RTC` | RTC |
| `uke-battery` | `UKE\SPMI_BATTERY` | Battery |
| `uke-backlight` | `ACPI\UKEL0001` | Display auxiliary |
| `uke-tsens` | `ACPI\UKET0002` | Thermal |
| `uke-wpss` | `ACPI\UKEW6750` | Network |
| `uke-bt` | `ACPI\UKEB0002` | Bluetooth |
| `uke-kbd` | `ACPI\UKEK0001` | HID |
| `uke-ir` | `ACPI\UKEI0001` | IR |
| `uke-sensors` | `ACPI\UKES0005` | Sensors |
| `uke-touch-hid` | `ACPI\UKET0001` | HID |
| `uke-hall` | `ACPI\UKEH0001` | HID |
| `uke-audio` | `ROOT\UKEAUDIO0`, `ACPI\UKEA0001` | Audio |
| `uke-adsp` | `ROOT\UKEADSP0`, `ACPI\UKEA0000` | ADSP |
| `uke-pen` | `ACPI\UKEP0001`, `ROOT\UKE_PEN` | Stylus HID |
| `uke-camera` | `ACPI\UKEC0001` | Camera (AVStream) |
| `uke-soc-arb` | `ACPI\UKEARB00`, `ROOT\UKE_SOC_ARB` | SoC Resource Arbiter |
| `uke-qtee` | `ACPI\UKEQTEE0`, `ROOT\UKE_QTEE` | TrustZone / QTEE |

## Boot storage

`uke-ufs` is the boot storage miniport. It replaces the inbox `storufs` service and binds through the Critical Device Database. The driver restricts writes to the Windows partition; GPT, ESP, boot, and vendor partitions are outside its write window.

## Buses

- QUPv3 GENI I2C, SPI, and UART controllers.
- SPMI arbiter with PMIC child devices.
- TLMM GPIO controller.
- USB Type-C PHY companion.

## Wireless

- Wi-Fi: QCA6750 via WPSS (PIL, QMI, SMMU, WifiCx).
- Bluetooth: WCN6750 over QUP UART (BTHX).

Both require firmware extracted from the user's own device; firmware is not distributed here.

## Audio and sensors

- ADSP: PIL, GLINK, GPR, QRTR.
- Audio: AudioReach PCM path, four FS19xx amplifiers, WCD939x codec configuration.
- Sensors: ADSP SSC hub over QMI/TFTP/FastRPC.

## Input

- Touch: Novatek NT36532 over SPI, exposed as a VHF HID multi-touch device.
- Pen: integrated stylus HID driver combining Novatek panel hand frames (`0x1D`) and BLE pressure via `UkePenBridge`.
- Hall: two GPIO interrupts, exposed as HID lid/tablet-mode state.
- Pogo keyboard: Nanosic over I2C, exposed as HID, with 5-step mutual authentication backed by `uke-qtee`.
- IR: QUP0 SE1 SPI blaster.

## TrustZone / QTEE

- `uke-qtee` provides a reusable, serialized Qualcomm QTEE / Mink SMCInvoke + QSEECom-compat TA service (IOCTL + kernel `QUERY_INTERFACE`).
- Boot-safe by design: `EvtPrepareHardware` issues zero SMCs; SHMBridge, `ClientEnv`, `CQSEEComCompatAppLoader`, and listener CBOs initialize lazily on first TA call.
- Registers a strictly read-only RPMB listener (`0x2000`) backed by `uke-ufs` WLUN `0xC4` (`IOCTL_SCSI_MINIPORT` `"UKERPMB0"`, hard-blocking RPMB writes/key programming) and a RAM-backed `FILE_SERVICE` (`0x000A`) listener (zero NTFS writes).
- Automatically deregisters stale UEFI RPMB listener `0x2000` via `TZ_OS_DEREGISTER_LISTENER_ID` before TA dispatch.

## Firmware boundary

This repository contains no firmware, calibration, or device-specific binary blobs. See `docs/firmware.md` for the required file names and sourcing rules.
