#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate the public uke-woa-repository tree from a read-only WoA checkout.

Only reads WoA/drivers. Writes only below the repository root. The generated
drivers/ and gpl/ trees are disposable; scaffold files are copied verbatim.

Usage:
  python tools/sync_from_woa.py                 # write the tree
  python tools/sync_from_woa.py --check         # compare and exit 1 on drift
  python tools/sync_from_woa.py --woa-root ... --repo-root ...
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import time
from pathlib import Path

SCRIPT = Path(__file__).resolve()
OPENSOURCE = SCRIPT.parents[2]
DEFAULT_WOA = OPENSOURCE.parent / "WoA"
DEFAULT_REPO = OPENSOURCE / "uke-woa-repository"
DEFAULT_SCAFFOLD = OPENSOURCE / "scaffold"

SKIP_DIRS = {"out", "build", "__pycache__", "firmware", "research", ".git"}
SKIP_SUFFIX = {
    ".obj", ".sys", ".cat", ".pdb", ".log", ".tgz", ".zip", ".img",
    ".iso", ".vhdx", ".wim", ".dll", ".exe", ".bin", ".mdt", ".mbn",
    ".tlv", ".elf", ".efi", ".lib", ".exp", ".ilk", ".pch", ".pyc",
}
TEXT_SUFFIX = {
    ".c", ".h", ".cpp", ".hpp", ".asm", ".inc", ".inf", ".py", ".ps1",
    ".md", ".txt", ".json", ".xml", ".patch", ".gitignore", ".gitattributes",
}
DEVICE_SERIAL = os.environ.get("UKE_DEVICE_SERIAL", "")
FORBIDDEN = [
    (re.compile(r"192\.168\.\d+\.\d+"), "private IPv4 address"),
    (re.compile(r"C:\\Users\\", re.I), "user profile path"),
    (re.compile(r"C:\\UKE-PROVISION", re.I), "provisioning path"),
    (re.compile(r"E:\\!PROJECT", re.I), "project absolute path"),
    (re.compile(r"E:\\PadRom", re.I), "ROM absolute path"),
    (re.compile(r"D:\\Tools", re.I), "toolchain absolute path"),
    (re.compile(r"password\s*=\s*['\"]123456", re.I), "documented VM password"),
]
if DEVICE_SERIAL:
    FORBIDDEN.insert(0, (re.compile(re.escape(DEVICE_SERIAL), re.I), "device serial"))


def sanitize_text(text: str) -> str:
    """Remove local absolute paths from comments/docs in the public copy."""
    text = text.replace("E:\\!PROJECT_MIPAD7_WINARM\\WoA\\", "")
    text = text.replace("E:\\!PROJECT_MIPAD7_WINARM\\", "")
    text = re.sub(r"C:\\Users\\[^\\\s]+\\", "", text)
    text = re.sub(r"C:\\UKE-PROVISION\\[^\\\s]*\\?", "", text)
    text = re.sub(r"E:\\PadRom\\[^\\\s]*\\?", "", text)
    text = re.sub(r"[A-Z]:\\[^\s'\"]*python\.exe", "python", text, flags=re.I)
    text = re.sub(r"192\.168\.\d+\.\d+", "192.0.2.1", text)
    if DEVICE_SERIAL:
        text = text.replace(DEVICE_SERIAL, "device")
    return text

VC_RE = re.compile(r'^VC = Path\(r?["\'][^"\']+["\']\)$', re.M)
SDK_RE = re.compile(r'^SDK = Path\(r?["\'][^"\']+["\']\)$', re.M)
WDK_RE = re.compile(r'^(WDK_ROOT|TOOLCHAIN_ROOT) = ROOT\.parents\[1\] / ["\'][^"\']+["\']$', re.M)
SDK_LINE = r'SDK = Path(os.environ.get("UKE_SDK_DIR", r"C:\Program Files (x86)\Windows Kits\10"))'


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_text(path: Path) -> bool:
    return path.suffix.lower() in TEXT_SUFFIX or path.name in (".gitignore", ".gitattributes")


