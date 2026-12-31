# Hardware bring-up and battle-test checklist

**Status: limited bench validation only.** One bare Arduino Mega 2560 R3 has
validated the custom-bridge fixed 1 Mbaud STK500v2 link and 115200 bootloader
upload, and (after restoring stock 16U2 firmware and fixing the host serial
transport in `33df757`) the stock 115200 link (COM7) and stock bootloader upload
(see Current bench status below). No target chip has been tested: all
target/protocol hardware validation remains pending, as do shield
hardware/bench, temperature behavior and a second board. All automated tests
are host-side (fake HAL/targets/simulator). This checklist is the manual
hardware validation plan for the **bare Mega 2560 direct-wired setup**
(`bare_mega2560` frontend, no ZIF shield) covering every protocol engine on real
spare chips. Run it first on **spare sacrifice targets only**; never on an
original/production chip. Stop at the first unexpected value or physical
symptom.

**USB-serial (ATmega16U2) profile:** flash the bare Mega with
`bare_mega2560_stock` for stock Arduino 16U2 firmware (115200 baud, default)
or `bare_mega2560_custom` for the custom 1 Mbaud full-duplex 16U2 bridge
(fixed 1,000,000 8N1, host virtual line coding ignored; 1 Mbaud is
non-whitelisted so the bridge stays in probe mode). The external 16U2 firmware
is maintained separately and defaults to neutral USB identity `ATmega16U2` /
`ATmega16U2 USB Bridge`; build-time profile `USB_PROFILE=atmegaprog` selects
`ATmegaProg` / `ATmegaProg USB Bridge`. VID/PID is `2341:0042` for both stock
and custom, so do not distinguish them by USB ID. Bootloader uploads always
use 115200 + DTR (`upload_speed = 115200`); normal host tools open with
DTR/RTS deasserted and use `--baud 115200` (stock) or `--baud 1000000`
(custom; `-Baud 1000000` for `avrdude_preflight.ps1`). 2 Mbaud is
unsupported. Both profiles are host-tested; bench validation so far covers the
fixed 1 Mbaud link and 115200 bootloader upload with the custom bridge, and the
stock 115200 link and upload after restoring stock 16U2 firmware (COM7; the
custom 1 Mbaud smoke rerun after the host transport fix is pending when the
custom bridge is restored).

**Current bench status (HVPP full validation PASS 2026-12-30/31):** ATmega64A ISP, classic JTAG and HVPP are validated; see [`atmega64a_hvpp_validation.md`](atmega64a_hvpp_validation.md) for Q2.3/Q2.4/Q2.5-HVPP/Q2.10 evidence and production `bare_mega2560_stock` 97,318 B restore. Historical 2026-12-25/26 status follows: one bare
Arduino Mega 2560 R3 with spare ATmega64A connected externally at 5.00 V.
**ATmega64A ISP passed full end-to-end validation on both stock 16U2 (COM7,
115200) and custom fixed-1 Mbaud 16U2 (COM13, 1,000,000), 3/3 back-to-back
full cycles each** (signature `1E 96 02`, initial fuses `BF/97/FF`, lock
`FC`→`FF`, erase + 64 KiB flash and 2 KiB EEPROM write/verify/raw readback
exact, D13 ~8 MHz external clock → XTAL1 pin 24, ISP data on **PE0 pin 2
(MOSI)/PE1 pin 3 (MISO)**); evidence summary in
[`atmega64a_isp_validation.md`](atmega64a_isp_validation.md). Final target
fuse readback after the hung custom 1M flash write is `1B/03/FC` via both
profiles (chip functional; root cause: stray fuse-write ISP opcodes from a
bit-shifted SPI stream after a target clock glitch; see validation doc). Fuses were later restored to `BF/97/FF` and re-read; classic AVR JTAG is validated on ATmega64A with the required 10 kΩ TDO pull-up (`atmega64a_jtag_validation.md`); **ATmega64A HVPP full validation PASSED 2026-12-30/31** (Q2.3/Q2.4/Q2.5-HVPP/Q2.10; generic alternate entry + active-low VCC switch build, then production `bare_mega2560_stock` restored; evidence `atmega64a_hvpp_validation.md`); XMEGA JTAG PASSED on XM64 (`xm64_wiring.md`); XMEGA PDI remains pending;
XM64 direct mkII PDI works (`Vtarget 3.3 V`, signature `1E 97 42`) while
ATmegaProg PDI awaits a BSS138/2N7002 PDI_DATA shifter (**TXS0108E is not
applicable to PDI**; a TXS0108E on PDI_DATA failed; use TXS0108E for
push-pull JTAG/SPI/ISP lines on 3.3 V targets).

- **Stock 16U2 (current state, COM7, `USB VID:PID=2341:0042 SER=5583834323335101B030`):**
  firmware restored from backup `backups\16u2-backup-20261224-143702` via raw
  JTAGICE mkII (`-c jtag2isp -B 125kHz -P usb`, chip erase + flash + EEPROM)
  after a >6 s settle between JTAGICE avrdude invocations. Read-only probe
  verified ATmega16U2 signature `1E 94 89`, fuses `FF/D9/F4/FF`; backup
  hashes/integrity verified; full 16 KiB flash + 512 B EEPROM read-back matched
  the backup byte-for-byte, bootloader preserved (`e441d3c0…`), fuses/lock
  `FF/D9/F4/FF`, user power-cycled. (First restore attempt failed before any
  write: back-to-back JTAGICE sessions lose USB re-open; chip stayed intact on
  custom firmware; no sibling updater edits.) `pio run -e bare_mega2560_stock
  -t upload --upload-port COM7` succeeded (latest image with EEPROM fix:
  90,056 bytes written + read-back verified; earlier baseline 89,624 bytes):
  m2560 signature `0x1e9801`, fuses read-only `E:FD H:D8 L:FF`,
  `upload_speed` 115200/wiring. After host transport fix `33df757`, unmodified
  `tools\serial_smoke.py --port COM7 --baud 115200` (DTR/RTS deasserted) passed
  4/4 runs, 8/8 checks each (`STK500_2` sign-on, parameters, benign
  SET_PARAMETER/LOAD_ADDRESS, malformed-frame recovery).
- **Custom 1 Mbaud bridge (prior state, COM13, neutral USB identity
  `ATmega16U2 USB Bridge`):** `pio run -e bare_mega2560_custom -t upload` via
  the stock Mega wiring bootloader at 115200 succeeded twice: m2560 signature
  `0x1e9801`, 89,628 bytes written + read-back verified, fuses read-only
  `E:FD H:D8 L:FF`; no fuse/EEPROM writes. Safe read-only
  `tools\serial_smoke.py --port COM13 --baud 1000000` (DTR/RTS deasserted)
  passed 3/3 runs, 8/8 checks each. `bare_mega2560_custom` config verified
  `monitor_speed=1000000`, `monitor_dtr=0`, `monitor_rts=0`,
  `upload_speed=115200`. This link evidence predates the host transport fix;
  rerun the unmodified 1 Mbaud smoke after `33df757` when the custom bridge is
  restored.
