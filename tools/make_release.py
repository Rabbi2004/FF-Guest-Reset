#!/usr/bin/env python3
"""Create a signed online-update release for FF Guest Reset.

What it does:
  1. takes the built EXE ("FF Guest Reset.exe") and a new version number,
  2. copies it into the feed folder as FF-Guest-Reset-<version>.exe,
  3. hashes it (SHA-256) and signs the manifest fields with the release
     ECDSA P-256 private key (tools/keys/release_private_key.pem),
  4. writes feed/latest.json (the file the app's update checker downloads).

Upload the whole feed folder (latest.json + FF-Guest-Reset-<version>.exe) to
your HTTPS web server / static host.  Installed apps pointed at that
latest.json will offer the update automatically.

Canonical payload signed by the key (UTF-8, "\n" separators):
    ffgr-update-v1
<version>
<published>
<sha256>
<size>
<url>
<min_version>
<notes>
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
import re
import shutil
import sys
from datetime import datetime, timezone
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_KEY = ROOT / "tools" / "keys" / "release_private_key.pem"
VERSION_RE = re.compile(r"^\d+(\.\d+){1,3}$")


def canonical_payload(version: str, published: str, sha256: str, size: int, url: str, min_version: str,
                      notes: str) -> bytes:
    return (
        "ffgr-update-v1\n"
        f"{version}\n{published}\n{sha256.lower()}\n{size}\n{url}\n{min_version}\n{notes}"
    ).encode("utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description="Build a signed update feed for FF Guest Reset")
    ap.add_argument("--exe", default=str(ROOT / "dist" / "FF Guest Reset.exe"), help="built EXE to publish")
    ap.add_argument("--version", required=True, help="new version, e.g. 1.1.0")
    ap.add_argument("--base-url", default="",
                    help="HTTPS base URL of the feed folder, e.g. https://example.com/ffgr")
    ap.add_argument("--github-repo", default="",
                    help="GitHub repo (owner/name): derives https://github.com/<repo>/releases/download/v<version>")
    ap.add_argument("--notes", default="", help="release notes (use \\n for line breaks)")
    ap.add_argument("--notes-file", default="", help="file with release notes (overrides --notes)")
    ap.add_argument("--published", default="", help="ISO-8601 UTC timestamp (default: now)")
    ap.add_argument("--min-version", default="", help="optional minimum version allowed to update directly")
    ap.add_argument("--key", default=str(DEFAULT_KEY), help="ECDSA P-256 private key PEM")
    ap.add_argument("--out", default=str(ROOT / "feed"), help="output feed folder")
    ap.add_argument("--name", default="", help="artifact filename (default FF-Guest-Reset-<version>.exe)")
    args = ap.parse_args()

    if not VERSION_RE.match(args.version):
        ap.error("version must look like 1.2.0 (digits and dots)")
    exe = Path(args.exe)
    if not exe.is_file():
        ap.error(f"EXE not found: {exe}")
    key_path = Path(args.key)
    if not key_path.is_file():
        ap.error(f"private key not found: {key_path} (run tools/generate_keys.py)")

    if args.github_repo:
        repo = args.github_repo.strip().strip("/")
        if not re.match(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$", repo):
            ap.error("--github-repo must look like owner/name")
        base = f"https://github.com/{repo}/releases/download/v{args.version}"
    elif args.base_url:
        base = args.base_url.rstrip("/")
    else:
        ap.error("pass --base-url <https URL> or --github-repo <owner/name>")
    if not (base.startswith("https://") or base.startswith("http://127.0.0.1") or base.startswith("http://localhost")):
        ap.error("base URL must be HTTPS (plain HTTP only for localhost tests)")

    notes = args.notes
    if args.notes_file:
        notes = Path(args.notes_file).read_text(encoding="utf-8").strip()
    else:
        notes = notes.replace("\\n", "\n")
    published = args.published or datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    data = exe.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    size = len(data)
    artifact_name = args.name or f"FF-Guest-Reset-{args.version}.exe"
    url = f"{base}/{artifact_name}"

    payload = canonical_payload(args.version, published, sha, size, url, args.min_version, notes)
    key = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
    der_sig = key.sign(payload, ec.ECDSA(hashes.SHA256()))
    # Normalize once through the same DER->raw->DER conversion the app uses so
    # signatures are deterministic to verify (standard DER from cryptography).
    sig_b64 = base64.b64encode(der_sig).decode("ascii")

    manifest = {
        "schema": 1,
        "version": args.version,
        "published": published,
        "notes": notes,
        "url": url,
        "sha256": sha,
        "size": size,
        "min_version": args.min_version,
        "signature": sig_b64,
    }

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(exe, out_dir / artifact_name)
    (out_dir / "latest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    print(f"Release {args.version} written to {out_dir}")
    print(f"  artifact : {artifact_name} ({size} bytes)")
    print(f"  sha256   : {sha}")
    print(f"  url      : {url}")
    print(f"  manifest : {out_dir / 'latest.json'}")
    print(f"  payload  : {payload[:120]!r}...")
    return 0


if __name__ == "__main__":
    sys.exit(main())