def transform_text(text: str, path: Path) -> tuple[str, bool]:
    """Apply reproducible public-tree transformations. Returns (text, changed)."""
    original = text
    if path.suffix.lower() == ".py":
        text, n1 = VC_RE.subn('VC = Path(os.environ.get("UKE_MSVC_DIR", ""))', text)
        text, n2 = SDK_RE.subn(lambda m: SDK_LINE, text)
        text, n3 = WDK_RE.subn(lambda m: f'{m.group(1)} = Path(os.environ.get("UKE_WDK_ROOT", ""))', text)

        if n1 and "UKE_MSVC_DIR must point" not in text:
            text = text.replace(
                'VC = Path(os.environ.get("UKE_MSVC_DIR", ""))',
                'VC = Path(os.environ.get("UKE_MSVC_DIR", ""))\n'
                'if not VC.is_dir():\n'
                '    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")',
                1,
            )
        if n3 and "UKE_WDK_ROOT must point" not in text:
            # Insert the WDK check after the WDK_X64 assignment.
            m = re.search(r'^(WDK_X64 = .+)$', text, re.M)
            if m:
                root_var = re.search(r'^(WDK_ROOT|TOOLCHAIN_ROOT) = Path', text, re.M)
                root_name = root_var.group(1) if root_var else "WDK_ROOT"
                check = (
                    f"{m.group(1)}\n"
                    f'if not {root_name}.is_dir():\n'
                    f'    raise SystemExit("UKE_WDK_ROOT must point to the extracted WDK toolchain root")'
                )
                text = text[:m.start(1)] + check + text[m.end(1):]
        if n2 and "UKE_MSVC_DIR must point" not in text:
            # build.py without a WDK section still needs the MSVC check.
            text = text.replace(
                'VC = Path(os.environ.get("UKE_MSVC_DIR", ""))',
                'VC = Path(os.environ.get("UKE_MSVC_DIR", ""))\n'
                'if not VC.is_dir():\n'
                '    raise SystemExit("UKE_MSVC_DIR must point to the MSVC toolset directory")',
                1,
            )

        # The public tree adds a generated README; keep the driver's
        # "no stray README" invariant for every other file.
        text = text.replace(
            'readmes = [p for p in ROOT.rglob("*") if p.is_file() and p.name.lower().startswith("readme")]',
            'readmes = [p for p in ROOT.rglob("*") if p.is_file() and p.name.lower().startswith("readme") and p.name != "README.md"]',
        )

    if path.name == "uke_audio_host_test.c":
        old = '    CHECK(f != NULL, "Open real stock fs19xx.fsm");\n'
        new = (
            '    if (f == NULL) {\n'
            '        printf("SKIP real fs19xx.fsm: place it at ../../firmware/fs19xx.fsm to run the stock-preset checks\\n");\n'
            '    }\n'
        )
        text = text.replace(old, new)

    if path.name == "build.py":
        if DEVICE_SERIAL:
            text = text.replace(DEVICE_SERIAL, "device")
    else:
        text = sanitize_text(text)
    return text, text != original


def check_forbidden(dest_rel: str, text: str) -> None:
    for rx, label in FORBIDDEN:
        for m in rx.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            raise SystemExit(f"forbidden {label} at {dest_rel}:{line}")


def iter_include(src_root: Path, entry: str) -> list[Path]:
    p = src_root / entry
    if p.is_file():
        return [p]
    if p.is_dir():
        out = []
        for dirpath, dirnames, filenames in os.walk(p):
            dirnames[:] = sorted(d for d in dirnames if d.lower() not in SKIP_DIRS)
            for name in sorted(filenames):
                f = Path(dirpath) / name
                if f.suffix.lower() in SKIP_SUFFIX:
                    continue
                out.append(f)
        return out
    raise SystemExit(f"missing include path: {p}")


def expected_files(driver: dict, woa_root: Path) -> dict[str, tuple[Path, bool]]:
    """dest_rel -> (source_path, generated_readme)"""
    src_root = woa_root / "drivers" / driver["source"]
    dest_root = driver["dest"]
    result: dict[str, tuple[Path, bool]] = {}
    for entry in driver.get("include", []):
        for path in iter_include(src_root, entry):
            rel = path.relative_to(src_root).as_posix()
            rel = driver.get("rename", {}).get(rel, rel)
            dest_rel = f"{dest_root}/{rel}"
            result[dest_rel] = (path, False)
    # Generate a README for every driver except the one that ships its own.
    if not any(k.endswith("/README.md") for k in result):
        result[f"{dest_root}/README.md"] = (src_root / "README.md", True)
    return result


