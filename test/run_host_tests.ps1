param(
  [switch]$NoBuild,   # reuse existing .pio/build/*/firmware.elf (skip pio run)
  [switch]$SkipSize   # skip the firmware size/symbol gate entirely
)

# One-command wrapper for all host-side checks:
#   1. make -C test all            (host_tests_{bare,shield,bare_vcc,baud_custom}, sim_main_{bare,shield})
#   2. make -C test check          (C++ tests)
#   3. python -m unittest ...      (simulator integration + golden vectors + tools unit tests)
#   4. python tools/check_size.py  (firmware size + symbol assertions)
#
# Offline; needs MinGW g++/make, Python 3 and (for the size gate) PlatformIO.
#
# Native stderr handling: Windows PowerShell 5.1 turns stderr from a native
# command into a terminating NativeCommandError when $ErrorActionPreference is
# 'Stop' and output is merged/redirected (e.g. `run_host_tests.ps1 2>&1 | ...`),
# even when the tool exits 0 (unittest writes its normal progress to stderr).
# Keep native invocations non-terminating, fold stderr into plain text output
# (2>&1 | ForEach-Object { "$_" }) and enforce success explicitly via
# $LASTEXITCODE after every native command below. Failures throw internally,
# are reported on the error stream and make the script exit with code 1.

$ErrorActionPreference = 'Continue'
# PowerShell 7.3+ opt-in: never let native stderr become an error record.
$PSNativeCommandUseErrorActionPreference = $false

$root = Split-Path -Parent $PSScriptRoot

# Emit stdout+stderr of a native command as plain text lines. Windows
# PowerShell 5.1 wraps native stderr in ErrorRecords (and emits an empty
# RemoteException record for blank stderr lines); unwrap them so merged logs
# are readable, while exit status is still checked via $LASTEXITCODE.
filter ConvertTo-LogLine {
  if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.Exception.Message }
  else { "$_" }
}

$makeCmd = Get-Command make -ErrorAction SilentlyContinue
if (-not $makeCmd) { $makeCmd = Get-Command mingw32-make -ErrorAction SilentlyContinue }

$pyCmd = Get-Command python -ErrorAction SilentlyContinue
if (-not $pyCmd) { $pyCmd = Get-Command python3 -ErrorAction SilentlyContinue }

$failed = $false
Push-Location $root
try {
  if (-not $makeCmd) { throw "GNU make (make/mingw32-make) not found in PATH" }
  if (-not $pyCmd) { throw "Python 3 not found in PATH" }

  Write-Output "== [1/4] Building host tests and simulators =="
  & $makeCmd.Source -C test all 2>&1 | ConvertTo-LogLine
  if ($LASTEXITCODE -ne 0) { throw "make -C test all failed (exit $LASTEXITCODE)" }

  Write-Output "== [2/4] Running C++ host tests =="
  & $makeCmd.Source -C test check 2>&1 | ConvertTo-LogLine
  if ($LASTEXITCODE -ne 0) { throw "C++ host tests failed (exit $LASTEXITCODE)" }

  Write-Output "== [3/4] Running Python simulator / golden vector tests =="
  & $pyCmd.Source -m unittest discover -s test/py -p "test_*.py" -v 2>&1 | ConvertTo-LogLine
  if ($LASTEXITCODE -ne 0) { throw "Python simulator tests failed (exit $LASTEXITCODE)" }

  Write-Output "== [3b/4] Running tools unit tests (serial and XPROG/PDI smoke) =="
  & $pyCmd.Source -m unittest discover -s tools -p "test_*.py" -v 2>&1 | ConvertTo-LogLine
  if ($LASTEXITCODE -ne 0) { throw "Tools unit tests failed (exit $LASTEXITCODE)" }

  if (-not $SkipSize) {
    Write-Output "== [4/4] Firmware size / symbol gate =="
    if ($NoBuild) {
      & $pyCmd.Source tools/check_size.py 2>&1 | ConvertTo-LogLine
    } else {
      & $pyCmd.Source tools/check_size.py --build 2>&1 | ConvertTo-LogLine
    }
    if ($LASTEXITCODE -ne 0) { throw "Firmware size/symbol gate failed (exit $LASTEXITCODE)" }
  } else {
    Write-Output "== [4/4] Firmware size / symbol gate skipped (-SkipSize) =="
  }

  Write-Output "All host tests and checks passed."
} catch {
  $failed = $true
  Write-Error -ErrorAction Continue ("ERROR: " + $_.Exception.Message)
} finally {
  Pop-Location
}
if ($failed) { exit 1 }
