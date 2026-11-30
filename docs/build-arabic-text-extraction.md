# Building PDFium for Arabic text extraction

This guide covers CMake/Ninja builds on **Windows with MSYS2 UCRT64**, focused on:

- **`pdfium`** — main library target (`libpdfium.a` when unit tests are enabled)
- **`fpdftext_exported`** — text extraction slice (`core/fpdftext/`, linked into pdfium)
- **`extract_arabic_text`** — sample that dumps extracted text (UTF-8) from a PDF
- **`fpdftext_unittests`** — unit tests for diacritic anchoring, BiDi order, font decoder

The project uses the **CMake** build in the repo root (`CMakeLists.txt`), not Chromium GN.

---

## Prerequisites

### 1. MSYS2 UCRT64

Install [MSYS2](https://www.msys2.org/), then open the **UCRT64** shell (not MSYS or MINGW64).

Install toolchain and libraries:

```bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-freetype \
  mingw-w64-ucrt-x86_64-lcms2 \
  mingw-w64-ucrt-x86_64-libjpeg-turbo \
  mingw-w64-ucrt-x86_64-zlib \
  mingw-w64-ucrt-x86_64-icu
```

CMake **3.31+** is required (`cmake_minimum_required` in root `CMakeLists.txt`).

### 2. Run builds from UCRT64

Always configure and build from the **UCRT64** environment so `cmake`, `ninja`, and `c++` resolve to `D:/msys64/ucrt64/bin/`.

PowerShell/CMD can run the produced `.exe` files, but **do not** run `cmake --build` from PowerShell unless that shell’s `PATH` includes UCRT64 tools — mixed shells often fail with silent or empty compiler errors.

---

## First-time configure

From the repo root (`PDFium/`):

```bash
cd /d/legora/pdfium_core/PDFium

mkdir -p build-ucrt64
cd build-ucrt64

cmake -G Ninja .. \
  -DPDFIUM_BUILD_FPDFTEXT_UNITTESTS=ON \
  -DPDFIUM_BUILD_SAMPLES=ON
```

| CMake option | Default | Purpose |
|--------------|---------|---------|
| `PDFIUM_BUILD_FPDFTEXT_UNITTESTS` | `OFF` | Builds `fpdftext_unittests`; fetches GoogleTest on first configure (network) |
| `PDFIUM_BUILD_SAMPLES` | `ON` | Builds `extract_arabic_text` |
| `USE_STATIC_LIBRARY` | `OFF` | Forced **`ON`** when unit tests are enabled (MinGW export requirements) |

Optional release build:

```bash
cmake -G Ninja .. \
  -DCMAKE_BUILD_TYPE=Release \
  -DPDFIUM_BUILD_FPDFTEXT_UNITTESTS=ON \
  -DPDFIUM_BUILD_SAMPLES=ON
```

Re-configure after changing CMake options:

```bash
cd /d/legora/pdfium_core/PDFium/build-ucrt64
cmake ..
```

---

## Building PDFium

PDFium is the main library target produced by CMake. Arabic text extraction changes live in **`fpdftext_exported`**, which is linked into **`pdfium`**.

### Target layout

```
fpdftext_exported   ← core/fpdftext/*.cpp (text page, diacritic anchor, BiDi order, …)
        ↓
     pdfium          ← full library (fpdfapi, fpdfsdk, fxge, … + fpdftext_exported)
        ↓
extract_arabic_text ← sample executable (links pdfium only)

fpdftext_unittests  ← links pdfium + fpdftext_exported (MinGW static group)
```

With `PDFIUM_BUILD_FPDFTEXT_UNITTESTS=ON`, **`USE_STATIC_LIBRARY` is forced ON** — you get `libpdfium.a` and `libfpdftext_exported.a`, not a shared `pdfium.dll`.

### Build the library

From `build-ucrt64/`:

```bash
# pdfium (rebuilds fpdftext_exported first if its sources changed)
cmake --build . --target pdfium -j 4

# fpdftext slice only (faster when iterating on text extraction)
cmake --build . --target fpdftext_exported -j 4
```

After either command, relink dependents:

```bash
cmake --build . --target extract_arabic_text -j 4
cmake --build . --target fpdftext_unittests -j 4
```

Or build library + dependents in one step:

```bash
cmake --build . --target pdfium extract_arabic_text fpdftext_unittests -j 4
```

### What to rebuild after editing…

| Changed files | Minimum rebuild |
|---------------|-----------------|
| `core/fpdftext/**` | `fpdftext_exported` → then `pdfium` or `extract_arabic_text` / `fpdftext_unittests` |
| `fpdfsdk/fpdf_text.cpp`, other SDK/API | `pdfium` → relink sample/tests |
| `samples/extract_arabic_text.cpp` | `extract_arabic_text` only |
| `core/fpdftext/*_unittest.cpp` | `fpdftext_unittests` only |
| `CMakeLists.txt`, trace headers | `cmake ..` then rebuild affected targets |

Ninja tracks dependencies: building `pdfium` automatically rebuilds `fpdftext_exported` when its object files are stale.

### Clean rebuild

When the build tree is corrupted or CMake options changed drastically:

```bash
cd /d/legora/pdfium_core/PDFium
rm -rf build-ucrt64
mkdir build-ucrt64 && cd build-ucrt64

cmake -G Ninja .. \
  -DPDFIUM_BUILD_FPDFTEXT_UNITTESTS=ON \
  -DPDFIUM_BUILD_SAMPLES=ON

cmake --build . -j 4
```

Soft clean (recompile everything, keep CMake cache):

```bash
cd /d/legora/pdfium_core/PDFium/build-ucrt64
ninja -t clean
cmake --build . -j 4
```

### Library artifacts

| Target | Output (UCRT64 / MinGW) |
|--------|-------------------------|
| `pdfium` | `build-ucrt64/libpdfium.a` (static; default with unit tests ON) |
| `fpdftext_exported` | `build-ucrt64/libfpdftext_exported.a` |
| `pdfium` (shared) | `build-ucrt64/libpdfium.dll` + import lib — only when `USE_STATIC_LIBRARY=OFF` and unit tests OFF |

---

## Incremental build

From `build-ucrt64/` (see **Building PDFium** above for library-specific targets):

```bash
# Full tree: pdfium, sample, tests, third_part

# Sample and tests only (assumes pdfium is already up to date)
cmake --build . --target extract_arabic_text -j 4
cmake --build . --target fpdftext_unittests -j 4
```

Artifacts (typical paths):

| Output | Path |
|--------|------|
| PDFium library | `build-ucrt64/libpdfium.a` |
| FPDftext objects | `build-ucrt64/libfpdftext_exported.a` |
| Sample | `build-ucrt64/extract_arabic_text.exe` |
| Unit tests | `build-ucrt64/fpdftext_unittests.exe` |

---

## Running unit tests

From `build-ucrt64/` in **UCRT64** (so MSYS2 DLLs are on `PATH`):

```bash
./fpdftext_unittests.exe

# Diacritic anchoring only
./fpdftext_unittests.exe --gtest_filter=CPDFTextPageDiacriticAnchorTest.*

# BiDi / digit order only
./fpdftext_unittests.exe --gtest_filter=CPDFTextPageBidiOrderTest.*

# Via CTest
ctest -R fpdftext_unittests -V
```

From **PowerShell** (add UCRT64 bin for ICU/zlib/freetype DLLs):

```powershell
$env:PATH = "D:\msys64\ucrt64\bin;" + $env:PATH
D:\legora\pdfium_core\PDFium\build-ucrt64\fpdftext_unittests.exe --gtest_filter=CPDFTextPageDiacriticAnchorTest.*
```

---

## Running `extract_arabic_text`

```bash
cd /d/legora/pdfium_core/PDFium/build-ucrt64

./extract_arabic_text.exe ../testing/resources/bct.pdf
./extract_arabic_text.exe ../testing/resources/bct.pdf 0
./extract_arabic_text.exe ../testing/resources/bct.pdf 0 --lines 7-9
./extract_arabic_text.exe ../testing/resources/bct.pdf 0 --lines 7-9 --numbered
```

| Argument | Meaning |
|----------|---------|
| `<file.pdf>` | Input PDF |
| `[page_index]` | 0-based page; omit to dump all pages |
| `--lines <from>-<to>` | 1-based inclusive line range (requires page index) |
| `--numbered` | Prefix lines with `N:` for debugging |

Capture trace + numbered lines to a file:

```bash
./extract_arabic_text.exe ../testing/resources/bct.pdf 0 --lines 7-9 --numbered 2>&1 | tee /d/bc4.txt
```

PowerShell equivalent:

```powershell
$env:PATH = "D:\msys64\ucrt64\bin;" + $env:PATH
D:\legora\pdfium_core\PDFium\build-ucrt64\extract_arabic_text.exe `
  D:\legora\pdfium_core\PDFium\testing\resources\bct.pdf 0 --lines 7-9 --numbered `
  2>&1 | Tee-Object -FilePath D:\bc4.txt
```

---

## Debug trace flags

Defined in headers (rebuild after changing):

| Flag | Header | Default | Effect |
|------|--------|---------|--------|
| `PDFIUM_ARABIC_EXTRACT_SHADDA` | CMake option → `core/fpdftext/cpdf_textpage_arabic_extract.h` | `1` (ON) | When `0`, U+0651 (shadda) is omitted from extracted page text |
| `PDFIUM_ARABIC_DIACRITIC_TRACE` | `core/fpdftext/cpdf_textpage_diacritic_trace.h` | `1` | `[DIACRITIC_ANCHOR]` logs: raw line stream, bind candidates L1/L2/L3, relocate |
| `PDFIUM_RTL_DIGIT_TRACE` | `core/fpdftext/cpdf_textpage_digit_trace.h` | `0` | Digit cluster reorder telemetry |

### With shadda vs without shadda

Configure two build directories to compare extraction output:

```bash
# With shadda (default)
cmake -S .. -B build-ucrt64-shadda -G Ninja -DPDFIUM_ARABIC_EXTRACT_SHADDA=ON
cmake --build build-ucrt64-shadda --target extract_arabic_text -j 4

# Without shadda — drops U+0651 from FPDFText_GetText output
cmake -S .. -B build-ucrt64-no-shadda -G Ninja -DPDFIUM_ARABIC_EXTRACT_SHADDA=OFF
cmake --build build-ucrt64-no-shadda --target extract_arabic_text -j 4
```

CMake prints `PDFIUM_ARABIC_EXTRACT_SHADDA: 0` or `1` at configure time.

Build from the **UCRT64** shell (or ensure `/ucrt64/bin` is on `PATH` when using PowerShell):

```bash
export PATH=/ucrt64/bin:$PATH
cmake --build build-ucrt64-no-shadda --target extract_arabic_text -j 4
./build-ucrt64-no-shadda/extract_arabic_text.exe testing/resources/bct.pdf 0 --lines 7-9
```

Example line 7 output with shadda **off**: `إن محافظ...` (U+0651 omitted). With shadda **on**, bound shadda appears as `إنّ`.

To disable diacritic trace before release, set in `cpdf_textpage_diacritic_trace.h`:

```cpp
//#define PDFIUM_ARABIC_DIACRITIC_TRACE 0
```

Or pass at compile time (example for one target rebuild):

```bash
cmake --build . --target fpdftext_exported extract_arabic_text -j 4 \
  -- -DCMAKE_CXX_FLAGS="-DPDFIUM_ARABIC_DIACRITIC_TRACE=0"
```

(Prefer editing the trace header for a stable project-wide default.)

---

## Typical edit–build–verify loop

After changing files under `core/fpdftext/`:

```bash
cd /d/legora/pdfium_core/PDFium/build-ucrt64

# Rebuild pdfium (includes fpdftext_exported) and dependents
cmake --build . --target pdfium extract_arabic_text fpdftext_unittests -j 4

./fpdftext_unittests.exe --gtest_filter=CPDFTextPageDiacriticAnchorTest.*
./extract_arabic_text.exe ../testing/resources/bct.pdf 0 --lines 7-9 --numbered
```

---

## Troubleshooting

### Link error: multiple definition of `std::basic_ostringstream` vtable (MinGW shared DLL)

When linking `libpdfium.dll` with LTO, MinGW can report duplicate `fxcrt::ostringstream` vtables (e.g. between `cpdf_pagecontentgenerator.cpp` and `cpdf_npagetooneexporter.cpp`). The root `CMakeLists.txt` disables IPO/LTO for the shared `pdfium` target on MinGW. Re-run `cmake ..` after pulling that change, then rebuild.

- Use **UCRT64** shell, not PowerShell, for `cmake` and `ninja`.
- Confirm: `which cmake c++ ninja` → paths under `/ucrt64/bin/`.

### `extract_arabic_text.exe` exits immediately (code 0xC0000135 / 3221225781)

Missing DLLs. Prepend MSYS2 UCRT64 to `PATH`:

```powershell
$env:PATH = "D:\msys64\ucrt64\bin;" + $env:PATH
```

### First configure fails on FetchContent (googletest)

- Ensure network access; GoogleTest is downloaded once into `build-ucrt64/_deps/`.
- Re-run `cmake ..` from `build-ucrt64/`.

### `PDFIUM_BUILD_FPDFTEXT_UNITTESTS=ON` disables install rules

Install/export targets are skipped when unit tests are enabled (`CMakeLists.txt`). Turn tests `OFF` for a installable `pdfium` package build.

### Known unrelated test failure

`CPDFTextPageBidiOrderTest.Cluster_HandlesSlashSeparators` may fail independently of diacritic work; filter tests when iterating on anchoring only.

---

## Related docs

- **Architecture & pipeline:** `docs/arabic-text-extraction-pipeline.md`
- Sample usage comments: `samples/extract_arabic_text.cpp`
- Diacritic design rules: `.cursor/rules/arabic-diacritic-anchoring.mdc`
- General PDFium API: `docs/getting-started.md`
