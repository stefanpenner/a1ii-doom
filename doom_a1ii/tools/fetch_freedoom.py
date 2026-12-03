#!/usr/bin/env python3
"""Download and verify Freedoom: Phase 1 (freedoom1.wad) for DOOM on Sony A1 II.

Downloads the official Freedoom v0.13.0 release archive from GitHub, verifies its
SHA-256 checksum, extracts freedoom1.wad, validates the IWAD header and SHA-256,
and writes it atomically to the destination path (default outside the git repo).
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

FREEDOOM_VERSION = "0.13.0"
FREEDOOM_ZIP_URL = (
    f"https://github.com/freedoom/freedoom/releases/download/"
    f"v{FREEDOOM_VERSION}/freedoom-{FREEDOOM_VERSION}.zip"
)
# Official SHA-256 from freedoom-0.13.0-CHECKSUM (PGP-signed release asset).
FREEDOOM_ZIP_SHA256 = (
    "3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59"
)
# Pin extracted freedoom1.wad checksum (verified from official v0.13.0 zip).
FREEDOOM1_WAD_SHA256: str = (
    "7323bcc168c5a45ff10749b339960e98314740a734c30d4b9f3337001f9e703d"
)

DEFAULT_OUT = Path("/Users/stef/src/ArcaneLantern/a1ii-work/freedoom1.wad")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_wad(path: Path, expected_sha256: str | None) -> tuple[int, str]:
    size = path.stat().st_size
    with path.open("rb") as f:
        magic = f.read(4)
    if magic != b"IWAD":
        raise RuntimeError(f"{path}: invalid WAD magic {magic!r}, expected b'IWAD'")
    digest = sha256_file(path)
    if expected_sha256 is not None and digest != expected_sha256:
        raise RuntimeError(
            f"{path}: SHA-256 mismatch:\n"
            f"  got:      {digest}\n"
            f"  expected: {expected_sha256}"
        )
    return size, digest


def download_file(url: str, dest: Path) -> None:
    req = urllib.request.Request(url, headers={"User-Agent": "a1ii-doom-fetch/1.0"})
    with urllib.request.urlopen(req, timeout=60) as resp, dest.open("wb") as out:
        total = resp.headers.get("Content-Length")
        total_int = int(total) if total and total.isdigit() else None
        downloaded = 0
        while True:
            chunk = resp.read(256 * 1024)
            if not chunk:
                break
            out.write(chunk)
            downloaded += len(chunk)
            if total_int:
                pct = downloaded * 100.0 / total_int
                print(
                    f"\rDownloading freedoom-{FREEDOOM_VERSION}.zip: "
                    f"{downloaded / (1024 * 1024):.1f} / "
                    f"{total_int / (1024 * 1024):.1f} MiB ({pct:.1f}%)",
                    end="",
                    flush=True,
                )
        if total_int:
            print()


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Fetch and verify Freedoom Phase 1 (freedoom1.wad)."
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=DEFAULT_OUT,
        help=f"Output path for freedoom1.wad (default: {DEFAULT_OUT})",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="Re-download even if destination already exists and verifies.",
    )
    args = parser.parse_args()

    out_path: Path = args.out.expanduser().resolve()

    if out_path.exists() and not args.force:
        try:
            size, digest = verify_wad(out_path, FREEDOOM1_WAD_SHA256)
            print(f"Already present and verified: {out_path}")
            print(f"  magic:   IWAD")
            print(f"  size:    {size:,} bytes ({size / (1024 * 1024):.2f} MiB)")
            print(f"  sha256:  {digest}")
            return 0
        except RuntimeError as exc:
            print(f"Existing file failed verification ({exc}); re-downloading...")

    out_path.parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="freedoom_") as tmpdir:
        tmp = Path(tmpdir)
        zip_path = tmp / f"freedoom-{FREEDOOM_VERSION}.zip"
        print(f"Fetching {FREEDOOM_ZIP_URL}")
        download_file(FREEDOOM_ZIP_URL, zip_path)

        zip_digest = sha256_file(zip_path)
        if zip_digest != FREEDOOM_ZIP_SHA256:
            raise RuntimeError(
                f"Zip SHA-256 mismatch:\n"
                f"  got:      {zip_digest}\n"
                f"  expected: {FREEDOOM_ZIP_SHA256}"
            )
        print(f"Verified archive SHA-256: {zip_digest}")

        with zipfile.ZipFile(zip_path, "r") as zf:
            matches = [
                name
                for name in zf.namelist()
                if Path(name).name.lower() == "freedoom1.wad"
            ]
            if len(matches) != 1:
                raise RuntimeError(
                    f"Expected exactly 1 freedoom1.wad in archive, found: {matches}"
                )
            member = matches[0]
            extracted = tmp / "freedoom1.wad"
            with zf.open(member, "r") as src, extracted.open("wb") as dst:
                while True:
                    buf = src.read(1024 * 1024)
                    if not buf:
                        break
                    dst.write(buf)

        size, digest = verify_wad(extracted, FREEDOOM1_WAD_SHA256)

        # Atomic move into target directory
        staged = out_path.parent / f".{out_path.name}.tmp.{os.getpid()}"
        try:
            with extracted.open("rb") as src, staged.open("wb") as dst:
                while True:
                    buf = src.read(1024 * 1024)
                    if not buf:
                        break
                    dst.write(buf)
            os.replace(staged, out_path)
        finally:
            if staged.exists():
                staged.unlink()

    print(f"Saved and verified: {out_path}")
    print(f"  magic:   IWAD")
    print(f"  size:    {size:,} bytes ({size / (1024 * 1024):.2f} MiB)")
    print(f"  sha256:  {digest}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        raise SystemExit(1)