- **Bench finding fixed in `33df757`:** on Windows/pyserial 3.5, unmodified
  `serial_smoke.py` failed at 115200 because `SerialTransport.recv_bytes()`
  assigned `serial.timeout` per call (`SetCommState` during receive corrupted
  frames); a diagnostic fixed-timeout in-memory smoke passed 8/8, confirming
  the firmware/app path. `33df757` opens with a fixed nonblocking timeout and
  uses monotonic/`in_waiting` polling, never writing timeout/port state after
  open.
- **Not tested / still pending:** no target chip was connected, so no
  ISP/HVPP/HVSP/TPI/PDI/UPDI/JTAG/debugWIRE target validation, including
  minimal stock/custom read-only target reruns; custom 1 Mbaud smoke rerun
  after the host transport fix; shield hardware/bench; temperature behavior; a
  second board. All target steps below remain unchecked.

Related hardware docs:

- bare all-protocol pin map, ISP/XPROG/HVSP circuits and level-shifting:
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
- bare fixture all-MOSFET RESET driver (Q1 IRF9540N/IRF4905 P-MOSFET high-side, Q2/Q3 IRLZ44N N-MOSFET driver/sink):
  [`bare_reset_driver.md`](bare_reset_driver.md) (SVG/PNG/PDF alongside)
- per-protocol wiring schematics (SVG/PNG/PDF) for every protocol:
  [`schematics/README.md`](schematics/README.md)
- optional external switched 510 Ω TPI-reset pre-discharge shunt for
  `PARAM_DISCHARGEDELAY` on D17/PH0 (discharge-only: not in series with the
  push-pull RESET drive):
  [`schematics/discharge_sink.svg`](schematics/discharge_sink.svg) and
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md) §1.4
- shield XPROG adapter (reference; not used for the bare-only matrix):
  [`xprog_adapter.md`](xprog_adapter.md)
- JTAG header wiring and 3.3 V/5 V level safety:
  [`jtag_adapter.md`](jtag_adapter.md)
- Barion XM64 target board (ATxmega128A3U, signature `1E 97 42`, avrdude
  `x128a3u`, JTAG part `0x9742`): exact SV1 PDI / JP3 JTAG / JP7-JP8 power
  wiring, level-shifter BOM and DMM checks:
  [`xm64_wiring.md`](xm64_wiring.md) (verified against the vendor PDF/crop and
  `XM64/docs/programming/README.md` §2.3: SV1 pin 2 = VCC 3.3 V, pin 6 = GND;
  the modified local KiCad netlist under `hardware_schematics/Barion_XM64`
  swaps pins 2/6 and must not be used for physical wiring — verify with DMM)
- architecture/fuse mapping: [`../architecture.md`](../architecture.md)

## 0. Bench safety and equipment

- [ ] Work on a current-limited bench supply; keep the spare target socketed
      so it can be removed quickly. Use **spare targets only**.
- [ ] External **target VDD supply**, set per target: **5.00 V** for
      classic AVR/HVPP/HVSP/TPI and 5 V-class UPDI parts; **3.30 V for XMEGA
      PDI/JTAG and 3.3 V-class UPDI parts**.
      Current limit start **0.10 A**, adjust only after confirming quiescent
      draw (no target short). Common ground with Mega 2560 and target. The
      bare Mega never drives target VCC.
- [ ] External **+12 V reset-driver supply**, current limit start **0.10 A**
      (normal reset load is ~1 mA; worst-case overlap fault is ~27 mA with
      R4+R6 = 430 Ω — see reset doc). Verify polarity before connecting; never
      connect the +12 V supply to a Mega GPIO or directly to a target.
- [ ] Connect **only the fixture/target under test** (one at a time); keep
      other headers disconnected or unpowered. The HVPP fixed-signal fixture
      and HVSP header share the `HVPP_Reset` reset-driver output: use a
      selector jumper or physically swap the target. See
      [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md).
- [ ] **Series resistors / back-feed protection (ISP and JTAG):** for
      final/reused wiring, fit **220–330 Ω series resistors (330 Ω
      recommended)** on every ISP line D50–D53 and every JTAG line D4–D7
      between the Mega pin and target/level shifter. Never fit pull-downs on
      ISP lines (D53/RESET is active-low; if biased, use a 10 kΩ pull-up to
      target VDD). Fit the JTAG TDO series resistor after its target-side
      10 kΩ pull-up. Series resistors limit clamp-diode back-feed from a
      powered target into an unpowered/reset/bootloader Mega; power down or
      disconnect target VDD before unpowering the Mega whenever practical.
- [ ] **3.3 V target level conversion (generic, any target family):** for
      push-pull JTAG (TCK/TMS/TDI/TDO) and SPI/ISP (SCK/MOSI/MISO/CS) lines
      on a 3.3 V target, a **TXS0108E auto-direction level converter** is a
      generic 5 V↔3.3 V solution (VCCA = target 3.3 V rail, VCCB = Mega 5 V,
      OE high to VCCA, common GND, 100 nF at both rails; target-side signals
      ≤3.3 V, never >3.6 V). **TXS0108E is NOT applicable to PDI**:
      PDI_DATA uses a BSS138/2N7002 pass-MOSFET + 2×10 kΩ pull-ups and
      PDI_CLK uses a resistor divider or 74LVC buffer.
