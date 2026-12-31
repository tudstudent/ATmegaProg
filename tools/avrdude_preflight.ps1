param(
  [Parameter(Mandatory = $true)]
  [string]$Port,

  [string]$Programmer = "stk500pp",
  [string]$Part = "m64a",
  # Normal-session serial baud: 115200 for stock 16U2 firmware (default) or
  # 1000000 for the custom 1 Mbaud full-duplex 16U2 bridge (-Baud 1000000).
  # Bootloader uploads are separate and always stay at 115200 + DTR through
  # `avrdude -c wiring -b 115200` / PlatformIO; 2 Mbaud is not supported.
  [int]$Baud = 115200,

  # Without -Execute this script only prints the exact read-only command and
  # safety warnings. It never performs erase/program operations.
  [switch]$Execute
)

# Read-only avrdude preflight for a SPARE ATmega64A on the bare fixture
# (stk500pp / m64a). It reads signature, fuse bytes and lock bits only.
#
# SAFETY:
#   * Use a SPARE target ONLY. NEVER connect the original chip.
#   * Supply target VDD from the external target VDD supply at 5.00 V and
#     +12 V from the external reset-driver supply before starting avrdude; the
#     bare frontend does not switch target VCC.
#   * This command does not erase, write flash/EEPROM or change fuses/locks.
#   * Expected output values: signature 1e9602, hfuse 97, lock FC.

$ErrorActionPreference = "Stop"

$avrdudeArgs = @(
  "-c", $Programmer,
  "-p", $Part,
  "-P", $Port,
  "-b", "$Baud",
  "-v",
  "-U", "signature:r:-:h",
  "-U", "lfuse:r:-:h",
  "-U", "hfuse:r:-:h",
  "-U", "efuse:r:-:h",
  "-U", "lock:r:-:h"
)

Write-Host "READ-ONLY AVRDUDE PREFLIGHT - SPARE TARGET ONLY - NEVER THE ORIGINAL CHIP" -ForegroundColor Yellow
Write-Host "Expected on the spare ATmega64A: signature 1e9602, hfuse 97, lock FC"
Write-Host "Ensure external target VDD is 5.00 V and external +12 V reset-driver supply is present."
Write-Host "Serial baud: $Baud (115200 stock 16U2; 1000000 custom 1 Mbaud 16U2 bridge)."
Write-Host ("Command: avrdude " + ($avrdudeArgs -join " "))

if (-not $Execute) {
  Write-Host "Dry run: pass -Execute to run this read-only preflight."
  exit 0
}

$avrdude = Get-Command avrdude -ErrorAction SilentlyContinue
if (-not $avrdude) {
  Write-Error "avrdude was not found in PATH"
  exit 2
}

Write-Host "Running read-only preflight on $Port ..."
& $avrdude.Source @avrdudeArgs
exit $LASTEXITCODE
