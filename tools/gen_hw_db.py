#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate platform/sm7675/hw_db.json against drivers.json, INFs, and C headers,
and generate/verify drivers/common/include/uke/sm7675_hw_db.h.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
HW_DB_PATH = REPO / "platform" / "sm7675" / "hw_db.json"
MANIFEST_PATH = REPO / "tools" / "manifest" / "drivers.json"
DEFAULT_HEADER_PATH = REPO / "drivers" / "common" / "include" / "uke" / "sm7675_hw_db.h"
VALID_PROVENANCE = {
    "SILICON_VERIFIED",
    "PUBLIC_SPEC",
    "FIRMWARE_EXTRACTED",
    "INFERRED",
    "UNCONFIRMED",
}


def parse_hex(val: str) -> int:
    return int(val, 16)


def parse_inf_ids(inf_path: Path) -> set[str]:
    ids: set[str] = set()
    for line in inf_path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.split(";", 1)[0].strip()
        if not s or "=" not in s:
            continue
        rhs = s.split("=", 1)[1].strip()
        if "," not in rhs:
            continue
        for token in rhs.split(",")[1:]:
            tok = token.strip()
            if tok.upper().startswith(("ACPI\\", "ROOT\\", "UKE\\", "BTHLEDEVICE\\")):
                ids.add(tok.upper())
    return ids


def parse_c_macro_u64(header_path: Path, macro: str) -> int | None:
    pat = re.compile(rf"^\s*#define\s+{re.escape(macro)}\s+(0x[0-9A-Fa-f]+)[uUlL]*\b")
    for line in header_path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = pat.match(line)
        if m:
            return int(m.group(1), 16)
    return None


def render_header(db: dict) -> str:
    lines = [
        "// SPDX-License-Identifier: MIT",
        "/*",
        " * AUTO-GENERATED from platform/sm7675/hw_db.json by tools/gen_hw_db.py.",
        " * Do not edit manually; run `python tools/gen_hw_db.py --write-header`.",
        " */",
        "#pragma once",
        "",
        f"#define UKE_HWDB_CPU_SOCKETS               {int(db['cpu_topology']['sockets'])}U",
        f"#define UKE_HWDB_CPU_CORES                 {int(db['cpu_topology']['cores'])}U",
        f"#define UKE_HWDB_SMBIOS_FALLBACK_MHZ       {int(db['cpu_topology']['smbios_type4']['fallback_mhz'])}U",
        f"#define UKE_HWDB_SMBIOS_LIVE_CLOCKDXE_MHZ  {int(db['cpu_topology']['smbios_type4']['live_clockdxe_mhz'])}U",
        "",
    ]
    for cl in db["cpu_topology"]["clusters"]:
        tag = cl["name"].upper()
        lines.append(f"#define UKE_HWDB_EPSS_{tag}_PHYS          0x{parse_hex(cl['epss_base']):08X}ULL")
        lines.append(f"#define UKE_HWDB_CPU_{tag}_BOOT_MHZ       {int(cl['boot_freq_mhz'])}U")
    lines.append("")
    for blk in db["shared_blocks"]:
        tag = blk["id"].upper()
        lines.append(f"#define UKE_HWDB_{tag}_PHYS          0x{parse_hex(blk['base']):08X}ULL")
        lines.append(f"#define UKE_HWDB_{tag}_SIZE          0x{parse_hex(blk['size']):08X}U")
    lines.append("")
    return "\n".join(lines)


def check_provenance_tree(obj: object, path: str, errors: list[str]) -> None:
    if isinstance(obj, dict):
        prov = obj.get("provenance")
        if prov is not None:
            if prov not in VALID_PROVENANCE:
                errors.append(f"{path}: invalid provenance {prov!r}")
            if obj.get("production") is True and prov == "UNCONFIRMED":
                errors.append(f"{path}: UNCONFIRMED entry forbidden in production path")
        for k, v in obj.items():
            check_provenance_tree(v, f"{path}.{k}", errors)
    elif isinstance(obj, list):
        for i, item in enumerate(obj):
            check_provenance_tree(item, f"{path}[{i}]", errors)


