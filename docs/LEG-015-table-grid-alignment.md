# LEG-015 — Dense and sparse Arabic table grid alignment

Working specification for LEG-015. This document supersedes, for implementation, the PDF blueprint `LEG-015 Technical Specification & Remediation Blueprint — Dense & Sparse Multi-Cell Arabic Table Grid Alignment (Legora _ PDFium) (1).pdf` in this directory. That PDF is the original proposal and is left unchanged.

LEG-015 covers reading-order and line-assembly failures inside multi-cell tables on RTL Arabic pages. It unifies CAND-006, CAND-010, and CAND-025. It does not change multi-column prose (LEG-014).

The PDF's headline figures (about 13 percentage points, 43.4% versus 96.1%) are not an acceptance gate. They are not backed by a corpus, a metric, or a script in this repo.

This file records what landed, what the tests did, and the regression that is still in the tree. Section 6 is the open work.

## 1. Scope

v1 was Reproducers 1–3 only.

| Id | Page | Failure |
|----|------|---------|
| R1 | `bct3.pdf` page 3 (sparse annex). `pdfium_an_and_cand.pdf` is not in `testing/resources` and is not a gate. | Header tokens and sparse numeric cells interleave or merge across cells. |
| R2 | `Cir_2026_10__ar.pdf` pages 32–34 | A wrapped cell whose top line sits a few points above the row's code is emitted as its own line, so `330RLABFTT`, `350RLABFTA`, `150 RCACA`, `170 RCACA`, and `260RCACA` split from the rest of the row. |
| R3 | Wide tables with two or fewer horizontal rules (CAND-010) | `FindColumns` treats the cell gutters as prose columns and emits the table column by column. |

`1part1-112461_v90_tcm11-112461.pdf` (Central Bank of Kuwait, landscape annex) was not a v1 gate. It was extracted afterward as a check. The extractions live next to the build, not in `testing/resources`:

| File | What it is |
|------|------------|
| `docs/before.txt` | Extraction before the LEG-015 edits. |
| `docs/after.txt` | Extraction after the gap-isolate and table veto (section 3.1). |
| `build-ucrt64/1part1-112461_v90_tcm11-112461-2.txt` | Extraction after the digit-run guard (section 3.2). |
| `build-ucrt64/1part1-112461_v90_tcm11-112461-3.txt` | Extraction after the cell-boundary change (section 3.3). |

Still not in this ticket:

- Pages with `/Rotate` 90, 180, or 270.
- Colspan and rowspan.
- Tab-delimited cell output.
- LEG-016 font-mapping corruption.
- A parenthesis whose outline is already mirrored (LEG-008).

## 2. Where the code lives

Names in the PDF that are not in this tree: `CPDF_TextPage::PlanReadingOrder`, `CPDF_TextPage::BuildLineEmitPlan`, `m_LineList`, `CPDF_TextLine`, `CPDF_Cell`, `CFX_WideString`, `CFX_WideTextBuffer`, `ApplyBiDiReordering`, `EmitRowRTL`, `m_charList`. Do not add those types.

| Piece | Where it lives |
|-------|----------------|
| Column planner | `cpdf_textpage_columns::PlanReadingOrder` in `core/fpdftext/cpdf_textpage_columns.cpp`. `FindColumns` is private to that file. |
| Table veto | `FindTableRegions`, `OrderTableRegion`. |
| Glyph comb | `CombCellStarts`. Called from `CombEmissionGroups` in `core/fpdftext/cpdf_textpage.cpp`. |
| Two-object header break | `BaselinePairBreaks`. |
| Table gate | `IsAcceptedTableRegion` in `core/fpdftext/cpdf_textpage_columns.cpp`, section 8. Called by `ProcessObjectsInColumnOrder` on every candidate from `FindTableRegions`. |
| Page rules | `CPDF_TextPage::CollectTableFrames` fills `horizontal_rule_segments_` from the merged horizontal rules. |
| Caller | `CPDF_TextPage::ProcessObjectsInColumnOrder`. |
| Per-cell line close | `FinishCellLine`, used by `BreakLineAtColumnBoundary` and by the comb. |
| Gap isolate | `IsolateStarts` / `BuildLineEmitPlan` in `core/fpdftext/cpdf_textpage_diacritic_anchor.cpp`. |
| Line close | `CloseTempLine` anchors diacritics, normalizes lam-alef, and emits. Table emission goes through this function. |

`char_list_` and `text_buf_` are not 1:1. The LEG-022 purge runs before `BuildCharIndices`. None of the LEG-015 edits rewrite `char_list_` after the line pipeline.

