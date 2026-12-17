# Arabic Text Extraction Pipeline

Technical reference for the Arabic-aware text extraction layer in PDFium’s `core/fpdftext/` module. This document describes **why** raw extraction fails on Arabic PDFs and **exactly how** the current code remediates encoding, layout, BiDi, and diacritic issues.

**Primary source files**

| File | Role |
|------|------|
| `fpdfsdk/fpdf_text.cpp` | Public API entry (`FPDFText_LoadPage`, `FPDFText_GetText`) |
| `core/fpdftext/cpdf_textpage.cpp` | Page ingestion, line assembly, character emit |
| `core/fpdftext/font_decoder/` | Fallback glyph → Unicode cascade when ToUnicode fails |
| `core/fpdftext/cpdf_textpage_bidi_order.cpp` | Digit cluster reorder, per-object mirror fix |
| `core/fpdftext/cpdf_textpage_diacritic_anchor.cpp` | Tashkeel anchoring, RTL wrap gate, stream normalization |
| `core/fpdftext/cpdf_textpage_table_frame.cpp` | Table-frame detection from thin vector rules (line-break barrier) |
| `core/fpdftext/cpdf_textpage_arabic_extract.h` | Shadda output CMake flag |
| `samples/extract_arabic_text.cpp` | Debug sample over `FPDFText_GetText` |

**Design rules:** `.cursor/rules/arabic-diacritic-anchoring.mdc`

---

## 1. Technical Root Cause Analysis

### 1.1 Why raw PDFium output is backward on RTL pages

PDF text is **not stored as logical Unicode strings**. A page content stream contains a sequence of **text-showing operators** (`Tj`, `TJ`, `'`, `"`) that paint **glyph IDs** from embedded fonts at absolute positions. Extraction therefore inherits three independent ordering problems:

