# Regression smoke test for RTL Western digit extraction (bct.pdf).
# Run from repo root after building extract_arabic_text:
#   .\samples\run_digit_smoke_test.ps1

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$Exe = Join-Path $Root "build-ucrt64\extract_arabic_text.exe"
$Pdf = Join-Path $Root "testing\resources\bct.pdf"

if (-not (Test-Path $Exe)) {
  Write-Error "Build extract_arabic_text first: cmake --build build-ucrt64 --target extract_arabic_text"
}

$Text = & $Exe $Pdf 0 2>&1 | Out-String

$MustContain = @("2020", "2016")
$MustNotContain = @("0202", "6112", "6102")

foreach ($needle in $MustContain) {
  if ($Text -notmatch [regex]::Escape($needle)) {
    Write-Error "Expected text to contain '$needle'"
  }
}

foreach ($needle in $MustNotContain) {
  if ($Text -match [regex]::Escape($needle)) {
    Write-Error "Expected text NOT to contain '$needle'"
  }
}

Write-Host "PASS: bct.pdf digit smoke test"