`FindColumns` still accepts a prose column only when the gutter is at least 10 pt and 1.5 times the median height, the column has at least 3 baselines, and the column is at least 140 pt wide. Two or three wide stacks stay prose. A grid is a table when every stack is narrower than 140 pt, or when there are at least `kWideTableMinStacks` (4) stacks.

## 3. What changed

Three edits landed, in this order. No `TableGrid`, no cell class, and no second text emitter.

### 3.1 Gap isolate, table veto, row bands

`BuildLineEmitPlan` splits a visual line into isolates before BiDi. A new isolate starts where the center-x gap between consecutive non-space glyphs is greater than both `kGapIsolateMedianRatio` (3) times that line's median gap and `kGapIsolateMinAbsolute` (40 pt). On an RTL line with more than one isolate, isolates emit right to left. A split isolate is RTL only when it contains a character of bidi class R or AL. One isolate keeps the page direction.

`FindTableRegions` groups object rectangles into a table when the same x slots recur: at least two stacks, at least three shared baselines, row pitch within twice the median gap, and a gutter of at least `max(10 pt, 1.5 times height)`. The first cut required every box in a stack to share the left edge of the first row, within 10 pt. `OrderTableRegion` emits each band top to bottom and right to left, and sets `starts_column` on every item after the first. `ProcessObjectsInColumnOrder` runs the veto on the original page-space rectangles, only on RTL pages, then `PlanReadingGroups` on what remains.

The anchor-column heuristic was not added. Cir row codes were still detached after the row-band pass, and the follow-up did not build it.

### 3.2 Digit-run guard

`IsolateStarts` no longer records a gap whose glyphs on both sides are ASCII digits. Those gaps are also left out of the median. A gap between a digit and a letter can still split. The 40 pt floor was not lowered.

This was added because section 3.1 scrambled column-number headers. A pure reverse such as `38…24` became `24–27` forward, then `34…28`, then `38…35`, once the row was cut into pieces and each piece was resolved on its own.

### 3.3 Cell boundaries (the comb regressed prose; fixed in section 10)

Three more cuts, aimed at the Kuwait pages that sections 3.1 and 3.2 did not change.

1. `IsTableGrid` matches a column by the intersection of the boxes' horizontal intervals, not by a shared left edge. After a grid is accepted, a one-box row is added when its interval overlaps exactly one column slot and its baseline is within one row pitch of the grid.
2. `CombCellStarts` takes display-space glyph centers. A gutter is a center step at least twice the median step. Four or more such gutters, within a factor of two of each other, start cells. A second branch treats every positive step as a gutter when the run is uniform (`max / min <= 2`) and the median step is at least `kMinGutterAbsolute` (10 pt). `CombEmissionGroups` emits those cells right to left and closes the temp line between them with `FinishCellLine`.
3. `BaselinePairBreaks` marks a line break between exactly two X-clusters on one baseline when those objects are not already in a table region or a `FindColumns` block. The same pair on three or more baselines returns nothing.

The center step is the wrong measurement. A wide Arabic letter (ص، ض، ط، ت، and a stretched ل) has a large center step while it still touches the letter before it. The uniform branch then makes every letter its own cell once the median step reaches 10 pt, and the bimodal branch peels off every wide letter when four or more of those steps are similar. Cells emit right to left, so the right-hand fragment comes out first. That is the regression in section 5. The empty gap between glyph boxes is the measurement that should replace the center step, and the uniform branch should not stay.

## 4. Tests

Unit tests added, all in the tree:

| Test | Asserts |
|------|---------|
| `Leg015Tables.TwoColumnProseIsNotATable`, `ThreeColumnProseIsNotATable` | `FindTableRegions` is empty. `PlanReadingOrder` still reads the right column first. |
| `Leg015Tables.WideFourColumnGridIsReadByRow` | Four wide stacks, order `{3,2,1,0, 7,6,5,4, 11,10,9,8}`, a line break on every cell after the first. |
| `Leg015Tables.NarrowGridIsATableAndNotProseColumns` | Two narrow stacks. `PlanReadingOrder` is empty. Row order is `{1,0, 3,2, …}`. |
| `Leg015Tables.RightAlignedNarrowColumnsIncludeAOneBoxRow` | Uneven left edges, shared right edge, plus a label-only row. Eleven boxes, row-major. |
| `Leg015Tables.UniformDigitPitchIsAComb` | Thirty-eight centers at a 15 pt pitch return 38 cell starts. This is the uniform branch. |
| `Leg015Tables.OneJustificationGapIsNotAComb` | One 28 pt gap among 12 pt steps returns nothing. |
| `Leg015Tables.TwoObjectsOnOneBaselineBreakTheLine` | One pair returns the later stream index. |
| `Leg015Tables.PairRepeatedOnThreeBaselinesIsNotAHeaderBreak` | Three baselines return nothing. The two-column prose fixture is unchanged. |
| `CPDFTextPageEmitPlanTest.CellGapIsolatesParenthesesFromArabic` | `(S.N.)` after a large gap is its own LTR isolate, emitted before the reversed Arabic. |
| `CPDFTextPageEmitPlanTest.ParenthesisCellJustAboveFloorStaysLtr` | The same split with a gap one point past 40 pt. |
| `CPDFTextPageEmitPlanTest.JustifiedGapBelowMedianRatioStaysOneSegment` | A 28 pt gap inside Arabic stays one RTL segment. |
| `CPDFTextPageEmitPlanTest.DigitRunGapDoesNotSplitColumnNumbers` | `24 25 26 27 28 29` with a 50 pt shift between `27` and `28` matches the unsplit plan. |

