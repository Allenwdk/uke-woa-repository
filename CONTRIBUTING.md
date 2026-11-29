# Contributing

## Before a pull request

- Build the affected driver with the documented toolchain.
- Run its host test; include the `UKE_*_HOST_TEST=PASS (...)` output.
- Run `python tools/verify_repo.py`.
- Do not add firmware, calibration data, device serial numbers, private IP addresses, keys, or prebuilt images.
- Do not move an existing file between the MIT tree and the GPL tree without updating its notice.

## License

- Contributions to `drivers/` are accepted under MIT.
- Contributions to `gpl/uke-touch-thp/` are accepted under GPL-3.0-or-later.
- By submitting a change, you confirm you have the right to license it under the file's existing license.

## Style

- C11 for portable host code; KMDF/WDF interfaces as used by the surrounding driver.
- `/W4 /WX` clean.
- Keep hardware-specific constants in the driver that uses them.
- Document the ACPI/device contract in the driver README.
- Label verification honestly: `LIVE`, `OFFLINE`, or `HISTORICAL`.

## Driver changes

- Do not claim hardware validation without a device log or a documented user test.
- Keep the host test independent of the device where possible.
- Update `opensource/scaffold/manifest/drivers.json` and rerun `tools/sync_from_woa.py` for generated documentation.

## Reporting

Security issues: see `SECURITY.md`.