- [ ] Use a DMM/scope with adequate probe ratings; never probe 12 V with a
      3.3 V-only input without attenuation. Verify XMEGA PDI_CLK/PDI_DATA and
      UPDI DATA never exceed 3.3 V before connecting a 3.3 V target. UPDI
      needs an external DATA pull-up to target VDD; never apply 12 V to the
      UPDI DATA pin (HV-UPDI activation uses the external 12 V pulse/protection adapter on shield ZIF pin 4 or bare D39/D40 reset-driver output through R_HV/R_DATA/clamp/pull-up; never apply 12 V directly to the UPDI DATA pin). For 3.3 V targets add a TXS0108E-like level-safe adapter powered from target VDD. debugWIRE needs
      an external 10–20 kΩ pull-up from target RESET/dW to target VDD, no
      RESET capacitor/external reset source, and external target VCC; never
      connect target VCC to a Mega pin. Use open-drain-compatible wiring for
      3.3 V debugWIRE targets (the engine uses no internal pull-up and never
      drives the pin high). The engine implements the full classic debugWIRE
      programming and debugger/OCD surface (`DW_*` 0x20–0x2B halt/run/step/
      reset/PC/HWBP/EXEC_INSTR/WAIT_STOP, software BREAK flash breakpoints, one
      comparator, EEPROM EEPM modes/ready polling/page grouping) plus the GDB
      RSP stub `tools/avr_dw_gdbstub.py`; debugWIRE's protocol has no
      fuse/lock/user-signature/chip-erase commands, so use `LEAVE` (`0x06`)
      then ISP/HVSP/HVPP for those. Classic AVR CPU EEPROM has no page-buffer
      hardware over debugWIRE (programming-interface feature only). Classic AVR
      JTAG implements the full programming interface, IEEE 1149.1 boundary scan
      (`BS_*` 0x30–0x34: IDCODE/BYPASS/EXTEST/SAMPLE-PRELOAD/AVR_RESET/host
      BSDL USERCODE, built-in 55-signature/81-part table lookups from
      `tools/classic_jtag_bsdl.json` with BSR/IR/opcodes for 54 rows / 80 parts
      and ATmega406 storing `bsBsrBits=0`, raw IR/DR scans, chains) and the
      classic JTAG OCD debugger (`OCD_*` 0x40–0x4F: halt/run/step/reset/run-to,
      word PC, CPU/SREG/SP/SRAM/flash/EEPROM access, four hardware comparators
      with PDMSB/PDSB range-mask exclusion, flow/step/software-BREAK causes,
      raw OCD regs, one-word EXEC_INSTR, clean leave) with host GDB RSP stub
      `tools/avr_jtag_gdbstub.py`. At programming/BS/OCD ENTER the IDCODE
      selects the classic table row and populates page size/mode, EEPROM page
      size, OCDR/SREG/SP/SPMCSR (incl. extended-data `STS` on ATmega64/128)/
      RAMPZ/EEPROM I/O addresses, SPM PC and (for the 54 rows / 80 parts that
      carry them) BSR/IR/opcodes with zero per-device `SET_PARAM`; host
      overrides win and unknown/custom parts keep
      host parameters. OCD requires the OCDEN fuse programmed and lock bits
      clear; classic JTAGICE/Avr060 debug is limited to 16-bit word PC parts
      (≤64K words; >128 KiB parts such as ATmega2560 tabulate `SPM_PC=0` so
      OCD flash writes fail cleanly while reads/other debug work).
      USERCODE/cell-to-pin mapping remain host-supplied; ATmega406 stores
      `bsBsrBits=0` (the cited datasheet 2548F §26/§28.7.5 in
      `tools/classic_jtag_bsdl.json` records no boundary-scan chain/BSDL;
      repo-cited, not independently re-checked) and needs a host BSR length.
      Verify boundary scan only with known-safe
      pull-ups/loads and stop on any unexpected pin drive.
- [ ] A Bus Pirate v4 / logic analyzer may be used as an optional independent
      monitor/reference; never drive two masters simultaneously on the same
      target ISP/TPI/PDI/UPDI lines.

## 1. Build and flash the bare Mega image

```powershell
# Build all four firmware environments (no hardware interaction):
pio run -e shield_stock -e shield_custom -e bare_mega2560_stock -e bare_mega2560_custom

# Flash the bare all-protocols image matching the 16U2 firmware (adjust COM port):
pio run -e bare_mega2560_stock -t upload --upload-port COMx   # stock 16U2, 115200
pio run -e bare_mega2560_custom -t upload --upload-port COMx  # custom 1 Mbaud 16U2 bridge
# Bootloader uploads always stay at 115200 + DTR through the 16U2 pass-through.

# Optional 14-pin HVSP wiring preset 13 (ATtiny24/44/84): add
# -DATMEGAPROG_BARE_HVSP_PACKAGE=13 to the bare_mega2560_stock /
# bare_mega2560_custom build_flags, rebuild, and reflash. Default 12 = 8-pin
# direct-header wiring preset.
#
# Optional D3/PE5 external target-VDD load switch (enables toggleVtg power
# cycling): add -DATMEGAPROG_BARE_VCC_SWITCH=1 to the bare_mega2560_stock /
# bare_mega2560_custom build_flags and fit the Q4/Q5 circuit in
# docs/hardware/bare_all_protocols_wiring.md §1.2. Default build leaves D3
# untouched and VCC permanently external.
```

- [x] Upload `bare_mega2560_custom` / `bare_mega2560_stock` through the stock
      Mega wiring bootloader at 115200 (`pio run -e <env> -t upload`): custom
      performed twice on the bench board (m2560 signature `0x1e9801`, 89,628
      bytes written + read-back verified, fuses read-only `E:FD H:D8 L:FF`; no
      fuse/EEPROM writes); stock performed twice after stock 16U2 restore via
      `pio run -e bare_mega2560_stock -t upload --upload-port COM7` (m2560
      signature `0x1e9801`, 89,624 bytes written + verified, fuses read-only
      `E:FD H:D8 L:FF`, `upload_speed` 115200/wiring).
- [x] Confirm the Mega runs the intended image with the matching 16U2 profile:
      stock 16U2 `python tools\serial_smoke.py --port COMx --baud 115200` or
      custom bridge `python tools\serial_smoke.py --port COMx --baud 1000000`
      (SIGN_ON returns `"STK500_2"`, safe read-only checks pass; no programming
      commands sent). The Python tool deasserts DTR/RTS before open, so a
      normal session does not reset the Mega into the bootloader. *Performed for
      the custom bridge on the bench board (COM13): 3/3 runs, 8/8 checks each
      (prior to host transport fix `33df757`); performed for stock 16U2
      (COM7) after the fix: unmodified `serial_smoke.py --port COM7 --baud
      115200` passed 4/4 runs, 8/8 checks each. Before the fix, unmodified
      smoke failed at 115200 on Windows/pyserial 3.5 because
      `SerialTransport.recv_bytes()` assigned `serial.timeout` per call
      (`SetCommState` during receive corrupted frames); `33df757` fixed it with
      a fixed nonblocking open timeout + monotonic/`in_waiting` polling (no
      post-open timeout/port writes).*
- [x] On the custom 1 Mbaud bridge, confirm the enumerated USB identity matches
      the built profile (neutral default `ATmega16U2` / `ATmega16U2 USB Bridge`,
      or a build-time profile such as `USB_PROFILE=atmegaprog` → `ATmegaProg` /
      `ATmegaProg USB Bridge`) and select the port by connection, not by USB
      VID/PID (`2341:0042` is shared with stock 16U2). *Confirmed on the bench
      board: neutral `ATmega16U2 USB Bridge` identity (COM13). Stock 16U2
      currently enumerates as COM7 (`USB VID:PID=2341:0042
      SER=5583834323335101B030`).*
- [ ] Confirm `bare_mega2560` boot safe state: 12 V OFF, RESET-low sink ON
      (D39=0, D40=1), D4-D7 (JTAG) and D41-D53/A8/A9 all inputs low, no
      heat/odour. Default build: D3/PE5 remains input/low. If built with the
      optional VCC switch (`-DATMEGAPROG_BARE_VCC_SWITCH=1`), D3/PE5 goes
      output HIGH after `frontendInit()` (switch ON, transparent target
      power); verify D3 LOW/inputs turn the external load switch off before
      connecting a target and that `HVPP/HVSP ENTER` with `toggleVtg=1`
      pulses D3 low for `powerOffDelay` ms then high. With the default build,
      `toggleVtg`/`powerOffDelay` are skipped on bare because target VCC is
      permanently external (board/fixture configuration without the optional
      switch control pin).
- [ ] Run host self-tests before touching hardware:
      `python tools\serial_smoke.py --self-test`,
      `python tools\xprog_pdi_smoke.py --self-test`.