`fpdftext_unittests` after section 3.3: 223 tests, all passed. Build is MinGW UCRT64 in `build-ucrt64`, `ninja -j 2`.

Corpus checks that passed:

| Check | Result |
|-------|--------|
| `bct2.pdf` after 3.1 (once the 40 pt floor was in) | Identical to `build-ucrt64/bct2.txt` once `[DIACRITIC_ANCHOR]` trace lines are ignored. |
| `bct3.pdf` after 3.1 | Identical to its `build-ucrt64` baseline. |
| `bct2.pdf` after 3.2 and again after 3.3 | Still identical. Letter step on that file is under 10 pt, so the uniform comb does not fire. |
| LEG-014 column fixtures | Still right-column-first. |

Corpus checks that did not pass, and were left as recorded:

| Check | Result |
|-------|--------|
| `bct.pdf` after 3.1 | 12 lines changed. Some French code-table labels became reading order. Some spaces glued (`TTrimestre`, `RCM00`). |
| `Cir_2026_10__ar.pdf` after 3.1 | 66 lines changed, mostly a space moving to the end of a line (`j XML` to `jXML`). Row codes on the annex page stayed on their own lines. Anchor column was not added. |
| Kuwait PDF after 3.1 (`docs/after.txt` versus `docs/before.txt`) | Dense grids unchanged. Four lines on pages 68–69 changed. `12…23` became ascending. `38…24` and `26…14` became mixed. `الائنماني (9) FRS I وفقا` became `الائنمانيI FRS (9) وفقا`. |
| Kuwait PDF after 3.2 (`-2.txt`) | Pages 68–69 match `docs/before.txt` except that same IFRS line. Column numbers are one reversed run again (`1110987654321`, `232221…12`, `383736…24`, `131211…1`, `262524…14`). `(.N.S(` and `(Name Bank(` unchanged. |
| Kuwait PDF after 3.3 (`-3.txt` versus `-2.txt`) | Tables 9 and 10, forms أ.م (4) and أ.م (5), and the 38-column headers are not fixed. Prose regressed. See section 5. |

The Cir oracle (row code on the same line as the rest of the row) was specified for v1 and was not added. The index round trip on a synthetic table PDF was added with the section 8 gates.

## 5. Regression in `-3.txt`

Compared with `-2.txt`, 35 pages changed: 0–6, 10, 12–13, 16, 18, 21, 23, 27, 41, 44–60, 68–69. The new text is a line break inside a word, and on some pages the right-hand fragment is emitted first. Those pages were clean before section 3.3.

Mid-word splits on ص، ض، ت، ط، ل:

| Page | Before | After |
|------|--------|-------|
| 2 | الغرض | الغر, then ض |
| 2 | التسهيلات | التسهيلا, then ت |
| 2 | وضع | و, then ضع |
| 2 | شخصية | شخ, then صيـة |
| 10 | المخصص | المخ, then ص, then ص |
| 10 | الأشخاص | الأشخـا, then ص |
| 13 | القبولات المصرفية | القبولا, then ت الم, then ص, then رفية |
| 44–60 | أرصدة التسهيلات | أر, then صدة التسهيلا, then ت |

Line-fragment reordering:

| Page | What happened |
|------|----------------|
| 0 | Contents item هـ splits into 22 single-letter or fragment lines, reverse order. `) 2/رب…` is at the top and `ه– (` is at the bottom. |
| 3 | `1 - الماليــــــــــــــــــة : يشمل هذا البند…` breaks on الأ / صول, and `يشمل هذا البند…` is emitted above the heading. |

Pages 68–69 also gained short fragments at the bottom (`ثلللقااااااننو`, `:`, `بب`, `ي`) where a wide-pitch run was cut. The column-number strings on those pages did not split.

`bct2.pdf` did not show this. Its letter step stays under the 10 pt uniform floor.

