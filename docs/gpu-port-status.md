[中文](zh-CN/gpu-port-status.md) | English

# External Adreno 732 GPU port status

> **Scope boundary:** This page records verification of an **external** WDDM 2.7
> GPU driver port. It is not part of the MIT `drivers/uke-gpu` tree, which remains
> a device-independent core with `OFFLINE` verification only. No AGPL-3.0-or-later
> source, Qualcomm firmware, calibration data, device serials, or prebuilt images
> are copied into this repository.

## Status

| Item | Value |
|---|---|
| Verification label | `LIVE` (external port) / `OFFLINE` (in-repo `uke-gpu` core) |
| Device | Xiaomi Pad 7 (`uke`), Qualcomm SM7675 |
| GPU | Adreno 732 |
| OS | Windows 11 ARM64, build 26300 |
| Device node | `ACPI\QCOM0732\0` (GPU0), PnP status OK |
| Verified | 2026-12-08 |

## Live evidence

- The external WDDM 2.7 miniport binds to `ACPI\QCOM0732\0` and reports
  `Adreno 732 READY (CHIP_ID=43030b00 CB0(split-TTBR0/TTBR1)+CB2+GMU+SQE+ZAP hw_rings=4 preempt=on ...)`.
- ZAP/PAS authentication completed: `PAS_INIT_IMAGE`, `PAS_MEM_SETUP` and
  `PAS_AUTH_RESET` all returned zero status.
- DWM composes through the hardware path. MDP zero-copy direct scanout was
  observed on a 3200x2136 panel with a continuously increasing flip counter.
- A native ARM64 D3D11 stress scene (4096 instanced cubes, 1600x1000, feature
  level 11_1) rendered at 120 fps with vsync locked to the panel refresh and
  approximately 205 fps with vsync disabled. A readback of the rendered frame
  confirmed correct geometry, shading and depth.
- The GMU power counter reported 21-66% busy while the GPU clock scaled up to
  950 MHz and the temperature reached 48 C.

## Known limitation

Task Manager's `GPU Engine` utilization remains 0% for this port. The user-mode
submission path uses the MSM escape channel and writes directly to the CP ring,
bypassing the WDDM scheduler; dxgkrnl therefore never accumulates per-node
running time. GPU load must be read from the driver's GMU power counter instead.
This is a reporting limitation, not an idle GPU.

The in-repo `uke-gpu` modules are unchanged by this report: they stay at
`RESEARCHING` / `OFFLINE`, with the host-test result documented in
[`drivers/uke-gpu/README.md`](../drivers/uke-gpu/README.md).

## Reproducing it

The port is buildable from the external repository. It is not a drop-in package:
the firmware blobs and four service parameters are required, and the boot image must
expose the `ACPI\QCOM0732\0` node.

| Step | What to do |
|---|---|
| Build | `powershell -File scripts/build_kmd_arm64.ps1 -OutDir out -Sign -CertThumbprint <SHA1>` |
| Firmware | Stage `gen71100_gmu.bin`, `gen71100_sqe.fw`, `gen71100_zap.mbn` under `C:\Windows\System32\drivers\adreno732\` |
| Parameters | `DisableHw3D=0`, `HwStopAt=0`, `SmcSkipFid=0x42002801`, `SmcSkipFid2=0` |
| ACPI | Boot image with the GPU0 node; without it the driver never loads |

The firmware is Qualcomm material extracted from the device and is intentionally not
distributed. A missing SQE image or an unimplemented platform SMC FID without
`SmcSkipFid` produces a driver that builds and installs but leaves the GPU down.
3D user-mode libraries (`vulkan_freedreno.dll`, `adreno740_ogl.dll`,
`adreno740_d3d11umd.dll`, `adreno740_d3d12umd.dll`) are built from the companion
AGPL-3.0-or-later SharkyWoA UMD repositories. The full procedure, including the
`armasm64` requirement for the SMCCC call, is documented in
[`MuxYang/uke-woa-adreno732`](https://github.com/MuxYang/uke-woa-adreno732).

## External source

The working port is maintained outside this repository under
`AGPL-3.0-or-later` at
[`MuxYang/uke-woa-adreno732`](https://github.com/MuxYang/uke-woa-adreno732)
(forked from [`Allenwdk/Adreno740-KMD`](https://github.com/Allenwdk/Adreno740-KMD)
and upstream [`SharkyWoA/Adreno740-KMD`](https://github.com/SharkyWoA/Adreno740-KMD));
see also the external companion links in the repository READMEs and
[`references.md`](references.md). The GMU, SQE and ZAP firmware blobs are
user-extracted from the device and are not distributed here.

## 中文摘要

外部 Adreno 732 WDDM 2.7 驱动移植已在小米平板 7（SM7675，Windows 11 ARM64 build 26300）上完成真机验证：GPU0 节点 `ACPI\QCOM0732\0` 状态正常，ZAP/PAS 认证通过，GMU+SQE+ZAP 全部就绪，DWM 走硬件合成与 MDP 零拷贝直出；4096 实例立方体的 D3D11 压测在 120Hz 面板下锁 120fps，关垂直同步约 205fps。任务管理器 GPU 占用率显示 0% 是因为提交走 escape 直写 CP ring、绕开 WDDM 调度器，属于统计口径限制。本仓库内的 MIT `uke-gpu` 核心模块仍然是 `RESEARCHING` / `OFFLINE`，没有引入外部 AGPL 代码或固件。
