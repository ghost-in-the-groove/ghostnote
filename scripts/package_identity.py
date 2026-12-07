#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Record each packaged artifact's identity alongside its check results.

Writes a JSON summary (`package-identity.json`) containing the source version,
host system and processor, and for every packaged artifact its filename, byte
size and SHA-256 digest (`docs/roadmap.md`, `docs/lab-study.md` section 5).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import sys
from collections.abc import Sequence
from pathlib import Path
from typing import Any

import release

ROOT = Path(__file__).resolve().parent.parent
PACKAGE_EXTENSIONS = (".zip", ".msi", ".dmg", ".tar.gz", ".appimage")
DEFAULT_IDENTITY_FILE = "package-identity.json"


def sha256_file(path: Path) -> str:
    """Returns the lowercase SHA-256 hex digest of `path`."""
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def is_package_artifact(path: Path) -> bool:
    """True when `path` is a packaged Ghostnote archive or installer file."""
    return (
        path.is_file()
        and path.name.startswith("Ghostnote-")
        and path.name.lower().endswith(PACKAGE_EXTENSIONS)
    )


def host_identity(*, system: str | None = None, processor: str | None = None) -> tuple[str, str]:
    """Returns `(system, processor)` describing the host running the check."""
    resolved_system = system or platform.platform()
    resolved_processor = processor or platform.processor() or platform.machine()
    return resolved_system, resolved_processor


def verify_sidecar_sha256(path: Path, digest: str) -> None:
    """Verifies `<path>.sha256` matches `digest` when the sidecar file exists."""
    sidecar = path.with_name(path.name + ".sha256")
    if not sidecar.is_file():
        return
    tokens = sidecar.read_text(encoding="utf-8").strip().split()
    if not tokens:
        raise ValueError(f"{sidecar} is empty")
    recorded = tokens[0].lower()
    if recorded != digest.lower():
        raise ValueError(f"{sidecar} records {recorded}, expected {digest}")


def artifact_identity(
    path: Path,
    *,
    version: str,
    system: str | None = None,
    processor: str | None = None,
) -> dict[str, Any]:
    """Computes the identity record for a single packaged artifact."""
    resolved_system, resolved_processor = host_identity(system=system, processor=processor)
    digest = sha256_file(path)
    verify_sidecar_sha256(path, digest)
    return {
        "version": version,
        "system": resolved_system,
        "processor": resolved_processor,
        "artifact": path.name,
        "size_bytes": path.stat().st_size,
        "sha256": digest,
    }


def collect_package_identities(
    out_dir: Path,
    *,
    version: str,
    system: str | None = None,
    processor: str | None = None,
    checks: Sequence[dict[str, Any]] | None = None,
) -> dict[str, Any]:
    """Builds the JSON identity document for all artifacts under `out_dir`."""
    resolved_system, resolved_processor = host_identity(system=system, processor=processor)
    artifacts = [
        artifact_identity(
            path,
            version=version,
            system=resolved_system,
            processor=resolved_processor,
        )
        for path in sorted(out_dir.iterdir(), key=lambda p: p.name)
        if is_package_artifact(path)
    ]
    if not artifacts:
        raise FileNotFoundError(f"no packaged Ghostnote artifacts found in {out_dir}")
    return {
        "version": version,
        "system": resolved_system,
        "processor": resolved_processor,
        "artifacts": artifacts,
        "checks": list(checks or []),
    }


def write_package_identity(
    out_dir: Path,
    *,
    version: str,
    output_path: Path | None = None,
    system: str | None = None,
    processor: str | None = None,
    checks: Sequence[dict[str, Any]] | None = None,
) -> Path:
    """Computes and writes `package-identity.json` in `out_dir` (or `output_path`)."""
    data = collect_package_identities(
        out_dir,
        version=version,
        system=system,
        processor=processor,
        checks=checks,
    )
    target = output_path or (out_dir / DEFAULT_IDENTITY_FILE)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return target


def record_check_result(
    identity_path: Path,
    check: dict[str, Any],
    *,
    out_dir: Path | None = None,
    version: str | None = None,
) -> dict[str, Any]:
    """Appends or updates a named check result inside `identity_path`."""
    if identity_path.is_file():
        data = json.loads(identity_path.read_text(encoding="utf-8"))
    else:
        resolved_out = out_dir or identity_path.parent
        resolved_version = version or release.sources_version(ROOT)
        data = collect_package_identities(resolved_out, version=resolved_version)
    checks = [entry for entry in data.get("checks", []) if entry.get("name") != check.get("name")]
    checks.append(dict(check))
    data["checks"] = checks
    identity_path.parent.mkdir(parents=True, exist_ok=True)
    identity_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    return data


def format_markdown_summary(identity: dict[str, Any]) -> str:
    """Formats `identity` and its recorded check results as Markdown."""
    lines = [
        "### Package identity",
        "",
        f"- **Version:** `{identity.get('version', '')}`",
        f"- **System:** `{identity.get('system', '')}`",
        f"- **Processor:** `{identity.get('processor', '')}`",
        "",
        "| Artifact | Size (bytes) | SHA-256 |",
        "|---|---:|---|",
    ]
    for item in identity.get("artifacts", []):
        lines.append(
            f"| `{item['artifact']}` | {item['size_bytes']} | `{item['sha256']}` |"
        )
    checks = identity.get("checks", [])
    if checks:
        lines += ["", "| Check | Status | Details |", "|---|---|---|"]
        for check in checks:
            lines.append(
                f"| `{check.get('name', '')}` | `{check.get('status', '')}` "
                f"| {check.get('details', '')} |"
            )
    return "\n".join(lines) + "\n"


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, default=ROOT / "build" / "package",
                        help="Directory containing packaged artifacts")
    parser.add_argument("--version", default=None, help="Package version (default: from sources)")
    parser.add_argument("--out", type=Path, default=None,
                        help=f"Output JSON path (default: <dir>/{DEFAULT_IDENTITY_FILE})")
    parser.add_argument("--markdown-summary", type=Path, default=None,
                        help="Optional path (such as GITHUB_STEP_SUMMARY) to append Markdown to")
    parser.add_argument("--github-summary", action="store_true",
                        help="Append Markdown summary to GITHUB_STEP_SUMMARY when set")
    args = parser.parse_args(argv)

    version = args.version or release.sources_version(ROOT)
    target = args.out or (args.dir / DEFAULT_IDENTITY_FILE)
    existing_checks: list[dict[str, Any]] = []
    if target.is_file():
        existing_checks = json.loads(target.read_text(encoding="utf-8")).get("checks", [])
    written = write_package_identity(
        args.dir,
        version=version,
        output_path=target,
        checks=existing_checks,
    )
    text = written.read_text(encoding="utf-8")
    sys.stdout.write(text)
    summary_path = args.markdown_summary
    if summary_path is None and args.github_summary:
        raw_summary = os.environ.get("GITHUB_STEP_SUMMARY", "").strip()
        if raw_summary:
            summary_path = Path(raw_summary)
    if summary_path is not None:
        data = json.loads(text)
        with summary_path.open("a", encoding="utf-8") as handle:
            handle.write("\n" + format_markdown_summary(data))
    return 0


if __name__ == "__main__":
    sys.exit(main())