## 6. Still unresolved on the Kuwait PDF

Unchanged from `-2.txt` to `-3.txt`, and still open:

| Pages | What is still wrong |
|-------|---------------------|
| 36–37, tables 9 and 10 | Row numbers 1–25 are a vertical strip, then the 26 labels `ضمانات حكومية` through `الإجمالــــــي`. Headers (`العملاء المقيمين* …`, `ضمانات عينية تغطي التسهيلات …`) stay one line. The boxes do not form the overlap grid. |
| 24–25, forms أ.م (4) and أ.م (5) | Side-by-side headers stay one line (`بنك الكويت المركزي الإشارة : …`, `.قـطـــاع الرقــابــــــة التاريـخ : …`, `إدارة الرقابة المكتبيـة مذكرة شطب العملاء`). |
| 68–69, مرفق رقم (1) and (2) | Column numbers stay one reversed string. `(.N.S(`, `(Name Bank(`, `(ce balan Loan(` stay mirrored. Data rows stay unaligned. |
| 21–23, 28–35, 45–60 | Dense grids stay smeared. Several of these pages are also in the section 5 regression. LEG-016 wrong glyphs on these pages are a separate ticket. |

## 7. Explicitly rejected from the PDF

- Stage A `SynthesizeTableGrid` as a v1 type. A projection over the whole page cuts through prose.
- Stage C `EmitRowRTL` and per-cell BiDi that bypasses `CloseTempLine`. That drops diacritic anchoring, lam-alef normalization, and orphan-mark carry.
- Stage D rewriting `char_list_` before `BuildCharIndices`.
- Option B as written. Filtering table indexes out of `PlanReadingOrder` drops those objects unless the caller emits them, and it breaks `PlannedItem.index`.
- A weighted `ScoreTableLikelihood` over cell strings. Wrapped cells, which R2 is made of, would lose a score that treats long text as prose.
- Using an empty `PlanReadingOrder` to mean row-major order. It means stream order.

## 8. LEG-015E negative gates (`IsAcceptedTableRegion`)

`FindTableRegions` only looks at geometry, so it also returns justified prose columns, numbered lists and bullet lists. `ProcessObjectsInColumnOrder` now runs every candidate through `IsAcceptedTableRegion` before any object is marked as a table cell. A rejected region's objects stay with the prose planner, so none is dropped.

### 8.1 Defects found and fixed

| Defect | Fix |
|--------|-----|
| `horizontal_rule_segments_` was declared and never filled. Every region scored 0.55, below the 0.65 threshold, so the gate rejected everything. | `CollectTableFrames` clears it and fills it with the merged horizontal rules (page space, same space as the text rectangles). |
| Rules were a requirement, not evidence. A table without interior rules could never pass. | A candidate starts at `kTableBaseScore` (0.70). Each interior rule adds `kInteriorRuleBonus` (0.05, at most three). Vetoes subtract. |
| The caller passed no text, so `IsMarkerOnlyColumn` treated every column narrower than 24 pt as markers. Columns of `SAR`, `EUR`, `2.78%` and `1-25` were vetoed. | The caller passes each object's Unicode (`ObjectUnicodeText`, glyphs with no mapping left out). The helpers work on `std::wstring`. |
| `JustifyPenalty` counted any column with flush edges as prose, so a uniform code column lost 0.85. | `IsJustifiedProseColumn` needs a width of at least 7 line heights, at least three words per object when text is known, and flush edges on 70% of the lines but the last. The veto needs two such columns. |
| Indices were used unchecked in `ComputeRegionBounds`, `ClusterRegionColumns` and the sorts. | The gate copies the region into a compact vector of normalized, finite rectangles. Out-of-range indices are skipped. Every later index is in range by construction. The inputs are `const` and are never modified. |

### 8.2 Decisions

