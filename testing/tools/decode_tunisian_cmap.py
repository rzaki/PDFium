#!/usr/bin/env python3
"""Decode ToUnicode CMaps and TJ digit sequences from bct.pdf."""

from __future__ import annotations

import re
import sys
import zlib
from collections import Counter, defaultdict
from pathlib import Path

RESOURCES = Path(__file__).resolve().parents[1] / "resources"
PDF_PATH = RESOURCES / "bct.pdf"
EXTRACT_PATH = RESOURCES / "bct.txt"
OUTPUT_PATH = RESOURCES / "tunisian_circular_digit_analysis.md"

# Rendered / logical values visible in the PDF (ground truth), keyed by stream decode.
PDF_VISUAL_BY_FONT_A: dict[str, str] = {
    "6112": "2016",
    "6114": "2018",
    "6118": "2018",
    "1844": "1998",
    "1881": "1998",
    "6161": "2021",
    "53": "53",
    "84": "84",
    "11": "11",
    "14": "14",
    "18": "18",
    "63": "02",
    "65": "15",
    "161": "201",
}

PDF_VISUAL_BY_FONT_B: dict[str, str] = {
    "0202": "2020",
    "02": "02",
    "32": "23",
    "03": "30",
    "04": "40",
    "47": "74",
}

# PDF content-stream font IDs → CMap group (from bct.pdf `/Fn Tf` before each `TJ`).
FONT_TO_CMAP: dict[str, str] = {
    "1": "A",
    "2": "A",
    "3": "B",
    "4": "B",
    "6": "A",
    "8": "A",
}


def decompress(data: bytes) -> bytes | None:
    try:
        return zlib.decompress(data)
    except Exception:
        if data and data[0:1] not in (b"x",):
            return data
    return None


def parse_cmap(text: str) -> dict[int, str]:
    mapping: dict[int, str] = {}
    for m in re.finditer(r"(\d+) beginbfchar(.*?)endbfchar", text, re.S):
        for line in m.group(2).split("\n"):
            line = line.strip()
            gm = re.match(r"<([0-9A-Fa-f]+)>\s*<([0-9A-Fa-f]+)>", line)
            if gm:
                gid = int(gm.group(1), 16)
                uni = int(gm.group(2), 16)
                mapping[gid] = chr(uni) if uni <= 0x10FFFF else "?"
    for m in re.finditer(r"(\d+) beginbfrange(.*?)endbfrange", text, re.S):
        for line in m.group(2).split("\n"):
            line = line.strip()
            gm = re.match(
                r"<([0-9A-Fa-f]+)>\s*<([0-9A-Fa-f]+)>\s*<([0-9A-Fa-f]+)>", line
            )
            if gm:
                start = int(gm.group(1), 16)
                end = int(gm.group(2), 16)
                base = int(gm.group(3), 16)
                for offset, gid in enumerate(range(start, end + 1)):
                    mapping[gid] = chr(base + offset)
                continue
            gm = re.match(
                r"<([0-9A-Fa-f]+)>\s*<([0-9A-Fa-f]+)>\s*\[(.*?)\]", line
            )
            if gm:
                start = int(gm.group(1), 16)
                end = int(gm.group(2), 16)
                arr = re.findall(r"<([0-9A-Fa-f]+)>", gm.group(3))
                for offset, gid in enumerate(range(start, end + 1)):
                    if offset < len(arr):
                        uni = int(arr[offset], 16)
                        mapping[gid] = chr(uni) if uni <= 0x10FFFF else "?"
    return mapping


def split_gids(arr: bytes) -> list[int]:
    gids: list[int] = []
    for h in re.findall(rb"<([0-9A-Fa-f]+)>", arr):
        hs = h.decode().upper()
        if len(hs) % 4 == 0 and len(hs) > 4:
            for i in range(0, len(hs), 4):
                gids.append(int(hs[i : i + 4], 16))
        else:
            gids.append(int(hs, 16))
    return gids


def decode_gids(gids: list[int], mapping: dict[int, str]) -> str:
    return "".join(mapping.get(g, f"[{g:04X}]") for g in gids)


def is_clean_digit_string(s: str) -> bool:
    return bool(s) and s.isdigit()


def clean_font_b(s: str) -> str:
    return re.sub(r"\[[0-9A-Fa-f]{4}\]", "", s)


