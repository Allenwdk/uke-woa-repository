[中文](zh-CN/build.md) | English

# Build

## Host

| Item | Version |
|---|---|
| OS | Windows 10/11 x64 |
| MSVC | 14.51.36231 |
| Windows SDK | 10.0.26100.0 |
| WDK | 10.0.26100.0 |
| Python | 3.11+ |

## Environment

`build.py` uses three environment variables:

| Variable | Required | Contents |
|---|---|---|
| `UKE_MSVC_DIR` | yes | MSVC toolset directory, e.g. `...\VC\Tools\MSVC\14.51.36231` |
| `UKE_WDK_ROOT` | yes | Directory containing `microsoft.windows.wdk.arm64` and `microsoft.windows.wdk.x64` |
| `UKE_SDK_DIR` | no | Windows Kits root; default `C:\Program Files (x86)\Windows Kits\10` |

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_WDK_ROOT = "C:\path\to\wdk-toolchain"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # optional
```

## Single driver

```powershell
cd drivers/uke-gpio
python build.py
```

Outputs:

| Path | Contents |
|---|---|
| `out/x64/` | host test executable and logs |
| `out/arm64/` | ARM64 driver binary |
| `out/pkg/` | INF, SYS, CAT package |

The host test prints a `UKE_<NAME>_HOST_TEST=PASS (...)` line. A failed test exits non-zero.

## Toolchain layout

The WDK root must contain:

```text
<UKE_WDK_ROOT>/
  microsoft.windows.wdk.arm64/c/
  microsoft.windows.wdk.x64/c/
```

`build.py` uses `Inf2Cat.exe` and `infverif.exe` from the x64 WDK tree.

## Signing

No signing key or certificate is included. The on-device packages use a private diagnostic certificate that is not distributed.

To install a driver on a test device:

1. Sign the SYS and CAT with your own test certificate.
2. Trust the certificate in the test device's `ROOT` and `TrustedPublisher` stores.
3. Enable test signing.
4. Install the INF package.

Do not reuse the project's diagnostic certificate for public releases.

## Reproducibility

`SOURCE-SNAPSHOT.json` records the source path and SHA-256 of every generated file. `tools/sync_from_woa.py --check` verifies that the public tree matches the recorded snapshot and current source. `tools/verify_repo.py` checks layout, exclusions, and license markers.
