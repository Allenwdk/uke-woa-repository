#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Assemble and verify a Phase 5 release readiness bundle (e.g. v1.0.0-rc1).

Runs all offline governance gates (verify_repo, gen_hw_db, gen_sbom), emits
SPDX 2.3 and CycloneDX 1.5 SBOMs plus a deterministic release-manifest.json
referencing SOURCE-SNAPSHOT.json, platform/sm7675/hw_db.json, and optional
ARM64 WDK build-report.json. Private signing keys are strictly excluded.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
DRIVERS_JSON = REPO / "tools" / "manifest" / "drivers.json"
HW_DB_JSON = REPO / "platform" / "sm7675" / "hw_db.json"
SNAPSHOT_JSON = REPO / "SOURCE-SNAPSHOT.json"


def _validate_output_path(raw_path: str) -> Path:
    resolved = os.path.realpath(raw_path)
    repo_root = os.path.realpath(str(REPO))
    cwd_root = os.path.realpath(os.getcwd())
    tmp_root = os.path.realpath(tempfile.gettempdir())
    runner_env = os.environ.get("RUNNER_TEMP", "").strip()
    runner_root = os.path.realpath(runner_env) if runner_env else ""
    allowed = [repo_root, cwd_root, tmp_root] + ([runner_root] if runner_root else [])
    if not any(resolved == base or resolved.startswith(base + os.sep) for base in allowed):
        raise SystemExit(f"Output path {raw_path!r} is outside allowed workspace/temp directories")
    return Path(resolved)


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def _run_gate(label: str, cmd: list[str]) -> None:
    res = subprocess.run(cmd, cwd=str(REPO), capture_output=True, text=True, check=False)
    if res.returncode != 0:
        detail = (res.stdout + "\n" + res.stderr).strip()
        raise SystemExit(f"[cut_release] GATE FAILED ({label}):\n{detail}")
    print(f"[cut_release] GATE PASS ({label})")


def _git_info() -> tuple[str, bool]:
    sha = "unknown"
    dirty = False
    r1 = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(REPO), capture_output=True, text=True, check=False)
    if r1.returncode == 0 and r1.stdout.strip():
        sha = r1.stdout.strip()
    r2 = subprocess.run(["git", "status", "--porcelain"], cwd=str(REPO), capture_output=True, text=True, check=False)
    if r2.returncode == 0 and r2.stdout.strip():
        dirty = True
    return sha, dirty


def main() -> int:
    ap = argparse.ArgumentParser(description="Validate gates and emit a v1.0.0-rc1 release manifest bundle")
    ap.add_argument("--tag", default="v1.0.0-rc1", help="Release tag name (default: v1.0.0-rc1)")
    ap.add_argument("--out-dir", required=True, help="Output directory for release-manifest.json and SBOMs")
    ap.add_argument("--build-report", default="", help="Optional path to build-report.json from tools/uke_build.py")
    args = ap.parse_args()

    out_dir = _validate_output_path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    spdx_path = out_dir / "uke-woa.spdx.json"
    cdx_path = out_dir / "uke-woa.cdx.json"

    _run_gate("verify_repo", [sys.executable, str(REPO / "tools/verify_repo.py"), "--license-ready"])
    _run_gate("gen_hw_db", [sys.executable, str(REPO / "tools/gen_hw_db.py"), "--check"])
    _run_gate(
        "gen_sbom",
        [
            sys.executable,
            str(REPO / "tools/gen_sbom.py"),
            "--spdx-out",
            str(spdx_path),
            "--cdx-out",
            str(cdx_path),
            "--check",
        ],
    )

    drivers_data = json.loads(DRIVERS_JSON.read_text(encoding="utf-8"))
    drivers = drivers_data["drivers"]
    snapshot = json.loads(SNAPSHOT_JSON.read_text(encoding="utf-8"))
    git_sha, git_dirty = _git_info()

    status_counts: dict[str, int] = {}
    for d in drivers:
        st = d["status"]
        status_counts[st] = status_counts.get(st, 0) + 1

    build_evidence = None
    if args.build_report:
        br_path = _validate_output_path(args.build_report)
        if not br_path.is_file():
            raise SystemExit(f"Build report not found: {br_path}")
        build_evidence = {
            "path": br_path.name,
            "sha256": _sha256(br_path),
            "summary": json.loads(br_path.read_text(encoding="utf-8")).get("toolchain"),
        }

    manifest = {
        "schema": 1,
        "release_tag": args.tag,
        "repository": "https://github.com/MuxYang/uke-woa-repository",
        "git_commit": git_sha,
        "git_dirty": git_dirty,
        "signing_policy": "Maintainer-isolated local test-signing; private keys strictly excluded from CI/agent environments; Microsoft WHQL not required.",
        "independent_tracks": {
            "uke-gpu": "RESEARCHING (tracked independently per P5-W2; never blocks stable BSP release)"
        },
        "digests": {
            "SOURCE-SNAPSHOT.json": _sha256(SNAPSHOT_JSON),
            "platform/sm7675/hw_db.json": _sha256(HW_DB_JSON),
            "uke-woa.spdx.json": _sha256(spdx_path),
            "uke-woa.cdx.json": _sha256(cdx_path),
        },
        "counts": {
            "tracked_source_files": len(snapshot.get("files", [])),
            "components_total": len(drivers),
            "mit_drivers": sum(1 for d in drivers if d["license"] == "MIT"),
            "gpl_components": sum(1 for d in drivers if d["license"] != "MIT"),
            "by_status": status_counts,
        },
        "build_evidence": build_evidence,
        "components": [
            {
                "name": d["name"],
                "dest": d["dest"],
                "license": d["license"],
                "status": d["status"],
                "devices": d.get("devices", []),
            }
            for d in drivers
        ],
    }

    out_manifest = out_dir / "release-manifest.json"
    out_manifest.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"[cut_release] PASS: emitted {out_manifest} (tag={args.tag}, commit={git_sha[:12]}, components={len(drivers)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