def render_driver_readme(driver: dict, template: str) -> str:
    ids = ", ".join(f"`{d}`" for d in driver.get("devices", [])) or "n/a"
    txt = template
    replacements = {
        "{{NAME}}": driver["name"],
        "{{STATUS}}": driver["status"],
        "{{LICENSE}}": driver["license"],
        "{{ROLE}}": driver["role"],
        "{{DEVICES}}": ids,
        "{{VERIFIED}}": driver["verified"],
        "{{LIMITS}}": driver["limits"],
        "{{SUMMARY}}": driver["summary"],
        "{{SUMMARY_ZH}}": driver.get("summary_zh", ""),
    }
    for k, v in replacements.items():
        txt = txt.replace(k, v)
    return txt


def render_driver_table(drivers: list[dict], lang: str) -> str:
    if lang == "zh":
        lines = ["| 驱动 | 状态 | 说明 |", "|---|---|---|"]
        for d in drivers:
            lines.append(f"| `{d['name']}` | {d['status']} | {d.get('summary_zh') or d['summary']} |")
    else:
        lines = ["| Driver | Status | Role |", "|---|---|---|"]
        for d in drivers:
            lines.append(f"| `{d['name']}` | {d['status']} | {d['summary']} |")
    lines.append("")
    return "\n".join(lines)


def render_references(refs: list[dict], lang: str, detailed: bool) -> str:
    """Render grouped reference tables for README / notices."""
    lines: list[str] = []
    group_key = "group_zh" if lang == "zh" else "group"
    seen = set()
    for ref in refs:
        group = ref[group_key]
        if group not in seen:
            seen.add(group)
            group_use = ref.get("group_use_zh" if lang == "zh" else "group_use", "")
            lines += ["", f"### {group}", "", f"_{group_use}_", ""]
            if detailed:
                lines += [
                    "| Repository | License | Evidence | Use | Code copied |",
                    "|---|---|---|---|---|",
                ]
            else:
                lines += [
                    "| Repository | License | Use | Code copied |",
                    "|---|---|---|---|",
                ]
        copied = "yes" if ref.get("copied") else "no"
        if lang == "zh":
            copied = "是" if ref.get("copied") else "否"
        repo = ref["repo"]
        url = ref.get("url", "")
        cell = f"[{repo}]({url})" if url else repo
        if detailed:
            lines.append(f"| {cell} | {ref['license']} | {ref['evidence']} | {ref['note']} | {copied} |")
        else:
            lines.append(f"| {cell} | {ref['license']} | {ref['note']} | {copied} |")
    lines.append("")
    return "\n".join(lines)


def render_status_zh(drivers: list[dict], excluded: list[dict]) -> str:
    lines = [
        "[English](../driver-status.md) | 中文",
        "",
        "# 驱动状态",
        "",
        "状态：`ACCEPTED` 已有真机基线验证；`PARTIAL` 部分路径已验证；`DEPLOYED` 已在真机绑定但无专项验收矩阵；`RESEARCHING` 正在研发中的设备无关/核心模块；`OFFLINE` 仅主机/离线验证。",
        "",
        "## 已发布驱动 - MIT",
        "",
        "| 驱动 | 状态 | 说明 | 设备 ID | 验证 |",
        "|---|---|---|---|---|",
    ]
    for d in drivers:
        if d["license"] != "MIT":
            continue
        ids = "<br>".join(f"`{x}`" for x in d.get("devices", [])) or "n/a"
        lines.append(f"| `{d['name']}` | {d['status']} | {d.get('summary_zh') or d['summary']} | {ids} | {d['verified']} |")
    lines += [
        "",
        "## GPL 组件",
        "",
        "| 组件 | 许可证 | 状态 | 说明 | 验证 |",
        "|---|---|---|---|---|",
    ]
    for d in drivers:
        if d["license"] == "MIT":
            continue
        lines.append(f"| `{d['name']}` | {d['license']} | {d['status']} | {d.get('summary_zh') or d['summary']} | {d['verified']} |")
    lines += [
        "",
        "## 首版排除",
        "",
        "| 驱动 | 状态 | 原因 |",
        "|---|---|---|",
    ]
    for d in excluded:
        lines.append(f"| `{d['name']}` | {d['status']} | {d['reason']} |")
    lines.append("")
    return "\n".join(lines)


