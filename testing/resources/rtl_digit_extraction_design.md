# RTL / Arabic PDF — Western Digit Extraction Design

| Status | **Phase 1–5 implemented** — verify on `bct.pdf` (Font A identity may need Tier 2b/font instrumentation) |
|--------|-----------------------------------|
| Related analysis | [`tunisian_circular_digit_analysis.md`](tunisian_circular_digit_analysis.md) |
| Primary fixture | `testing/resources/bct.pdf`, `testing/resources/tunisian_circular.pdf` |
| Extraction baseline | `testing/resources/bct.txt` |

---

## 1. Problem statement

When extracting text from Arabic/RTL PDFs that embed Western digits (years, dates, law numbers), PDFium often returns **wrong digit strings** even though the PDF renders correctly in a viewer.

Examples from `bct.pdf` (`bct.txt` baseline):

| Visual (PDF) | PDFium extract | Active font |
|--------------|----------------|-------------|
| `2020` | `0202` | Font B / F3 |
| `2016` | `6112` | Font A / F1 |
| `2018` | `6114` | Font A / F1 |
| `1998` | `1844`, `1881` | Font A / F1 |
| `2021` | `6161` | Font A / F1 |
| `53`, `84`, `11` | correct | Font A / F1 |

Arabic prose extraction is largely acceptable; **Western digit runs embedded in RTL context** are the failure class.

**Requirements for the fix:**

- One **deterministic, general algorithm** — no filename branches, no per-PDF lookup tables.
- Inputs are only what the PDF provides: **font identity**, **glyph ID (`char_code`)**, **display coordinates**.
- TDD: unit tests for the assembler + embedder tests on fixtures before/alongside implementation.
- Do **not** use the hardcoded `PDF_VISUAL_BY_FONT_*` tables in `decode_tunisian_cmap.py` as runtime logic.

---

## 2. Root cause — two independent failure modes

Digit errors in `bct.pdf` are **not one bug**. They split into two orthogonal problems that must both be handled by a single pipeline.

### Mode A — Order only (ToUnicode is correct)

**Example:** Font B (F3), GIDs `0015 0013 0015 0013` → ToUnicode **`0202`** → visual **`2020`**.

| GID | Font B ToUnicode |
|-----|------------------|
| `0015` | `0` |
| `0013` | `2` |

ToUnicode matches what is drawn. Glyphs are painted in **stream / paint order** that differs from **LTR reading order** (RTL text matrix, mirrored layout, or reversed TJ progression).

**Fix class:** Sort glyphs by **display X** (ascending) within a digit cluster on the same baseline. If all X coordinates are equal (degenerate layout), reverse stream order as fallback.

**Evidence:** Reversing `0202` → `2020`. Header/footer years in `bct.pdf` using Font B respond to order fixes alone.

---

### Mode B — Character identity + order (ToUnicode is wrong or incomplete)

**Example:** Font A (F1), GIDs `0015 0013 0014 0019` → ToUnicode **`6112`** → visual **`2016`**.

| GID | Font A ToUnicode |
|-----|------------------|
| `0015` | `6` |
| `0013` | `1` |
| `0014` | `1` |
| `0019` | `2` |

Critical facts:

1. **Simple reverse** of `6112` → `2116`, not `2016`.
2. **Sort by X + keep ToUnicode** → still `2116` (third slot needs `0`, ToUnicode gives `1`).
3. Font A ToUnicode maps **no GID to digit `0`** (`U+0030`), yet visual years are `2016`, `2018`, `2021` — all contain `0`.

Therefore at least one glyph’s **drawn appearance** does not match its **ToUnicode label**. The font author used an Identity-H style encoding where:

- Glyph outlines draw one digit.
- ToUnicode CMap maps the same GID to a different digit (anti-copy / obfuscation).

Same pattern for other Font A year runs:

| Stream (ToUnicode) | Visual |
|--------------------|--------|
| `6112` | `2016` |
| `6114`, `6118` | `2018` |
| `1844`, `1881` | `1998` |
| `6161` | `2021` |

**Fix class:** Resolve the **display character** from the **embedded font program** (glyph name, reverse FreeType cmap, outline) keyed by `(font_obj_num, char_code)`, **then** apply spatial ordering.

---

### Mode C — No fix needed

Short runs where stream decode equals visual: `53`, `84`, `11`, `14`, `18` under Font A. French annex ASCII text. Pipeline must pass these through unchanged.

---

