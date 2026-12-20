# Hardware bring-up and battle-test checklist

**Status: NO hardware has been tested yet in this fork.** All automated tests
are host-side (fake HAL/targets/simulator). This checklist is the manual
hardware validation plan; run it first on a **spare sacrifice target only**,
never on an original/production chip. Stop at the first unexpected value or
physical symptom.

Related hardware docs:

- bare fixture reset driver:
  [`bare_reset_driver.md`](bare_reset_driver.md) (SVG/PNG/PDF alongside)
- XPROG/TPI/PDI adapter wiring/safety:
  [`xprog_adapter.md`](xprog_adapter.md)
- fuse/lock/control-stack architecture:
  [`../architecture.md`](../architecture.md)

## 0. Bench safety and equipment

- [ ] Work on a current-limited bench supply; keep the spare target socketed
      so it can be removed quickly.
- [ ] GPP-4323 **CH2 = target VDD 5.00 V** for the bare ATmega64A fixture
      (the Mega does not supply target VDD there), current limit starting at
      **0.10 A**, adjust only after confirming quiescent draw (no target
      short). Common GND with Mega 2560 and target.
- [ ] GPP-4323 **CH1 = +12.00 V** reset-driver rail, current limit starting
      at **0.10 A** (normal reset load is ~1 mA; worst-case overlap fault is
      ~27 mA with R4+R6 = 430 Ω — see reset doc). Verify polarity before
      connecting.
- [ ] Shield variant: Mega/USB supplies logic and shield 5 V target VCC;
      verify `VTG_PIN`/VPP_CSENSE wiring and that HV is off at boot
      (`HVxP_ON_12V` D9 = HIGH = 12 V off).
- [ ] Use a DMM/scope with adequate probe ratings; never probe 12 V with a
      3.3 V-only input without attenuation.

## 1. Build and flash the two Mega 2560 variants

```powershell
# Build both firmware environments (no hardware interaction):
pio run -e shield -e bare_atmega64a

# Flash the correct image to the Mega 2560 (adjust COM port):
pio run -e bare_atmega64a -t upload --upload-port COMx
# or:
pio run -e shield -t upload --upload-port COMx
```

- [ ] Confirm the Mega is running the intended image (`.\tools\serial_smoke.py
      --port COMx --baud 115200` or `SIGN_ON` returns `"STK500_2"`).
- [ ] Confirm `bare_atmega64a` boot safe state: 12 V OFF, RESET-low sink ON
      (D39=0, D40=1), fatigue/thermal normal.
- [ ] Confirm `shield` boot UI/OLED/heartbeat and HV off (D9 high).

## 2. Bare fixture reset driver static/scope checks

Reference: [`bare_reset_driver.md`](bare_reset_driver.md).

- [ ] Unpowered resistance checks per the reset doc (R4≈100 Ω, R5/R1/R2/R3/
      R8≈10 kΩ, R6≈330 Ω/0.5 W, R7≈4.7 kΩ, no Q3 C–E short).
- [ ] With rails on and Mega idle: D39≈0 V, D40≈5 V, `HVPP_Reset`≈0.3 V
      (target held in reset, 12 V off).
- [ ] Scope `D39`, `D40`, `HVPP_Reset` during a PP ENTER/LEAVE:
      - ENTER: D40 falls to 0 before D39 rises to 5 V; dead time ~2 µs
        (firmware `frontendHvOn`: D40=0 → 2 µs → D39=1); `HVPP_Reset`
        rises to ≈12 V only after D39; never D39=D40=1 together.
      - LEAVE: D39 falls before D40 rises (D39=0 → 2 µs → D40=1); no 12 V
        glitch on RESET.
      - If transistor turn-off is slower than 2 µs on the built hardware,
        increase the firmware dead time and re-run host timing tests before
        continuing (hardware-dependent, document the value used).
- [ ] Scope `RDY/BSY` (D30) and `WR` (D32) during a harmless read/preflight:
      RDY goes high when ready; WR commit pulse width matches the command
      (programmed `pulseWidth` ms or 1 µs default), no spurious WR edges.

## 3. Read-only avrdude preflight — SPARE ATmega64A ONLY

Connect **only a spare ATmega64A** (never the original chip) and use the
read-only preflight. Expected values on the spare: **signature `1e9602`,
`hfuse 97`, `lock FC`** (record `lfuse`/`efuse` as read).

```powershell
# Safe default: prints the exact command/warnings without running avrdude.
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx
# Actually run the read-only preflight:
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Execute
```

Equivalent raw command:

