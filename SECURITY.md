# Security policy

## Scope

This repository contains Windows kernel-mode driver source and offline components. It does not contain firmware, signing keys, certificates, or device credentials.

## Reporting

Report security issues privately to the repository maintainer. Do not open a public issue for:

- a bug that can corrupt storage, firmware, or calibration data,
- a signing or secure-boot bypass,
- a credential or key exposure,
- a driver that can be triggered remotely or by untrusted input.

Include the affected driver, host build, and a minimal reproducer if possible.

## Response

The project is development-stage and has no formal SLA. Valid reports will be acknowledged and fixed on a best-effort basis.

## No warranty

The software is provided "as is", without warranty of any kind. See `LICENSE`.