## 3. What PDF stores (per glyph instance)

Each painted glyph is fully described without heuristics:

```
glyph_instance = (
  font_obj_num,     # from /Fn Tf → CPDF_Font::GetFontDictObjNum()
  char_code,        # GID from TJ hex string (Identity-H: char_code == GID)
  origin_page,      # text matrix × form matrix × local origin
  bbox_page,        # transformed FontBBox at origin
  stream_index      # order within text object / line buffer
)
```

PDFium already computes most of this in `ProcessTextObjectItems()`:

- `char_code` → `CharInfo::char_code()` (via constructor; not exposed on public API today).
- `origin`, `char_box` → page space after matrix transform.
- `font` → reachable via `CharInfo::text_object()->GetFont()` but **not stored per char** for cross-object clustering.

Unicode today comes **only** from:

```cpp
WideString unicode = font->UnicodeFromCharCode(item.char_code_);
```

The multi-tier `font_decoder` runs **only when `unicode.IsEmpty()`**, so it never activates for `bct.pdf` (ToUnicode always succeeds).

---

## 4. Current code — why it is incomplete

### 4.1 `cpdf_textpage_bidi_order.cpp`

| Issue | Location | Effect |
|-------|----------|--------|
| Compact clusters skip line-level sort | `ShouldReorderClusterAtLineLevel()` gate in `ReorderNumericClustersOnLine()` | Single-`TJ` runs like `6112` never sorted at line level |
| Reorder permutes unicode only | `SortDigitsWithinCluster()` | Does not re-resolve `(font, char_code)` at each X slot |
| Equal-X reverse heuristic | `SortDigitsWithinCluster()` RTL branch | Helps Font B `0202` but cannot fix `6112` |
| Two competing pipelines | Per-object `FixMirroredTextSegmentOrder()` vs line `ReorderNumericClustersOnLine()` | Heuristic choice (`split_from_prev_object`, spaces, split text objects) |

### 4.2 `cpdf_textpage.cpp` — `CloseTempLine()`

Processing order today:

1. `ReorderNumericClustersOnLine()` on temp buffer
2. `CFX_BidiString` — reverses `kRight` / `kNeutral` segments
3. Merge into `char_list_`
4. `ReorderNumericClustersOnLine()` again on final line

BiDi segment reversal can **undo** digit reordering inside RTL runs.

### 4.3 `font_decoder/` module

| Tier | Purpose | Gap for `bct.pdf` |
|------|---------|-------------------|
| 1 | Glyph name → Unicode | Not invoked when ToUnicode succeeds |
| 2 | FreeType platform cmap | Treats `char_code` as Unicode for Identity-GID fonts — wrong |
| 3 | Pattern registry | Case-by-case — **must not use for this fix** |
| 4 | OCR placeholder | Not real recognition |

### 4.4 Analysis doc generator caveat

`testing/tools/decode_tunisian_cmap.py` uses hardcoded `PDF_VISUAL_BY_FONT_A` / `PDF_VISUAL_BY_FONT_B` dicts for the “Really displayed on PDF” column. That is useful for **documentation** but must **not** become runtime extraction logic.

---

## 5. Target architecture — one pipeline

```
┌──────────────────────────────────────────────────────────────────┐
│ PHASE 1 — EXTRACT (ProcessTextObjectItems, per glyph)            │
│   Record: font_obj_num, char_code, origin, bbox, stream_index    │
│   unicode = ResolveDisplayCharacter(font, char_code)             │
└──────────────────────────────────────────────────────────────────┘
                                │
                                ▼
┌──────────────────────────────────────────────────────────────────┐
│ PHASE 2 — LINE ASSEMBLY (CloseTempLine)                          │
│   Identify EN/AN digit clusters on same baseline (Y tolerance)   │
│   Split clusters when X gap exceeds threshold                    │
└──────────────────────────────────────────────────────────────────┘
                                │
                                ▼
┌──────────────────────────────────────────────────────────────────┐
│ PHASE 3 — SPATIAL ORDER (within each cluster)                    │
│   Sort by ascending bbox.center.x (page space)                   │
│   Stable tie-break: stream_index                                 │
│   If all X equal: reverse stream order (Font B degenerate case)  │
└──────────────────────────────────────────────────────────────────┘
                                │
                                ▼
┌──────────────────────────────────────────────────────────────────┐
│ PHASE 4 — EMIT                                                     │
│   Output ResolveDisplayCharacter(font, char_code) at each slot   │
│   (re-resolve at emit time if font differs within cluster)       │
└──────────────────────────────────────────────────────────────────┘
                                │
                                ▼
┌──────────────────────────────────────────────────────────────────┐
│ PHASE 5 — BIDI (Arabic letters only)                             │
│   Treat spatially sorted digit clusters as atomic EN runs        │
│   Do not reverse interior of EN clusters                         │
└──────────────────────────────────────────────────────────────────┘
```