- [ ] D17/PH0 discharge sink control (shield and bare): with no circuit or
      target connected it must be input/low after boot (`frontendInit()`) and
      never driven high outside a TPI RESET toggle. If the external Q1 + R2
      510 Ω circuit (§1.4 / `discharge_sink.svg`) is fitted, verify with a
      DMM/scope that D17 goes high (Q1 on, ~510 Ω shunt to GND pre-discharging
      the reset node) for `PARAM_DISCHARGEDELAY` ms while RESET is released,
      then returns input/low before the new RESET level is driven push-pull
      (discharge-only shunt: the recharge edge is not current-limited by this
      circuit); `PARAM_DISCHARGEDELAY=0` must leave it low. On shield wire the
      sink to the TPI reset node: `XPROG_PIN_RESET` = ZIF socket pin 4
      (PF4, logical 4), not IDC06 reset (J9 pin 5); bare TPI reset is D43.
      Never connect D17 directly to a RESET line or to 12 V/`HVPP_Reset`.
- [ ] STK600 status sanity: on shield, `GET_PARAMETER PARAM_VTARGET` returns the
      stored value while `PARAM_STATUS_TGT_CONN`/`CMD_CHECK_TARGET_CONNECTION`
      follow the VTG_PIN ADC (`raw/20`; 0 V = `0x10` not detected, >=2.0 V =
      `0x00` ready); bare has no VTG ADC circuit and uses the documented
      deterministic `PARAM_VTARGET` emulation. Virtual card IDs are
      deterministic per package profile (0xFF = not present).

## 2. Bare reset driver static/scope checks

Reference: [`bare_reset_driver.md`](bare_reset_driver.md).

- [ ] Unpowered resistance/continuity checks per the reset doc
      (R1/R2/R5/R8≈10 kΩ, R3/R4≈100 Ω, R6≈330 Ω/0.5 W, R7≈1 kΩ; no D–S or
      G–S short on Q1/Q2/Q3; verify TO-220 pinout against actual datasheets).
- [ ] With rails on and Mega idle: D39≈0 V, D40≈5 V, `HVPP_Reset`≈0.16 V
      (≤ 0.2 V; target held in reset, 12 V off; Q1 off, Q3 on with
      VGS≈4.55 V through R7 1 kΩ / R8 10 kΩ).
- [ ] Scope `D39`, `D40`, Q1/Q2/Q3 gates and `HVPP_Reset` during PP
      ENTER/LEAVE (and an HVSP ENTER/LEAVE on the spare tiny):
      - ENTER: D40 falls to 0 before D39 rises to 5 V; dead time ~2 µs
        (firmware `frontendHvOn`: D40=0 → 2 µs → D39=1); `HVPP_Reset`
        rises to ≈11.8–11.9 V only after D39 (Q1 gate ≈0.1 V, VGS≈−11.9 V;
        Q3 gate ≈0 V); never D39=D40=1 together.
      - LEAVE: D39 falls before D40 rises (D39=0 → 2 µs → D40=1); no 12 V
        glitch on RESET.
      - If MOSFET turn-off is slower than 2 µs on the built hardware,
        increase the firmware dead time and re-run host timing tests before
        continuing (hardware-dependent, document the value used).
- [ ] Scope `RDY/BSY` (D30) and `WR` (D32) during a harmless HVPP read:
      RDY goes high when ready; WR commit pulse width matches the command.
- [ ] Optional bare VCC switch (§1.2): unpowered/Hi-Z D3 must leave the
      external target VDD load switch OFF (R14/R15 pull Q5/Q4 off). With
      `-DATMEGAPROG_BARE_VCC_SWITCH=1` and rails on, D3≈5 V after init and
      switched target VCC≈external target VDD; HVPP/HVSP ENTER `toggleVtg=1`
      shows D3 low for `powerOffDelay` ms then high. Never connect D3 or
      target VCC directly to the +12 V RESET rail.
- [ ] Optional bare VCC switch is not required for any protocol; if fitted
      verify 3.3 V protocol targets still see level-safe wiring and that the
      logical VCC placeholder 19 never drives a pin (D3 is the only switch
      control).

## 3. Bare-only validation matrix (no shield)

Run in the order below; stop on any anomaly. Each row is optional if the
corresponding spare chip/header is not available, but at minimum validate one
HVPP target (for example a spare ATmega64A or ATmega328P wired per section 1.1),
one ISP target (ATmega644) and one XMEGA PDI target. The avrdude and preflight
examples below use `-b 115200` (stock 16U2 / `bare_mega2560_stock`); for the
custom 1 Mbaud bridge (`bare_mega2560_custom`) substitute `-b 1000000` and
`-Baud 1000000`, and add `--baud 1000000` to the Python smoke tools.

| # | Target (spare) | Interface / bare pins | Read-only check first | Expected identity / read | Then safe write test |
|---:|---|---|---|---|---|
| 1 | ATmega64A (or other spare HVPP part such as ATmega328P/ATtiny2313 with its own control stack) | HVPP fixed-signal D22-D40 via passive adapter (section 1.1) + D39/D40 | `tools/avrdude_preflight.ps1 -Port COMx -Execute` (`stk500pp m64a`) or `avrdude -c stk500pp -p <part>` | ATmega64A: signature `1e9602`, hfuse `97`, lock `FC`; ATmega328P: `1e950f` | erase/program/readback + optional fuses |
| 2 | ATmega644 (5 V) | ISP D50-D53 (+ D53 reset), external 5 V | `avrdude -c stk500v2 -p m644 ...` signature/fuse read | signature `1e9609` (`m644p`/`m644pa`: `1e960a`); record fuses/lock | erase/program/readback + verify |
| 3 | XMEGA128 (3.3 V; available board: Barion XM64 ATxmega128A3U, sig `1E 97 42`) | PDI D41/D42 + level-safe adapter, external 3.3 V (XM64: SV1 2x3, see [`xm64_wiring.md`](xm64_wiring.md)) | `python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read` (read-only PDI) | SIGN_ON `STK500_2`, PDI enter, 16 bytes at `0x00800000`, leave; XM64 signature `1e9742` | any write/erase is explicit custom test only |
| 4 | ATtiny85/45/25, ATtiny15L, or ATtiny84/44/24 (5 V) | HVSP D44-D49/A8 + `HVPP_Reset`; wiring preset 12/13 | `avrdude -c stk500hvsp -p t85` / `-p t15` / `-p t84` read signature/fuse/lock | `t85`: `1e930b`; `t15`: `1e9006`; `t84`: `1e930c` (record fuses/lock) | erase/program/readback + scope HVSP (ATtiny15L exercises 16-pulse SCI mode) |
| 5 | Optional ATtiny4/5/9/10/20/40/102/104 (5 V) | TPI D41/D42/D43, external 5 V before ENTER | no stock avrdude path; use Python read-only XPROG note below | read-only TPI ENTER/READ_MEM/LEAVE | optional custom TPI test |
| 6 | Optional UPDI part (5 V or 3.3 V per part; e.g. tinyAVR 0/1/2, megaAVR 0, AVR-Dx) | UPDI DATA D42 only + external target VDD + external DATA pull-up; level-safe wiring for 3.3 V parts (e.g. TXS0108E); optional 12 V HV-UPDI pulse via external protection adapter (see updi_hv_wiring) | no stock avrdude XPROG path and no dedicated UPDI helper yet; use a custom/generic STK500v2/XPROG client (host tests cover the protocol) | read-only UPDI ENTER/SIB or READ_MEM/LEAVE | optional custom UPDI test; hardware bring-up pending |
| 7 | Optional JTAG target: classic 5 V AVR (e.g. ATmega128/16 with `JTAG_PAGE_MODE=1`, or ATmega32U4/AT90USB-class with `JTAG_PAGE_MODE=2`) or XMEGA (3.3 V), optionally in a scan chain | JTAG D4 TCK / D5 TMS / D6 TDI / D7 TDO + **10 kΩ TDO pull-up to target VDD (required)**; optional 10 kΩ TMS/TDI pull-ups to target VDD and 10 kΩ TCK pull-down to GND; external target VCC; XMEGA needs a level-safe 3.3 V adapter on TCK/TMS/TDI | no stock avrdude serial-XPROG path; use a custom STK500v2/XPROG client: SETMODE mode 1, XPROG ENTER, GET_IDCODE (0x10) read-only check | verify IDCODE manufacturer `0x01F` and LSB 1; classic send `JTAG_VARIANT=1` (and matching `JTAG_PAGE_MODE`), XMEGA default variant 2; optional `JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS` and `JTAG_HALF_US` | **ATmega64A classic JTAG PASS** (read/write/boundary, standalone, 10 kΩ TDO pull-up); XMEGA JTAG, chains and OCD pending; never drive target VCC or apply 12 V to JTAG pins |
| 8 | Optional classic AVR with DWEN fuse programmed + lock bits clear (e.g. spare ATmega328P on adapter) | debugWIRE D2/PE4 (bare) or IDC06 RESET J9 pin 5 = logical 44/PB4/D10 via 4053 (shield) + external 10–20 kΩ pull-up to target VDD + external target VCC; no RESET cap/external reset | no stock avrdude serial STK500v2 debugWIRE programmer type; use a custom/generic STK500v2/XPROG client (`SETMODE 4`, `SET_PARAM` page/register values, `ENTER`, `READ_MEM` ID etc.) | read-only debugWIRE ENTER + signature/ID READ_MEM + LEAVE (0x06 restores RESET/ISP) | optional custom flash-page/EEPROM test; leave with 0x06 then clear DWEN via ISP and power-cycle; hardware bring-up pending |

