#!/usr/bin/env python3
# Copyright 2026 The PDFium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Compare extract_arabic_text Markdown output with the checked-in goldens.

The comparison is byte-for-byte, including CRLF. On Windows the reference
faces used by the outline matcher must be installed, or the extract can
change without any source change.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "testing" / "resources" / "legora"

CASES = (
    ("pdf3.pdf", "pdf3.md"),
    ("pdf31.pdf", "pdf31.md"),
    ("1part1-112461_v90_tcm11-112461.pdf", "1part1.md"),
    ("ch1part1-118624_v20_tcm11-118624.pdf", "ch1part1.md"),
)

# Matches kReferenceFaces in system_font_outline_matcher.cpp.
WINDOWS_REFERENCE_FONTS = (
    "times.ttf",
    "timesbd.ttf",
    "arial.ttf",
    "arialbd.ttf",
    "simpo.ttf",
    "simpbdo.ttf",
)


def missing_reference_fonts() -> list[str]:
    if sys.platform != "win32":
        return []
    font_dir = Path(r"C:\Windows\Fonts")
    return [name for name in WINDOWS_REFERENCE_FONTS if not (font_dir / name).is_file()]


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_legora_goldens.py <extract_arabic_text>", file=sys.stderr)
        return 2

    exe = Path(sys.argv[1]).expanduser().resolve()
    if not exe.is_file():
        print(f"extractor not found: {exe}", file=sys.stderr)
        return 2

    missing = missing_reference_fonts()
    if missing:
        print("missing reference fonts: " + ", ".join(missing), file=sys.stderr)
        return 1

    failed = 0
    for pdf_name, golden_name in CASES:
        pdf = FIXTURES / pdf_name
        golden_path = FIXTURES / golden_name
        if not pdf.is_file() or not golden_path.is_file():
            print(f"missing fixture or golden: {pdf_name} / {golden_name}", file=sys.stderr)
            failed += 1
            continue

        golden = golden_path.read_bytes()
        proc = subprocess.run(
            [str(exe), str(pdf), "--format", "md"],
            capture_output=True,
            check=False,
        )
        # Exit 2 is a partial result: the Markdown is still the extract, and
        # pdf3 / pdf31 are decode-flagged goldens.
        if proc.returncode not in (0, 2):
            err = proc.stderr.decode("utf-8", "replace").strip()
            print(f"{pdf_name}: extractor exit {proc.returncode}: {err}", file=sys.stderr)
            failed += 1
            continue
        if proc.stdout != golden:
            print(
                f"{golden_name}: differs "
                f"({len(proc.stdout)} bytes, golden {len(golden)} bytes)",
                file=sys.stderr,
            )
            failed += 1
            continue
        print(f"{golden_name}: identical ({len(golden)} bytes)")

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