**Principle:** Spatial order and character resolution are **separate, composable steps**. Neither alone is sufficient for Font A; both together are sufficient without PDF-specific tables.

---

## 6. `ResolveDisplayCharacter(font, char_code)`

Unified cascade — applies to **every** glyph at extract time (at minimum: every EN/AN digit in RTL context; optionally all glyphs for simplicity).

### 6.1 Priority order

| Priority | Source | Notes |
|----------|--------|-------|
| 1 | `ActualText` / marked content | PDF explicit override when present |
| 2 | Glyph name (Tier 1) | `uni0030`, `zero`, Adobe standard names via `FT_Get_Glyph_Name` |
| 3 | Reverse FreeType cmap (Tier 2b) | glyph_index → Unicode; required for Identity-H / GID fonts |
| 4 | PDF ToUnicode CMap | Current default; may be obfuscated |
| 5 | Raw `char_code` | Last resort (`CharType::kNotUnicode`) |

### 6.2 Conflict policy (Western digits)

When Tier 2/3 and ToUnicode **disagree** and both yield `U+0030`–`U+0039`:

```
prefer Tier 2 or Tier 3 (embedded font program)
over Tier 4 (PDF ToUnicode)
```

Rationale: PDF spec treats ToUnicode as the extraction hint, but when it contradicts the font program’s glyph semantics, the **drawn glyph** is the user-visible truth. Font A’s missing `0` in ToUnicode while years display `0` is the smoking gun.

When they **agree**, use either.

### 6.3 Tier 2b — reverse cmap (new work)

Current Tier 2 does:

```cpp
const int glyph_index = face->GetCharIndex(char_code);
// ...
return static_cast<wchar_t>(char_code);  // wrong for GID fonts
```

Required behavior for Identity-H / `cid_is_gid`:

1. `glyph_index = GlyphFromCharCode(char_code)` (GID → glyph index).
2. Scan embedded font cmaps (Unicode BMP, symbol, etc.) for codepoint `U` where `FT_Get_Char_Index(face, U) == glyph_index`.
3. If exactly one Western digit matches, return it.
4. Else fall through to Tier 4 (ToUnicode).

This is font-local and deterministic — not case-by-case.

### 6.4 Tier 2c — outline fingerprint (fallback, only if needed)

**Trigger:** Instrumentation shows Tier 1 + 2b still disagree with visual for Font A GIDs.

**Approach:** Within a font, classify glyph outline against 10 digit templates **from the same font file** (bounding box ratios, stroke topology). Still general — no per-PDF patterns.

**Scope:** Defer until instrumentation pass confirms Tier 1/2b insufficient.

### 6.5 What we explicitly reject

- Runtime `PDF_VISUAL_BY_FONT_A["6112"] = "2016"` tables
- Filename checks (`bct.pdf`, `tunisian_circular.pdf`)
- Tier 3 pattern registry entries for BCT GIDs
- String reverse without spatial evidence
- Separate heuristic stacks for “split vs consolidated” text objects

---

## 7. Spatial cluster rules

### 7.1 Cluster membership

Include in one cluster:

- Characters with BiDi class `EN` or `AN`
- Optional `WS` between digits (collapse after sort)
- Optional number separators (`/`, `-`, `.`, `:`, `U+202F`) between digit sub-runs — sort sub-runs independently

Exclude from cluster:

- Arabic letters (`AL`, `R`)
- Large X gaps (existing `ComputeGapThreshold()` logic is reasonable)

### 7.2 When to sort

```
sort_cluster = rtl_line || arabic_on_line
```

When `sort_cluster` is true: **always** sort — remove `ShouldReorderClusterAtLineLevel()` gate for EN clusters.

When false (pure LTR Latin page): preserve stream order.

### 7.3 Sort key

Primary: `(bbox.left + bbox.right) / 2` ascending (page user space — already computed in `GetCharSortX()`).

Secondary: `stream_index` (stable sort).

Tertiary: `origin.y` if needed for skewed lines.