def render_status(drivers: list[dict], excluded: list[dict], main_license: str) -> str:
    lines = [
        "[中文](zh-CN/driver-status.md) | English",
        "",
        "# Driver status",
        "",
        "Status values: `ACCEPTED` (hardware-verified baseline), `PARTIAL` (some paths verified, some open),",
        "`DEPLOYED` (bound on device, no dedicated acceptance matrix), `RESEARCHING` (in-development core modules), `OFFLINE` (host/offline only).",
        "",
        f"## Published drivers - {main_license}",
        "",
        "| Driver | Status | Role | Device IDs | Verified |",
        "|---|---|---|---|---|",
    ]
    for d in drivers:
        if d["license"] != "MIT":
            continue
        ids = "<br>".join(f"`{x}`" for x in d.get("devices", [])) or "n/a"
        lines.append(f"| `{d['name']}` | {d['status']} | {d['role']} | {ids} | {d['verified']} |")
    lines += [
        "",
        "## GPL component",
        "",
        "| Component | License | Status | Role | Verified |",
        "|---|---|---|---|---|",
    ]
    for d in drivers:
        if d["license"] == "MIT":
            continue
        lines.append(f"| `{d['name']}` | {d['license']} | {d['status']} | {d['role']} | {d['verified']} |")
    lines += [
        "",
        "## Excluded from the first release",
        "",
        "| Driver | Status | Reason |",
        "|---|---|---|",
    ]
    for d in excluded:
        lines.append(f"| `{d['name']}` | {d['status']} | {d['reason']} |")
    lines.append("")
    return "\n".join(lines)


def scaffold_files(scaffold: Path) -> list[Path]:
    result = []
    for name in ("README.md", "README.zh-CN.md", "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_NOTICES.zh-CN.md",
                 "CONTRIBUTING.md", "SECURITY.md", ".gitignore", ".gitattributes", "sonar-project.properties"):
        p = scaffold / name
        if p.is_file():
            result.append(p)
    for sub in (".github", "docs", "docs/zh-CN", "LICENSES", "tools", "manifest"):
        root = scaffold / sub
        if root.is_dir():
            for dirpath, dirnames, filenames in os.walk(root):
                dirnames[:] = sorted(d for d in dirnames if d != "__pycache__")
                for name in sorted(filenames):
                    if name.endswith(".pyc"):
                        continue
                    result.append(Path(dirpath) / name)
    return result