### 3.1 HVPP fixed-signal fixture (D22-D40 + reset driver; ATmega64A example)

The fixture works for any HVPP-capable AVR; wire the chosen spare part through
a passive adapter per [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
section 1.1 and let avrdude send that part's control stack. The commands below
use a spare ATmega64A as an example. **Generic alternate-entry condition:** if
any HVPP-capable target has `RSTDISBL` programmed or External Crystal/RC clock
fuses selected (so qualified XTAL1 entry pulses cannot be applied), normal
XTAL1-pulse entry may not arm; fit the optional D3/PE5 VCC switch and set
`PARAM_HVPP_ENTRY_ALT=1` (DS8160 §31.6.1), or reprogram the target to External
Clock (`CKSEL=0000`) via ISP/JTAG before normal HVPP entry. Connect **only the
spare target** (never the original chip). Ensure external target VDD = 5.00 V
and external +12 V reset-driver supply present. Use the read-only preflight
(`tools/avrdude_preflight.ps1` is a manual-only operator helper requiring
PowerShell and avrdude on PATH;
it is dry-run by default and is not part of the automated host test suite):

```powershell
# Safe default: prints the exact command/warnings without running avrdude.
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx
# Custom 1 Mbaud 16U2 bridge: add -Baud 1000000.
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000
# Actually run the read-only preflight on the spare (-Execute):
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Execute
```

Equivalent raw command:

```powershell
avrdude -c stk500pp -p m64a -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

- [ ] Verify signature `1e9602`; if anything else, stop immediately (S*),
      power down and inspect wiring/target orientation.
- [ ] Record expected `lfuse`, `hfuse 97`, `efuse`, `lock FC`; do not write
      fuses or memory yet.
- [ ] Scope/confirm RDY behavior and reset/12 V transitions; no unexpected
      current draw (`VPP_CSENSE` fault sense does not exist on bare; watch
      external supply current limits and the reset driver).
- [ ] Prepare a small known test image on the host. Chip erase the spare via
      `stk500pp`, read blank flash (`0xFF`) and confirm no timeout/error.
- [ ] Program the small test image to flash; read back and compare
      byte-for-byte (avrdude `-U flash:v:test.hex:i` or read+diff).
- [ ] Repeat for EEPROM with a small pattern; verify erase/write/readback.
- [ ] Optional fuse write tests only on the spare after verifying the
      mapping (program index 0..3 low/high/ext/ext2 = BS2/BS1 00/01/10/11;
      read index 0..2 low/high/ext = 00/11/10; lock read 01; read index 3
      rejected): write values, read back, restore recorded originals. Do not
      touch lock bits unless prepared to lose further programming access.
- [ ] Leave the fixture in safe idle (12 V off, reset low sink on), verify
      D39=0, and power down before changing fixtures.

### 3.2 ATmega644 ISP (direct D50-D53 header + external 5 V)

Wire per [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
section 2: D53→ATmega644 DIP pin 9 RESET, D51→pin 6 MOSI, D50→pin 7 MISO,
D52→pin 8 SCK; external 5.00 V target VDD supply to pins 10 (VCC) and 30 (AVCC);
pins 11/31 GND common; 100 nF decoupling; optional 100-330 Ω series
resistors and 10 k RESET pull-up. Confirm target VCC is 5.00 V and no short
before applying target power.

Read-only preflight (uses the bare direct IDC06-style hardware SPI path; no
ZIF/package setup):

```powershell
avrdude -c stk500v2 -p m644 -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

- [ ] For ATmega644P/PA use `-p m644p`/`-p m644pa` as appropriate; expected
      signature **`1e9609`** for `m644`, **`1e960a`** for `m644p`/`m644pa`.
      If the part name in avrdude does not match the chip marking, read
      `signature` first and verify against the datasheet; stop (S*) on a
      mismatch.
- [ ] Record fuse/lock values as read (do not write fuses/lock yet).
- [ ] Optionally inspect `avrdude -v` output for SCK/SPI timing and confirm
      INFO/status responses; `tools/serial_smoke.py --port COMx` exercises
      safe SIGN_ON/GET/SET/LOAD_ADDRESS/malformed frames before this.
- [ ] Scope RESET (D53), SCK (D52), MOSI (D51), MISO (D50) during ENTER/read;
      verify no signal exceeds target VCC rating (5 V). Default SCK is
      125 kHz; optionally test `PARAM_SCK_DURATION` 0/1/4 and the
      software-SPI limp fallback.
- [ ] Only after read-only checks pass: chip erase, program a small known
      image, read back and compare; verify EEPROM too. Test `SPI_MULTI`/fuses
      only as needed on the spare. Leave ISP mode cleanly and power down.
- [ ] If `ENTER_PROGMODE_ISP` fails/times out, stop (S), verify wiring/VCC
      and target RESET/pin orientation before retrying.

### 3.2a ATmega64A ISP (direct D50-D53 header + external 5 V + XTAL1 clock)

**ATmega64A programming data pins are PE0/PE1, not PB2/PB3** (DS8160 §31.9 /
Table 31-13). Verified on real hardware 2026-12-25 (see
[`atmega64a_isp_validation.md`](atmega64a_isp_validation.md)):

| Mega bare signal | ATmega64A signal | 64-lead pin |
|---|---|---:|
| D51 MOSI | **PE0 / PDI** | **2** |
| D50 MISO | **PE1 / PDO** | **3** |
| D52 SCK | PB1 / SCK | 11 |
| D53 RESET | RESET | 20 |
| D13 clock output | XTAL1 (external clock when CKSEL is not internal RC) | 24 |

External 5.00 V to VCC pins 21/52 and AVCC 64; GND pins 22/53/63; common GND.
With `lfuse = 0xBF` (`CKSEL3:0=1111`, no crystal fitted) the target needs an
external clock on XTAL1 pin 24; Mega D13/PB7 clock output via
`PARAM2_CLOCK_CONF=0xD000` (readback `d000`) measured ~7.98 MHz on the OWON
VDS1022 and gave full EEPROM/flash program/verify/readback at `-B 500kHz`
(see validation doc; `-B 125kHz` read path also checked). Wiring MOSI/MISO
to pins 12/13 (PB2/PB3) fails ISP entry with `initialization failed (rc = -1)`.

- [x] **Validation PASS (stock 16U2 COM7 115200 + custom 1 Mbaud COM13,
      2026-12-25/26):** signature `1E 96 02`; initial fuses `BF/97/FF`, lock
      `FC`; each profile passed **3/3 back-to-back cycles** of chip erase +
      full 65,536 B flash write/verify/raw readback + 2,048 B EEPROM
      write/verify/raw readback exact; EESAVE preserves EEPROM on erase;
      same-value fuse writes verified initially. Firmware fixes: EEPROM
      per-byte termination and custom-1M RX overflow on 266-byte page frames
      (see validation doc). Final fuse readback after the hung 1M flash write is
      `1B/03/FC` via both profiles (chip functional; root cause: stray
      fuse-write ISP opcodes from a bit-shifted SPI stream after a target
      clock glitch; see validation doc). Lock remains `0xFF` (original `0xFC` not restorable via ISP).

### 3.3 XMEGA128 PDI (D41/D42 + external 3.3 V + level-safe adapter)

**Never connect Mega D41/D42 directly to an XMEGA and never apply 5 V to
XMEGA VCC.** Use 3.3 V-safe level shifters: **PDI_DATA (D42 ↔ SV1 pin 1)
must use a BSS138/2N7002 pass-MOSFET shifter** (gate = XM64 3.3 V rail,
source = SV1 pin 1 + 10 kΩ to 3.3 V rail, drain = Mega D42 + 10 kΩ to Mega
5 V pin, common GND). **Do not use a TXS0108E on PDI_DATA**: its always-on
~4 kΩ smart pull-up (while OE is high) and edge accelerators fight the XMEGA
PDI_DATA bus keeper; hardware evidence on the XM64 shows direct JTAGICE mkII
PDI works (`Vtarget 3.3 V`, signature `1E 97 42`) while an ATmegaProg PDI
session with TXS0108E on PDI_DATA fails (`RSP_FAILED`/timeout) even at
3.3 V/3.3 V and after OE/channel checks. PDI_CLK (D41 → SV1 pin 5) uses a
1 kΩ series + 2 kΩ to GND divider (~3.3 V) or a 74LVC125/74LVC1T45 powered
from the XM64 3.3 V rail (5 V-tolerant input). TXS0108E is not applied to
PDI (neither PDI_DATA nor PDI_CLK). See [`xm64_wiring.md`](xm64_wiring.md) §5/§7.
Generic 3.3 V targets use the same BSS138 DATA + buffer/divider PDI_CLK
options described in [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
section 3. Power target VCC/AVCC from the external 3.3 V target VDD supply,
common GND. Confirm with a DMM that logical VCC placeholder/pin is never
driven by the Mega before inserting the spare.

**Barion XM64 board (ATxmega128A3U, signature `1E 97 42`):** exact SV1 2x3
pinout, physical orientation, JP7/JP8 power rules and the BSS138/2N7002
PDI_DATA + PDI_CLK level-shifter wiring (+ fallback BOM) are in
[`xm64_wiring.md`](xm64_wiring.md): SV1 pin 1 = `PDI_DATA` (MCU pin
56), pin 2 = `VCC` 3.3 V rail (reference/measure only), pins 3/4 = NC,
pin 5 = `RESET/PDI_CLK` (MCU pin 57, 10 kΩ R2 + RESET switch S1), pin 6 =
GND. This is verified against the vendor schematic PDF/crop and the working
mkII guide (`XM64/docs/programming/README.md` §2.3); the old
`XM64/docs/XM64_pinmap.md` agrees and was right. The modified local KiCad
netlist (`hardware_schematics/Barion_XM64`) swaps SV1 pins 2 and 6 — **do not
use it** for physical wiring. Verify with an unpowered DMM continuity check
(GND = pin 6 ↔ JP7 GND/USB shell; 3.3 V = pin 2 ↔ JP7 pins 3–5; RESET = pin 5
↔ S1; PDI_DATA = pin 1) before connecting the adapter.

**Stock avrdude 8.3 XPROG/PDI finding (host-tool limitation, not firmware):**
stock avrdude cannot use XPROG over this firmware's STK500v2 serial framing;
generic STK600-over-serial support is proposed upstream in avrdudes/avrdude PR #2260 (pending, not merged). In
upstream `src/stk500v2.c`:

- `stk500v2_getsync()` maps the `SIGN_ON` identity `"STK500_2"` to
  `PGMTYPE_STK500`;
- `stk500v2_use_xprog()` returns true only for `PGMTYPE_STK600`,
  `PGMTYPE_AVRISP_MKII` or `PGMTYPE_JTAGICE_MKII`, and its config entry for
  `-c stk500v2` does not advertise `PM_PDI`;
- `-c stk600` / `-c avrispmkII` are USB programmer types (`connection_type
  = usb`) and use raw USB framing (`stk500v2_send_mk2`/`recv_mk2`), not the
  0x1B-framed serial protocol; returning `"STK600"`/`"AVRISP_MK2"` from the
  serial firmware would therefore break framing rather than enable XPROG.

The clean, supported read-only path is the Python client tool in this repo
(uses the same `test/py/stk500v2.py` framed serial client; explicit opt-in;
**no erase/write/program commands exist**):

```powershell
# In-memory self-test first (no hardware):
python tools\xprog_pdi_smoke.py --self-test

# Hardware read-only smoke (requires explicit --allow-pdi-read):
python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read
# Optional address/length (default 0x00800000 application flash, 16 bytes):
python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read --address 0x00800000 --length 16
```

Expected successful output includes `[PASS] sign_on`, `[PASS] setmode_pdi`,
`[PASS] enter_pdi`, `[PASS] read_mem`, `[PASS] leave_pdi`, the 16 read bytes
printed in hex, and a note that no erase/write commands were sent. The tool
only sends SIGN_ON, XPROG_SETMODE(PDI), XPROG ENTER_PROGMODE, read-only
READ_MEM and XPROG LEAVE_PROGMODE; it refuses to open the port without
`--allow-pdi-read`.

- [ ] Verify XMEGA VCC = 3.30 V and all PDI signals are level-safe before
      connecting.
- [ ] Run `xprog_pdi_smoke.py --port COMx --allow-pdi-read`; if ENTER returns
      FAILED/TIMEOUT, stop (S), remove target power and verify PDI_CLK/PDI_DATA
      polarity, level shifter orientation, target RESET/PDI pins and VCC.
- [ ] Scope `D41`/`D42` at the Mega side and target-side PDI_CLK/PDI_DATA:
      Mega side 0-5 V, target side must stay within 0-3.6 V. PDI is software
      bit-bang at ~500 kHz nominal; check for clean edges and no excessive
      ringing.
- [ ] Record the read bytes and compare with expected blank/known spare
      content. Full write/erase/CRC validation on XMEGA is not part of the
      default read-only tool; any such test must be an explicit custom script
      on a spare with 3.3 V-safe wiring (do not add erase/write to the
      default tool).
- [ ] Leave PDI mode (tool attempts LEAVE) and power down.

### 3.4 Optional HVSP tiny (direct-header wiring preset 12 / 13)

Build/flash the bare image with default preset 12 (8-pin positions) or
reflash with `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` for 14-pin positions. Any
HVSP-capable part can be wired to the chosen header through a passive adapter.
Wire per [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
section 4: D44 SCI, D45 SDI, D46 SII, D47 SDO; D48/D49/A8 profile-specific
PEN pins; target RESET to the `HVPP_Reset` reset-driver output (selector
jumper); external 5.00 V target VCC from the external target VDD supply; common GND. Keep any other
reset-driver target disconnected.

Read-only preflight on a spare (avrdude's STK500v2 HVSP programmer type; it
uses the framed serial STK500_2 path and does not need XPROG):

```powershell
# Default preset 12 (ATtiny85/45/25; also ATtiny15L with -p t15):
avrdude -c stk500hvsp -p t85 -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
# ATtiny15L on preset 12 wiring (16-pulse SCI mode selected by host latchCycles=16):
avrdude -c stk500hvsp -p t15 -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U lock:r:-:h
# Preset 13 (ATtiny84/44/24) after reflashing with the build flag:
avrdude -c stk500hvsp -p t84 -P COMx -b 115200 -v `
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

Expected identities: ATtiny85 `1e930b` (ATtiny45 `1e9206`, ATtiny25 `1e9108`);
ATtiny15L `1e9006`; ATtiny84 `1e930c` (ATtiny44 `1e9207`, ATtiny24 `1e910b`). Confirm part name
in avrdude matches the chip marking; stop (S*) on mismatch.

- [ ] Verify D39/D40/Q1/Q2/Q3 reset sequencing on scope during HVSP
      ENTER/LEAVE (same non-overlap 2 µs dead time as HVPP; `HVPP_Reset` only
      to the target RESET pin; never D39=D40=1; Q3 VGS≈4.55 V via R7/R8).
- [ ] Verify PEN/SCI/SDI/SII/SDO pins on D44-D49/A8 per profile; SDO must be
      released to input after ENTER; no 12 V reaches Mega pins.
- [ ] Read signature/fuses/lock as above; then only on spare test erase,
      program a small image, readback/verify, and STK600 alias enter/leave
      (0x3D/0x3E) if desired.
- [ ] Power down and remove/re jumper reset selector before attaching another
      target.

### 3.5 Optional TPI tiny (D41/D42/D43 + external 5 V)

Wire per [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)
section 3: D41 CLK→TPICLK, D42 DATA→TPIDATA, D43 RESET→target RESET, common
GND; **turn on external 5.00 V target VCC before TPI ENTER** (bare VCC
placeholder is a no-op). TinyAVR TPI parts accept 1.8-5.5 V supply. Stock
avrdude has the same XPROG limitation described for PDI (it cannot enable
XPROG over the STK500_2 serial identity); no stock-avrdude TPI command is
documented here. A read-only TPI check (SETMODE TPI, ENTER, READ_MEM at
address 0, LEAVE) can be scripted with `test/py/stk500v2.py` the same way as
`tools/xprog_pdi_smoke.py`; any TPI write/erase test is an explicit custom
script on a spare only.

- [ ] Verify target VCC is present before ENTER and the XPROG header logical
      pins D41/D42/D43 are mapped correctly (no adapter VCC drive from Mega).
- [ ] Scope D43/D41/D42 during TPI ENTER/LEAVE; verify RESET/data/clock
      levels are 5 V max and no 12 V is present.
- [ ] If using a custom read-only script, record read bytes and leave TPI
      mode cleanly; otherwise mark TPI as not hardware-tested.

### 3.6 Optional JTAG (classic AVR programming/boundary scan/OCD or XMEGA, D4-D7 + external target VCC)

Wire per [`jtag_adapter.md`](jtag_adapter.md) and
[`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md) section 3a:
D4 TCK, D5 TMS, D6 TDI, D7 TDO, common GND; target VCC from the external
supply at 5 V (classic AVR) or 3.3 V (XMEGA). **Fit the required 10 kΩ
pull-up from target TDO (ATmega64A pin 55) / Mega D7 to target VDD**
(+5 V for ATmega64A; +3.3 V or the level-shifter 3.3 V side for XMEGA).
TDO is tri-stated outside shift states and has no internal pull-up; without
this resistor standalone Mega JTAG IDCODE entry fails. Optional 10 kΩ
pull-ups to target VDD on TMS/TDI are safe; an optional 10 kΩ pull-down on
TCK to GND keeps TCK low when the Mega is Hi-Z. Do not fit a pull-up on TCK
and no pull-down on TDO/TMS/TDI. **XMEGA requires a level-safe 3.3 V adapter
on TCK/TMS/TDI (and TDO level-safe)** because Mega I/O is 5 V; never connect
12 V to JTAG pins and never drive target VCC from the Mega.
**Barion XM64 board:** exact wiring is in [`xm64_wiring.md`](xm64_wiring.md)
— **TXS0108E for JTAG only** (VCCA = XM64 3.3 V rail, VCCB = Mega 5 V
header, OE → VCCA, GND common, 100 nF at VCCA + VCCB; Ch3–Ch6 JTAG;
Ch1/Ch2/Ch7–Ch8 spare; **TXS0108E never PDI**): D4/D5/D6/D7 → Ch3/Ch4/Ch5/Ch6
→ JP3 pins 7/5/6/8 (PB6/PB4/PB5/PB7 = ATxmega pins 12/10/11/13; JP3 pins 1–4
unused; JP3 is the bottom-edge rightmost 8-pin header, silkscreen 0 left → 7
right = PB0..PB7 = pins 1..8); discrete 74LVC/74AHCT fallback only.
**PDI is separate (BSS138/2N7002 pass-MOSFET for PDI_DATA; divider/74LVC for
PDI_CLK; never TXS0108E)** — see §3.3. Expected JTAG
IDCODE `0x?974203F` (part `0x9742`); requires Fuse Byte 4 `JTAGEN`
programmed and `MCUCR.JTAGD` clear (factory default; otherwise use PDI).

- [ ] Verify with scope/DMM that D4-D7 idle as inputs before ENTER (TCK/TMS/TDI
      released; TDO pulled up to target VDD) and that no D4-D7 signal exceeds
      the target rail (3.3 V for XMEGA). Verify the 10 kΩ TDO pull-up is
      fitted and goes to target VDD, not GND.
- [ ] Use a custom STK500v2/XPROG client: SETMODE JTAG (`1`), ENTER, then
      GET_IDCODE (`0x50 0x10`) as the read-only identity check; verify the
      returned 32-bit IDCODE has LSB 1 and Atmel manufacturer `0x01F` in
      bits 11:1. For classic AVR send `JTAG_VARIANT=1` before ENTER and set
      `JTAG_PAGE_MODE` to `1` (ATmega16/32/64/128/162/324PB-class virtual page
      registers) or `2` (ATmega16U4/32U4/AT90USB-class 8-bit FDBR); XMEGA
      uses the default variant `2`. For a multi-device chain wire
      TDI->...->TDO per [`jtag_adapter.md`](jtag_adapter.md) and set
      `JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS` before ENTER; reduce TCK with
      `JTAG_HALF_US` if the target clock is slow.
- [ ] On an XMEGA spare, also read a few bytes/CRC read-only and LEAVE; on a
      classic AVR spare, read signature via `FACTORY_CALIBRATION` addresses
      0..2 and LEAVE. Any erase/write is an explicit custom test on a spare
      only after the read-only step passes.
- [ ] **Classic AVR boundary scan (read-only first):** after LEAVE, select
      `BS_ENTER` (`0x50 0x30`, no active programming) with `JTAG_VARIANT=1`;
      on an ATmega128/ATmega16 (or any tabulated classic part) spare the
      built-in boundary length/opcodes resolve automatically from IDCODE
      (e.g. 205 bits for ATmega128, 141 for ATmega16). Load IDCODE via
      `BS_LOAD_IR` class 1 and `BS_SCAN_DR` 32 bits to confirm the code,
      then load SAMPLE/PRELOAD (class 2) and scan the boundary register
      read-only; do not load EXTEST until the pin-drive consequences are
      understood and safe (known pull-ups/loads). Leave with `BS_LEAVE`
      (`0x50 0x34`) and confirm D4-D7 are inputs/LOW and VCC was never
      driven.
- [ ] **Classic AVR JTAG OCD (spare only, OCDEN fuse programmed, lock bits
      clear, external target VCC):** run
      `python tools\avr_jtag_gdbstub.py --self-test` offline first. On
      hardware, verify at least `OCD_GET_STATUS`/`OCD_READ_PC` after attach;
      for the 55 tabulated signatures the IDCODE table row supplies the I/O
      params automatically (`OCDR` 0x22 ATmega128 / 0x31 ATmega16/32/64,
      `SREG`, `SPL/SPH`, `SPMCSR` incl. extended-data `STS`, EEPROM regs,
      `SPM_PC`, optional `RAMPZ`), while unknown/custom parts need explicit
      host `SET_PARAM`. Then halt/step/continue and `OCD_LEAVE` (`0x4F`) or
      `LEAVE_PROGMODE`. Confirm the target resumes cleanly and that no
      fuse/lock programming is attempted during debug. Do not connect OCD to
      a part whose OCDEN fuse/lock state is unknown; recover via ISP/HVPP
      if debug attach fails.
- [ ] Confirm LEAVE returns all D4-D7 pins to inputs/LOW and target VCC was
      never driven by the Mega; then record the result.

## 4. Stop rules (S / S* / A)

- **S — Stop step:** stop the current test step, return to safe idle (HV
  off, target power removed/held safe, no further commands), record what
  failed; do not advance to the next step until reviewed.
- **S* — Stop all:** immediately stop the entire run and remove/disable
  power rails (target VDD and +12 V reset-driver supplies) for: unexpected signature/identity, overcurrent,
  HV fault/abnormal current, smoke/heat/odour, target or Mega reset/brownout,
  PDI signal above 3.6 V, repeated timeouts, or any doubt about
  adapter/target wiring. Disconnect the spare target only after rails are
  off.
- **A — Abort:** abort the bring-up campaign and escalate for investigation
  for any risk to the original chip (original chip must never be used),
  damaged hardware, mains/bench hazard, or ambiguous safety result. Document
  the abort and do not resume until root cause is resolved.

## 5. Sign-off record

Record for each hardware session / matrix row: firmware git commit, env
(`bare_mega2560_stock` or `bare_mega2560_custom`, plus
`-DATMEGAPROG_BARE_HVSP_PACKAGE=13` if profile 13; record which 16U2 firmware
and baud were used),
target part/package/signature, rail voltages/current limits, scope captures
(reset dead time, RDY/WR, ISP edges, PDI/TPI levels, HVSP timing),
`serial_smoke.py` result, `xprog_pdi_smoke.py` result/data if PDI, avrdude
preflight values, erase/program/readback result, and any stop/abort events.
Until all target-chip/protocol items above are checked on real hardware,
target/protocol behavior remains **unvalidated**: current evidence is the host
test suite plus the limited bench runs on one bare Mega 2560 R3 (custom-bridge
fixed 1 Mbaud link + 115200 bootloader upload; restored-stock 115200 link +
upload after host transport fix `33df757`) — see Current bench status.

## Appendix: original shield smoke order (reference only, not part of bare-only validation)

Run in this order on spare targets; exact protocol/status expectations are in
[`../test-plan.md`](../test-plan.md) and [`../../test/README.md`](../../test/README.md).
1. Serial/smoke (no target): `tools/serial_smoke.py --port COMx`.
2. ISP: spare ATmega328P/ATtiny in ZIF/IDC06; verify scope edges and status,
   read signature, erase/program/verify, test limp-mode SCK if needed.
3. HVPP (shield): spare ATmega328P/ATtiny in ZIF; verify `VPP_CSENSE` fault
   path safely, then PP entry/exit, preflight, erase/program/verify; confirm
   4053 routing.
4. HVSP: spare ATtiny84/85 in package 4/5 ZIF; verify PEN/RESET/VCC/HV
   sequencing, SDO polling, signature/OSCCAL, erase/program/verify, STK600
   aliases 0x3D/0x3E.
5. TPI (shield XPROG adapter wiring [`xprog_adapter.md`](xprog_adapter.md)):
   `SETMODE TPI`, ENTER (150 ms VCC/RESET sequencing), read memory/signature,
   erase/write/readback on spare TPI tiny.
6. PDI/XMEGA (shield XPROG adapter): XMEGA VCC external 3.3 V, pin 1 high-Z;
   `SETMODE PDI`, ENTER, read/write/erase/CRC on spare XMEGA within voltage
   ratings.