### 7.4 Degenerate X (equal coordinates)

If all digits in cluster share the same X (within `kXEpsilon`):

```
emit order = reverse(stream order)   // RTL paint-order fallback
```

Covers Font B `0202` → `2020` when geometry does not differentiate slots.

### 7.5 Cross-font clusters

Same GID, different fonts → different digits:

| GID | Font A (F1) | Font B (F3) |
|-----|-------------|-------------|
| `0015` | `6` | `0` |
| `0013` | `1` | `2` |

Resolution key is **`(font_obj_num, char_code)`**, never GID alone.

**CharInfo change (proposed):** store `font_obj_num` (or retain `CPDF_Font*`) on each `CharInfo` so line-level clustering does not depend on `text_object` pointer equality alone.

---

## 8. BiDi integration

Unicode UAX #9: European digits (`EN`) in RTL context keep **LTR digit order** within the run when logically ordered.

After Phase 3–4 (spatial sort + emit):

- Digit clusters are already in correct LTR reading order.
- `CFX_BidiString` / segment reversal must **not** reverse interiors of completed EN clusters.
- Implementation options:
  - **A)** Run spatial assembly **after** BiDi letter handling, only on EN segments; or
  - **B)** Mark EN cluster boundaries and skip reversal for `kLeftWeak` segments that are purely digits; or
  - **C)** Replace digit handling inside `FixMirroredTextSegmentOrder` with the unified assembler and remove duplicate reorder calls.

Recommended: **single reorder pass at line level after temp merge, before BiDi letter reversal**, plus **protect EN clusters** from subsequent segment reverse.

Remove duplicate `ReorderNumericClustersOnLine()` call on `char_list_` after BiDi unless proven necessary.

---

## 9. Expected outcomes on `bct.pdf`

| Case | Mode | Mechanism |
|------|------|-----------|
| F3 `0202` → `2020` | A | Spatial sort / equal-X reverse |
| F1 `6112` → `2016` | B + A | ResolveDisplayCharacter → `2,0,1,6` then sort by X |
| F1 `6114`/`6118` → `2018` | B + A | Same |
| F1 `1844`/`1881` → `1998` | B + A | Same |
| F1 `6161` → `2021` | B + A | Same |
| F1 `53`, `84`, `11` | — | Pass through (resolve + sort = identity) |
| French annex | — | Pass through (LTR, no RTL context) |

---

## 10. Validation plan (before implementation sign-off)

### 10.1 Instrumentation dump (mandatory first step)

Add a **debug-only** trace (or standalone tool) for one failing `6112` text object:

```
font_obj_num, char_code, to_unicode, glyph_name, ft_reverse_cmap, bbox.x, stream_index
```

Sort by `bbox.x`. Compare to visual `2016`.

**Decision gate:**

| Instrumentation result | Action |
|------------------------|--------|
| Resolved unicodes at sorted X = `2,0,1,6` | Implement Phases 1–5 without outline tier |
| Resolved unicodes still `2,1,1,6` | Implement Tier 2c outline fingerprint before spatial emit |
| Glyph names empty / `.notdef` | Prioritize Tier 2b reverse cmap; then 2c |

### 10.2 Unit tests (`cpdf_textpage_bidi_order_unittest.cpp` + new resolver tests)

| Test | Input | Expected |
|------|-------|----------|
| Order-only Font B | unicodes `0,2,0,2` at X descending, RTL context | `2020` |
| Order-only equal X | unicodes `0,2,0,2` at same X, RTL context | `2020` |
| Identity+order Font A | unicodes `6,1,0,2` at X descending (simulated resolve), RTL | `2016` |
| Limit proof | unicodes `6,1,1,2` at X descending, **no resolve** | `2116` (proves reorder alone fails) |
| Cross-gap | `2016` + gap + `2020` | `20162020` |
| Separators | date with `/` | `02/02/2020` |
| LTR passthrough | `2020` LTR page | `2020` unchanged |

### 10.3 Embedder tests (`fpdf_text_embeddertest.cpp`)

Existing synthetic fixtures must stay green:

- `arabic_digits.pdf`, `arabic_digits_normal_matrix.pdf`
- `arabic_digits_split_objects.pdf`, `arabic_digits_digits_only.pdf`
- `arabic_digits_separators.pdf`

Regression target:

- `tunisian_circular.pdf` / `bct.pdf`: contains `2020`, `2016`; does **not** contain `0202`, `6112`

### 10.4 Font decoder tests

