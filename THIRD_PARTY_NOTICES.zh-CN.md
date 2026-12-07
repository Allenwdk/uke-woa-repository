[English](THIRD_PARTY_NOTICES.md) | 中文

# 第三方声明

本文件记录本项目使用或参考的第三方仓库与代码。

## 参考仓库


### 内核与平台源码

_内核、DT、时钟、电源、SMMU、音频、相机与 GPU 行为参考；未复制代码。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [MiCode/Xiaomi_Kernel_OpenSource](https://github.com/MiCode/Xiaomi_Kernel_OpenSource) | GPL-2.0 | SOURCES SRC-01 | uke-v-oss DTS/clock/SCM/GPUCC | 否 |
| [MiCode/vendor_qcom_opensource_camera-kernel](https://github.com/MiCode/vendor_qcom_opensource_camera-kernel) | GPL-2.0 | SOURCES SRC-12 | camera CSIPHY/CSID/IFE | 否 |
| [MiCode/vendor_qcom_proprietary_camera-devicetree](https://github.com/MiCode/vendor_qcom_proprietary_camera-devicetree) | Proprietary | SOURCES SRC-11 | camera topology | 否 |
| [torvalds/linux](https://github.com/torvalds/linux) | GPL-2.0 | LICENSE-MATRIX; SOURCES SRC-04/05 | msm, sound, media, soc/qcom | 否 |
| [mainlining/linux](https://github.com/mainlining/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [sm7125-mainline/linux](https://github.com/sm7125-mainline/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [sm8450-mainline/linux](https://github.com/sm8450-mainline/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [alfaonyt/nuwa-mainline](https://github.com/alfaonyt/nuwa-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [index986/sm8750-mainline](https://github.com/index986/sm8750-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [jiganomegsdfdf/aston-mainline](https://github.com/jiganomegsdfdf/aston-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [jiganomegsdfdf/ubuntu-oneplus-aston](https://github.com/jiganomegsdfdf/ubuntu-oneplus-aston) | GPL-2.0 (not recorded) | not verified | mainline platform reference | 否 |
| [renhiyama/pagani-kernel](https://github.com/renhiyama/pagani-kernel) | GPL-2.0 (not recorded) | not verified | kernel reference | 否 |
| [FantomTchi7/kaanapali-mainline-linux](https://github.com/FantomTchi7/kaanapali-mainline-linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | 否 |
| [MCC45TR/senemos-uke-kernel-mainline](https://github.com/MCC45TR/senemos-uke-kernel-mainline) | MIT (repo) / GPL-2.0 (kernel) | GitHub license API | uke kernel reference | 否 |
| [MCC45TR/uke-linux](https://github.com/MCC45TR/uke-linux) | MIT (repo) / GPL-2.0 (kernel) | GitHub license API | uke kernel reference | 否 |
| [MCC45TR/uke-project-aloha](https://github.com/MCC45TR/uke-project-aloha) | MIT | GitHub license API | uke project reference | 否 |

### Windows on ARM 驱动与板级移植

_WoA 板级/驱动参考；未复制代码。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [AistopGit/windows_oem_samsung_gtaxllte](https://github.com/AistopGit/windows_oem_samsung_gtaxllte) | not recorded | not verified | WoA OEM reference | 否 |
| [AistopGit/windows_oem_xiaomi_lisa](https://github.com/AistopGit/windows_oem_xiaomi_lisa) | not recorded | not verified | WoA OEM reference | 否 |
| [AistopGit/windows_oem_xiaomi_nitrogen](https://github.com/AistopGit/windows_oem_xiaomi_nitrogen) | not recorded | not verified | WoA OEM reference | 否 |
| [Robotix22/windows_silicon_qcom_waipio](https://github.com/Robotix22/windows_silicon_qcom_waipio) | MIT | raw LICENSE.md probe | WoA silicon reference | 否 |
| [WOA-Project/Project-Croissant](https://github.com/WOA-Project/Project-Croissant) | MIT | GitHub license API | WoA driver reference | 否 |
| [WOA-Project/Qualcomm-Reference-Drivers](https://github.com/WOA-Project/Qualcomm-Reference-Drivers) | not recorded | not verified | driver reference | 否 |
| [WOA-Project/windows_qcom_platforms](https://github.com/WOA-Project/windows_qcom_platforms) | MIT | raw LICENSE.md probe | WoA platform reference | 否 |
| [WOA-Project/windows_silicon_qcom_hana](https://github.com/WOA-Project/windows_silicon_qcom_hana) | MIT | raw LICENSE.md probe | WoA silicon reference | 否 |
| [WOA-Project/windows_silicon_qcom_kailua](https://github.com/WOA-Project/windows_silicon_qcom_kailua) | MIT | raw LICENSE.md probe | WoA silicon reference | 否 |
| [edk2-porting/WOA-Drivers](https://github.com/edk2-porting/WOA-Drivers) | not recorded | not verified | WoA driver reference | 否 |
| [woa-a52s/windows_oem_samsung_a52sxq](https://github.com/woa-a52s/windows_oem_samsung_a52sxq) | not recorded | probe inconclusive | WoA OEM reference | 否 |
| [woa-cedros/windows_silicon_qcom_cedros](https://github.com/woa-cedros/windows_silicon_qcom_cedros) | not recorded | license API rate limited | WoA silicon reference | 否 |
| [woa-miatoll/Miatoll-Releases](https://github.com/woa-miatoll/Miatoll-Releases) | not recorded | license API rate limited | release reference | 否 |
| [woa-vayu/POCOX3Pro-Releases](https://github.com/woa-vayu/POCOX3Pro-Releases) | not recorded | license API rate limited | release reference | 否 |
| [orhunnx/beyond2lte-uefi](https://github.com/orhunnx/beyond2lte-uefi) | not recorded | not verified | UEFI reference | 否 |

### 触摸、笔与输入

_触摸/笔协议或驱动参考；除标注外未复制代码。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [ianchb/xiaomi-sheng-thp](https://github.com/ianchb/xiaomi-sheng-thp) | Apache-2.0 | project NOTICE | vendor nvt_touch_core in gpl/uke-touch-thp | 是 |
| [MCC45TR/uke-linux-hardware-support](https://github.com/MCC45TR/uke-linux-hardware-support) | MIT (repo) / GPL-2.0-or-later (files) | project NOTICE | four patches and touch-thp-packet.hpp in gpl/uke-touch-thp | 是 |
| [map220v/nt36532e_win](https://github.com/map220v/nt36532e_win) | MIT | GitHub license API | NT36532 protocol comparison | 否 |
| [edk2-porting/nt36xxx_win](https://github.com/edk2-porting/nt36xxx_win) | MIT | GitHub license API | Novatek touch reference | 否 |
| [gus33000/FocalTechTouch](https://github.com/gus33000/FocalTechTouch) | MIT | GitHub license API | touch driver reference | 否 |
| [theR4K/SynapticsTouch](https://github.com/theR4K/SynapticsTouch) | not recorded | not verified | touch driver reference | 否 |
| [Allenwdk/NativeFocusPenPro](https://github.com/Allenwdk/NativeFocusPenPro) | BSD-2-Clause-Patent | SOURCES SRC-10 | 笔报告描述符、CSOT/Tianma 边缘校准与笔迹连续性常量参考（由上游原作者以 MIT 协议贡献至 `drivers/uke-pen`；BSD-2-Clause-Patent 原文见 `LICENSES/BSD-2-Clause-Patent.txt`） | 原作者 MIT 贡献 |
| [Allenwdk/UniXNU-uke](https://github.com/Allenwdk/UniXNU-uke) | BSD-2-Clause-Patent | raw LICENSE probe | uke prior art | 否 |

### GPU 与着色器工具链

_GPU ISA、命令流与着色器编译器参考；本版本未复制代码。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [mesa/mesa (gitlab.freedesktop.org)](https://gitlab.freedesktop.org/mesa/mesa) | MIT (file-level audit) | SOURCES SRC-06 | freedreno/ir3/a7xx reference | 否 |
| [llvm/llvm-project](https://github.com/llvm/llvm-project) | Apache-2.0 WITH LLVM-exception | upstream license | shader/toolchain reference | 否 |

### 工具与库

_构建/验证工具参考；未复制进驱动。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [Microsoft/vcpkg](https://github.com/Microsoft/vcpkg) | MIT | GitHub license API | build tooling reference | 否 |
| [PJK/libcbor](https://github.com/PJK/libcbor) | MIT | GitHub license API | CBOR reference | 否 |
| [Yubico/libfido2](https://github.com/Yubico/libfido2) | BSD-2-Clause | upstream license | security key reference | 否 |
| [madler/zlib](https://github.com/madler/zlib) | Zlib | upstream license | compression reference | 否 |
| [PowerShell/Win32-OpenSSH](https://github.com/PowerShell/Win32-OpenSSH) | OpenSSH (BSD-style) | upstream license | image provisioning tool (not in repo) | 否 |

### Microsoft 参考

_示例/工具链/DDI 参考；MS-PL 示例仅用于已排除的显示驱动。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [microsoft/Windows-driver-samples](https://github.com/microsoft/Windows-driver-samples) | MS-PL | SOURCES SRC-07 | KMDOD sample used by excluded uke-display | 否 |
| [Microsoft WDK/SDK 10.0.26100.0](https://learn.microsoft.com/windows-hardware/drivers/) | Microsoft EULA | SOURCES SRC-08 | build toolchain and DDI headers | 否 |
| [Microsoft WDDM documentation](https://learn.microsoft.com/windows-hardware/drivers/) | docs | SOURCES SRC-09 | KMD/UMD architecture reference | 否 |

### 指南与先例

_Bring-up 指南或先例参考；未复制代码。_

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [Project-Silicium/Guides](https://github.com/Project-Silicium/Guides) | not recorded | not verified | WoA bring-up guide | 否 |
| [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) | BSD-2-Clause | GitHub license API | UEFI reference | 否 |
| [erdilS/Port-Windows-11-Xiaomi-Pad-5](https://github.com/erdilS/Port-Windows-11-Xiaomi-Pad-5) | not recorded | not verified | Pad WoA prior art | 否 |
| [qaz6750/XiaoMi9-Drivers](https://github.com/qaz6750/XiaoMi9-Drivers) | MIT | raw LICENSE.md probe | WoA driver reference | 否 |


## 包含的上游代码

### `gpl/uke-touch-thp`

该目录整体为 GPL-3.0-or-later，组合了：

| 组件 | 来源 | 许可证 |
|---|---|---|
| `vendor/nvt_touch_core.cpp`、`vendor/nvt_touch_core.hpp` | `ianchb/xiaomi-sheng-thp`，commit `34046210932d654a4c0df0121ecc31c008f8148c` | Apache-2.0 |
| `vendor/touch-thp-packet.hpp`、`vendor/touch-thp-geometry-linux-reference.hpp`、`patches/*.patch` | `MCC45TR/uke-linux-hardware-support`，commit `5e583fe91832e0079e7cd4dbe4dfc684a62902b1` | GPL-2.0-or-later（文件级） |
| `uke_thp_replay.cpp`、本地移植修改 | 本项目 | GPL-3.0-or-later |

Apache-2.0 与 GPL-2.0-or-later 组件与 GPL-3.0 兼容。四个 patch 保持原文；上游归因见本文件与 `gpl/uke-touch-thp/NOTICE.md`。

### `drivers/`

MIT 驱动为本项目自研代码，未复制第三方源码。使用的系统接口包括 WDF、KMDF、GPIOClx、SPB、StorPort、NetAdapterCx/WifiCx、BTHX、VHF、HID 与 PortCls；这些是 Microsoft 接口，不是复制实现。

## 未包含的组件

以下组件不在首版。若后续加入，适用其声明。

| 组件 | 上游 | 许可证 | 说明 |
|---|---|---|---|
| `uke-display` | Microsoft `Windows-driver-samples` KMDOD，commit `d49bb7d72f3651952b2b6e4ad28d14fe2247eb69` | MS-PL | 保留 MS-PL 声明；不使用商标 |
| `uke-gpu` 编译器 | Mesa `freedreno`/`ir3`/`a7xx`，commit `1c3d88375e565ff02b63f9a2b94a340af45f0804` | MIT（文件级审计） | 若后续复用，保留版权/许可证 |

## 许可证全文

| 许可证 | 文件 |
|---|---|
| MIT | `LICENSES/MIT.txt` |
| Apache-2.0 | `LICENSES/Apache-2.0.txt` |
| GPL-2.0 | `LICENSES/GPL-2.0.txt` |
| GPL-3.0 | `LICENSES/GPL-3.0.txt` |
| BSD-2-Clause-Patent | `LICENSES/BSD-2-Clause-Patent.txt` |
| MS-PL | `LICENSES/MS-PL.txt` |

## 说明

- 固件、校准与设备相关二进制不属于上述许可证范围，且不在本仓库分发。
- 仓库级许可证检测可能漏掉文件级声明；以文件级声明为准。
- `not recorded` 表示审计未找到可靠的许可证文件或元数据；该仓库仅作行为参考。