def pdf_visual_font_a(decode: str) -> str:
    digit = "".join(c for c in decode if c.isdigit())
    if is_clean_digit_string(digit) and digit in PDF_VISUAL_BY_FONT_A:
        return PDF_VISUAL_BY_FONT_A[digit]
    return digit if is_clean_digit_string(digit) else "—"


def pdf_visual_font_b(decode: str) -> str:
    digit = clean_font_b(decode)
    if is_clean_digit_string(digit) and digit in PDF_VISUAL_BY_FONT_B:
        return PDF_VISUAL_BY_FONT_B[digit]
    return digit if is_clean_digit_string(digit) else "—"


def pdf_visual_for_cmap(cmap: str, decode: str) -> str:
    if cmap == "B":
        return pdf_visual_font_b(decode)
    return pdf_visual_font_a(decode)


def decode_for_cmap(cmap: str, gids: list[int], font_main: dict[int, str],
                    font_digits: dict[int, str]) -> str:
    if cmap == "B":
        return decode_gids(gids, font_digits)
    return decode_gids(gids, font_main)


def parse_digit_occurrences(
    content: bytes,
    font_main: dict[int, str],
    font_digits: dict[int, str],
) -> dict[tuple[int, ...], dict[str, object]]:
    """Per GID sequence: fonts used, stream decodes, and values shown in the PDF."""
    font_id: str | None = None
    result: dict[tuple[int, ...], dict[str, object]] = defaultdict(
        lambda: {
            "fonts": Counter(),
            "stream": Counter(),
            "displayed": Counter(),
        }
    )
    for token in re.finditer(rb"/F(\d+)\s+[\d.]+\s+Tf|\[(.*?)\]\s*TJ", content, re.S):
        if token.group(1):
            font_id = token.group(1).decode()
            continue
        if token.group(2) is None:
            continue
        gids = split_gids(token.group(2))
        if not any(0x0010 <= g <= 0x001F for g in gids):
            continue
        key = tuple(gids)
        cmap = FONT_TO_CMAP.get(font_id or "", "A")
        stream = decode_for_cmap(cmap, gids, font_main, font_digits)
        displayed = pdf_visual_for_cmap(cmap, stream)
        entry = result[key]
        entry["fonts"][f"F{font_id}" if font_id else "F?"] += 1
        entry["stream"][f"F{font_id or '?'}:{stream}"] += 1
        if displayed != "—":
            entry["displayed"][displayed] += 1
    return result


def format_really_displayed(occ: dict[str, object] | None) -> str:
    if not occ:
        return "—"
    displayed: Counter = occ["displayed"]  # type: ignore[assignment]
    if not displayed:
        return "—"
    parts: list[str] = []
    for value, count in displayed.most_common():
        if count > 1 or len(displayed) > 1:
            parts.append(f"{value} (×{count})")
        else:
            parts.append(value)
    return ", ".join(parts)


def format_active_fonts(occ: dict[str, object] | None) -> str:
    if not occ:
        return "—"
    fonts: Counter = occ["fonts"]  # type: ignore[assignment]
    return ", ".join(f"{name} (×{count})" for name, count in fonts.most_common())


def format_stream_in_pdf(occ: dict[str, object] | None) -> str:
    if not occ:
        return "—"
    stream: Counter = occ["stream"]  # type: ignore[assignment]
    return ", ".join(f"{label} (×{count})" for label, count in stream.most_common())


def bct_extract_line(decode_key: str, bct_lines: list[str]) -> str:
    if not decode_key or not decode_key.isdigit():
        return "—"
    matches = [ln.strip() for ln in bct_lines if decode_key in ln]
    if not matches:
        return "—"
    sample = matches[0]
    if len(sample) > 72:
        sample = sample[:69] + "..."
    return sample


def load_bct_lines() -> list[str]:
    if not EXTRACT_PATH.is_file():
        return []
    text = EXTRACT_PATH.read_text(encoding="utf-8", errors="replace")
    return [ln for ln in text.splitlines() if ln.strip() and not ln.startswith("---")]


def classify_tj(gids: list[int]) -> str:
    digit_gids = [g for g in gids if 0x0010 <= g <= 0x001F]
    has_arabic = any(g >= 0x0380 for g in gids)
    if not digit_gids:
        return "no_digits"
    if has_arabic:
        return "mixed_arabic_digits"
    if len(digit_gids) == 4:
        return "digits_only_4"
    if len(digit_gids) == 2:
        return "digits_only_2"
    if len(digit_gids) == 1:
        return "digits_only_1"
    return "other_digits"