| Gate | Rule |
|------|------|
| TC-015-11 markers | A column is text-marker when at least 75% of its objects are only a marker: a bullet (including U+2212 and Word's Private Use bullets U+F0A7, U+F0B7), `1.`, `12)`, `(3)`, `1-`, `a)`, or an Arabic ordinal word. Digits may be ASCII, Arabic-Indic or Extended Arabic-Indic. A bare number is data. `2.78%` and `1-25` are data because text follows the terminator. A column with at least 35% data tokens is content. |
| TC-015-11 geometry only | With no text, a marker-sized box (22 pt or 2.6 line heights) is a marker only when another column has more baselines, there are fewer than three columns, and the region has no interior rule. The same count of baselines is a table. |
| TC-015-12 rules | A rule counts when it covers at least half of the region width, is shorter than 88% of the page width, and is not within `min(6 pt, 6% of the height)` of the top or bottom. Two or more interior rules are a grid: marker columns count as content and the justified veto is lifted. |
| TC-015-09, -10 | At least two justified prose columns, wide or narrow, subtract 0.85. One justified column beside data is a table. |
| TC-015-13 | One cluster with at least three lines at an even step (largest step at most 1.45 times the smallest) is bullets or verse. |

### 8.3 Tests

`fpdftext_unittests`: 245 tests, all passed (was 223). The gate was also checked by mutation: setting `kJustifiedPenalty` and `kInteriorRuleMinCoverage` to 0 fails the four tests that cover them.

| Test | Asserts |
|------|---------|
| `Leg015eGate.WideJustifiedColumnsAreRejected`, `NarrowJustifiedColumnsAreRejected` | TC-015-09, -10, with and without text. |
| `OneJustifiedColumnBesideDataIsATable`, `RuledGridIsNotVetoedAsJustifiedProse` | One justified column is not enough. Two rules lift the veto, one rule does not. |
| `NumberedListIsRejected`, `NumberedListWithoutTextIsRejectedByGeometry` | TC-015-11 for twelve marker spellings, and the geometry fallback. |
| `RuledNumberedGridIsATable` | The same list with interior rules is a table. |
| `OnlyInteriorRulesCount` | TC-015-12: page-wide, perimeter and short rules are ignored. A reversed segment is the same segment. A zero page width disables only the page-wide test. |
| `ShortLineVerseIsRejected`, `BulletColumnBesideShortLinesIsRejected` | TC-015-13. |
| `NarrowDataColumnsAreTables`, `DataColumnWithDashCellsIsATable`, `ThreeNarrowColumnsAreATableWithoutText`, `BareNumbersAreDataButNumbersWithADotAreMarkers` | `SAR`, `EUR`, `USD`, `PDF`, `XML`, `2.78%`, `1-25`, `12,345`, `10/12`, `25`, `$5` and an Arabic-Indic percentage stay tables. |
| `OutOfRangeIndicesAreIgnored`, `DegenerateRegionsAreRejected`, `ShortTextVectorAndBadPageWidthAreSafe`, `NonFiniteAndReversedRectsAreHandled`, `InputsAreNotModified` | Bounds, NaN and infinity, short text vectors, and constness. |
| `CPDFTextPageAlefShaddaTest.AcceptedTableKeepsIndexInvariants` | LEG-022 on a real in-memory PDF. A 4 by 2 grid is emitted cell by cell: eight cells, seven generated `\r\n` pairs, the purge inside one cell, `ExpectIndexInvariants` and every char box inside its column. |
| `RejectedListKeepsIndexInvariants`, `TableAndListAreStableAcrossLoads` | The numbered list stays prose (`1. text` on one line), the purge still applies, the invariants hold, and a second load gives the same text. |

The two in-memory PDF tests use a Type3 font (`BuildPdf(content, type3_font=true)`). The Type1 font in the older tests has no glyph for its control-code range, so every object is zero high and the table detector sees no rows. A Type1 font with printable codes is not usable either: the font decoder drops a character when the glyph disagrees with `ToUnicode`.

### 8.4 Corpus

| Check | Result |
|-------|--------|
| `bct2.pdf`, `bct3.pdf` | Identical to their baselines (`[DIACRITIC_ANCHOR]` lines ignored). |
| Kuwait PDF pages 24, 25, 36, 37, 68, 69 | Output equals the pre-gate output. These pages produce no candidate region, so the gate does not run. |
| All ten PDFs in `build-ucrt64`, before section 9 | No candidate region on any page. `IsTableGrid` needed the same box count in every row, which real tables rarely meet. Section 9 changes this. |
| `Cir_2026_10__ar.pdf` | 128 lines differ from `Cir_2026_10__ar.txt` (1754 lines against 1700). Words sit on their own lines. This is the section 5 glyph-comb regression, which is not fixed. The gate is not involved, because the circular has no candidate region. |

### 8.5 Limits

- Without text, a one-line-per-item bullet list looks the same as a two-column table, and is accepted. With text, the bullet column is rejected.
- Verse written as two hemistich columns of even line step is accepted as a table. Geometry cannot tell it from a table.
- Without text, a uniform flush column at least 7 line heights wide counts as justified. Two of them are rejected. The object text, when known, rules this out.
- A lone `-` is a marker, so a column of nothing but `-` is a marker column. A column with other cells is not.
- Section 5 (comb splitting inside words) was open when this section was written. Section 10 fixes it.

## 9. Equal-row runs in FindTableRegions

Section 8 found that the table path never ran on a real page. FindTableRegions handed every multi-box row of the page to IsTableGrid, which needs the same box count in every row. A page with header rows of three, four or six boxes above a table could never pass.

SplitAtBoxCount now splits the multi-box rows into maximal runs of consecutive rows with the same number of boxes. SplitAtRowPitch then runs on each run, and IsTableGrid tests each result. One-box rows are still claimed afterwards when they hit exactly one column slot. A run needs at least kMinColumnBaselines (3) rows, and the existing width rule still applies: every stack narrower than 140 pt, or at least four stacks. IsAcceptedTableRegion then runs on each candidate.

### 9.1 Result on the Kuwait PDF

The detector change alters three of 70 pages. -8 is the new output. -7 and -6 were byte-identical to each other.

| Page | Before | After |
|------|--------|-------|
| 36 (table 9) | Row numbers 1–25 in one strip, then the 25 labels. | Each number is followed by its own label (1, ضمانات حكومية, 2, ضمانات من بنوك, …, 25, أخرى). Header lines are unchanged. The total row reads الإجمالــــــي000000: label and amounts share a line, with no space between them. |
| 37 (table 10) | Same as page 36. | Same as page 36. |
| 53 | Dense grid of mixed-up glyphs (LEG-016). | Still mixed up. Some cells moved to separate lines. No gain or loss in readable text. |

Pages 24, 25, 68 and 69 are line for line the same. The prose pages are unchanged by this step, because no prose page produced a candidate that the gate accepted.

| Check | Result |
|-------|--------|
| ct2.pdf, ct3.pdf | Identical to their baselines. |
| ct.pdf, ct1.pdf, Cir_2026_10__ar.pdf | Identical with and without section 9 (compared per page with the old grouping restored by a temporary switch). Their differences from the old baseline files, where there are any, predate section 9 and were not traced further. |

### 9.2 Tests

pdftext_unittests: 249 tests, all passed (was 245).

| Test | Asserts |
|------|---------|
| Leg015Tables.RunOfEqualRowsIsATableAmongRowsOfOtherWidths | Header rows of three and four boxes, eight two-box rows and a six-box total row give one region with exactly the eight rows. |
| Leg015Tables.RowOfAnotherWidthSplitsTwoTables | A three-box row between two four-row runs gives two regions. |
| Leg015Tables.TwoEqualRowsAreNotATable | A run of two rows is not a grid. |
| Leg015Tables.NumberedRunIsAcceptedByTheGate | A bare-number strip beside ragged labels passes IsAcceptedTableRegion. |

### 9.3 Limits

- A table whose rows differ in box count is cut at each change. A table with one wrapped, two-object cell splits into two regions, and a run shorter than three rows is dropped.
- The label and amounts of the total row on pages 36 and 37 are on one line with no space. The gap-isolate step does not add one.
- The tables on pages 24–25 (forms) and the dense grids on 21–23, 28–35, 45–60 and 68–69 still produce no candidate.
- A row-numbered table whose numbers are written 1. is a list to the gate unless it has two interior rules.
- The prose regression in section 5 was open when this section was written. Section 10 fixes it.

## 10. Comb gutter floor (fixes section 5)

The comb in section 3.3 is measured on the empty gap between glyph boxes (`CombCellSpanStarts`), not on the glyph-center step. It still cut prose. On a justified line the letter gaps are about 1 pt and the word gaps about 5 pt. The word gaps are at least twice the median positive gap, they are uniform, and there are four or more of them, which is the definition of a comb. Kuwait pages 4, 5 and 18 came out with one word per line.

`CombCellSpanStarts` now also requires each gutter to be at least `max(kMinGutterAbsolute, kMinGutterHeightRatio * median glyph height)`. This is the same width as a column gutter: 10 pt, or 1.5 glyph heights. `GlyphDisplaySpanX` gained a `height` field, which `GlyphDisplaySpan` fills from the glyph box. A word space is a fraction of an em, and a table column gap is wider than the glyph is high.

### 10.1 How the floor was chosen

The floor was tried at 0, 6, 8, 10 and 12 pt. Each output was compared page by page with the output of the same build with the comb switched off.

| Floor | Result |
|-------|--------|
| 0 | Kuwait pages 4, 5 and 18 differ from "comb off" (prose cut into words). |
| 6, 8, 10, 12 | Kuwait, the circular, `bct`, `bct2` and `bct3` all equal "comb off" on every page. |

On this corpus the comb now fires nowhere. The floor is the column-gutter width and not the smallest value that works, so it is the same rule the column planner uses.

### 10.2 Result

- Kuwait prose pages are restored. Against `docs/before.txt`, only 15 pages differ: 24, 25, 28-37, 53, 67 and 68. All are table or form pages.
- Kuwait output with this change: `build-ucrt64/1part1-112461_v90_tcm11-112461-9.txt`. It differs from `-8` on pages 4, 5 and 18 only.
- The circular pages 32-34 still differ from the old baseline file. The cause is the gap-isolate step from section 3.1, not the comb.

### 10.3 Tests

`fpdftext_unittests`: 254 tests, all passed. The helper `GlyphRuns(cells, glyphs, glyph_width, inner_gap, gutter, height)` builds the spans.

| Test | Asserts |
|------|---------|
| `Leg015Tables.JustifiedWordGapsAreNotAComb` | 6 words of 4 glyphs, 1 pt letter gaps, 5 pt word gaps, 10 pt glyph height: no cell starts. |
| `WideEvenGuttersBetweenGlyphRunsAreAComb` | 6 runs of 3 glyphs, 14 pt gutters, 5.4 pt height: starts 0, 3, 6, 9, 12, 15. |
| `GutterFloorScalesWithGlyphHeight` | With 12 pt glyphs a 14 pt gutter is not a comb and a 20 pt gutter is. |
| `UnknownGlyphHeightUsesTheAbsoluteFloor` | With no height a 14 pt gutter is a comb and an 8 pt gutter is not. |
| `UnevenGuttersAreNotAComb` | Moving the last two runs 30 pt right gives no cell starts. |

### 10.4 Limits

- A justified line with four or more word gaps of at least 10 pt and 1.5 glyph heights would still be cut. No page in the corpus has one.
- A row of single digits at equal pitch has no gap twice the median, so it is not a comb here. The 38-column header on pages 68 and 69 stays one reversed string, as in section 6.
- `CombCellStarts` (the center-step version) is no longer called by `CPDF_TextPage`. It stays because its tests describe the uniform-pitch case.
## 11. TC-015-04, TC-015-05 and TC-015-06

Three fixes, each behind its own narrow rule. Each was found by dumping the page objects (LEG015_DUMP=1) and the table/row decision (LEG015_DEBUG=1).

| Case | Cause | Fix |
|------|-------|-----|
| TC-015-04 (pages 36-37, tables 9 and 10) | The total row الإجمالــــــي plus six   cells has one label that overlaps no column slot, so it was left out of the region and printed as a stream line. | FindTableRegions claims one more multi-box row under the last region row when its boxes sit within kSummaryRowPitchFactor (1.5) row pitches, none is already claimed and exactly one box lands in each column extent (the union of the region's boxes over a slot). Header rows above the grid stay out. |
| TC-015-05 (pages 24-25, 36-37, forms أ.م 4 and 5) | These pages have no table and no prose columns, so they took the stream path, which joins the objects on a baseline. Issuer and reference cells came out as one line. | FindSideBySideRows finds baseline bands with exactly two clusters at least max(kFormGutterAbsolute = 40, kFormGutterHeightRatio = 4 x median height) apart, each with one or two text labels (3 or more letters, horizontal, not a list marker). ProcessObjectsInColumnOrder emits each such row as two groups, right cell first, so the cell ends its line and any leading full stop or dot leader stays in its own cell. A row is dropped if other ink shares its vertical range (wrapped header) or a cell has more than kFormCellMaxLabels (2) labels (a table header, such as ct3.pdf page 3). |
| TC-015-06 (pages 68-69, مرفق رقم 1 و 2) | BuildLineEmitPlan reversed a Latin-only cell on an RTL page, so (S.N.) became (.N.S( and (Bank Name) became )Name Bank(. | A cell with Latin letters, no Arabic letter and RTL page context is an LTR isolate. Cells with an Arabic letter, or with no Latin letter (digits), keep the page direction. |

### 11.1 Tests

- Leg015Tc01504Collateral (columns): 26-row schedule (rows 1-25 plus total) is one table, every index and total amount on its label's row band, independent of stream order, accepted by the gate when ruled; a misaligned control (two labels that trade places trade rows, so the pairing is by geometry); summary-row negatives (two boxes in one column, or a row far below the grid, is not claimed).
- Leg015Tc01505FormHeader (columns): gutter split, leading full stop, stream-order independence, title beside a label, controls (narrow gutter, three cells, list marker, rotated or single-glyph cell, wrapped cell, table header with four labels, two-label cell).
- CPDFTextPageEmitPlanTest.* (diacritic anchor): Latin-only cell, sentence, no RTL context, Arabic control, mixed cell, two Latin cells, Arabic plus Latin cells.
- CPDFTextPageAlefShaddaTest.*Header* (in-memory PDF): bilingual annex header and the form header, with index invariants.

### 11.2 Corpus

Compared with the same build with the three rules switched off, per page: 1part1-112461 pages 24, 25, 36, 37, 53, 68, 69 only; ct3.pdf none; Cir_2026_10__ar.pdf page 34 (RLABFTT330, now as mutool reads it); ct.pdf/ct1.pdf pages 1 and 3 (French lines were reversed in word order; the numerator and denominator labels البسط / المقام are now two cells); ct2.pdf the footer URL www.legislation-securite.tn (was reversed).

### 11.3 Limits

- Pages 68-69: the 11/38-column number header is still one reversed digit string (1110987654321); single digits at equal pitch have no gap (section 10.4).
- Generated spaces between glyphs of a few Latin words remain (Borrowe r’ s, colu m ns). They come from glyph positions, not from ordering.
- Page 53 changed with the grid fix, but it is a LEG-016 wrong-glyph page.
- The form-row rule needs an RTL page and objects of 3 or more letters. A form whose label is a single object per cell with a dot leader in the same object is already handled by the stream path.
- Rotated text, such as the stray م on page 37, is a font/rotation limit, not a layout one.
## 12. TC-015-07 floated summary table beside prose

Spec: FloatedSideBySideTable_TopYReMerge (LEG-015B, Step 3 + Top-Y merge). A prose paragraph with a compact summary table beside it. The cells (الحد الأدنى : 15 000 د.ك, الموعد : 10 أيام عمل) must not land between two lines of the sentence.

### 12.1 Audit

There is no separate "Top-Y re-merge" pass in the code. The same result comes from three places, and none of them handled this page:

- FindTableRegions needs two full rows of at least two boxes; the paragraph lines add a third box to some rows and a single box to the others, so no region forms (aw_table_candidates=0).
- PlanReadingGroups / FindColumns need every column to be at least kMinColumnWidthAbsolute (140 pt) wide with three baselines. The table is narrower, so the whole page is rejected and stays in stream order.
- FindSideBySideRows (TC-015-05) needs exactly two clusters in a row, and the table's own label/value gap makes three, so it does not apply either.

In stream order the objects are merged line by line, so the output was the paragraph line, a table cell, the next paragraph line, and so on (reproduced with a Type3 page; one row also glued a cell into the paragraph line).

### 12.2 Fix

FindFloatedColumns (cpdf_textpage_columns.cpp) runs inside the PlanReadingGroups recursion, after FindColumns fails on a region. It splits the region at vertical gutters like FindColumns and accepts it when:

- exactly one cluster is prose-wide (140 pt, 12 x median height) and has three baselines;
- the other clusters (at most kFloatedMaxClusters = 8 in all) are on one side of it and have two baselines (kFloatedMinSideBaselines);
- the two overlap vertically by half of the shorter;
- at least three quarters of the side objects are wider than a marker (kMarkerMaxWidth, kMarkerWidthHeightRatio). A bullet or number column beside text is a list, not a table. Without this rule Cir_2026_10__ar.pdf pages 15, 23-26 split every - bullet from its line.

The paragraph is read whole, then the compact block in row bands (OrderTableRegion, right to left), one cell per line. On an RTL page the right block is read first, so a table on the right comes before the paragraph. The groups are the existing ReadGroup type, so the char_list_, 	ext_buf_ and char_indices_ paths are unchanged.

### 12.3 Tests

- Leg015Tc01507Floated (16, columns): two blocks with the stream alternating; line starts; each index once; table on the right; one object per table row; table rows off the paragraph baselines; heading and footer keep their place. Controls: paragraph alone, table alone, bullet column, one side line, blocks on both sides, narrow gap, LTR page, two prose columns, bad input.
- CPDFTextPageAlefShaddaTest (6, in-memory Type3 PDF with ExpectIndexInvariants): exact text for the alternating stream, three stream orders giving the same text, one-object table rows, and controls (paragraph alone, table alone, bullet column).
- With the fix switched off, 10 of the 22 new tests fail (all positives, 3 of them integration). The controls pass either way.

### 12.4 Corpus

Compared with the same build with the rule switched off: no page differs in 1part1-112461, ct, ct1, ct2, ct3 or Cir_2026_10__ar.

### 12.5 Limits

- RTL pages only. The paragraph must be 140 pt wide with three baselines. A one-line paragraph, or a table with one baseline, is not treated as a block.
- A table on each side of the paragraph, or two prose-wide stacks, is not handled here (the second is the LEG-014 column case).
- Geometry only: blank objects with wide rectangles between the blocks can close the gutter, as they can for FindColumns.
- A number with an ordinary space (10 000) on an RTL page reads as two numbers, right to left; this is the existing BiDi rule, not a layout one.
- The corpus has no page with this layout, so the behaviour is covered by the synthetic tests, not by a real PDF.