def build_expected(woa: Path, scaffold: Path, manifest: dict, template: str, refs: list[dict]) -> dict[str, tuple[bytes, str]]:
    """dest_rel -> (bytes, source_kind)"""
    expected: dict[str, tuple[bytes, str]] = {}
    for p in scaffold_files(scaffold):
        rel = p.relative_to(scaffold).as_posix()
        if rel.startswith("manifest/"):
            rel = "tools/" + rel
        if p.suffix.lower() in {".md", ".txt"}:
            text = p.read_text(encoding="utf-8")
            text = text.replace("{{REFERENCES_TABLE}}", render_references(refs, "en", False))
            text = text.replace("{{REFERENCES_TABLE_ZH}}", render_references(refs, "zh", False))
            text = text.replace("{{REFERENCES_TABLE_DETAILED}}", render_references(refs, "en", True))
            text = text.replace("{{REFERENCES_TABLE_DETAILED_ZH}}", render_references(refs, "zh", True))
            text = text.replace("{{DRIVER_TABLE}}", render_driver_table(manifest["drivers"], "en"))
            text = text.replace("{{DRIVER_TABLE_ZH}}", render_driver_table(manifest["drivers"], "zh"))
            expected[rel] = (text.encode("utf-8"), f"scaffold:{rel}")
        else:
            expected[rel] = (p.read_bytes(), f"scaffold:{rel}")
    for driver in manifest["drivers"]:
        for dest_rel, (src, generated) in expected_files(driver, woa).items():
            if generated:
                tpl = template
                if driver.get("readme_template"):
                    tpl = (scaffold / driver["readme_template"]).read_text(encoding="utf-8")
                data = render_driver_readme(driver, tpl).encode("utf-8")
                expected[dest_rel] = (data, "generated:README")
                continue
            raw = src.read_bytes()
            if is_text(src):
                decoded = raw.decode("utf-8", "replace").replace("\r\n", "\n").replace("\r", "\n")
                text, _ = transform_text(decoded, src)
                check_forbidden(dest_rel, text)
                data = text.encode("utf-8")
            else:
                data = raw
            expected[dest_rel] = (data, f"woa:{src}")
    expected["docs/driver-status.md"] = (
        render_status(manifest["drivers"], manifest["excluded"], manifest["main_license"]).encode("utf-8"),
        "generated:driver-status",
    )
    expected["docs/zh-CN/driver-status.md"] = (
        render_status_zh(manifest["drivers"], manifest["excluded"]).encode("utf-8"),
        "generated:driver-status-zh",
    )
    return expected


def write_snapshot(repo: Path, expected: dict[str, tuple[bytes, str]], woa: Path) -> None:
    files = []
    for rel in sorted(expected):
        data, source = expected[rel]
        files.append({
            "path": rel,
            "source": source,
            "bytes": len(data),
            "sha256": sha256_bytes(data),
        })
    snap = {
        "generated_at": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "woa_root": str(woa),
        "repo_root": str(repo),
        "file_count": len(files),
        "files": files,
    }
    (repo / "SOURCE-SNAPSHOT.json").write_text(
        json.dumps(snap, indent=2, ensure_ascii=False), encoding="utf-8", newline="\n"
    )


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--woa-root", default=str(DEFAULT_WOA))
    ap.add_argument("--repo-root", default=str(DEFAULT_REPO))
    ap.add_argument("--scaffold-root", default=str(DEFAULT_SCAFFOLD))
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()

    woa = Path(args.woa_root).resolve()
    repo = Path(args.repo_root).resolve()
    scaffold = Path(args.scaffold_root).resolve()
    if not (woa / "drivers").is_dir():
        raise SystemExit(f"WoA root has no drivers/: {woa}")
    if not (scaffold / "manifest" / "drivers.json").is_file():
        raise SystemExit(f"missing manifest: {scaffold / 'manifest' / 'drivers.json'}")

    manifest = json.loads((scaffold / "manifest" / "drivers.json").read_text(encoding="utf-8"))
    refs = json.loads((scaffold / "manifest" / "references.json").read_text(encoding="utf-8"))["references"]
    template = (scaffold / "templates" / "driver-README.md").read_text(encoding="utf-8")
    expected = build_expected(woa, scaffold, manifest, template, refs)

    if args.check:
        problems = []
        for rel, (data, _) in sorted(expected.items()):
            p = repo / rel
            if not p.is_file():
                problems.append(f"missing: {rel}")
            elif p.read_bytes() != data:
                problems.append(f"drift: {rel}")
        for p in sorted(repo.rglob("*")):
            if not p.is_file():
                continue
            rel = p.relative_to(repo).as_posix()
            if rel.startswith(".git/") or rel == "SOURCE-SNAPSHOT.json":
                continue
            if rel not in expected:
                problems.append(f"unexpected: {rel}")
        if problems:
            print("\n".join(problems))
            print(f"CHECK FAILED: {len(problems)} problem(s)")
            return 1
        print(f"CHECK OK: {len(expected)} files")
        return 0

    repo.mkdir(parents=True, exist_ok=True)
    for sub in ("drivers", "gpl"):
        d = repo / sub
        if d.exists():
            shutil.rmtree(d)
    for rel, (data, _) in expected.items():
        p = repo / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
    write_snapshot(repo, expected, woa)
    print(f"wrote {len(expected)} files to {repo}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
