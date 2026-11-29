[English](../build.md) | 中文

# 构建

## 主机

| 项 | 版本 |
|---|---|
| 系统 | Windows 10/11 x64 |
| MSVC | 14.51.36231 |
| Windows SDK | 10.0.26100.0 |
| WDK | 10.0.26100.0 |
| Python | 3.11+ |

## 环境变量

| 变量 | 必填 | 内容 |
|---|---|---|
| `UKE_MSVC_DIR` | 是 | MSVC 工具集目录，如 `...\VC\Tools\MSVC\14.51.36231` |
| `UKE_WDK_ROOT` | 是 | 包含 `microsoft.windows.wdk.arm64` 与 `microsoft.windows.wdk.x64` 的目录 |
| `UKE_SDK_DIR` | 否 | Windows Kits 根目录；默认 `C:\Program Files (x86)\Windows Kits\10` |

```powershell
$env:UKE_MSVC_DIR = "C:\path\to\VC\Tools\MSVC\14.51.36231"
$env:UKE_WDK_ROOT = "C:\path\to\wdk-toolchain"
$env:UKE_SDK_DIR  = "C:\Program Files (x86)\Windows Kits\10"  # 可选
```

## 单驱动构建

```powershell
cd drivers/uke-gpio
python build.py
```

输出：

| 路径 | 内容 |
|---|---|
| `out/x64/` | host test 可执行文件与日志 |
| `out/arm64/` | ARM64 驱动二进制 |
| `out/pkg/` | INF、SYS、CAT |

host test 通过时输出 `UKE_<NAME>_HOST_TEST=PASS (...)`；失败时非零退出。

## 工具链布局

```text
<UKE_WDK_ROOT>/
  microsoft.windows.wdk.arm64/c/
  microsoft.windows.wdk.x64/c/
```

`build.py` 使用 x64 WDK 树中的 `Inf2Cat.exe` 与 `infverif.exe`。

## 签名

仓库不包含签名密钥或证书。真机包使用私有诊断证书，仓库不分发。

安装到测试设备：

1. 用自己的测试证书签名 SYS 与 CAT。
2. 将证书加入测试设备的 `ROOT` 与 `TrustedPublisher`。
3. 启用测试签名。
4. 安装 INF。

不要把项目诊断证书用于公开版本。

## 可重复性

`SOURCE-SNAPSHOT.json` 记录每个生成文件的源路径与 SHA-256。`tools/sync_from_woa.py --check` 校验发布树与快照/当前源码一致；`tools/verify_repo.py` 校验布局、排除项与许可证标记。
