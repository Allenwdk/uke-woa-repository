[English](../gpu-port-status.md) | 中文

# 外部 Adreno 732 GPU 移植状态

> **范围边界：** 本页记录的是**外部** WDDM 2.7 GPU 驱动移植的验证情况，不属于本仓库 MIT 许可的 `drivers/uke-gpu` 树。仓库内的核心模块仍为与设备无关的 `OFFLINE` 验证状态。本页不引入任何 AGPL-3.0-or-later 源码、高通固件、校准数据、设备序列号或预编译镜像。

## 状态

| 项目 | 值 |
|---|---|
| 验证标签 | `LIVE`（外部移植）/ `OFFLINE`（仓库内 `uke-gpu` 核心） |
| 设备 | 小米平板 7（`uke`），高通 SM7675 |
| GPU | Adreno 732 |
| 系统 | Windows 11 ARM64，build 26300 |
| 设备节点 | `ACPI\QCOM0732\0`（GPU0），PnP 状态正常 |
| 验证日期 | 2026-12-08 |

## 真机证据

- 外部 WDDM 2.7 miniport 成功绑定到 `ACPI\QCOM0732\0`，并报告
  `Adreno 732 READY (CHIP_ID=43030b00 CB0(split-TTBR0/TTBR1)+CB2+GMU+SQE+ZAP hw_rings=4 preempt=on ...)`。
- ZAP/PAS 认证完成：`PAS_INIT_IMAGE`、`PAS_MEM_SETUP`、`PAS_AUTH_RESET` 均返回零状态。
- DWM 通过硬件路径合成；在 3200x2136 面板上观察到 MDP 零拷贝直出，翻转计数持续增长。
- 原生 ARM64 D3D11 压力场景（4096 实例立方体，1600x1000，特性级别 11_1）在垂直同步锁定面板刷新时达到 120fps，关闭垂直同步约 205fps。回读渲染帧确认几何、明暗与深度均正确。
- GPU 工作期间 GMU 功耗计数器报告 21-66% 负载，GPU 频率升到 950MHz，温度达到 48 摄氏度。

## 已知限制

该移植的任务管理器 `GPU Engine` 占用率仍为 0%。用户态提交走 MSM escape 通道并直接写 CP ring，绕开了 WDDM 调度器，dxgkrnl 因此不会累计每节点运行时间。GPU 负载需从驱动的 GMU 功耗计数器读取。这是统计口径限制，不代表 GPU 空闲。

本仓库内的 `uke-gpu` 模块不受本报告影响，仍为 `RESEARCHING` / `OFFLINE`，其 host 测试结果见
[`drivers/uke-gpu/README.md`](../drivers/uke-gpu/README.md)。

## 外部源码

可工作的移植在仓库外以 `AGPL-3.0-or-later` 维护于独立伴生仓库
[`MuxYang/uke-woa-adreno732`](https://github.com/MuxYang/uke-woa-adreno732)（fork 自
[`Allenwdk/Adreno740-KMD`](https://github.com/Allenwdk/Adreno740-KMD) 与上游
[`SharkyWoA/Adreno740-KMD`](https://github.com/SharkyWoA/Adreno740-KMD)，配套 3D UMD 来自 SharkyWoA 上游仓库），详见仓库 README 中的配套仓库链接及
[`references.md`](references.md)。GMU、SQE、ZAP 固件由用户从本机提取，不在此分发。