def validate(db: dict, header_path: Path, check_header: bool) -> list[str]:
    errors: list[str] = []
    check_provenance_tree(db, "hw_db", errors)

    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    manifest_by_name = {d["name"]: d for d in manifest["drivers"]}

    # 1. Cross-check shared block physical bases against C headers
    for blk in db.get("shared_blocks", []):
        expected = parse_hex(blk["base"])
        for chk in blk.get("c_header_checks", []):
            hdr = REPO / chk["file"]
            if not hdr.is_file():
                errors.append(f"Missing C header {chk['file']} referenced by {blk['id']}")
                continue
            actual = parse_c_macro_u64(hdr, chk["macro"])
            if actual is None:
                errors.append(f"Macro {chk['macro']} not found in {chk['file']}")
            elif actual != expected:
                errors.append(
                    f"Drift in {chk['file']} {chk['macro']}: header=0x{actual:X} != hw_db=0x{expected:X}"
                )

    # 2. Cross-check every device_binding against INF files AND drivers.json
    seen_infs: set[str] = set()
    for bind in db.get("device_bindings", []):
        drv = bind["driver"]
        inf_rel = bind["inf"]
        seen_infs.add(inf_rel)
        inf_path = REPO / inf_rel
        if not inf_path.is_file():
            errors.append(f"Missing INF {inf_rel} for driver {drv}")
            continue
        inf_ids = parse_inf_ids(inf_path)
        db_ids = {x.upper() for x in bind["ids"]}
        if inf_ids != db_ids:
            errors.append(f"INF/hw_db ID drift for {drv} ({inf_rel}): inf={sorted(inf_ids)} vs hw_db={sorted(db_ids)}")
        if bind.get("companion"):
            continue
        if drv not in manifest_by_name:
            errors.append(f"Driver {drv} in hw_db.json missing from drivers.json")
        else:
            man_ids = {x.upper() for x in manifest_by_name[drv].get("devices", [])}
            if man_ids != db_ids:
                errors.append(f"Manifest/hw_db ID drift for {drv}: manifest={sorted(man_ids)} vs hw_db={sorted(db_ids)}")

    # Ensure every non-out INF in drivers/ is covered by hw_db.json
    repo_infs = {
        p.relative_to(REPO).as_posix()
        for p in (REPO / "drivers").rglob("*.inf")
        if "out" not in p.parts
    }
    uncovered = sorted(repo_infs - seen_infs)
    if uncovered:
        errors.append(f"INF files not tracked in hw_db.json: {uncovered}")

    # 3. Enforce ADR exclusions (e.g. ADR-001 ACPI\UKEI0009 never bound in uke_qup_i2c.inf)
    by_drv_inf = {b["driver"]: REPO / b["inf"] for b in db.get("device_bindings", [])}
    for exc in db.get("adr_exclusions", []):
        if "forbidden_driver" in exc and "device_id" in exc:
            fdrv = exc["forbidden_driver"]
            fid = exc["device_id"].upper()
            if fdrv in by_drv_inf and by_drv_inf[fdrv].is_file():
                if fid in parse_inf_ids(by_drv_inf[fdrv]):
                    errors.append(f"{exc['adr']} VIOLATION: {fid} must not appear in {by_drv_inf[fdrv]}")

    # 4. Verify generated header parity
    if check_header:
        expected_hdr = render_header(db)
        if not header_path.is_file():
            errors.append(f"Generated header missing: {header_path.relative_to(REPO).as_posix()}")
        else:
            actual_hdr = header_path.read_text(encoding="utf-8").replace("\r\n", "\n")
            if actual_hdr != expected_hdr:
                errors.append(
                    f"Generated header drift: {header_path.relative_to(REPO).as_posix()} "
                    "(run `python tools/gen_hw_db.py --write-header`)"
                )

    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description="SM7675 Hardware DB validator & header generator")
    ap.add_argument("--check", action="store_true", help="Validate hw_db.json against INFs, manifest, C headers, and generated header")
    ap.add_argument("--write-header", action="store_true", help="Write drivers/common/include/uke/sm7675_hw_db.h from hw_db.json")
    args = ap.parse_args()

    db = json.loads(HW_DB_PATH.read_text(encoding="utf-8"))
    if args.write_header:
        DEFAULT_HEADER_PATH.parent.mkdir(parents=True, exist_ok=True)
        DEFAULT_HEADER_PATH.write_text(render_header(db), encoding="utf-8", newline="\n")
        print(f"[gen_hw_db] wrote {DEFAULT_HEADER_PATH.relative_to(REPO).as_posix()}")

    if args.check or not args.write_header:
        errors = validate(db, DEFAULT_HEADER_PATH, check_header=True)
        if errors:
            for e in errors:
                print(f"[gen_hw_db] ERROR: {e}", file=sys.stderr)
            return 1
        print(
            f"[gen_hw_db] PASS: {len(db['shared_blocks'])} shared blocks, "
            f"{len(db['device_bindings'])} INFs/manifest bindings, "
            f"{len(db['adr_exclusions'])} ADR exclusions, header parity OK"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