```powershell
avrdude -c stk500pp -p m64a -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

- [ ] Ensure GPP CH2 target VDD = 5.00 V, CH1 +12 V present, targets/cables
      stable; run preflight.
- [ ] Verify signature `1e9602`; if anything else, stop immediately (S*),
      power down and inspect wiring/target orientation.
- [ ] Record expected `lfuse`, `hfuse 97`, `efuse`, `lock FC`; do not
      write fuses or memory yet.
- [ ] Run `tools/serial_smoke.py --port COMx` (safe protocol-only checks:
      SIGN_ON/GET params/SET benign/LOAD_ADDRESS/malformed recovery; no
      programming commands).

## 4. Safe erase / program / readback on the spare (bare fixture)

Only after preflight and scope checks pass. Prepare a small known test
image (e.g. a few flash pages with a distinctive pattern) on the host.

- [ ] Chip erase the spare via `stk500pp`, then read blank flash (`0xFF`)
      and confirm no timeout/error status.
- [ ] Program the small test image to flash; read it back and compare
      byte-for-byte (avrdude `-U flash:v:test.hex:i` or read+diff).
- [ ] Repeat for EEPROM with a small pattern; verify erase/write/readback.
- [ ] Scope/confirm RDY behavior and reset/12 V transitions during each
      operation; no HV fault (`VPP_CSENSE`) and no unexpected current draw.
- [ ] Fuse write tests are optional and only on the spare after verifying
      the mapping: write low/high/extended fuse values, read back, and
      restore recorded originals; verify BS2/BS1 behavior from the test-plan
      table (write 00/01/10, read 00/11/10, lock 01). Do not touch lock bits
      unless prepared to lose further programming access.
- [ ] Leave the fixture in safe idle (12 V off, reset low sink on or reset
      released per leave sequence), verify D39=0, and power down.

## 5. Shield smoke order (all on spare targets)

Run in this order; use host tests/simulator first and stop on any anomaly.
Exact protocol/status expectations are in
[`../test-plan.md`](../test-plan.md) and [`../test/README.md`](../test/README.md).

1. **Serial/smoke (no target):** `tools/serial_smoke.py --port COMx`.
2. **ISP:** spare ATmega328P/ATtiny in ZIF/IDC06; verify RESET/SCK/MOSI/MISO
   scope edges and `STATUS_CMD_OK`, read signature, erase/program/verify,
   TEST limp-mode SCK behavior if needed.
3. **HVPP (shield):** spare ATmega328P/ATtiny in ZIF; first verify
   `VPP_CSENSE` fault path with HV off/on safely, then PP entry/exit,
   signature/read-only preflight, erase/program/verify. Confirm 4053 routing
   matches the package table.
4. **HVSP:** spare ATtiny84/85 in package 4/5 ZIF (or adapter); verify PEN,
   RESET, VCC, HV sequencing/scope, SDO ready polling, signature/OSCCAL
   read, erase/program/verify, and STK600 alias enter/leave (0x3D/0x3E).
5. **TPI (shield XPROG adapter):** wire per
   [`xprog_adapter.md`](xprog_adapter.md) (VCC=1, CLK=2, DATA=3, RESET=4,
   GND=40; TPI tinyAVR VCC 1.8–5.5 V so shield 5 V is acceptable). Verify
   adapter logical pin mapping and no short before inserting target.
   `SETMODE TPI`, ENTER (scope 150 ms VCC/RESET sequencing/24 clocks if
   desired), read signature/memory, erase/write/readback on a spare
   ATtiny4/5/9/10/20/40/102/104.
6. **PDI/XMEGA (shield XPROG adapter):** **XMEGA VCC is external 3.3 V.**
   The PDI engine keeps logical pin 1 high-Z and must never drive 5 V into
   the XMEGA; power XMEGA from an external 3.3 V supply and use series
   resistors/level shifting on PDI_CLK/PDI_DATA as needed (Mega outputs are
   5 V). Verify with DMM that pin 1 is not driven before connecting.
   `SETMODE PDI`, ENTER (scope enable/reset/guard behavior), read
   memory/signature, write/erase/CRC on a spare supported XMEGA; keep all
   PDI signals within XMEGA voltage ratings.

## 6. Stop rules (S / S* / A)

- **S — Stop step:** stop the current test step, return to safe idle (HV
  off, target power removed/held safe, no further commands), record what
  failed; do not advance to the next step until reviewed.
- **S* — Stop all:** immediately stop the entire run and remove/disable
  power rails (CH1/CH2) for: unexpected signature/identity, overcurrent,
  HV fault sense, smoke/heat/odour, target or Mega reset/brownout, repeated
  timeouts, or any doubt about adapter/target wiring. Disconnect the spare
  target only after rails are off.
- **A — Abort:** abort the bring-up campaign and escalate for investigation
  for any risk to the original chip (original chip must never be used),
  damaged hardware, mains/bench hazard, or ambiguous safety result. Document
  the abort and do not resume until root cause is resolved.

## 7. Sign-off record

Record for each hardware session: firmware git commit, env
(`shield`/`bare_atmega64a`), target part/signature, rail voltages/current
limits, scope captures (reset dead time, RDY/WR, TPI/PDI entry), `serial_smoke`
result, avrdude preflight values, erase/program/readback result, and any
stop/abort events. Until all items above are checked on real hardware, the
project remains **host-verified only**.
