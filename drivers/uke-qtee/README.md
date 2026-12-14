# uke-qtee

**Status:** `ACCEPTED`  
**License:** MIT  
**Role:** Standalone QTEE / Mink SMCInvoke transport driver  
**Device IDs:** `ACPI\UKEQTEE0`, `ROOT\UKE_QTEE`

## Verification

### S4 lifecycle in 1.0.0.6

The restored OS image can contain cached application handles from the
previous secure environment. On the Pad, 1.0.0.5 returned `-92` at keyboard
authentication step 2 after S4 even with a complete MCU upload.

The IOCTL and kernel interface paths share a rundown gate. D0 exit closes
the gate, drains users and retires applications, listeners and shared
memory bindings. Open RAM file descriptors expire while file contents
survive. The first request in the next D0 recreates the session. PnP
still owns the backing allocations.

With the keyboard attached, compare `QteeD0Count`, `QteeSessionStarts`
and `QteeSessionStops` under `Parameters\Diag` before and after S4.
Each full cycle should add one entry, one session start and one stop.
Verify the keyboard completed step 5 and check that the counters stay
stable at idle. The host suite includes descriptor closure and reopening
across a session boundary.

With uke-kbd 1.0.0.29, one boot and two S4 resumes produced three
session starts and two stops on Pad 7. All three keyboard authentication
exchanges reached step 5 with no failed attempts.

### Earlier verification

v1.0.0.4: 52/52 host tests pass; ARM64 KMDF 1.33 `/W4 /WX` + InfVerif pass; live-verified on Pad 7 (SM7675) with lazy zero-SMC boot, stale UEFI RPMB `0x2000` deregistration, read-only UFS WLUN `0xC4` RPMB listener (`0x2000`), RAM VFS `FILE_SERVICE` (`0x000A`), `devauth` `0x2008`/`0x2003` (`"00000002"`)/`0x2020` (`TaSt=0`), and `uke-kbd` 5-step mutual auth (`LastAuthStep=5`, `AuthSuccessCount=7`).

## Limits

Requires user-supplied QTEE TA images (such as `devauth.mbn`) placed in `%SystemRoot%\System32\drivers\uke_qtee\`; firmware is not in this repository. The RPMB listener (`0x2000`) is strictly read-only (blocks RPMB write and key-program frames), and `FILE_SERVICE` (`0x000A`) is RAM-backed with zero NTFS writes.

## Build

Prerequisites: MSVC 14.51, WDK/SDK 10.0.26100, Python 3.11+.

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_WDK_ROOT = "C:\path\to\wdk-toolchain"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # optional
python build.py
```

Outputs: `out/host` (host tests), `out/arm64` (driver), `out/pkg` (INF/CAT).

## Scope

Standalone SM7675 Qualcomm QTEE / Mink SMCInvoke transport driver exposing serialized TA session management via device interface IOCTLs (`GUID_DEVINTERFACE_UKE_QTEE`) and kernel `QUERY_INTERFACE` (`GUID_UKE_QTEE_INTERFACE`), reusable by `uke-kbd` and future TA clients.

## 中文摘要

独立可复用的 SM7675 Qualcomm QTEE / Mink SMCInvoke 传输驱动，支持零 SMC 安全启动、只读 RPMB（`0x2000`）与内存态 `FILE_SERVICE`（`0x000A`）监听器，供 `uke-kbd` 及后续 TA 客户端共享调用。
