#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fail if an overlay port has fallen behind vcpkg's own port.

Reads every port configured under vcpkg-configuration.overlay-ports in
vcpkg.json and compares its version against VCPKG_ROOT/ports/<name>/vcpkg.json.
Skips cleanly when VCPKG_ROOT is not set or the checkout has no ports/.
"""

from __future__ import annotations

import json
import os
import re
import sys
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent


@dataclass(frozen=True)
class PortVersion:
    raw: str
    port_version: int
    key: tuple[tuple[int, ...], int, tuple[tuple[int, int | str], ...], int]

    def display(self) -> str:
        return f"{self.raw}#{self.port_version}" if self.port_version else self.raw


@dataclass(frozen=True)
class OverlayCheck:
    name: str
    overlay_rel: str
    overlay: PortVersion
    upstream: PortVersion | None
    behind: bool


def parse_port_version(manifest: Mapping[str, Any]) -> PortVersion:
    """Extracts a comparable version key from a vcpkg.json port manifest."""
    raw: str | None = None
    is_date = False
    for field in ("version", "version-semver", "version-date", "version-string"):
        value = manifest.get(field)
        if value is not None:
            if not isinstance(value, str) or not value.strip():
                raise ValueError(f"invalid {field!r} value: {value!r}")
            raw = value.strip()
            is_date = field == "version-date"
            break
    if raw is None:
        raise ValueError("port manifest has no version field")

    port_ver = manifest.get("port-version", 0)
    if isinstance(port_ver, bool) or not isinstance(port_ver, int) or port_ver < 0:
        raise ValueError(f"invalid 'port-version': {port_ver!r}")

    if is_date or re.fullmatch(r"\d{4}-\d{2}-\d{2}", raw):
        nums = tuple(int(part) for part in raw.split("-"))
        return PortVersion(raw=raw, port_version=port_ver, key=(nums, 1, (), port_ver))

    base, _, pre = raw.partition("-")
    if not re.fullmatch(r"\d+(?:\.\d+)*", base):
        raise ValueError(f"unsupported version format: {raw!r}")
    nums = tuple(int(part) for part in base.split("."))
    pre_tokens: list[tuple[int, int | str]] = []
    if pre:
        for token in re.split(r"[.\-]", pre):
            if token.isdigit():
                pre_tokens.append((0, int(token)))
            else:
                pre_tokens.append((1, token))
    # Stable releases (no prerelease suffix) sort after prereleases.
    stability = 0 if pre else 1
    return PortVersion(raw=raw, port_version=port_ver,
                       key=(nums, stability, tuple(pre_tokens), port_ver))


def overlay_port_dirs(root: Path) -> list[Path]:
    """Returns every overlay port directory configured in root/vcpkg.json."""
    manifest_path = root / "vcpkg.json"
    if not manifest_path.is_file():
        return []
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    config = manifest.get("vcpkg-configuration") or {}
    entries = config.get("overlay-ports") or []
    ports: list[Path] = []
    for entry in entries:
        candidate = (root / entry).resolve()
        if (candidate / "vcpkg.json").is_file():
            ports.append(candidate)
        elif candidate.is_dir():
            for child in sorted(candidate.iterdir()):
                if child.is_dir() and (child / "vcpkg.json").is_file():
                    ports.append(child)
    return ports


def check_overlays(root: Path, vcpkg_root: Path | None) -> list[OverlayCheck]:
    """Compares configured overlay ports under `root` against `vcpkg_root/ports`."""
    if vcpkg_root is None or not (vcpkg_root / "ports").is_dir():
        return []
    results: list[OverlayCheck] = []
    for port_dir in overlay_port_dirs(root):
        overlay_manifest = json.loads((port_dir / "vcpkg.json").read_text(encoding="utf-8"))
        name = str(overlay_manifest.get("name") or port_dir.name)
        overlay_ver = parse_port_version(overlay_manifest)
        try:
            rel = port_dir.resolve().relative_to(root.resolve()).as_posix()
        except ValueError:
            rel = port_dir.as_posix()
        upstream_manifest_path = vcpkg_root / "ports" / name / "vcpkg.json"
        if not upstream_manifest_path.is_file():
            results.append(OverlayCheck(name=name, overlay_rel=rel, overlay=overlay_ver,
                                        upstream=None, behind=False))
            continue
        upstream_manifest = json.loads(upstream_manifest_path.read_text(encoding="utf-8"))
        upstream_ver = parse_port_version(upstream_manifest)
        results.append(OverlayCheck(
            name=name,
            overlay_rel=rel,
            overlay=overlay_ver,
            upstream=upstream_ver,
            behind=overlay_ver.key < upstream_ver.key,
        ))
    return results


def main(root: Path = ROOT, vcpkg_root: Path | None = None) -> int:
    if vcpkg_root is None:
        raw = os.environ.get("VCPKG_ROOT", "").strip()
        vcpkg_root = Path(raw) if raw else None
    if vcpkg_root is None or not (vcpkg_root / "ports").is_dir():
        print("overlays: skipped (VCPKG_ROOT not set or ports/ missing)")
        return 0
    results = check_overlays(root, vcpkg_root)
    if not results:
        print("overlays: no overlay ports configured")
        return 0
    failures = 0
    for item in results:
        if item.upstream is None:
            print(f"[ok  ] {item.overlay_rel}: {item.overlay.display()} (no upstream port)")
        elif item.behind:
            failures += 1
            print(f"[FAIL] {item.overlay_rel}: overlay {item.overlay.display()} is behind "
                  f"vcpkg port {item.upstream.display()}")
        elif item.overlay.key == item.upstream.key:
            print(f"[ok  ] {item.overlay_rel}: {item.overlay.display()} matches vcpkg")
        else:
            print(f"[ok  ] {item.overlay_rel}: {item.overlay.display()} "
                  f"(ahead of vcpkg {item.upstream.display()})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
