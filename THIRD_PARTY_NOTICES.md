[中文](THIRD_PARTY_NOTICES.zh-CN.md) | English

# Third-party notices

This file records third-party repositories and code used by or referenced from this project.

## Repository-level references


### Kernel and platform sources

_Kernel, DT, clock, power, SMMU, audio, camera and GPU behavior reference; no code copied._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [MiCode/Xiaomi_Kernel_OpenSource](https://github.com/MiCode/Xiaomi_Kernel_OpenSource) | GPL-2.0 | SOURCES SRC-01 | uke-v-oss DTS/clock/SCM/GPUCC | no |
| [MiCode/vendor_qcom_opensource_camera-kernel](https://github.com/MiCode/vendor_qcom_opensource_camera-kernel) | GPL-2.0 | SOURCES SRC-12 | camera CSIPHY/CSID/IFE | no |
| [MiCode/vendor_qcom_proprietary_camera-devicetree](https://github.com/MiCode/vendor_qcom_proprietary_camera-devicetree) | Proprietary | SOURCES SRC-11 | camera topology | no |
| [torvalds/linux](https://github.com/torvalds/linux) | GPL-2.0 | LICENSE-MATRIX; SOURCES SRC-04/05 | msm, sound, media, soc/qcom | no |
| [mainlining/linux](https://github.com/mainlining/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [sm7125-mainline/linux](https://github.com/sm7125-mainline/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [sm8450-mainline/linux](https://github.com/sm8450-mainline/linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [alfaonyt/nuwa-mainline](https://github.com/alfaonyt/nuwa-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [index986/sm8750-mainline](https://github.com/index986/sm8750-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [jiganomegsdfdf/aston-mainline](https://github.com/jiganomegsdfdf/aston-mainline) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [jiganomegsdfdf/ubuntu-oneplus-aston](https://github.com/jiganomegsdfdf/ubuntu-oneplus-aston) | GPL-2.0 (not recorded) | not verified | mainline platform reference | no |
| [renhiyama/pagani-kernel](https://github.com/renhiyama/pagani-kernel) | GPL-2.0 (not recorded) | not verified | kernel reference | no |
| [FantomTchi7/kaanapali-mainline-linux](https://github.com/FantomTchi7/kaanapali-mainline-linux) | GPL-2.0 | raw COPYING probe | mainline platform reference | no |
| [MCC45TR/senemos-uke-kernel-mainline](https://github.com/MCC45TR/senemos-uke-kernel-mainline) | MIT (repo) / GPL-2.0 (kernel) | GitHub license API | uke kernel reference | no |
| [MCC45TR/uke-linux](https://github.com/MCC45TR/uke-linux) | MIT (repo) / GPL-2.0 (kernel) | GitHub license API | uke kernel reference | no |
| [MCC45TR/uke-project-aloha](https://github.com/MCC45TR/uke-project-aloha) | MIT | GitHub license API | uke project reference | no |

### Windows on ARM drivers and board ports

_WoA board/driver reference; no code copied._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [AistopGit/windows_oem_samsung_gtaxllte](https://github.com/AistopGit/windows_oem_samsung_gtaxllte) | not recorded | not verified | WoA OEM reference | no |
| [AistopGit/windows_oem_xiaomi_lisa](https://github.com/AistopGit/windows_oem_xiaomi_lisa) | not recorded | not verified | WoA OEM reference | no |
| [AistopGit/windows_oem_xiaomi_nitrogen](https://github.com/AistopGit/windows_oem_xiaomi_nitrogen) | not recorded | not verified | WoA OEM reference | no |
| [Robotix22/windows_silicon_qcom_waipio](https://github.com/Robotix22/windows_silicon_qcom_waipio) | MIT | raw LICENSE.md probe | WoA silicon reference | no |
| [WOA-Project/Project-Croissant](https://github.com/WOA-Project/Project-Croissant) | MIT | GitHub license API | WoA driver reference | no |
| [WOA-Project/Qualcomm-Reference-Drivers](https://github.com/WOA-Project/Qualcomm-Reference-Drivers) | not recorded | not verified | driver reference | no |
| [WOA-Project/windows_qcom_platforms](https://github.com/WOA-Project/windows_qcom_platforms) | MIT | raw LICENSE.md probe | WoA platform reference | no |
| [WOA-Project/windows_silicon_qcom_hana](https://github.com/WOA-Project/windows_silicon_qcom_hana) | MIT | raw LICENSE.md probe | WoA silicon reference | no |
| [WOA-Project/windows_silicon_qcom_kailua](https://github.com/WOA-Project/windows_silicon_qcom_kailua) | MIT | raw LICENSE.md probe | WoA silicon reference | no |
| [edk2-porting/WOA-Drivers](https://github.com/edk2-porting/WOA-Drivers) | not recorded | not verified | WoA driver reference | no |
| [woa-a52s/windows_oem_samsung_a52sxq](https://github.com/woa-a52s/windows_oem_samsung_a52sxq) | not recorded | probe inconclusive | WoA OEM reference | no |
| [woa-cedros/windows_silicon_qcom_cedros](https://github.com/woa-cedros/windows_silicon_qcom_cedros) | not recorded | license API rate limited | WoA silicon reference | no |
| [woa-miatoll/Miatoll-Releases](https://github.com/woa-miatoll/Miatoll-Releases) | not recorded | license API rate limited | release reference | no |
| [woa-vayu/POCOX3Pro-Releases](https://github.com/woa-vayu/POCOX3Pro-Releases) | not recorded | license API rate limited | release reference | no |
| [orhunnx/beyond2lte-uefi](https://github.com/orhunnx/beyond2lte-uefi) | not recorded | not verified | UEFI reference | no |

### Touch, pen, and input

_Touch/pen protocol or driver reference; no code copied unless marked._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [ianchb/xiaomi-sheng-thp](https://github.com/ianchb/xiaomi-sheng-thp) | Apache-2.0 | project NOTICE | vendor nvt_touch_core in gpl/uke-touch-thp | yes |
| [MCC45TR/uke-linux-hardware-support](https://github.com/MCC45TR/uke-linux-hardware-support) | MIT (repo) / GPL-2.0-or-later (files) | project NOTICE | four patches and touch-thp-packet.hpp in gpl/uke-touch-thp | yes |
| [map220v/nt36532e_win](https://github.com/map220v/nt36532e_win) | MIT | GitHub license API | NT36532 protocol comparison | no |
| [edk2-porting/nt36xxx_win](https://github.com/edk2-porting/nt36xxx_win) | MIT | GitHub license API | Novatek touch reference | no |
| [gus33000/FocalTechTouch](https://github.com/gus33000/FocalTechTouch) | MIT | GitHub license API | touch driver reference | no |
| [theR4K/SynapticsTouch](https://github.com/theR4K/SynapticsTouch) | not recorded | not verified | touch driver reference | no |
| [Allenwdk/NativeFocusPenPro](https://github.com/Allenwdk/NativeFocusPenPro) | BSD-2-Clause-Patent | SOURCES SRC-10 | pen report map, CSOT/Tianma edge calibration, and stroke continuity constants (contributed by upstream author under MIT in `drivers/uke-pen`; BSD-2-Clause-Patent text in `LICENSES/BSD-2-Clause-Patent.txt`) | author-contributed (MIT) |
| [Allenwdk/UniXNU-uke](https://github.com/Allenwdk/UniXNU-uke) | BSD-2-Clause-Patent | raw LICENSE probe | uke prior art | no |

### GPU and shader toolchain

_GPU ISA, command stream and shader compiler reference; no code copied in this release._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [mesa/mesa (gitlab.freedesktop.org)](https://gitlab.freedesktop.org/mesa/mesa) | MIT (file-level audit) | SOURCES SRC-06 | freedreno/ir3/a7xx reference | no |
| [llvm/llvm-project](https://github.com/llvm/llvm-project) | Apache-2.0 WITH LLVM-exception | upstream license | shader/toolchain reference | no |

### Tools and libraries

_Build/verification tooling reference; no code copied into drivers._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [Microsoft/vcpkg](https://github.com/Microsoft/vcpkg) | MIT | GitHub license API | build tooling reference | no |
| [PJK/libcbor](https://github.com/PJK/libcbor) | MIT | GitHub license API | CBOR reference | no |
| [Yubico/libfido2](https://github.com/Yubico/libfido2) | BSD-2-Clause | upstream license | security key reference | no |
| [madler/zlib](https://github.com/madler/zlib) | Zlib | upstream license | compression reference | no |
| [PowerShell/Win32-OpenSSH](https://github.com/PowerShell/Win32-OpenSSH) | OpenSSH (BSD-style) | upstream license | image provisioning tool (not in repo) | no |

### Microsoft references

_Sample/toolchain/DDI reference; the MS-PL sample is used only by the excluded display driver._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [microsoft/Windows-driver-samples](https://github.com/microsoft/Windows-driver-samples) | MS-PL | SOURCES SRC-07 | KMDOD sample used by excluded uke-display | no |
| [Microsoft WDK/SDK 10.0.26100.0](https://learn.microsoft.com/windows-hardware/drivers/) | Microsoft EULA | SOURCES SRC-08 | build toolchain and DDI headers | no |
| [Microsoft WDDM documentation](https://learn.microsoft.com/windows-hardware/drivers/) | docs | SOURCES SRC-09 | KMD/UMD architecture reference | no |

### Guides and prior art

_Bring-up guide or prior-art reference; no code copied._

| Repository | License | Evidence | Use | Code copied |
|---|---|---|---|---|
| [Project-Silicium/Guides](https://github.com/Project-Silicium/Guides) | not recorded | not verified | WoA bring-up guide | no |
| [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) | BSD-2-Clause | GitHub license API | UEFI reference | no |
| [erdilS/Port-Windows-11-Xiaomi-Pad-5](https://github.com/erdilS/Port-Windows-11-Xiaomi-Pad-5) | not recorded | not verified | Pad WoA prior art | no |
| [qaz6750/XiaoMi9-Drivers](https://github.com/qaz6750/XiaoMi9-Drivers) | MIT | raw LICENSE.md probe | WoA driver reference | no |


## Included third-party code

### `gpl/uke-touch-thp`

This directory is GPL-3.0-or-later. It combines:

| Component | Origin | License |
|---|---|---|
| `vendor/nvt_touch_core.cpp`, `vendor/nvt_touch_core.hpp` | `ianchb/xiaomi-sheng-thp`, commit `34046210932d654a4c0df0121ecc31c008f8148c` | Apache-2.0 |
| `vendor/touch-thp-packet.hpp`, `vendor/touch-thp-geometry-linux-reference.hpp`, `patches/*.patch` | `MCC45TR/uke-linux-hardware-support`, commit `5e583fe91832e0079e7cd4dbe4dfc684a62902b1` | GPL-2.0-or-later (file-level) |
| `uke_thp_replay.cpp`, local portability changes | This project | GPL-3.0-or-later |

The Apache-2.0 and GPL-2.0-or-later components are compatible with GPL-3.0. The four patch files are kept verbatim; their upstream provenance is recorded here and in `gpl/uke-touch-thp/NOTICE.md`.

### `drivers/`

The MIT drivers contain project-authored code. No third-party source code is copied into this tree. OS interfaces used include WDF, KMDF, GPIOClx, SPB, StorPort, NetAdapterCx/WifiCx, BTHX, VHF, HID, and PortCls. These are Microsoft interfaces, not copied implementations.

## Excluded components

The following components are not in the first release. Their notices apply if they are added later.

| Component | Upstream | License | Note |
|---|---|---|---|
| `uke-display` | Microsoft `Windows-driver-samples` KMDOD, commit `d49bb7d72f3651952b2b6e4ad28d14fe2247eb69` | MS-PL | Keep the MS-PL notice; no trademark use |
| `uke-gpu` compiler | Mesa `freedreno`/`ir3`/`a7xx`, commit `1c3d88375e565ff02b63f9a2b94a340af45f0804` | MIT (file-level audit) | Preserve copyright/license if code is later reused |

## Full license texts

| License | File |
|---|---|
| MIT | `LICENSES/MIT.txt` |
| Apache-2.0 | `LICENSES/Apache-2.0.txt` |
| GPL-2.0 | `LICENSES/GPL-2.0.txt` |
| GPL-3.0 | `LICENSES/GPL-3.0.txt` |
| BSD-2-Clause-Patent | `LICENSES/BSD-2-Clause-Patent.txt` |
| MS-PL | `LICENSES/MS-PL.txt` |

## Notes

- Firmware, calibration, and device-specific blobs are not covered by these licenses and are not distributed.
- Repository-level license detection can miss file-level notices. File-level notices take precedence.
- `not recorded` means the audit did not find a reliable license file or metadata for that repository. It is listed as a behavior reference only.
