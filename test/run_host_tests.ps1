param(
  [switch]$NoBuild,   # reuse existing .pio/build/*/firmware.elf (skip pio run)
  [switch]$SkipSize   # skip the firmware size/symbol gate entirely
)

# One-command wrapper for all host-side checks:
#   1. make -C test all            (host_tests_{bare,shield}, sim_main_{bare,shield})
#   2. make -C test check          (C++ tests)
#   3. python -m unittest ...      (simulator integration tests)
#   4. python tools/check_size.py  (firmware size + symbol assertions)
#
# Offline; needs MinGW g++/make, Python 3 and (for the size gate) PlatformIO.

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$makeCmd = Get-Command make -ErrorAction SilentlyContinue
if (-not $makeCmd) { $makeCmd = Get-Command mingw32-make -ErrorAction SilentlyContinue }
if (-not $makeCmd) { throw "GNU make (make/mingw32-make) not found in PATH" }

$pyCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $pyCmd) { $pyCmd = Get-Command python3 -ErrorAction SilentlyContinue }
if (-not $pyCmd) { throw "Python 3 not found in PATH" }

Push-Location $root
try {
  Write-Host "== [1/4] Building host tests and simulators =="
  & $makeCmd.Source -C test all
  if ($LASTEXITCODE -ne 0) { throw "make -C test all failed (exit $LASTEXITCODE)" }

  Write-Host "== [2/4] Running C++ host tests =="
  & $makeCmd.Source -C test check
  if ($LASTEXITCODE -ne 0) { throw "C++ host tests failed (exit $LASTEXITCODE)" }

  Write-Host "== [3/4] Running Python simulator integration tests =="
  & $pyCmd.Source -m unittest discover -s test/py -p "test_*.py" -v
  if ($LASTEXITCODE -ne 0) { throw "Python simulator tests failed (exit $LASTEXITCODE)" }

  if (-not $SkipSize) {
    Write-Host "== [4/4] Firmware size / symbol gate =="
    if ($NoBuild) {
      & $pyCmd.Source tools/check_size.py
    } else {
      & $pyCmd.Source tools/check_size.py --build
    }
    if ($LASTEXITCODE -ne 0) { throw "Firmware size/symbol gate failed (exit $LASTEXITCODE)" }
  } else {
    Write-Host "== [4/4] Firmware size / symbol gate skipped (-SkipSize) =="
  }

  Write-Host "All host tests and checks passed."
} finally {
  Pop-Location
}