- Tier 1: glyph name `uni0030` → `0`
- Tier 2b: Identity-H GID with reverse cmap → correct digit
- Conflict: ToUnicode=`1`, glyph name=`zero` → prefer `0`
- Cache isolation per `font_obj_num`

---

## 11. Proposed file changes (for implementation phase)

| File | Change |
|------|--------|
| `core/fpdftext/cpdf_textpage.h` | Add `font_obj_num` to `CharInfo`; optional `display_unicode` vs `tounicode` for debug |
| `core/fpdftext/cpdf_textpage.cpp` | Call `ResolveDisplayCharacter` in `ProcessTextObjectItems`; simplify `CloseTempLine` order |
| `core/fpdftext/cpdf_textpage_bidi_order.{h,cpp}` | Unified spatial assembler; remove compact-cluster skip; protect EN from BiDi reverse |
| `core/fpdftext/font_decoder/tier2_freetype_cmap_resolver.cpp` | Add reverse glyph_index → Unicode |
| `core/fpdftext/font_decoder/font_decoder_cascade.cpp` | Always-on path for digits; conflict policy |
| `core/fpdftext/cpdf_textpage_bidi_order_unittest.cpp` | New cases from §10.2 |
| `core/fpdftext/font_decoder/*_unittest.cpp` | Resolver conflict + Tier 2b |
| `fpdfsdk/fpdf_text_embeddertest.cpp` | `bct.pdf` regression assertions |
| `testing/tools/decode_tunisian_cmap.py` | **Doc only:** label “Really displayed” as human-verified / remove hardcoded dict from “ground truth” claims |

No changes to `BUILD.gn` / `CMakeLists.txt` unless new source files added.

---

## 12. Implementation order (after document approval)

1. Instrumentation dump on `bct.pdf` `6112` block → confirm Tier 1/2b vs need for 2c.
2. `ResolveDisplayCharacter` + Tier 2b + conflict policy + unit tests.
3. `CharInfo` font identity + spatial assembler refactor + bidi unit tests.
4. `CloseTempLine` pipeline simplification + EN cluster protection.
5. Embedder regression on `tunisian_circular.pdf`.
6. Remove redundant heuristics (`ShouldReorderClusterAtLineLevel` gate, duplicate reorder passes).
7. Update `tunisian_circular_digit_analysis.md` generator to distinguish measured vs human-verified columns.

---

## 13. Risks and mitigations

| Risk | Mitigation |
|------|------------|
| Preferring glyph name over ToUnicode breaks legitimate PDFs | Apply conflict policy **only** for `U+0030–U+0039` in RTL/Arabic context |
| Reverse cmap ambiguous (multiple codepoints → same glyph) | Prefer Western digit range; if ambiguous, keep ToUnicode |
| Performance (cascade per glyph) | Cache `(font_obj_num, char_code) → wchar_t` in existing `FontStore` |
| Outline tier complexity | Defer until instrumentation proves necessary |
| Regressions on CJK / non-digit Identity fonts | Gate always-on resolver on EN/AN or on RTL context initially |

---

## 14. Summary

| Question | Answer |
|----------|--------|
| Can font + coordinates solve this without case-by-case tables? | **Yes**, if “font” includes the embedded font program, not only ToUnicode. |
| Are coordinates alone enough? | **No** — Font A `6112` needs character re-resolution. |
| Is ToUnicode alone enough? | **No** — obfuscated CMap; Font A has no `0` mapping. |
| Is the existing font_decoder enough? | **Partially** — needs always-on invocation + Tier 2b reverse cmap. |
| Is the existing bidi reorder enough? | **Partially** — needs always-on spatial sort + no compact-cluster skip + BiDi protection. |

**One sentence:** Extract each glyph as `(font, char_code, x)`, resolve its **display digit** from the font program, sort Western digit clusters by **x ascending**, emit — with no PDF-specific lookup tables.

---

## 15. Approval checklist

Before implementation, confirm:

- [ ] Conflict policy (prefer font program over ToUnicode for digits) is acceptable
- [ ] Scope gate: EN/AN in RTL context only vs all glyphs
- [ ] Instrumentation pass on real `6112` block is scheduled first
- [ ] Tier 2c outline fingerprint is deferred vs in-scope
- [ ] `CharInfo` API extension (`font_obj_num`) is acceptable
- [ ] BiDi strategy (§8 option A/B/C) preference

---

*Document version: 1.0 — generated for review. No code changes included.*
