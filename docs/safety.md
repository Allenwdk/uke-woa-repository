[中文](zh-CN/safety.md) | English

# Safety

## Status

This is a development driver set. It is not production-ready and has no warranty.

## Test signing

The drivers are unsigned source. Loading them on a Windows device requires:

- test signing enabled,
- a certificate trusted in `ROOT` and `TrustedPublisher`,
- a signed SYS/CAT package.

The project's diagnostic certificate and private key are not distributed.

## Boot-critical storage

`uke-ufs` replaces the inbox UFS miniport. A defect can prevent Windows from booting.

- Keep a known-good boot image and a recovery path.
- Do not write GPT, ESP, boot, vendor, or calibration partitions.
- The driver write window is restricted to the Windows partition.

## Hardware access

The drivers program platform registers, clocks, power domains, and firmware loaders. Incorrect sequences can hang the device, corrupt firmware, or trigger a secure-world fault.

- Do not load unverified firmware.
- Do not bypass SMMU or secure-world authentication.
- Do not write unknown MMIO ranges.
- Use a spare device for first boot.

## Firmware

No firmware is included. Firmware extracted from a device is device-specific and may be subject to vendor terms. See `docs/firmware.md`.

## Reporting

Report security issues privately per `SECURITY.md`. Do not publish device serial numbers, firmware dumps, calibration data, or signing keys.