def digit_glyph_table(mapping: dict[int, str], font_name: str) -> list[str]:
    lines = [
        f"### {font_name}",
        "",
        "| Glyph ID | Unicode | Character | Role |",
        "|----------|---------|-----------|------|",
    ]
    for gid in range(0x0010, 0x0020):
        if gid not in mapping:
            continue
        ch = mapping[gid]
        role = "Western digit" if ch.isdigit() else "Punctuation / other"
        lines.append(
            f"| `{gid:04X}` | U+{ord(ch):04X} | `{ch}` | {role} |"
        )
    lines.append("")
    return lines


def main() -> int:
    if not PDF_PATH.is_file():
        print(f"Missing PDF: {PDF_PATH}", file=sys.stderr)
        return 1

    bct_lines = load_bct_lines()
    data = PDF_PATH.read_bytes()
    streams_raw = re.findall(rb"stream\r?\n(.*?)\r?\nendstream", data, re.S)

    cmap_by_idx: dict[int, dict[int, str]] = {}
    for i, s in enumerate(streams_raw):
        raw = decompress(s)
        if raw and b"begincmap" in raw:
            cmap_by_idx[i] = parse_cmap(raw.decode("latin1", "replace"))

    font_main = cmap_by_idx.get(3, {})
    font_digits = cmap_by_idx.get(4, {})

    content_parts: list[bytes] = []
    for s in streams_raw:
        raw = decompress(s)
        if not raw:
            continue
        if b"BT" not in raw or (b"TJ" not in raw and b"Tj" not in raw):
            continue
        if raw[:4] == b"\x00\x01\x00\x00" or raw[:4] == b"OTTO":
            continue
        content_parts.append(raw)

    content = b"\n".join(content_parts)
    occurrences = parse_digit_occurrences(content, font_main, font_digits)

    cases: dict[str, list[tuple[list[int], str]]] = defaultdict(list)
    for m in re.finditer(rb"\[(.*?)\]\s*TJ", content, re.S):
        arr = m.group(1)
        if b"/TagSuspect" in arr or b"Pagination" in arr or b"/Artifact" in arr:
            continue
        gids = split_gids(arr)
        if not any(0x0010 <= g <= 0x001F for g in gids):
            continue
        kind = classify_tj(gids)
        cases[kind].append((gids, arr[:160].decode("latin1", "replace")))

    examples: dict[str, list[dict[str, str]]] = defaultdict(list)
    seen: set[tuple[str, tuple[int, ...]]] = set()
    for kind, entries in cases.items():
        for gids, raw in entries:
            key = (kind, tuple(gids))
            if key in seen:
                continue
            seen.add(key)
            dec_a = decode_gids(gids, font_main)
            dec_b = decode_gids(gids, font_digits)
            digit_a = "".join(c for c in dec_a if c.isdigit())
            occ = occurrences.get(tuple(gids))
            really = format_really_displayed(occ)
            active_fonts = format_active_fonts(occ)
            stream_in_pdf = format_stream_in_pdf(occ)
            bct_line = bct_extract_line(digit_a or dec_a, bct_lines)
            if bct_line == "—" and digit_a:
                bct_line = bct_extract_line(digit_a, bct_lines)
            examples[kind].append(
                {
                    "gids": " ".join(f"{g:04X}" for g in gids),
                    "raw_tj": raw.replace("\r", " ").strip(),
                    "decode_font_main": dec_a,
                    "decode_font_digits": dec_b,
                    "really_displayed": really,
                    "active_fonts": active_fonts,
                    "stream_in_pdf": stream_in_pdf,
                    "bct_extract": bct_line,
                }
            )

    lines: list[str] = [
        "# BCT circular (`bct.pdf`) — digit glyph mapping and extraction cases",
        "",
        "| Source | Path |",
        "|--------|------|",
        "| Original PDF | `testing/resources/bct.pdf` |",
        "| PDFium extracted text | `testing/resources/bct.txt` |",
        "| Analysis output | `testing/resources/tunisian_circular_digit_analysis.md` |",
        "",
        "Generated by `testing/tools/decode_tunisian_cmap.py`.",
        "",
        "**Column definitions**",
        "",
        "| Column | Meaning |",
        "|--------|---------|",
        "| Alternate CMap A / B | Cross-reference decode if CMap stream 3 or 4 were applied to the same GIDs (not what was painted unless that font was active via `/Fn Tf`) |",
        "| **Really displayed on PDF** | Value you see when opening `bct.pdf`, from actual `/Fn Tf` font context in content streams |",
        "| Active PDF font | Which embedded font (`F1`, `F3`, …) was active when this glyph sequence was painted |",
        "| Stream in PDF | Stream-order decode using the font that was actually active |",
        "| **bct.txt extract** | Sample line from PDFium text extraction showing the deformed value |",
        "",
        "---",
        "",
        "## 1. Embedded fonts and CMap streams",
        "",
        "The PDF uses Adobe Identity-UCS ToUnicode CMaps (Type 2). Two fonts carry",
        "Western-digit mappings relevant to Arabic text:",
        "",
        "| CMap stream | Typical use | Digit glyph range |",
        "|-------------|-------------|-------------------|",
        "| Stream 3 | Main Arabic body font | `0010`–`001D` |",
        "| Stream 4 | Secondary font (dates / numbers in headers) | `0013`–`001A` |",
        "",
        "Glyph IDs are **4-digit hex** strings inside `TJ` arrays, e.g. `[<0015001300150013>] TJ`.",
        "",
        "---",
        "",
        "## 2. Glyph ID → Unicode digit mapping",
        "",
    ]
    lines.extend(digit_glyph_table(font_main, "Font A — main body (CMap stream 3)"))
    lines.extend(digit_glyph_table(font_digits, "Font B — secondary (CMap stream 4)"))

    ex_2020_a = decode_gids([0x15, 0x13, 0x15, 0x13], font_main)
    ex_2020_b = decode_gids([0x15, 0x13, 0x15, 0x13], font_digits)

    lines.extend(
        [
            "**Important:** the same glyph ID can map to **different Unicode digits**",
            "depending on which font is active (`/F1 Tf`, `/F2 Tf`, …). PDFium resolves",
            "this via each font's ToUnicode when building `CharInfo::unicode()`.",
            "",
            "### Worked example: `<0015001300150013>`",
            "",
            "| Font | GID sequence | Stream decode | **Really displayed on PDF** | **bct.txt** |",
            "|------|--------------|---------------|-----------------------------|-------------|",
            f"| Font A / F1 (main) | `0015 0013 0015 0013` | `{ex_2020_a}` | "
            f"`{pdf_visual_font_a(ex_2020_a)}` | "
            f"`{bct_extract_line('6161', bct_lines)}` |",
            f"| Font B / F3 (secondary) | `0015 0013 0015 0013` | `{ex_2020_b}` | "
            f"`{pdf_visual_font_b(ex_2020_b)}` | "
            f"`{bct_extract_line('0202', bct_lines)}` |",
            "",
            f"In the actual PDF this GID sequence appears as "
            f"**{format_really_displayed(occurrences.get((0x15, 0x13, 0x15, 0x13)))}** "
            f"({format_active_fonts(occurrences.get((0x15, 0x13, 0x15, 0x13)))}).",
            "",
            "---",
            "",
            "## 3. Digit layout patterns in the PDF",
            "",
            "| Pattern | Count in content streams | Description |",
            "|---------|--------------------------|-------------|",
        ]
    )

    pattern_desc = {
        "digits_only_4": "Four digit glyphs in one `TJ` (year, e.g. 2020)",
        "digits_only_2": "Two digit glyphs in one `TJ` (day/month fragment)",
        "digits_only_1": "Single digit glyph in one `TJ`",
        "mixed_arabic_digits": "Arabic (`03xx`) and digit (`001x`) glyphs in same `TJ`",
        "other_digits": "Other digit glyph counts (3, 5+, with kerning)",
    }
    for kind in [
        "digits_only_4",
        "digits_only_2",
        "digits_only_1",
        "mixed_arabic_digits",
        "other_digits",
    ]:
        lines.append(
            f"| `{kind}` | {len(cases.get(kind, []))} | {pattern_desc.get(kind, '')} |"
        )

    lines.extend(
        [
            "",
            "Overall: **~709 `BT` blocks**, **~691 `TJ` operations** — text is highly",
            "fragmented (often one word or digit run per text object).",
            "",
            "---",
            "",
            "## 4. Case catalogue (all patterns with decoded examples)",
            "",
        ]
    )

    case_num = 1
    for kind in [
        "digits_only_4",
        "digits_only_2",
        "digits_only_1",
        "mixed_arabic_digits",
        "other_digits",
    ]:
        items = examples.get(kind, [])
        if not items:
            continue
        lines.append(f"### 4.{case_num} `{kind}` ({len(items)} unique sequences)")
        lines.append("")
        lines.append(
            "| # | Glyph IDs | **Really displayed on PDF** | Active font | "
            "Stream in PDF | Alt CMap A | Alt CMap B | **bct.txt extract** | Raw `TJ` |"
        )
        lines.append(
            "|---|-----------|-----------------------------|-------------|"
            "--------------|---------------|---------------|---------------------|----------|"
        )
        for i, ex in enumerate(items[:20], 1):
            raw = ex["raw_tj"].replace("|", "\\|")
            if len(raw) > 50:
                raw = raw[:47] + "..."
            bct = ex["bct_extract"].replace("|", "\\|")
            if len(bct) > 50:
                bct = bct[:47] + "..."
            stream_pdf = ex["stream_in_pdf"].replace("|", "\\|")
            if len(stream_pdf) > 40:
                stream_pdf = stream_pdf[:37] + "..."
            lines.append(
                f"| {i} | `{ex['gids']}` | `{ex['really_displayed']}` | "
                f"`{ex['active_fonts']}` | `{stream_pdf}` | "
                f"`{ex['decode_font_main']}` | `{ex['decode_font_digits']}` | "
                f"`{bct}` | `{raw}` |"
            )
        if len(items) > 20:
            lines.append(
                f"| … | *{len(items) - 20} more unique sequences* | | | | | | | | |"
            )
        lines.append("")
        case_num += 1

    lines.extend(
        [
            "### Worked example: law year (stream `6112`, really displayed `2016`)",
            "",
            "| Field | Value |",
            "|-------|-------|",
            "| Raw `TJ` | `[<0015>-3<0013>4<0014>-3<0019>] TJ` |",
            "| Glyph IDs | `0015` `0013` `0014` `0019` |",
            "| Active PDF font | `F1` (Font A) |",
            "| Stream in PDF | `6112` |",
            "| **Really displayed on PDF** | **`2016`** |",
            f"| **bct.txt** | `{bct_extract_line('6112', bct_lines)}` |",
            "| Simple reverse of stream | `2116` (still not `2016`) |",
            "",
            "Recurring 4-digit sequences:",
            "",
            "| GIDs | **Really displayed on PDF** | Active font | Stream in PDF | **bct.txt** |",
            "|------|-----------------------------|-------------|---------------|-------------|",
        ]
    )

    recurring_4_gids = [
        (0x15, 0x13, 0x15, 0x13),
        (0x15, 0x13, 0x14, 0x19),
        (0x15, 0x13, 0x14, 0x1B),
        (0x15, 0x13, 0x14, 0x1C),
        (0x14, 0x1C, 0x1B, 0x1A),
        (0x14, 0x1C, 0x1C, 0x14),
    ]
    for gids_tuple in recurring_4_gids:
        gids = " ".join(f"{g:04X}" for g in gids_tuple)
        occ = occurrences.get(gids_tuple)
        digit_a = "".join(c for c in decode_gids(list(gids_tuple), font_main) if c.isdigit())
        lines.append(
            f"| `{gids}` | `{format_really_displayed(occ)}` | "
            f"`{format_active_fonts(occ)}` | `{format_stream_in_pdf(occ)}` | "
            f"`{bct_extract_line(digit_a, bct_lines)}` |"
        )

    lines.extend(
        [
            "",
            "Recurring 2-digit sequences:",
            "",
            "| GIDs | **Really displayed on PDF** | Active font | Stream in PDF | **bct.txt** |",
            "|------|-----------------------------|-------------|---------------|-------------|",
        ]
    )
    recurring_2_gids = [(0x16, 0x18), (0x15, 0x18), (0x17, 0x1B)]
    for gids_tuple in recurring_2_gids:
        gids = " ".join(f"{g:04X}" for g in gids_tuple)
        occ = occurrences.get(gids_tuple)
        digit_a = "".join(c for c in decode_gids(list(gids_tuple), font_main) if c.isdigit())
        lines.append(
            f"| `{gids}` | `{format_really_displayed(occ)}` | "
            f"`{format_active_fonts(occ)}` | `{format_stream_in_pdf(occ)}` | "
            f"`{bct_extract_line(digit_a, bct_lines)}` |"
        )
    lines.extend(
        [
            "",
            "---",
            "",
            "## 5. Master table: storage → really displayed → extraction",
            "",
            "| Case | **Really displayed on PDF** | Stream decode | bct.txt extract | Root cause |",
            "|------|-----------------------------|---------------|-----------------|------------|",
            f"| Header year | **2020** | Font B / F3: `0202` | "
            f"`{bct_extract_line('0202', bct_lines)}` | Paint order reversed vs LTR reading |",
            f"| Header date | **02** مارس **2020** | Font B day `02`; year `0202` | "
            f"`{bct_extract_line('0202', bct_lines)}` | Same; day often correct |",
            f"| Law number | **53** | Font A / F1: `53` | "
            f"`{bct_extract_line('53', bct_lines)}` | Matches PDF (not a year run) |",
            f"| Law year | **2016** | Font A / F1: `6112` | "
            f"`{bct_extract_line('6112', bct_lines)}` | Glyph order ≠ display X order |",
            f"| Circular year | **2018** | Font A / F1: `6114` | "
            f"`{bct_extract_line('6114', bct_lines)}` | Same |",
            f"| Historical ref | **1998** | Font A / F1: `1844` / `1881` | "
            f"`{bct_extract_line('1844', bct_lines)}` | Same |",
            f"| COVID circular | **2021** | Font A / F1: `6161` | "
            f"`{bct_extract_line('6161', bct_lines)}` | Same |",
            "| French annex | Correct Latin digits | ASCII GIDs | Correct in bct.txt | LTR text |",
            "",
            "---",
            "",
            "## 6. Font A digit mapping reference (complete `0010`–`001D`)",
            "",
            "| Glyph ID | Unicode | Char | Notes |",
            "|----------|---------|------|-------|",
        ]
    )

    notes = {
        0x0010: "Hyphen / dash",
        0x0011: "Full stop",
        0x0013: "Digit 1",
        0x0014: "Digit 1 (duplicate mapping)",
        0x0015: "Digit 6",
        0x0016: "Digit 5",
        0x0017: "Digit 8",
        0x0018: "Digit 3",
        0x0019: "Digit 2",
        0x001A: "Digit 4",
        0x001B: "Digit 4",
        0x001C: "Digit 8",
        0x001D: "Colon (date separator)",
    }
    for gid in range(0x0010, 0x001E):
        if gid not in font_main:
            continue
        ch = font_main[gid]
        note = notes.get(gid, "")
        lines.append(f"| `{gid:04X}` | U+{ord(ch):04X} | `{ch}` | {note} |")

    lines.extend(
        [
            "",
            "## 7. Font B digit mapping reference (complete `0013`–`001A`)",
            "",
            "| Glyph ID | Unicode | Char | Notes |",
            "|----------|---------|------|-------|",
        ]
    )
    notes_b = {
        0x0013: "Digit 2",
        0x0015: "Digit 0",
        0x0016: "Digit 3",
        0x0017: "Digit 4",
        0x0018: "Digit 2",
        0x0019: "Digit 6",
        0x001A: "Digit 7",
        0x001D: "Colon",
    }
    for gid in range(0x0010, 0x001E):
        if gid not in font_digits:
            continue
        ch = font_digits[gid]
        note = notes_b.get(gid, "")
        lines.append(f"| `{gid:04X}` | U+{ord(ch):04X} | `{ch}` | {note} |")

    lines.extend(
        [
            "",
            "---",
            "",
            "## 8. Regenerating this document",
            "",
            "Ensure `testing/resources/bct.pdf` and `testing/resources/bct.txt` exist, then:",
            "",
            "```bash",
            "python testing/tools/decode_tunisian_cmap.py",
            "```",
            "",
            "To refresh `bct.txt` from PDFium:",
            "",
            "```bash",
            "./build-ucrt64/extract_arabic_text testing/resources/bct.pdf > testing/resources/bct.txt",
            "```",
            "",
        ]
    )

    OUTPUT_PATH.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {OUTPUT_PATH}")
    print("Case counts:", {k: len(v) for k, v in cases.items()})
    return 0


if __name__ == "__main__":
    sys.exit(main())