| Layer | What goes wrong | Symptom |
|-------|-----------------|---------|
| **Content-stream order** | Operators run in the order the PDF author emitted them — on RTL pages this is often **visual paint order** (right-to-left along the baseline). | Logical word `والأفراد` arrives in buffer as `دارفألاو` (letters reversed relative to reading order). |
| **Text-object fragmentation** | One visual line may be dozens of separate `CPDF_TextObject` instances (font switches, kerning runs, margin wraps). | Words split across `\n` or with stray spaces (`إ نّ` instead of `إنّ`). |
| **BiDi mixing** | Unicode Bidirectional Algorithm (UAX #9) assigns direction classes (`AL`, `R`, `EN`, `WS`, …). Naïve “reverse the whole line” breaks digits, Latin fragments, and combining marks. | `2016` becomes `6102`; shadda detaches from its base. |

Stock PDFium (before this layer) appends characters **in stream order** and applies only minimal per-object mirroring. On an RTL page flagged by viewer preferences (`DirectionR2L`), that produces **visual-order glyph sequences**, not logical Arabic.

**Example — `والأفراد` → `دارفألاو`**

Logical Unicode (reading order): `U+0648 U+0627 U+0644 U+0623 U+0641 U+0631 U+0627 U+062F`

On an RTL page the PDF engine typically paints **from right to left**. The content stream therefore appends:

```
… U+062F U+0627 U+0631 U+0641 U+0623 U+0644 U+0627 U+0648
   د    ا    ر    ف    أ    ل    ا    و
```

Without a BiDi-aware flush, the extracted string is the literal buffer above — visually reversed relative to logical Arabic.

### 1.2 Why characters are disjointed (isolated / detached shapes)

Arabic fonts in PDFs usually encode **presentation-form glyphs** (Unicode block `U+FB50–U+FDFF` or compatibility `U+FE70–U+FEFF`), not abstract `U+06xx` letters:

- **Isolated** (`U+FE8x`), **initial**, **medial**, **final** forms are separate glyph IDs in the font program.
- **ToUnicode** *should* map each glyph back to a base letter (`U+0628` for all baa shapes). When ToUnicode is missing or incomplete, PDFium sees raw `char_code` values.

This codebase does **not** run a full Arabic shaping engine (no HarfBuzz-style contextual reshaper). Remediation is:

1. **ToUnicode** via `CPDF_Font::UnicodeFromCharCode()`.
2. **Font-decoder cascade** (glyph name → FreeType cmap → pattern registry) when step 1 fails.
3. **`GetUnicodeNormalization()`** — static decomposition table for a subset of ligatures/presentation clusters (notably Latin `U+FB00–U+FB06`; some Arabic entries exist in `unicodenormalizationdata.cpp`).

Detached appearance in output usually means **stream-order fragmentation** (glyphs correct but separated by spaces or line breaks), not missing glyph→letter mapping.

### 1.3 Why corrupt font mappings inject numbers and symbols

When ToUnicode is absent or maps incorrectly:

| Failure mode | Code path | Output |
|--------------|-----------|--------|
| Empty ToUnicode | `ProcessTextObjectItems()` falls through to `font_decoder_->Decode()` | Resolved via tier 1–3, or tier-4 placeholder |
| Still empty | `unicode += static_cast<wchar_t>(item.char_code_)`; `CharType::kNotUnicode` | Raw codepoint (often looks like random Latin digit/symbol) |
| Wrong ToUnicode for Western digits | `ResolveDisplayCharacter()` compares ToUnicode digit vs font-program cmap digit | Picks font-program value when they disagree |
| Adobe obfuscated fonts | Tier-3 `PatternRegistry` (per-font or wildcard `font_obj_num=0`) | Known `(char_code → Unicode)` overrides |

Tier 4 (`Tier4OcrPlaceholderEmitter`) does **not** perform OCR. It emits a structured placeholder:

```
[UNRESOLVED:obj=<font> code=0x<hex> bbox=(…)]
```

and marks `CharType::kOcrPending` for downstream tooling. There is no external OCR engine in the extraction hot path.

---

## 2. Code Execution Flow

### 2.1 API → text page construction

```
FPDFText_LoadPage(page)
  └─ CPDF_ViewerPreferences::IsDirectionR2L()
  └─ new CPDF_TextPage(page, rtl_flag)
       ├─ display_matrix_ = page->GetDisplayMatrix()
       ├─ font_decoder_ = CPDF_FontDecoderAdapter (FontDecoderCascade)
       └─ Init() → ProcessObject()
```

Public consumers (`FPDFText_GetText`, `extract_arabic_text`) read the finalized `char_list_` / `text_buf_` built during `Init()`.

### 2.2 Page object traversal and text-object sorting

`ProcessObject()` walks the page tree:

```
ProcessObject()
  for each page object (stream order):
    if Text  → ProcessTextObject(obj, matrix, holder, iterator)
    if Form → ProcessFormObject(form, matrix)   // recursive XObject traversal

  // Second pass: consume sorted text_objects_ deque
  for obj in text_objects_:
    ProcessTextObject(transformed_obj)

  CloseTempLine()   // flush final partial line
```

**Layout grouping (not OCR):** `ProcessTextObject(pObj, form_matrix, …)` does **not** extract characters immediately. It **inserts** each text object into `text_objects_` sorted by display position:

1. If the new object’s baseline Y differs from the current group by more than a threshold → flush the group (call `ProcessTextObject(TransformedTextObject)` on each member), start a new group.
2. Within the same row, insert by ascending display **X** (LTR sort key; RTL pages still use X ordering for object sequencing).

This converts arbitrary stream order into **roughly geometric reading sweeps** before character extraction.

### 2.3 Per-object ingestion (`ProcessTextObject(TransformedTextObject)`)

```
ProcessTextObject(transformed)
  ProcessInsertObject()          // line-break / hyphen decision
  ProcessTextObjectItems()       // append chars to temp buffers
  [optional] FixMirroredTextObjectOrder()  // digit-only per-object fix (see §3.3)
```

**Temp buffers:** Each logical output line accumulates in `temp_char_list_` (geometry + metadata per char) and `temp_text_buf_` (parallel wide string). Final committed output goes to `char_list_` / `text_buf_` inside `CloseTempLine()`.

### 2.4 Character extraction (`ProcessTextObjectItems`)

For each glyph item in the text object:

```
item = text_object->GetItemInfo(i)
unicode = font->UnicodeFromCharCode(item.char_code_)

if ToUnicode present:
  chosen = font_decoder_->ResolveDisplayCharacter(font, char_code, tounicode, rtl_context)
else if font_decoder available:
  decoded = font_decoder_->Decode(font, char_code, bbox, origin)
  unicode = decoded.text
  char_type = kOcrPending if tier == kOcrPlaceholder
else:
  unicode = (wchar_t)char_code; char_type = kNotUnicode

Build CharInfo(origin, char_box, matrix, text_object)
Append to temp_char_list_ / temp_text_buf_
```

Space characters may be **synthesized** (`CharType::kGenerated`) when word spacing exceeds a font-relative threshold.

### 2.5 Line-break detection (`ProcessInsertObject`)

Before appending a new text object, PDFium compares it to the previous object:

| Check | Condition | Result |
|-------|-----------|--------|
| `EndHorizontalLine()` | Bounding boxes do not overlap vertically | `GenerateCharacter::kLineBreak` |
| Baseline delta | `pos.y` exceeds threshold in prev-object space | `bNewline = true` |
| Arabic suppression | `ShouldSuppressLineBreakForArabicLineBreak()` | Downgrades break to continuation |

On line break → `CloseTempLine()` then continue on a fresh temp buffer.

### 2.6 Line flush pipeline (`CloseTempLine`) — single authority for RTL emit

This is the **only** place RTL text is serialized to the final buffer (by design):

```
CloseTempLine()
  │
  ├─ RC-2 carry-in: prepend pending_orphan_mark_ from previous line (if any)
  ├─ Space deduplication (collapse repeated U+0020)
  │
  ├─ AnchorDiacriticsOnLine(temp_char_list_, temp_text_buf_, display_matrix_)
  ├─ NormalizeRtlWrapWordFragmentOnLine(temp_char_list_, temp_text_buf_)
  │
  ├─ RC-2 carry-out: save unbound trailing mark → pending_orphan_mark_; strip from line
  │
  ├─ ReorderNumericClustersOnLine(..., effective_rtl)
  │
  ├─ BuildLineEmitPlan(temp_text, temp_char_list_, effective_rtl)
  │     (CFX_BidiString on base letters only; kPiece marks ride with their base)
  │
  └─ for each BiDi segment:
        if IsAtomicDigitCluster → forward emit (AddCharInfoByLRDirection)
        else if RTL segment      → AppendIndexAwareRtlEmitOrder → AddCharInfoByRLDirection
        else                     → forward emit (AddCharInfoByLRDirection)

  clear temp buffers
```

`effective_rtl = rtl_ || rtl_context_on_page_` — Arabic detected anywhere on the page activates RTL handling even if viewer prefs say LTR.

---

## 3. Algorithmic Remediation

### 3.1 Layout layer (geometry-based grouping)

**What it is:** Native PDFium geometry in `CPDF_TextPage` — **not** an OCR or computer-vision block detector.

**What it does:**

| Mechanism | Function | Purpose |
|-----------|----------|---------|
| Row grouping | Y-threshold in `ProcessTextObject` | Keeps same-baseline objects together |
| Horizontal sort | Insert-by-X in `text_objects_` | Stabilizes left-to-right object sweep |
| Line assignment | `EndHorizontalLine`, baseline `pos.y` test | Inserts `\n` between rows |
| Arabic continuation gate | `ShouldSuppressLineBreakForArabicContinuation` | Keeps diacritic/mark on same line as base (ascender/descender envelope) |
| RTL wrap gate | `ShouldSuppressLineBreakForArabicRtlWrap` | Joins margin-wrapped word fragments split across adjacent PDF rows (1–3 letter tail + incoming letter, vertical step ≈ line height or tight overlap) |
| Stream normalization | `NormalizeRtlWrapWordFragmentOnLine` | After wrap join, merges orphan consonant + suffix fragment and splices after last year cluster so BiDi emits `2016 المتعلق` not `المتعل … ق` |

**Tail anchor for wrap gate:** `ResolveRtlWrapTailAnchor` skips trailing spaces and orphan combining marks; geometry uses the **last base letter**, not a trailing shadda.

**Tight window and table-frame guard (LEG-004, LEG-006).** The wrap gate only joins an incoming object whose vertical offset from the tail is below `0.5 * line_height` (a mid-word glyph piece or margin fragment on the same row; see the LEG-006 paragraph below for why full line pitches are excluded). Independently, `CPDF_TextPage::CollectTableFrames()` (called at the top of `ProcessObject()`) scans the page and form objects for thin vector rules (`min(w,h) <= 1.5`, `max(w,h) >= 10`, filled rectangles or axis-aligned stroked segments, form paths mapped through the form matrix), merges collinear pieces with gap < 1.0, links rules whose rects touch (1.0 tolerance), and keeps each connected set with at least two horizontal and two vertical rules as a **table frame** (`cpdf_textpage_table_frame.cpp`). Underlines never form a frame. `ProcessInsertObject` passes `TableBoundaryBetween(prev_rect, this_rect)` (both in page space; true when the centers are in different frames or only one is inside a frame) as `ArabicLayoutContext::table_boundary`, and both `ShouldSuppressLineBreakForArabicRtlWrap` and `ShouldSuppressLineBreakForArabicLineBreak` return `false` when it is set, so prose is never merged with a table row (page 2 of `bct.pdf`: prose y=293.33 vs header row y=261.53, frame y 97.22-280.97).

**Normal line pitch is never a wrap (LEG-006).** `ShouldSuppressLineBreakForArabicRtlWrap` used to also accept `dy` in `[0.5, 1.5] * line_height`. Text objects are staged per row in ascending X, so the last object processed on a row is its rightmost word (the line start) and the first object of the next row is its leftmost. When the row starts with a 1-3 letter word (`في`, `إلى`, `إذا`), `HasValidWrapTailLength` accepts it as a split-word fragment, `|dx|` (400+ pt) alone satisfies the wrap signature, and an ordinary pitch of 1.2-1.3x (12.60 / 13.44 against a line height of 10.36 on `bct2.pdf` page 2) fell inside the window. The two rows were then merged into one temp line (`pre-anchor len` 147 / 157 / 204) and `SortTempLineByVisualX`, which sorts by X and ignores Y, interleaved their glyphs and digits. Only the tight window (`dy < 0.5 * line_height`) remains; the 1.56 pt same-row glyph pieces that need it are unaffected. Tests: `RtlWrap_RejectsVerticalRowBreaks`, `RtlWrap_StillSuppressesTightOffsets` (unit) and `ArabicRowsNotInterleavedBct2` (embedder, `bct2.pdf` page index 1).

**Visual-gap spaces (`SortTempLineByVisualX`).** At line close all generated spaces are dropped, the line is re-sorted by display X, and a U+0020 is re-injected wherever the gap between adjacent glyph ink boxes is wide enough (`ShouldInsertVisualGapSpace`). For ordinary pairs the gap must exceed `0.22 * glyph_height` (`0.12` for digit/non-digit pairs). Boxes include side bearings and short glyphs have small heights, so for pairs involving punctuation or brackets (`IsGapPunctuation`: `. , ; : ! ? ( ) [ ] « »` and `U+060C U+061B U+061F U+06D4`) the gap must instead exceed **0.25 em** (display-scaled font size). Measured on `bct.pdf`: bearing-only gaps are 0.09-0.19 em and intentional spaces (`الموضوع :`, French `Libellé :`, `« C`) are 0.31 em or more (LEG-002). Real space glyphs in the PDF are never affected.

**Stream-space guard (LEG-007).** Digit->digit pairs and Lam->Alef pairs (`ArabicChar::IsLam()` then `ا`/hamza-Alef) are normally joined with no gap check at all, because mid-word `ال` gaps are up to 0.9 pt and the glyph "1" has a large side bearing (`201|8`, `1|994` show 2.0-3.2 pt ink gaps). That also fused real word boundaries: Word emits zero-width U+0020 objects between words, PDFium drops them, `GenerateSpace` therefore inserts a generated space between the two neighbouring words, and that space is removed at the start of `SortTempLineByVisualX`. `طبقا للأنموذج` (gap 3.2-4.2 pt) and `000 500` (gap 4.6 pt) came out as `طبقاللأنموذج` and `000500`. `ShouldInsertVisualGapSpaceForPair` now takes `stream_space_between`, computed from a prefix count of U+0020 in the staged text between the two glyphs' stream indices: when a space was in the stream, the normal gap rule applies (so a tight stream-space pair still gets no space); when it was not, the pair stays joined as before. Digit pairs at least 1 em apart stay joined even with a stream space: digits of one number split into separate far-apart objects (`arabic_digits_split_objects.pdf`: 1.26 em, `bug_547706.pdf`: 12.5 em) also get a generated space between them, and `ArabicEmbeddedDigits*` expects `2020` there, while real digit boundaries in `bct2.pdf` are 0.33-0.47 em. Measured on `bct2.pdf` pages 1-3: all 9 Lam->Alef word boundaries and the 4 digit boundaries had a stream space, none of the 666 in-word `ال` pairs or 62 intra-number digit pairs did.

Without that space, a CS-class mark (`. , : / ،`) next to a digit cluster would fuse with it in `CFX_BidiString` (CS is "left weak") and be emitted before the digits (`.1991`). `BuildLineEmitPlan` therefore feeds BiDi a probe string where such a mark is neutral unless it sits between two numbers (`35/2016`); the real characters are untouched.

**Neutral between LTR and RTL (LEG-008).** `BuildLineEmitPlan` walks the BiDi segments in logical order and emits a neutral segment (spaces, brackets) RTL, reversed and mirrored through `AddCharInfoByRLDirection`, only if the last emitted segment was RTL. After a Latin acronym such as `SED` the last segment is LTR, so the neutral run that follows stayed forward and unmirrored: `(SED) قائمات` came out as `(SED (قائمات`, and `(SED)والذي` as `(SED(والذي` (`bct2.pdf` page 3). A neutral segment that sits between an LTR segment and an RTL segment now takes the line's overall direction when that is RTL (UBA rule N2). The rule is narrow on purpose: neutral runs between two LTR segments, between two RTL segments, at the end of a line, and in non-RTL lines are unchanged. `BuildTokenAwareEmitOrderForRange` (used by an internal reorder helper) still has the old inheritance rule and is a known follow-up.

**Pre-mirrored brackets (LEG-009).** `AddCharInfoByRLDirection` mirrors every character emitted in an RTL run (`GetMirrorChar`), which assumes ToUnicode names the character that is *drawn*. Some Word-generated Identity-H fonts (`bct2.pdf`, `ArialMT`) do the opposite for the brackets around amounts: gid 11 has the outline of `(` but ToUnicode `)`, gid 12 has the outline of `)` but ToUnicode `(`. ToUnicode is then already the logical character and the outline is the mirrored form a BiDi renderer would pick. Mirroring again swapped the pair: `(50 000 دينار)` came out as `)50 000 دينار(` (page 1, page 3 at `y = 606.58` and `y = 344.09`) and the list markers `1)` `2)` `3)` on page 4 as `1(` `2(` `3(`. `ProcessTextObjectItems` now asks `CPDF_FontDecoderAdapter::IsBracketGlyphPreMirrored` for every single-codepoint bracket. The adapter loads the glyph outline (`CFX_Face::LoadGlyphPath`, cached per font and glyph id) and `ClassifyBracketShape` flattens it and compares the horizontal centre of the ink near the two tips with the centre at mid-height: tips right of the middle is an opening shape (`( [ { < « ‹`), tips left of it a closing shape. `IsPreMirroredBracket` compares that drawn shape with the standard shape of the ToUnicode character (`StandardBracketShape`), flipping the drawn shape when the text matrix mirrors x. A mismatch sets `CharInfo::pre_mirrored()`, and `RtlEmissionChar` skips `GetMirrorChar` for such a character. The guard is narrow: an unreadable outline (no face, Type 3), an ambiguous one, a rotated text matrix (`|a| < |b|`), or a character with no bracket counterpart never sets the flag, so `bct.pdf` and standard RTL text, where the glyph matches ToUnicode, mirror exactly as before. LTR emission never mirrors and is unaffected. Spacing around the brackets is reproduced as the PDF draws it (the `500 000` line has a space glyph after `(` and none before `دينار`).

**Shadda over waw before a lam + hamza-alef ligature (LEG-010).** In `bct2.pdf` page 1 `لأوّل طلب` extracted as `ألّول طلب`. The shadda is its own glyph, X-centred on the waw (about 0.9 pt from the waw's middle, 4.4 pt from the next lam) and painted 1.3 pt below the baseline. `ShaddaMustNotBindToBase` rejects every vowel letter as a shadda base (LEG-001 / LEG-003: a shadda between a consonant and an alef belongs to the consonant), so the waw was skipped and the shadda bound to the lam that follows. The stream then read lam, shadda, hamza-alef and `NormalizeLamAlefHamzaVisualOrderOnLine`, which needed the hamza-alef directly after the lam, left the ligature pair unswapped. Two changes: (1) `ShaddaBindingBlocked` lets a shadda bind to U+0648 only, and only when its X-centre is within `kShaddaOnWawMaxCenterOffsetRatio` (0.3) of the waw's box width from the box middle; alef forms, yaa, alef maqsura and an off-centre shadda on a waw are still rejected, so the existing `ShaddaRejectsVowelLetterBase` and macro tests are unchanged. (2) The normalizer skips combining marks between the lam and the hamza-alef, and rotates `[Lam, lam-marks, Alef-Hamza, alef-marks]` into `[Alef-Hamza, alef-marks, Lam, lam-marks]` so each mark stays with the base it is anchored to; the three existing swap conditions are unchanged. The same waw rule also corrects `المحّولة` to `المحوّلة` and `يخّول` to `يخوّل` in `bct2.pdf`.

**Symbolic fonts keep their ToUnicode (LEG-011).** The page 2 list bullets of `bct2.pdf` are `SymbolMT` gid 16 with a valid ToUnicode entry `<0010>` -> U+2212 (`−`), yet every bullet line began with `ص`. `CPDF_FontDecoderAdapter::ResolveDisplayCharacter` asks the outline matcher for the nearest indexed character (digits and Arabic letters) whenever the font program gives no answer, and `ApplyDisplayConflictPolicy` accepted any match that differed from ToUnicode. The minus bar is close to the raster of U+0635, so the bullet became `ص`. The policy now takes a `symbolic_font` flag, set from `CPDF_Font::GetFontFlags()` (symbolic bit) or a base font name containing `Symbol`. For such a font a ToUnicode value that is a real symbol is returned unchanged, before either the font-program answer or the outline match is considered. `IsOutlineReplaceableToUnicode` defines what is still repairable in a symbolic font: digits, Arabic letters and presentation forms (the outline index can identify them), and blank or placeholder values (U+0000..U+0020, U+00A0, U+FFFD, private use) that mark a missing mapping. Non-symbolic fonts behave exactly as under LEG-005, and `Match()` is still called for every unanswered glyph because it also confirms the preserved-glyph-id state that `ShouldDropOmittedGlyph` relies on. Side effect: two Latin fixtures with a symbolic font also stop replacing a valid letter by a digit (`generated`, `sVeerruitma`, `ĠġĢģĤĥĦħĨĩ`). Known follow-up, deliberately not changed here: in non-symbolic Times New Roman PDFs (`bct.pdf`, `bct1.pdf`, several Latin fixtures) a ToUnicode hyphen `-` is still replaced by tatweel U+0640 through the same outline path, which makes Latin lines come out in RTL order (fixed under LEG-012).

**Hyphen kept as a hyphen; hyphen joins no longer interleave baselines (LEG-012).** Two defects stacked on the same fixtures (`bct1.pdf`, `bct.pdf`, `annots`, `weblinks`, `weblinks_across_lines`, `bug_650`, `bug_431824298`). (1) In non-symbolic fonts (Times New Roman and Times New Roman,Bold gid 16, Times-Roman, Helvetica gid 16, Cambria gid 486) the outline of a hyphen is a horizontal bar whose nearest indexed raster is tatweel U+0640 at distance 62-64, just inside `kMaxRasterDistance` (64); the margin rule is skipped because every near match is the same character. Real tatweel glyphs score 0 (Times New Roman gid 752), or keep their own ToUnicode U+0640 (Bold, d=74). U+0640 is bidi class AL, so one replaced hyphen set `rtl_context_on_page_` and `BuildLineEmitPlan` ran every line of the page with an RTL overall direction: Latin words came out reversed (`ـtest/com.example://http this Is`, `1 Page ـ Annotations Link`). `ApplyDisplayConflictPolicy` now returns ToUnicode unchanged when the outline answer is U+0640 and ToUnicode is real punctuation (`IsPunctuationToUnicode`: ASCII punctuation and symbols, U+00AD, U+2010..U+2015, U+2212). Genuine tatweel keeps its ToUnicode, a blank or placeholder mapping on a tatweel-shaped glyph is still repaired to U+0640, other Arabic letters still repair a punctuation mapping (LEG-005), and `Match()` is still called for every unanswered glyph. (2) With the page no longer RTL, a second, older defect surfaced. PDFium's hyphenation rule (`IsHyphen` / `GenerateCharacter::kHyphen`) keeps a line that ends in `-` open when the next object starts with an alphanumeric: the hyphen becomes the `U+FFFE` marker and the next object continues the same temp line, although it sits on another baseline (`y_spread` 20 in `bug_431824298`, 24 in `bug_650`, two joins in `weblinks_across_lines`). `SortTempLineByVisualX` sorts a temp line by X only, so the two baselines interleaved (`-<501F>wo<6B3E>rld<FFFE>`, `Iffsoo oot haais ll iihnntkkt??p:I/s/`). The tatweel had hidden this because it is not a hyphen code, so a normal line break was taken. `cpdf_textpage_bidi_order::OrderGlyphsBySegmentThenX` now splits the real glyphs of a temp line into baseline segments: a segment ends at a `kHyphen` marker `U+FFFE` when the following glyph's display Y differs by more than half an em (`IsBaselineBreakAfterHyphenJoin`; the glyph height stands in for an unknown font size). Each segment is X-sorted on its own, segments stay in stream order, and the visual-gap space pass restarts at a segment boundary so no space is synthesized across baselines. Lines without a hyphen join marker are one segment, so Arabic continuation merges (`ShouldSuppressLineBreakForArabicLineBreak`) behave as before. Results: `bug_431824298` extracts as `-hello-` / `-world\uFFFE借款` (the output the upstream embedder test expects), `bug_650` as `found at http://tutorial45.com/learn-autocad-basics-day\uFFFE166/`, `annots` and `weblinks` are plain LTR, and `bct1.pdf` page 4 table headers read left to right (`Dénominateur (10)=(2)-(3)+(4)+...`). Hyphen joins in `bug_1029` and `bug_781804` stop scrambling too (`Verita\uFFFEserum`). Corpus gate: 17 of 280 extraction files differ from the post-LEG-011 baseline, all of them the fixtures above or their copies (`bct`, `bct1`, `bct2` page 1 bullet `ـ` -> `-`, `tunisian_circular`); the other 263 are identical, but one of them, `res_annots_action_handling.pdf`, was an aborted run (empty output) in every baseline; see LEG-013. Known follow-up, not changed here: the `annots` fixture still shows a gap in `1 .7` / `pdfiu m` from the digit and letter spacing rules.

**Trailing space at the end of a page (LEG-013).** `bct3.pdf` page 1 aborted in `extract_arabic_text.exe` with the `std::deque::operator[]` assertion `__n < size()`. The space check at the start of `CPDF_TextPage::Init()` read `char_list_[i + 1]` for every U+0020 with `i > 0`, before testing whether that next glyph was a shadda. A space that is the last character on a page has no next element, so the read went one past the end. The read is now guarded by `i + 1 < nCount`. Every case that did not crash behaves as before. The block is not only logging: when a space follows alef (U+0627), waw with hamza (U+0624) or alef with hamza below (U+0625) and a shadda follows the space, it moves the following letter in front of the shadda and deletes the space. It therefore stays, and it still prints its debug lines to stdout. Test: `Bct3TrailingSpaceDoesNotReadPastEnd` loads every page of `testing/resources/bct3.pdf` (a copy of `build-ucrt64/bct3.pdf`) and expects characters on each page. Corpus: with the fix the corpus has 281 files, including `bct3`. 279 of the 280 files that were in the post-LEG-012 run are identical. The exception is `res_annots_action_handling.pdf`, which was empty in the post-LEG-010, post-LEG-011 and post-LEG-012 baselines. Reverting the guard reproduced the same assertion on it. With the fix it extracts 1090 bytes. `extract_corpus.py` discards exit codes, so an aborted run looks like an empty document. Check the exit code whenever a baseline file has zero bytes. Still open: `bug_782596.pdf` exits with `0x80000003` and prints nothing. That is a different failure from this one and was not analysed here.

**Column reading order on right-to-left pages (LEG-014).** In a two-column Arabic layout the left column was emitted first, because `ProcessObject()` walked page objects in stream order and nothing in the line-break path looked for a vertical gutter. `CPDF_TextPage::ProcessObjectsInColumnOrder()` now asks `cpdf_textpage_columns::PlanReadingOrder()` (`core/fpdftext/cpdf_textpage_columns.cpp`) for an XY-cut plan over the text-object rectangles: a vertical gutter (at least 10 pt and 1.5 times the median object height) splits a region into columns, otherwise the region is cut at its widest blank horizontal band. A split is accepted only when every column has at least 3 baselines, is at least max(140 pt, 12 times the median height) wide, and overlaps its neighbour vertically by at least half. On a page where at least one fifth of the objects are right-to-left (or have glyphs with no Unicode mapping), the columns of such a block are emitted rightmost first, each in stream order, and `BreakLineAtColumnBoundary()` closes the current line before each one so columns never share a line. Objects outside a block keep their stream position. Objects inside a multi-row table frame (more than two merged horizontal rules) are treated as one rectangle, so no gutter opens inside a table. An empty plan runs the previous loop unchanged. `testing/resources/arabic_two_column.pdf` page 7 and `Leg014TwoColumnArabicReadingOrder` cover the end-to-end case; limitation: wide-cell tables without ruling lines or with no more than two rules can still be taken for columns.

### 3.2 Arabic “Reshaper” — actual behavior in this codebase

**There is no standalone Arabic reshaper** (no initial/medial/final/final2 state machine, no lam-alef ligature composition step).

Instead:

| Stage | Behavior |
|-------|----------|
| **Font encoding** | Glyph ID → Unicode via ToUnicode + font-decoder cascade |
| **Presentation forms** | If ToUnicode returns `U+FBxx`/`U+FExx`, that codepoint is stored as-is unless covered by `GetUnicodeNormalization()` |
| **Emit** | Output is **Unicode abstract characters** suitable for downstream shaping (HarfBuzz, DirectWrite, etc.) — extraction does not re-apply OpenType `init`/`medi`/`fina` features |

**Font-decoder cascade** (`FontDecoderCascade::Decode`):

```
Tier 1: Glyph name postscript table (Tier1GlyphNameResolver)
Tier 2: FreeType cmap reverse lookup (Tier2FreetypeCmapResolver)
Tier 3: Pattern registry — learned / default (char_code → Unicode)
Tier 4: OCR placeholder token (needs_ocr = true)
```

`ResolveDisplayCharacter()` adds a **Western-digit-specific** correction: when ToUnicode and font-program disagree on `0–9`, prefer the font-program digit (fixes swapped Arabic/Western digit mappings in some embedded fonts).

### 3.3 BiDi algorithm — mathematical reorder to logical sequence

PDFium embeds **`CFX_BidiChar` / `CFX_BidiString`** (Unicode BiDi implementation). The Arabic layer wraps it with **index-aware emit** so combining marks stay attached.

#### Step A — Numeric pre-pass (`ReorderNumericClustersOnLine`)

Before BiDi segmentation:

1. Scan the temp line for `EN`/`AN` digit clusters (Western `0–9` and Arabic-Indic digits).
2. For each cluster in RTL context, **`SortDigitsWithinCluster`** reorders digit chars by display **X** (or reverses when all digits share the same X — degenerate overlap case).
3. Removes spurious inter-digit spaces when digits were split across text objects.

This ensures `2016` stays `2016` before the RTL mirror pass.

#### Step B — BiDi segmentation (`CFX_BidiString`)

Each codepoint receives a direction class. The string partitions into **segments** with uniform direction (`kRight`, `kLeft`, `kLeftWeak`, `kNeutral`, …).

**Segment on base letters only (LEG-001).** Arabic combining marks (shadda, harakat) are NSM and map to `kLeftWeak`, so segmenting the raw line gives every mark its own segment. RTL emission reverses segment order, which would emit `[Noon][Shadda][Alef]` as `Alef, Shadda, Noon` — the mark before its base (`إّن` instead of `إنّ`). `BuildLineEmitPlan` (`cpdf_textpage_diacritic_anchor`) therefore builds composite tokens (base + following `kPiece` marks, `BuildCompositeTokens`) and runs `CFX_BidiString` on the token leaders only; each segment maps back to its character range so a base and its marks always stay in one segment. If `temp_text_buf_` and `temp_char_list_` are out of sync, it falls back to segmenting the raw line. Lines without marks segment identically to before.

#### Step C — Segment emit

| Segment type | Emit strategy |
|--------------|---------------|
| **`IsAtomicDigitCluster`** | Forward index order — **no reversal** (protects dates, phone numbers, `35/2016`) |
| **RTL (`kRight`)** | `AppendIndexAwareRtlEmitOrder` — see below |
| **LTR / other** | Forward `AddCharInfoByLRDirection` |

#### Step D — Index-aware RTL emit (`AppendIndexAwareRtlEmitOrder`)

Naïve reversal breaks `lam + shadda` clusters. Because Step B keeps each base and its marks in the same segment, this walker now receives them together and emits `[base, marks]` in logical order (`BuildLineEmitPlan` returns the per-character `EmitStep` list that `EmitTempLineByBidiOrder` consumes). The custom walker:

```
for index m from seg_end-1 down to seg_start:
  if char is unattached diacritic:
    find nearest base consonant backward (skip spaces)
    emit [base, attached marks] in forward order
  else:
    emit base at m
    emit following kPiece diacritics forward
```

Then `AddCharInfoByRLDirection` applies Unicode mirror mapping (`GetMirrorChar`) for paired punctuation and appends to `char_list_`.

**Per-object mirror fix (limited scope):** `FixMirroredTextObjectOrder` runs **only** when the appended range has **no Arabic letters** but has BiDi digits on an RTL-context page with a mirrored text matrix. It re-sorts **LeftWeak** numeric runs by X — it does **not** reorder Arabic (forbidden by architecture rules).

---

## 4. Edge Case Handling (Mixed Scripts)

### 4.1 Arabic + Western digits

| Problem | Mitigation |
|---------|------------|
| Digits painted RTL-reverse in stream | `ReorderNumericClustersOnLine` + geometry sort |
| BiDi treats digit run as LTR island | `IsAtomicDigitCluster` → exempt from RTL reversal |
| Digits split across objects with spaces | Inter-digit space removal inside cluster |
| Slash/date separators (`25/04/2016`) | Separator chars allowed inside atomic cluster; sub-cluster sort when `weak_only_between && has_separator` |

### 4.2 Arabic + English / French phrases

BiDi naturally produces **directional runs**. An English proper noun embedded in Arabic becomes an **`kLeft`** segment surrounded by **`kRight`** Arabic segments — each segment emitted independently without reversing the other.

`rtl_context_on_page_` is set when:

- Viewer preference is R2L, **or**
- Any extracted char has bidi class `AL`/`R`, **or**
- A text object reports RTL writing mode.

Latin segments on an otherwise Arabic page still emit LTR forward.

### 4.3 Mixed fonts and forms

Each `CharInfo` retains its originating `CPDF_TextObject*`. Line-level operations use **display-space** geometry (`display_matrix_`) so different font sizes on the same line still participate in anchoring and digit sorting.

### 4.4 Generated vs semantic characters

| `CharType` | Meaning |
|------------|---------|
| `kNormal` | Extracted semantic character |
| `kGenerated` | Synthetic space from gap heuristics |
| `kPiece` | Part of a composite (bound diacritic, decomposed ligature piece) |
| `kNotUnicode` | Raw char_code fallback |
| `kOcrPending` | Tier-4 unresolved placeholder |

`kPiece` diacritics are skipped as standalone units during RTL index walk — they emit only with their base.

---

## 5. Diacritics (Tashkeel / Harakat)

Arabic combining marks (`U+064B–U+0652`, `U+0670`) are **Non-Spacing Marks (NSM)** in Unicode. PDFs routinely paint them **out of stream order** relative to their base consonant.

### 5.1 Pre-pass — space cleanup

`RemovePostDiacriticSpaces` strips a single `U+0020` immediately following a diacritic in the raw stream (`ن ّ ␠ إ` → `ن ّإ`) before geometry binding.

### 5.2 Three-tier geometric anchoring (`AnchorDiacriticsOnLine`)

All coordinates project through `display_matrix_` before comparison.

For each mark at display-space center `dia_x = (bbox.left + bbox.right) / 2`:

| Tier | Window | Stream constraint | Purpose |
|------|--------|-------------------|---------|
| **L1 Strict** | Exact `[left, right]` of base | Prefer backward-adjacent base on tie | Primary bind |
| **L2 Micro** | ±3.5 pt (scaled by display horizontal scale) | Base within **4 stream indices** | Slight misalignment |
| **L3 Macro** | L2 window + same baseline | **Neutral-only gap** between mark and base (spaces, marks, BiDi neutrals — **no consonants**) | Cross-word gaps like `إنّ` |

**Cross-tier tie-break:** smallest midpoint distance → stricter tier → **sandwich backward preference** (stream-adjacent backward base beats forward neutral-gap base).

**Shadda rule (`U+0651`):** `ShaddaMustNotBindToBase` rejects alef/waw/ya vowel letters — prevents `إّن` instead of `إنّ`.

After binding: mark spliced immediately after base; mark’s `CharType` set to **`kPiece`**.

### 5.3 RC-2 cross-line orphan carry

When a mark sits at end-of-line with no base on the same temp line:

```
CloseTempLine carry-out → pending_orphan_mark_ (display baseline Y stored)
Next CloseTempLine carry-in → prepend at index 0 → AnchorDiacriticsOnLine binds
```

Carried orphan binds only if candidate base shares stored baseline Y (±2 pt) and wins geometric match.

### 5.4 RTL wrap word repair (`NormalizeRtlWrapWordFragmentOnLine`)

After the wrap gate joins two PDF rows, paint order may look like:

```
… 2016 ق … بعد … لعتملا
```

BiDi alone yields `المتعل … 2016 ق`. Normalization:

1. Detect suffix fragment by **Y-row boundary** (only wrapped-row letters).
2. Find orphan `ق` at line start or isolated before suffix.
3. Append orphan to fragment → `…لعتملاق`.
4. Splice merged word after last `19xx`/`20xx` year cluster.

### 5.5 BiDi-safe emit of bound marks

`AppendIndexAwareRtlEmitOrder` treats **`base + kPiece marks`** as an atomic emission unit during backward index walk — marks are never separated from their base by naive RTL reversal.

### 5.6 Shadda output control

CMake option `PDFIUM_ARABIC_EXTRACT_SHADDA` (default **ON**):

- **ON:** `U+0651` emitted normally when bound.
- **OFF:** `ShouldEmitExtractedChar()` drops shadda in `AddCharInfoByLRDirection` / `AddCharInfoByRLDirection`.

### 5.7 Partial or shifted `/ToUnicode` (LEG-016)

Some producers (Adobe PDF Library / iTextSharp Word subsets, e.g. `SimplifiedArabic` as `Type0` / `Identity-H`) write a `/ToUnicode` CMap that maps letter glyphs to `U+0020`, names the wrong letter for some glyphs, and maps the justification kashida to alef. The following guards address this; none changes a font whose `/ToUnicode` and outline already agree.

- **Kashida fragment** (`CPDF_FontDecoderAdapter::IsKashidaFragment`): `/ToUnicode` names an alef but the glyph outline is smaller than 0.3 em. `ResolveDisplayCharacter` returns empty, so the glyph is skipped and the previous box is extended over its advance (no invented word space, no `ااااا` runs).
- **Dot refinement** (`RefineByDots`): the 32×32 raster in `SystemFontOutlineMatcher` cannot see dots, so ba/ta/tha/nun/ya (and jim/ha/kha, fa/qaf, ...) were confused. When `/ToUnicode` and the outline disagree on a fuzzy raster match, dots drawn on the outline (`CountOutlineDots`: small same-winding contours above or below the body; counters wind the other way) pick the family member that fits. A weak raster match (distance above 16) that only swaps a dot variant is dropped and `/ToUnicode` stays. Zero detected dots are never used as evidence, because dots can fuse with the body. Exact contour signature and per-font confirmed GID matches (`raster_distance < 0`) bypass fuzzy dot second-guessing.
- **Explicit empty destinations** (`CPDF_ToUnicodeMap::IsExplicitlyEmpty`): a `<code> <>` entry marks a cluster-continuation glyph. `ProcessTextObjectItems` skips it like an omitted glyph instead of emitting a Tier-4 `[UNRESOLVED…]` placeholder.
- **Per-font GID trust isolation & Simplified Arabic GSUB closure** (`SystemFontOutlineMatcher`, `DeriveGsubSingleLetterGids`):
  - Reference face GID trust (`trusted_faces_by_font_`) is tracked strictly per `font_obj_num` (never as a page-global boolean), and bold reference faces load with `,Bold` in their name so `CFX_FontMapper::FindSubstFont` does not reset weight to normal. This prevents a second font on the same page (e.g. `TimesNewRomanPSMT` alongside `SimplifiedArabic`) from contaminating `ReferenceOmitsGlyph`, and prevents omitted justification stretchers (e.g. Times New Roman `0x0467`) from being hijacked by another face's tatweel raster.
  - `Simplified Arabic` (regular and bold) is indexed alongside `Times New Roman` and `Arial`, with exact contour signatures and an OpenType `GSUB` single/alternate-substitution closure (`LookupType 1`, `3`, and `7` `ExtensionSubst`) seeded from Arabic `cmap` GIDs so contextual medial/final alternates (e.g. `0x02A8` final waw, `0x02B7` medial shin) resolve cleanly without adding cross-font fuzzy rasters.
- **Non-empty-outline `<0020>` fallback** (`CPDF_FontDecoderAdapter::ResolveBlankGlyphFallback`): if a glyph mapped to `U+0020` / `U+00A0` / `U+FFFD` has non-empty contours and misses the system reference matcher, the adapter checks (1) reverse lookup in the embedded face's own Unicode `cmap` and (2) exact `OutlineSignatureIndex` consistency against non-blank single-codepoint mappings within the same `CPDF_Font`. Real empty-contour spaces are never modified.
- **Invariants**: skipped glyphs take the same empty-result path as `ShouldDropOmittedGlyph`, so `char_list_`, `text_buf_` and `char_indices_` stay 1:1 (`LEG-022`). `ApplyDisplayConflictPolicy` and the `LEG-005`/`011`/`012` tests are unchanged.

### 5.8 Marked-content `/ActualText` BiDi direction and slot layout (LEG-017)

PDF `/ActualText` strings are always stored in logical Unicode order (ISO 32000-1 §14.9.4), whereas `CloseTempLine()` sorts glyphs by ascending visual X (`SortTempLineByVisualX`) and `BuildLineEmitPlan()` reverses RTL segments back into logical order. Previously, `CPDF_TextPage::ProcessMarkedContent` called `IsRightToLeft(*pTextObj)` on the underlying font/charcodes, so Arabic `/ActualText` backed by a Latin font (`Helvetica`, Variant A) or a `Type0` font without `/ToUnicode` (Variant C) received left-to-right `char_box`es and came out reversed.

- **Direction from `/ActualText`**: `GetActualTextFromContentMarks` reads the innermost mark dictionary that carries `"ActualText"` (so nested `/MCID` marks cannot clear it), and both `ProcessMarkedContent` and `IsRightToLeft` / `ObjectUnicodeText` inspect `/ActualText` before falling back to glyph charcodes. Any `/ActualText` with strong RTL sets `rtl_context_on_page_ = true`; LTR `/ActualText` leaves page direction untouched.
- **BiDi-inverse visual X slots & diacritic clustering**: combining marks share their preceding base's visual `char_box`, and when `/ActualText` contains strong RTL, logical segments are mapped to visual X slots as the exact inverse of `BuildLineEmitPlan` (RTL and RTL-context neutral segments laid out right-to-left, embedded Latin and digit runs left-to-right within their sub-span, `LEG-008` neutral-between-LTR-and-RTL honored).
- **Logical brackets (`LEG-009`)**: RTL `/ActualText` `CharInfo`s set `pre_mirrored = true` so `AddCharInfoByRLDirection` does not invert already-logical parentheses/brackets.

---

## Appendix A — End-to-end data flow diagram

```mermaid
flowchart TD
  A[PDF page content stream] --> B[ProcessObject tree walk]
  B --> C[Sort text objects by Y then X]
  C --> D[ProcessInsertObject line-break gates]
  D --> E[ProcessTextObjectItems glyph loop]
  E --> F{ToUnicode?}
  F -->|yes| G[ResolveDisplayCharacter]
  F -->|no| H[FontDecoderCascade tiers 1-4]
  G --> I[temp_char_list_ / temp_text_buf_]
  H --> I
  D -->|line break| J[CloseTempLine]
  I --> J
  J --> K[AnchorDiacriticsOnLine]
  K --> L[NormalizeRtlWrapWordFragmentOnLine]
  L --> M[ReorderNumericClustersOnLine]
  M --> N[CFX_BidiString segment]
  N --> O{segment type}
  O -->|digit cluster| P[Forward emit LTR]
  O -->|RTL Arabic| Q[AppendIndexAwareRtlEmitOrder]
  O -->|LTR Latin| P
  Q --> R[AddCharInfoByRLDirection]
  P --> S[AddCharInfoByLRDirection]
  R --> T[char_list_ / text_buf_ final]
  S --> T
  T --> U[FPDFText_GetText / extract_arabic_text]
```

---

## Appendix B — Debugging

| Flag / tool | Location | Effect |
|-------------|----------|--------|
| `PDFIUM_ARABIC_DIACRITIC_TRACE` | `cpdf_textpage_diacritic_trace.h` | Bind candidates, line gates, raw stream |
| `PDFIUM_RTL_DIGIT_TRACE` | `cpdf_textpage_digit_trace.h` | Digit cluster geometry |
| `PDFIUM_ARABIC_EXTRACT_SHADDA` | CMake → `cpdf_textpage_arabic_extract.h` | Include/omit shadda |
| `extract_arabic_text --numbered` | `samples/extract_arabic_text.cpp` | Line-numbered stdout dump |

Build and run instructions: `docs/build-arabic-text-extraction.md`.

Unit tests:

```bash
./fpdftext_unittests.exe --gtest_filter=CPDFTextPageDiacriticAnchorTest.*
./fpdftext_unittests.exe --gtest_filter=CPDFTextPageBidiOrderTest.*
./fpdftext_unittests.exe --gtest_filter=FontDecoder*
```

---

## Appendix C — Explicit non-goals

To avoid confusion with industry “Arabic OCR + reshaper” stacks:

- **No OCR engine** in the hot extraction path (tier 4 emits placeholders only).
- **No HarfBuzz / Unicode Arabic shaping** — no automatic `isol/init/medi/fina` selection on output.
- **No document-specific string patches** — fixes are geometry- and Unicode-category-driven only.
- **No second BiDi pass** in per-object mirroring for Arabic text — `CloseTempLine()` is the single RTL authority.
