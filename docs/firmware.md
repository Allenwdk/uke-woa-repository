[中文](zh-CN/firmware.md) | English

# Firmware

Firmware, calibration, and device-specific binary blobs are not distributed in this repository.

## Required files

The following drivers load firmware at runtime. File names are listed for identification; obtain them from the user's own device or vendor package.

| Driver | Runtime location | Files |
|---|---|---|
| `uke-adsp` | `%SystemRoot%\System32\drivers\uke_adsp\` | `adsp.mdt`, `adsp.b00`...`adsp.b52`, `adsp_dtb.mdt`, `adsp_dtb.b00`...`adsp_dtb.b02`, `adspr.jsn`, `adspua.jsn` |
| `uke-audio` | `%SystemRoot%\System32\drivers\uke_audio\` | `fs19xx.fsm` |
| `uke-bt` | `%SystemRoot%\System32\drivers\` | `msbtfw12.mbn` (or `msbtfw12.tlv`), `msnv12.bin` |
| `uke-kbd` | `%SystemRoot%\System32\drivers\` | `uke_nanosic_fw.bin` (from the Nanosic MCU package) |
| `uke-qtee` | `%SystemRoot%\System32\drivers\uke_qtee\` | `devauth.mbn` (QTEE Trusted Application image extracted from stock device firmware, used by `uke-kbd` 5-step mutual authentication) |
| `uke-touch-hid` | `%SystemRoot%\System32\drivers\` | `novatek_nt36532_o82_fw_csot.bin`, `novatek_nt36532_o82_fw_tm.bin` |
| `uke-wpss` | `%SystemRoot%\UkeDrivers\uke_wpss\firmware\` | `wpss.mdt`, `wpss.b00`...`wpss.b12`, `regdb_xiaomi.bin`, `bd_o82.elf` |

`uke-sensors` reads sensor configuration from the device's firmware partitions; no separate file is staged by this repository.

## Sourcing rules

- Extract firmware from the user's own device or a vendor package the user is licensed to use.
- Do not upload firmware to this repository, issues, releases, or pull requests.
- Do not modify or re-sign firmware to bypass authentication.
- Verify the file hash before use.
- Calibration data and per-device captures are not source code and are not accepted here.

## ACPI dependency

Several drivers require ACPI nodes and resources supplied by the platform UEFI image. The UEFI image and ASL are not part of this repository. Missing nodes leave a driver staged but unbound; this is not a driver build failure.
