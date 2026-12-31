# Fake target specification (host C++ test models)

Purpose: signal-level fake AVR targets for the host test harness. Target models observe the **same frontend/HAL
pin operations the firmware emits on hardware** (not firmware helper functions), maintain virtual-time state, drive
only input pins (data bus during reads, RDY/BSY, ISP MISO, SDO), and record a deterministic event trace for assertions.

Implementation status in this fork:
- Implemented bit-level host fake targets: `test/host/fake_tpi_target.h` (TPI target),
  `test/host/fake_xmega_target.h` (XMEGA PDI/NVM target), `test/host/fake_updi_target.h`
  (UPDI single-wire UART/NVM target using pin, read and virtual-time observers), and
  `test/host/fake_hvsp_target.h` (HVSP target with SDO read-observer polling), and
  `test/host/fake_debugwire_target.h` (classic-AVR debugWIRE single-wire target on
  shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053 / bare D2/PE4 logical 39). All use
  `frontendLogicalPin`/`frontendPinPort`/`frontendPinMask` and therefore run on **both**
  frontends: shield ZIF adapter/package pins and bare direct pins (TPI/PDI/UPDI D41/D42/D43,
  HVSP D44-D47 profiles 12/13). Fake XMEGA observes CLK and DATA on separate ports for bare
  (PG0/PL7) as well as the shared shield port; fake UPDI observes only XPROG DATA
  (shield pin 3 / bare D42) and verifies VCC is never driven.
- HVPP and ISP suites use the fake HAL port bank, event trace, scripted `driveExternal`/`queuePinReads`
  inputs and fake SPI responses (no separate full HVPP/ISP memory model is linked into `test/host`).
- The ATmega64A fuse/lock byte-select mapping is resolved (see §1.6); the HVSP instruction sequences and
  PDI/TPI frame protocols are verified against the Microchip/Atmel datasheets and AVR068 and covered by
  the host tests listed in `docs/test-plan.md`. Hardware scope verification is still pending per
  `docs/hardware/bringup_checklist.md`.
- Bare all-protocol extension: the pin map is documented in `src/frontends/frontend_bare.h` and
  `docs/hardware/bare_all_protocols_wiring.md`; added logical IDs 21-23 (XPROG), 24-27 (ISP/IDC06),
  31-38 (HVSP) and bare package/HVxP profiles 12/13. Logical 18/19/20 remain placeholders/no-ops.

Symbol/file names in the historical sections below (e.g. `src/stk500v2.h`, `src/avr_setup.h`) refer to the
pre-refactor upstream tree; current sources live under `src/protocol/`, `src/targets/`, `src/frontends/`.
Primary protocol references: Microchip AVR068, avrdude git (`src/avrdude.conf.in`, `src/stk500v2.c`), and the target datasheets cited in `docs/supported-ics.md`.

---

## 0. Harness integration (HAL port bank + virtual time)

### 0.1 Fake HAL state (`host_hal.cpp`, R2 §2.3/§3.3)

- Virtual time: `uint64_t now_us`; `halMillis() = now_us / 1000`. `halDelayUs(n)` / `halDelayMs(n)` advance `now_us`
  and emit an `EV_DELAY` event (do not emit per µs; one event per delay call is enough), then call
  `target.tick(now_us)` so busy-ready times elapse deterministically. No wall-clock sleeping.
- Port bank: ports `PA..PL` (index `0..11`): `ddr[12]`, `port[12]`, `pin_external[12]`.
  - `halPortSet(p, v)` / `halDdrSet(p, v)` update the bank, emit `EV_PORT_WRITE`/`EV_DDR_WRITE`, then call
    `observer.on_port_change(p)`.
  - `halPinGet(p)` returns `(port[p] & ddr[p]) | (ddr[p] ? 0 : ((port[p] & ~ddr[p]) | (pin_external[p] & ~ddr[p]) | pin_external[p]))`
    simplified model: output bits come from `port[p]`, input bits come from `pin_external[p]` OR pull-up `port[p]`
    when `ddr[p]` bit=0. The fake target writes **only** `pin_external[p]` bits (never `port`/`ddr`).
  - `halPinWrite(pin, level)` / `halPinMode(pin, mode)` / `halPinRead(pin)` for Arduino-numbered shield pins
    D2..D13, A0..A15: map to a small Arduino-pin table in the fake HAL, emit `EV_ARDUINO_PIN` and update bank bits
    or dedicated fake outputs (`VPP_CSENSE`, `SELA/B/C`, `HVxP_ON_12V`, LEDs). The shield frontend's `HV_apply()`
    uses digitalWrite(6..9); its hooks use D2, D9. Keep these separate from ports F/K/L/C/A/B unless a test maps them.
- Serial: RX queue (script input), TX capture (`std::vector<uint8_t>` with timestamps). `stk500v2.py` drives the
  simulator process via stdin/stdout (or MemoryTransport in Python unit tests).
- Hardware SPI (`halSpiBegin/Transfer/End`): forward each `halSpiTransfer(byte)` to the attached fake ISP target's
  `transfer(byte)` and emit `EV_SPI_BYTE`.
- Clock-out (`halClockOutStart(port, bitMask, pscale, cmatch)` /
  `halClockOutStop`): record port, bitMask and the live AVR068 pscale/cmatch
  parameters (getters `clockOutPscale()`/`clockOutCmatch()`; the
  `ClockOutStart` event packs `c = (pscale << 8) | cmatch`) plus start/stop
  counts. HVPP/ISP tests do not need a signal-level clock ISR; frontend tests
  verify PB7 (D13, HAL_PORTB/0x80) selection, raw-pscale masking, live
  CMATCH updates, stop/release and manual shield `xtalSetup()` values.
- Target hooks: the host build includes the real `frontend_bare.cpp`/`frontend_shield.cpp` code; `frontendResetLow`,
  `frontendHvOn`, `frontendHvOff` update PG1/PG2 or HVxP_ON_12V/SELA..C via HAL and therefore appear as ordinary port /
  Arduino-pin events. The fake target watches those physical bits, not hook calls. (Optional explicit `EV_HOOK` is
  allowed for readability but assertions must use physical pins.)

### 0.2 Bare fixture physical mapping (`frontend_bare.h:6-30,63-80`)

| Signal | Port/bit | Mega pin | Direction from firmware |
|---|---|---|---|
| DATA0..DATA7 | PORTA PA0..PA7 | D22..D29 | out on writes, in on reads (DDRA) |
| BS2 | PORTC PC0 | D37 | out |
| PAGEL | PORTC PC1 | D36 | out |
| XA1 | PORTC PC2 | D35 | out |
| XA0 | PORTC PC3 | D34 | out |
| BS1 | PORTC PC4 | D33 | out |
| WR | PORTC PC5 | D32 | out (active low pulse) |
| OE | PORTC PC6 | D31 | out (active low read enable) |
| RDY/BSY | PORTC PC7 | D30 | **input** (target drives `pin_external[C]` bit7) |
| XTAL1 | PORTD PD7 | D38 | out (clock pulses) |
| RESET 12 V switch enable | PORTG PG2 | D39 | out, active high (12 V on) |
| RESET low sink enable | PORTG PG1 | D40 | out, active high (sink on = RESET low) |
| External target VDD 5 V / +12 V reset-driver rail / common GND | external | — | test fixture knobs (`vdd_present`, `hv12_present`) |
| XPROG_CLK | PORTG PG0 | D41 | out (TPI/PDI clock) |
| XPROG_DATA | PORTL PL7 | D42 | half-duplex in/out |
| XPROG_RESET | PORTL PL6 | D43 | out (TPI reset) |
| ISP_RESET | PORTB PB0 | D53 | out (ISP reset) |
| ISP_MOSI | PORTB PB2 | D51 | out (hardware SPI) |
| ISP_MISO | PORTB PB3 | D50 | **input** (hardware SPI) |
| ISP_SCK | PORTB PB1 | D52 | out (hardware SPI) |
| HVSP_SCI/SDI/SII/SDO | PORTL PL5..PL2 | D44..D47 | out/in (SDO input) |
| HVSP_PEN0/PEN1 | PORTL PL1..PL0 | D48..D49 | out (profile 13) |
| HVSP_PEN2/PEN3 | PORTK PK0..PK1 | A8/A9 | out/reserved (profile 13) |
| JTAG TCK | PORTG PG5 | D4 | out (logical 41) |
| JTAG TMS | PORTE PE3 | D5 | out (logical 42) |
| JTAG TDI | PORTH PH3 | D6 | out (logical 43) |
| JTAG TDO | PORTH PH4 | D7 | **input** (logical 44; target drives via `driveExternal`) |
| CLOCKOUT | PORTB PB7 | D13 | out, Timer1 OC1C hardware clock output (logical 47; AVR068 OSC_PSCALE/CMATCH) |

Control byte from PORTC: `bit0=BS2, bit1=PAGEL, bit2=XA1, bit3=XA0, bit4=BS1, bit5=WR, bit6=OE, bit7=RDY`.
`zifWrite(logical)` updates only the mapped bit; `dataWrite()` writes bits individually via PORTA bit sets
(`avr_setup.h:524-541`); P1-14 atomic-byte optimization changes the trace granularity but not the resulting values.

### 0.3 Shield frontend physical mapping (`frontend_shield.h:10-135`, `avr_setup.h:497-516`)

- Logical ZIF pin `p` (1..48) → port index `p>>3` (0=PF,1=PK,2=PL,3=PC,4=PA,5=PB), bit `p&7`
  (`frontend_shield.h:34-57`). Package offset (`getOffsetPin`) is applied to table pins before pin events.
  JTAG uses logical ZIF pins 5 TCK (PF5), 6 TMS (PF6), 7 TDI (PF7), 8 TDO (PK0 input) and 40 GND (PB0);
  logical VCC pin 1 (PF1) is asserted never driven during JTAG sessions.
- `HVxP_ON_12V` = Arduino D9 (active **low** = 12 V on), `SELA/SELB/SELC` = D6/D7/D8, `VPP_CSENSE` = D2 input,
  `HV_apply(p)` truth table (`frontend_shield.h:103-135`): always D9=HIGH (HV off) first, then (SELA,SELB,SELC):
  9→000, 31→100, 10→010, 1→110, 41→001, 4→101, other→111. `frontendHvOn(p)` calls `HV_apply(p)` then D9=LOW.
- Target model for shield HVPP/HVSP attaches to a selected logical ZIF pin set (package table + optional 4053 routing
  assertion: when 12 V applied, selected ZIF pin must match the package's HVPP pin and 4053 select must match
  `HV_apply` table). For ISP shield tests, the fake target watches the logical pins for `ZIF40_PIN_MOSI/MISO/SCK/RESET`
  (bit-banged SPI via `BitBangedSPI`, `zif_io.h:31-73`) or the hardware-SPI calls for IDC06 (`targetISP==IDC06`,
  logical pins 41..44 per frontend defines; hardware SPI is forwarded by `halSpiTransfer`).
- Bipolar/edge detection: target knows old/new DDR/PORT for each event and detects **edges** (0→1, 1→0) and stable
  levels. All edges at the same `now_us` occur in emission order (event `seq` is authoritative).

### 0.4 Event trace format

Each event is a record (C++ struct and JSON line; the host simulator may print JSON lines to stderr with `--trace`):

```json
{"seq":42,"t_us":1234,"kind":"port","port":"C","ddr":"0x7f","port_val":"0x64","changed":"0x04"}
{"seq":43,"t_us":1234,"kind":"pin","name":"XTAL1","level":0,"src":"PD7"}
{"seq":44,"t_us":2500,"kind":"target","op":"pp_load_command","cmd":"0x10","sel":{"xa1":1,"xa0":0,"bs1":0,"bs2":0},"data":"0x10"}
{"seq":45,"t_us":4500,"kind":"target","op":"pp_page_latch","page_word":0,"lo":"0x11","hi":"0x22"}
{"seq":46,"t_us":9000,"kind":"target","op":"pp_commit","cmd":"0x10","addr":"0x0000","busy_until_us":90100}
{"seq":47,"t_us":91000,"kind":"target","op":"rdy_high"}
{"seq":48,"t_us":95000,"kind":"violation","code":"COMMAND_BEFORE_ENTRY","detail":"pp_load_command"}
{"seq":49,"t_us":95000,"kind":"tx_byte","value":"0x1b"}
```

Required fields per event: `seq` (monotonic uint64), `t_us`, `kind` (`port`, `ddr`, `arduino`, `pin`, `delay`,
`target`, `violation`, `rx_byte`, `tx_byte`, `hook`), plus kind-specific fields. Ordering rules: register update event
emitted **before** target reaction; target reaction emitted at the virtual time the action takes effect (immediate
acts at `now_us`; busy release at `ready_at_us` during `tick`). Assertion helpers:

- `count_edges(signal, level)` (e.g. XTAL1 rising edges during entry = 6/10);
- `find_first(kind, predicate)` / `assert_order(list of predicates)` (e.g. `D40==0`, delay≥2 µs, `D39==1`);
- `overlap(level(sigA)==1 && level(sigB)==1)` over every sample/edge (`never both D39 and D40 high`);
- `min_pulse_width(signal, level)` (WR low width, XTAL high/low width, PAGEL high width);
- `target.memory()` snapshot (flash, eeprom, fuses, lock, sig, osccal, page buffer, violation flags).

---

## 1. HVPP fake target (ATmega64A datasheet profiles; target-independent bare fixture, shield parameterized)

### 1.1 State

```
bool prog_enabled;           // true only after valid HVPP entry
bool hv12;                   // effective 12 V at RESET (bare: D39==1; shield: HVxP_ON_12V==LOW && routing ok)
bool reset_low;              // bare: D40==1 (sink on); shield: reset ZIF pin driven LOW
uint8_t xtal_pulses_while_reset_low;  // counted before 12 V rise, prog_enable==0000
uint8_t cmd;                 // last loaded command (0x00 idle)
uint8_t addr_lo, addr_hi;    // low/high address byte latches (byte select BS1)
uint8_t data_lo, data_hi;    // loaded data byte latches per BS1
uint16_t word_addr;          // current flash/EEPROM word address assembled from addr_lo/addr_hi
uint8_t page_buf[page_words];// default 128 words = ATmega64A 256-byte flash page (resolved)
uint8_t flash[flash_bytes];  // default 64 KiB (32768 words), erased = 0xFF
uint8_t eeprom[eeprom_bytes];// default 2 KiB, erased = 0xFF
uint8_t fuses[4];            // index 0=low, 1=high, 2=ext, 3=reserved/NA (defaults 62/99/FF/FF)
uint8_t lock;                // default 0xFF
uint8_t sig[3] = {0x1E, 0x96, 0x02};
uint8_t osccal = 0x7F;       // fixture value
bool rdy_level;              // target drives PC7 (bare) / selected RDY pin
uint64_t ready_at_us;        // when busy ends; 0 = ready
```

Configurable knobs (test constructor/`--target-opt`): `readyAfterUs` (per op or default e.g. 100 µs), `neverReady`,
`entryReadyUs` (default 100 µs after 12 V), `ignoreProgramEnable` (never enables -> RDY stays low),
`minXtalPulses` (default 6; host `latchCycles` is honored exactly, no firmware clamp minimum), `page_words` (default 128), `prog_enable_ok` (default all
zero on DATA+control), `vdd_present` (external target VDD 5 V; default true), `hv12_present` (external +12 V reset-driver supply; if false target never
enables), `fuse_write_map` (see §1.6), `chip_erase_eeprom` (default true), `drive_data_when_disabled` (default false).

### 1.2 Entry sequence detector (golden `PP-ENTER-*`, HVPE-002..011, R1 §6.2)

The target observes physical pins continuously. Expected valid entry (bare):

1. VDD present (external target VDD 5 V; fixture knob).
2. Control/data bus driven low (Prog_enable = 0000). Per the ATmega64A datasheet (DS8160 Table 31-10)
   Prog_enable is PAGEL/XA1/XA0/BS1 all 0; on the firmware these are the `kInit` control-stack controls (default 0x00) applied before VCC/HV, and DATA is tri-stated (input) during the HV transition to avoid OE/data-bus contention.
   Model rule (matches firmware `setupHVxP` + `kInit` apply): `prog_enable_ok = (control XA1/XA0/BS1/BS2/PAGEL==0 && data bus is not driven by the programmer)`.
3. RESET held low (bare D40==1 -> sink on); XTAL1 (PD7) pulsed ≥ `minXtalPulses` (6) full rising edges while RESET low
   and 12 V off. Count rising edges only; each edge separating high/low widths are recorded (firmware `toggleXTAL` 1 µs/1 µs).
4. 12 V applied: bare D40 transitions 1→0 (sink released), wait ≥ `HV_DEADTIME_MIN_US` (firmware 2 µs), then D39
   transitions 0→1 (12 V on). Shield: `HVxP_ON_12V` 1→0 with correct 4053 routing for package HVPP pin.
5. At the 12 V rising instant evaluate entry:
   - valid if `vdd_present && hv12_present && !ignoreProgramEnable && xtal_pulses >= minXtalPulses && reset_was_low_during_pulses && prog_enable_ok && !shoot_through_seen && deadtime_ok`.
   - if valid: `prog_enabled=true`, `cmd=0x00`, clear latches, schedule `rdy_high` at `now + entryReadyUs`
     (RDY held **LOW** from 12 V rise until then; firmware `CMD_ENTER_PROGMODE_PP` polls `while(RDY==LOW)` with
     50 ms timeout). Emit `target op=entry_ok`.
   - if invalid: `prog_enabled=false`, RDY stays **LOW** until 12 V removed (firmware ENTER returns `STATUS_CMD_FAILED`
     after the bounded 50 ms RDY wait, clears `progMode` and releases HV/reset/bus). Emit `violation` with reason (`TOO_FEW_XTAL_PULSES`, `PROG_ENABLE_NOT_ZERO`, `NO_RESET_LOW_BEFORE_HV`,
     `IGNORE_PROGRAM_ENABLE`, `HV_LOST`).
6. Reset/latches on 12 V removal (D39 0→1→0? i.e. D39 falls) or D40 rising while 12 V on: `prog_enabled=false`,
   `cmd=0`, RDY low/high per `rdy_when_disabled` (default high after reset release? For leave/enter tests: when 12 V
   is removed and sink returns on, target is unpowered-programming state; RDY level irrelevant; set high when
   `hv12==false` and VDD present, or expose knob). Emit `target op=exit_hvpp`.

Violation injection (always recorded in trace and `violations[]`, and where noted disable/abort):
- `COMMAND_BEFORE_ENTRY` / `ADDR_BEFORE_ENTRY` / `DATA_BEFORE_ENTRY` / `WRITE_BEFORE_ENTRY` / `READ_BEFORE_ENTRY`:
  bus operation observed while `prog_enabled==false`. Ignore memory effect; emit violation. (`READ_BEFORE_ENTRY`: do
  not drive data bus by default; if `drive_data_when_disabled` drive 0xFF and set flag.)
- `SHOOT_THROUGH`: D39==1 && D40==1 at any time (bare) or `HVxP_ON_12V==LOW` while reset sink/routing inconsistent.
- `HV_DEADTIME_VIOLATION`: D39 rose < `HV_DEADTIME_MIN_US` after D40 fell, or D40 rose < 2 µs after D39 fell.
- `RESET_GLITCH`: D40 toggled 1→0→1 (or shield reset pin toggled) while 12 V on and session active -> abort
  (`prog_enabled=false`, clear latches, emit violation, RDY low; firmware's next op should fail/timeout).
- `XTAL_DURING_RESET_RELEASE`: optional: XTAL pulse after D40 fell and before D39 rose (between sink off and HV on)
  -> record `xtal_pulses_in_deadtime`; does not count toward the 6 pre-HV pulses.
- `HV_WITHOUT_VDD`: 12 V rise with `vdd_present==false` -> invalid entry.
- `READ_BUS_CONTENTION`: firmware drives PORTA while DDRA is output during a read (target drives data bus) ->
  violation detected when target drives and firmware also drives same bit (model checks DDR/port).

### 1.3 Bus cycle decoding (after `prog_enabled`)

Firmware primitives (`stk500v2.h:175-209`, `avr_setup.h:524-564`) and their pin patterns in baseline bare build:

| Operation | XA1 | XA0 | BS1 | BS2 | WR | OE | Data bus | Edge that commits |
|---|---|---|---|---|---|---|---|---|
| `loadCommand(cmd)` | 1 | 0 | 0 | 0 | 1 | 1 | `cmd` | XTAL rising |
| `loadAddress(addr, low)` | 0 | 0 | 0 | 0 | 1 | 1 | `addr` | XTAL rising |
| `loadAddress(addr, high)` | 0 | 0 | 1 | 0 | 1 | 1 | `addr` | XTAL rising |
| `loadData(data, low)` | 0 | 1 | 0 | 0 | 1 | 1 | `data` | XTAL rising |
| `loadData(data, high)` | 0 | 1 | 1 | 0 | 1 | 1 | `data` | XTAL rising |
| page latch (`PAGEL` pulse) | 0 | 1 | as left | 0 | 1 | 1 | as left | PAGEL 1→0 (or 0→1; see note) |
| `commitWrite()` | 0 | 0 | **as left** | 0 | 0→1 | 1 | — | WR 1→0→1 pulse (execute on rising edge) |
| `readByte(bs1)` | 0 | 0 | `bs1` | as left | 1 | 0 | target drives | target drives while OE==0 |

Model decoding notes:
- XTAL rising edge latches command/address/data into the target; firmware `toggleXTAL()` holds high 1 µs, low 1 µs
  (`avr_setup.h:543-548`). If 12 V is active, same latch mechanism applies during programming.
- WR/commit execution edge and required XA/BS levels during WR pulse: the model executes on WR **rising** edge
  (after the low pulse) and logs the sampled control levels; the ATmega64A datasheet HVPP waveforms (DS8160
  section 31.6 and Figures 31-2/31-4) define command/address/data latching on XTAL1 rising and the WR low pulse
  initiating the write. The host/firmware control stack supplies the part-specific BS/XA levels. The fake target
  records raw `(XA1,XA0,BS1,BS2)` at the WR edge and makes page-commit acceptance policy configurable
  (`commit_requires_bs1_low`, default **lenient**: any BS at WR edge while `cmd==0x10/0x11/0x40/0x20/0x80`
  commits using stored address; strict mode checks BS1 low) so tests can assert baseline behavior or the strict
  datasheet waveform.
- PAGEL latch: baseline pulses PAGEL HIGH 1 µs then LOW while keeping XA1=0,XA0=1,BS1=high from last loadData.
  Model latches on PAGEL falling edge (configurable edge) using current `addr_lo` word offset and `data_lo`/`data_hi`.
- Data bus read: firmware sets DDRA=0 (input), then OE low, reads PINA, sets OE high. Target must drive `pin_external[A]`
  with the addressed byte while `OE==0 && prog_enabled`; release (high-Z/0) when OE high or DDR/port contention
  otherwise. Sampled value is whatever is on `pin_external[A]` at PINA read; model updates it combinationally on
  OE/address changes (no delay needed; optional `oe_access_us` if testing timing).
- 12 V/entry timing: LVPP load command/address/data pulses occur after entry; XTAL pulses before 12 V are counted
  only by entry detector and do not latch commands (ignored unless violation injection enabled).

### 1.4 Command set (loaded with `loadCommand`; golden `PP-*`, HVPC-*)

| Command | Meaning in model | Commit action (WR pulse) |
|---|---|---|
| `0x00` | leave programming mode / no op | clears flash/eeprom program mode; no memory change |
| `0x80` | chip erase | flash→0xFF, EEPROM→0xFF (if `chip_erase_eeprom`), fuses/lock unchanged; busy `readyAfterUs` |
| `0x10` | load/program flash page | load phase: XTAL latches addr/data; PAGEL stores word into `page_buf[addr_lo & (page_words-1)]`; WR commit writes `page_buf` into flash page selected by `addr_hi` (page base = `(addr_hi * 256) & ~(page_words-1)`; word offset = `addr_lo & (page_words-1)`), semantics `flash = flash & new` (erased 0xFF), busy `readyAfterUs` |
| `0x11` | load/program EEPROM page | PAGEL stores `data_lo` into eeprom page buffer at `addr_lo`; WR commit writes buffer to EEPROM at page base `addr_hi<<8` masked by page size, `eeprom = eeprom & new`; busy |
| `0x40` | write fuse | XTAL LoadData low = fuse value; WR commit writes fuse selected by current (BS2,BS1) per §1.6; busy; pulse width measured by trace |
| `0x20` | write lock | LoadData low = lock value; WR commit sets `lock = value`; busy |
| `0x02` | read flash | OE low drives flash byte at word address `(addr_hi<<8)|addr_lo`, byte select BS1=0 low byte / BS1=1 high byte; command stayed loaded |
| `0x03` | read EEPROM | OE low drives `eeprom[((addr_hi<<8)|addr_lo)]` (BS1 selects byte; 8-bit memory same for low/high) |
| `0x04` | read fuse/lock | OE low drives selected fuse/lock per (BS2,BS1) table §1.6 |
| `0x08` | read signature / calibration | low address byte 0..2 loaded via LoadAddress(low); OE low with BS1=0 returns `sig[addr_lo]`; BS1=1 at addr 0 returns `osccal` (OSCCAL); out-of-range returns 0xFF/0x00 configurable |

All memory accesses outside configured array bounds wrap or clamp per `addr_wrap` knob: default wrap within memory
size for flash (word address masked to `flash_words-1`) and saturate 0xFF for out-of-range (document in test).

### 1.5 Address / data latching details

- `loadAddress(addr, BS1=0)` sets `addr_lo = data`; `loadAddress(addr, BS1=1)` sets `addr_hi = data`.
- `loadData(data, BS1=0)` sets `data_lo`; `loadData(data, BS1=1)` sets `data_hi`.
- Flash word address = `(addr_hi<<8) | addr_lo` (word address; 64A flash = 32768 words fits 15 bits: addr_hi bit7
  must be 0; if addr_hi>=0x80 flag `flash_address_out_of_range` violation).
- EEPROM byte address: baseline ProgramEEPROM loads `addr_hi` from `(STKP_address>>8)` once before loop and `addr_lo`
  per byte; read EEPROM loads high and low per byte. Model uses same `(addr_hi<<8)|addr_lo`.
- Page buffer indexing: flash uses `addr_lo` as word offset within the page; model masks with `page_words-1` (default
  128 words = ATmega64A 256-byte flash page, datasheet-confirmed). Baseline firmware writes sequential
  `addr_lo` values 0..size/2-1 from `STKP_address` low byte (word address low) — tests should use page-aligned
  addresses matching avrdude behavior; a page crossing a 256-word boundary is a P1-12 target test.

### 1.6 Fuse / lock byte-select table (ATmega64A datasheet, resolved)

The mapping below is verified against the ATmega64A datasheet and implemented/tested in
`src/protocol/cmd_hvpp.cpp` + `test/host/test_hvpp_program_sequences.cpp` (no longer an open question):

| Operation | Item | BS2 | BS1 | Notes |
|---|---|---|---|---|
| Write fuse (`0x40`) | Fuse low (index 0) | 0 | 0 | `CMD_PROGRAM_FUSE_PP` index 0 |
| Write fuse (`0x40`) | Fuse high (index 1) | 0 | 1 | index 1; BS1=BS2=0 restored after write |
| Write fuse (`0x40`) | Extended fuse (index 2) | 1 | 0 | index 2; BS1=BS2=0 restored after write |
| Write fuse (`0x40`) | Extended fuse 2 (index 3) | 1 | 1 | index 3 (byteSel ext2; HVPP-08); other indices rejected FAILED |
| Write lock (`0x20`) | Lock bits | 0 | 0 | `CMD_PROGRAM_LOCK_PP`; value from data low |
| Read fuse (`0x04`) | Fuse low (index 0) | 0 | 0 | `CMD_READ_FUSE_PP` index 0 |
| Read fuse (`0x04`) | Fuse high (index 1) | 1 | 1 | `CMD_READ_FUSE_PP` index 1 |
| Read fuse (`0x04`) | Extended fuse (index 2) | 1 | 0 | `CMD_READ_FUSE_PP` index 2 |
| Read fuse (`0x04`) | Extended fuse 2 (index 3) | — | — | rejected `STATUS_CMD_FAILED` with no pin activity (classic HVPP has no documented ext2 fuse-read selector; lock bits use 01 via `CMD_READ_LOCK_PP`) |
| Read lock (`0x04`) | Lock bits | 0 | 1 | `CMD_READ_LOCK_PP` |

Program-fuse index range is 0..3 and read-fuse index range is 0..2 (read index 3 and any
index >3 are rejected with `STATUS_CMD_FAILED` and no pin activity; legacy `deviceFuseBytes`
bounds apply when `CMD_SET_DEVICE_PARAMETERS` is loaded). Tests are host-side only:
`test_hvpp_program_sequences.cpp` + `test_hvpp_protocol_completeness.cpp` (no bench result claimed here).
Host tests assert raw BS2/BS1 levels at the WR commit edge for programming and at OE low for reads,
plus the post-write restore to BS2=BS1=0. HVSP uses its own instruction-pair selection for fuse
addresses 0/1/2 (`test_hvsp_mem.cpp`) and likewise rejects out-of-range fuse indices.

### 1.7 Ready/busy (`RDY/BSY`, PC7 bare)

- Idle/enabled and not busy: target drives `pin_external[C]` bit7 = 1 (HIGH = ready). Firmware polls
  `while (zifRead(HVPP.RDY) == LOW && timeout > 0)` (`stk500v2.h:999-1002,1051-1054,1129-1132,1178-1181,1222-1225`).
- On commit: immediately set RDY low and `ready_at_us = now_us + readyAfterUs` (per command knob; default e.g. 100 µs;
  `neverReady` leaves low forever). `tick(now_us)` releases RDY high at `ready_at_us` and emits `target op=rdy_high`.
- On invalid entry or reset glitch: RDY low until 12 V removed; firmware ENTER times out after the bounded 50 ms wait and returns `STATUS_CMD_FAILED` with session cleanup/safe pins (HVPP-01). External 10 kΩ RDY pulldown recommended on bare hardware; firmware never relies on floating RDY for success.
- Firmware timeout unit: `timeout = 100 * pollByte` iterations × 10 µs ≈ `pollByte` ms (`stk500v2.h:995-1001` etc.).
  Tests choose `readyAfterUs` inside/outside this window (e.g. 5 ms vs 50 ms for erase pollByte=10) and `neverReady`
  for timeout status `STATUS_RDY_BSY_TOUT` (0x81). For pollByte=0 baseline immediately reports timeout (vector
  `PP-ERASE-POLL0-BASE`) unless hardened skip-poll policy applies (`-HARDENED`).

### 1.8 Example event trace — flash page program (golden `PP-PGMFLASH-CF`)

Preconditions: bare fixture, session already entered (`prog_enabled=true`, RDY high, WR=OE=1), `LOAD_ADDRESS`
0x00000000 already executed, `readyAfterUs=100`, `page_words=128`. Request: `CMD_PROGRAM_FLASH_PP` body
`23 00 04 CF 0A 11 22 33 44` (4 bytes, mode page+last+commit, poll=10). Times are illustrative relative µs.

```
t=0      port C=0x64 (XA1=1,XA0=0,BS1=0,BS2=0,WR=1,OE=1)   port A=0x10   # loadCommand(0x10)
t=1      pin XTAL1 1; t=2 XTAL1 0                          -> target pp_load_command cmd=0x10
t=2      port C=0x60 (XA1=0,XA0=0,BS1=0)     port A=0x00                  # loadAddress(0x00, low)
t=3/4    XTAL1 pulse                                       -> target addr_lo=0x00
t=4      port C=0x68 (XA1=0,XA0=1,BS1=0)     port A=0x11                  # loadData(0x11, low)
t=5/6    XTAL1 pulse                                       -> target data_lo=0x11
t=6      port C=0x78 (XA1=0,XA0=1,BS1=1)     port A=0x22                  # loadData(0x22, high)
t=7/8    XTAL1 pulse                                       -> target data_hi=0x22
t=8      port C 0x78->0x7A (PAGEL=1); delay 1us; ->0x78 (PAGEL=0)
                                                           -> target pp_page_latch word=0 lo=0x11 hi=0x22
t=10     port C=0x60->0x70? (XA1=0,XA0=0,BS1=1) data=0x01 ...             # word 1: loadAddress(0x01, low), data 0x33/0x44, PAGEL
t=~22    port C=0x70 (XA1=0,XA0=0,BS1=1)     port A=0x00                  # loadAddress(0x00, high) [baseline leaves BS1=1]
t=~23/24 XTAL1 pulse                                       -> target addr_hi=0x00
t=~24    port C 0x70->0x50 (WR=0); delay 1us; ->0x70 (WR=1)               # commitWrite()
                                                           -> target pp_commit cmd=0x10 addr=0x0000 busy_until=~124us
t=~24    target RDY(PC7)=0 (busy)
t=~24    port C=0x64 (loadCommand(0x00))                  # only because mode bit6 (last page) is set
t=~25/26 XTAL1 pulse                                       -> target cmd=0x00
t~124    target tick: RDY=1                                -> firmware poll exits, response [23 00]
```

Assertions: `load_command(0x10)` first; 2 words latched with (0x11,0x22) and (0x33,0x44); PAGEL pulse ≥1 µs;
commit WR low pulse ≥1 µs (or `pulseWidth` ms if host sends >0); `flash[0..3] == 11 22 33 44`; `target.cmd==0x00`
after last-page mode 0xCF; RDY low count ≥1; response `23 00`. For mode 0xC1 no final `loadCommand(0x00)` occurs.

### 1.9 Example event trace — flash read 4 bytes (golden `PP-RDFLASH-001`)

Precondition: entered, `LOAD_ADDRESS` 0, flash=11 22 33 44. Request `CMD_READ_FLASH_PP` `24 00 04`.

```
t=0      port C=0x64 (XA1=1,XA0=0) port A=0x02; t=1/2 XTAL pulse -> target cmd=0x02
# baseline repeats loadCommand(0x02) for every word (optimization P1-13 hoists it):
t=2      port C=0x64 port A=0x02; t=3/4 XTAL -> cmd=0x02
t=4      port C=0x70 (XA1=0,XA0=0,BS1=1) port A=0x00; t=5/6 XTAL -> addr_hi=0x00
t=6      port C=0x60 (XA1=0,XA0=0,BS1=0) port A=0x00; t=7/8 XTAL -> addr_lo=0x00
t=8      DDRA=0x00 (data bus input); port C 0x60->0x20 (OE=0, BS1=0) -> target drives PINA=0x11
t=8+     PINA read -> 0x11; port C 0x20->0x60 (OE=1) -> target releases bus
t=~9     port C 0x60->0x70 (BS1=1); 0x70->0x30 (OE=0) -> target drives PINA=0x22
t=~9     PINA read -> 0x22; OE=1 (0x70)
# word address increments: addr_lo=0x01 -> next reads 0x33, 0x44; then response body [24 00 11 22 33 44 00]
```

Assertions: `cmd=0x02`; each word loads high address byte before low; OE low windows have no port-A output drive
(DDRA=0); data driven only during OE low; response data order low byte then high byte, 4 bytes, terminator `0x00`.

---

## 2. ISP fake target (shield tests; forward-compatible with bare-guard tests)

Attach to hardware SPI (`halSpiTransfer`, IDC06) or bit-banged SPI pins (ZIF40: MOSI/MISO/SCK/RESET logical pins from
package table; `BitBangedSPI::transfer`, `zif_io.h:62-72`). Bit-bang detector samples MOSI on SCK rising, updates MISO
on SCK falling (mode 0, MSB first), emits `EV_SPI_BYTE` per 8 clocks. Hardware SPI path calls `target.spi_transfer(b)`
directly. The target implements the AVR 4-byte ISP instruction state machine (byte 0 = instruction, byte 1/2 address/
data, byte 3 = data/response; response byte returned on the 4th transfer unless noted).

State: `in_isp`, `isp_enabled` (set by `0xAC 0x53 0x00 0x00` answering `0x53` on byte index 2 — see firmware
`CMD_ENTER_PROGMODE_ISP` polling `val = transfer(cmd[2])`, `stk500v2.h:522-536`), flash/eeprom/fuse/lock/signature/
osccal memory, page buffer, `busy_until_us`, `poll_byte_busy=0x00`, `poll_byte_ready=0xFF` configurable. Reset mode:
when ISP RESET pin is LOW (`resetTarget` semantics; `Q` active low / `PARAM_RESET_POLARITY`), ISP enabled; when RESET
high, `in_isp` commands ignored and `0xF0` returns ready (define).

Supported instruction bytes (firmware passes host-provided `cmd1..cmd4`; standard AVR ISP encoding used by avrdude):
- Enter: `AC 53 00 00` → answer `0x53` in 3rd byte position (index2), enter ISP.
- Leave: `AC 12 00 00`/RESET high → `in_isp=false`.
- Chip erase: `AC 80 00 00` → flash=FF, EEPROM=FF, busy until `now+erase_us`.
- Program flash low/high byte: `40 00 addr_lo data` (low) and `48 00 addr_lo data` (high, or `0x48` = cmd|8 with
  address hi in byte1 as sent by word mode: model accepts byte1 as addr_hi for `0x40/0x48` word mode, byte1=0x00
  for page-buffer mode using `addr_lo` + current page addr); page commit: `4C addr_hi addr_lo 00` (or `4C 00 addr_lo`)
  writes page buffer to flash page base, busy.
- Program EEPROM: `C0/C1 00 addr_lo data` load/commit per page; commit `C2 addr_hi addr_lo 00` (standard encoding,
  host cmd1/cmd2 drive it); byte mode writes `C0` with data and commits immediately (model knob `eeprom_byte_mode`).
- Read flash: `20/28 addr_hi addr_lo dummy` returns low/high byte at word address `(addr_hi<<8)|addr_lo` (cmd bit3=1
  selects high byte; model also accepts `0x28` as explicit high).
- Read EEPROM: `A0 addr_hi addr_lo dummy` returns `eeprom[(addr_hi<<8)|addr_lo]`.
- Read signature: `30 00 00 idx` (or `30 00 idx 00` variant per host; model accepts standard `30 00 00 addr`
  returning sig[addr] on byte 4, and observes firmware `CMD_READ_SIGNATURE_ISP` which passes body bytes 2..5 as the
  4-byte command with body[4] as signature index — see `stk500v2.h:838-848`).
- Read fuse/lock/OSCCAL: `50 00 00 addr` (fuse; addr 0 low,1 high,2 ext), `58 00 00 00` (lock), `38 00 00 00`
  (OSCCAL) returning value on byte 4.
- Program fuse/lock: `AC A0 00 data` (fuse low/high/ext depending on byte1 addr? standard: `AC A0 addr data`),
  `AC E0 00 data` (lock). Firmware sends whatever body bytes host supplied and waits 20 ms (`stk500v2.h:802-826`).
- Poll RDY/BSY: `F0 00 00 00` returns `poll_byte_ready` if `now>=busy_until_us` else `poll_byte_busy`.
  **Polling polarity is configurable in the model**: baseline ATmegaProg ISP code checks `val == 1` for chip
  erase (`stk500v2.h:590`) and `(val & 0x01)` in flash/EEPROM loops (`:646,667,744,768`); tests set
  `poll_byte_busy/ready` to exercise busy and ready responses for the standard AVR ISP `0xF0` poll byte.
- SPI_MULTI: arbitrary raw transfers forwarded to the state machine (supports multi-byte sequences across calls).
- Violations: `_command_without_isp` (if commands sent while RESET high/not entered), `spi_write_before_enter`,
  `reset_glitch`. Busy timeout knob `never_ready` for `STATUS_RDY_BSY_TOUT`/`STATUS_CMD_TOUT` tests.

Trace events: `spi_byte` (dir tx/rx), `isp_cmd`, `isp_page_commit`, `isp_busy_start`, `isp_ready`, `violation`.
Example enter + read signature: `AC 53 00 00` (rx 00 00 53 00) → `30 00 00 00` returns `1E`, `30 00 00 01` returns
`96`, `30 00 00 02` returns `02`.

---

## 3. HVSP fake target (both frontends; 11-clock and ATtiny15 16-pulse SCI modes)

Signals come from the package's `HVSP_Pins` table (`avr_setup.h:467-477,504-505`, after `getOffsetPin`):
PEN3,PEN2,PEN1,PEN0 (Prog_enable), SCI, SDI, SII, SDO. Attach to shield logical pins for package 4 (ATtiny24/44/84)
or 5 (ATtiny25/45/85), or to the bare direct-header pins for wiring presets 12/13; the target observes `setupHVxP`
pin events and frontend HV hooks.

Entry:
- Firmware `CMD_ENTER_PROGMODE_HVSP` (`stk500v2.h:1329-1369`): setupHVxP -> PEN0..3 LOW, RESET LOW, VCC HIGH,
  100 µs delay, `frontendHvOn`, 10 µs, fault check, PEN2/SDO inputs, 300 µs delay, OK. Model validates VCC/12 V/reset
  sequence (PEN0..3 low before 12 V, reset low, 12 V applied via HV hook; note firmware HVSP writes `zifWrite(RESET,LOW)`
  directly rather than `frontendResetLow` at `:1337` — model observes physical pins so still works), then
  `hvsp_enabled=true`, SDO high (ready). Invalid -> SDO low forever.
- Leave: SCI low, reset low, HV off, pins input -> disabled.

`doubleTransfer(d, i)` protocol (`stk500v2.h:136-168`, Microchip HVSP timing): SCI idle high; the standard mode
uses 11 clock pulses per transfer: leading 0, 8 instruction/data bit pairs MSB-first on SDI/SII, two stop zero
bits; SDO is sampled on the first 8 clocks (4 µs pulse width). The target samples SII/SDI MSB-first into 8-bit
instruction and data bytes and shifts out 8 response bits on SDO. In ATtiny15L mode (`setSciPulsesPerBit(16)`,
matching firmware `latchCycles >= 16` and avrdude `t15` `latchcycles = 16`) each logical bit is clocked by 16
SCI pulses: SDI/SII are latched on the 8th rising edge and SDO becomes valid after the 9th rising edge
(ATtiny15L DS1187H Tables 25/26, Figures 30/31); the model counts pulses and performs the same 8-bit/11-bit
decode with 176 SCI pulses per transfer.

Because the HVSP instruction bit layout is datasheet-specific, the model implements a **white-box sequence decoder**
keyed on the instruction bytes the firmware actually emits (all values are instruction codes passed as second arg of
`doubleTransfer(data, instr)`):
- Command load: instr `0x4C`, data = command byte: `0x80` chip erase, `0x10` flash write, `0x11` EEPROM write,
  `0x02` read flash, `0x03` read EEPROM, `0x04` read fuse/lock, `0x08` read signature/cal, `0x00` no-op.
- Address/data loads (instr, data): `0x0C` addr low, `0x1C` addr high, `0x2C` data low, `0x3C` data high.
- Latch/PAGEL pulses: `0x6D`/`0x6C` (low byte data 0) and `0x7D`/`0x7C` (high byte data 0) — model treats pairs as
  latch strobes per the HVSP command sequence in the ATtiny HVSP datasheets (`stk500v2.h:1411-1585`).
- Commit/write: `0x64`/`0x6C` (and `0x74`/`0x7C` for high fuse / byte modes) start programming; busy until
  `ready_after_us`; `SDO` low while busy, high when ready (firmware polls `zifRead(HVSP.SDO) == LOW`).
- Reads: after command 0x02/0x03/0x04/0x08, `doubleTransfer` with instr `0x6C` (`SDO` returns low-byte read for flash/
  eeprom/signature/fuse low/RC), `0x7C` (high byte/OSCCAL/high fuse), `0x68..0x6A`, `0x78/0x7A/0x7E` per
  `stk500v2.h:1483-1708`; model returns the addressed byte MSB-first on SDO during the corresponding transfer.
- HVSP instruction codes/strobes above follow the ATtiny HVSP serial-instruction tables (DS1187H, DS2586,
  DS8006); the implemented fake target is `test/host/fake_hvsp_target.h` (shield package-4 pins 2/7/34/35 or
  bare wiring presets 12/13 pins 31/32/33/34, 11-clock plus optional 16-pulse SCI transfer decode, SDO
  response alignment, page buffers, busy read-observer polling). Chip erase 0x80/0x64/0x6C erases
  flash+EEPROM and lock bits while preserving fuses; `CMD_PROGRAM_FUSE_HVSP` addr 0/1/2 selects the low/high/ext
  instruction pairs, and addr>2 is rejected before activity by the hardened handler.
- Violations: `hvsp_command_before_entry`, `hvsp_reset_glitch`, `hvsp_shoot_through`; busy timeout knob.

Trace events: `hvsp_transfer` (instr, data, sdo_out), `hvsp_cmd`, `hvsp_latch`, `hvsp_commit`, `hvsp_busy_start`,
`hvsp_ready`, `violation`.

---

## 3a. UPDI fake target (`test/host/fake_updi_target.h`)

Purpose: bit-level host model of a UPDI target on XPROG DATA (shield logical pin 3 / bare
D42/PORTL PL7). It observes frontend pin/DDR writes via `hosthal::setPinObserver`, reads
via `hosthal::setPinReadObserver` (target drives DATA through `driveExternal`),
and asynchronous UART time via `hosthal::setTimeObserver` (added to the fake HAL:
invoked whenever virtual time advances, so the target can sample host bits at centres
and schedule its own 8E2 response bit stream). It works unchanged on both frontends via
`frontendLogicalPin(XPROG_PIN_DATA)` and records that `XPROG_PIN_VCC` is never driven
(output/DDR).

- **Frame decode / target TX:** host open-drain TX (drive low for 0, release to
  input pull-up for 1) is decoded as UPDI 8E2 frames: start 0, 8 data LSB-first, even
  parity, stop1/stop2 high; framing errors increment `txFramingErrors()`. Target
  responses are queued as 12-bit 8E2 frames streamed at `kUpdiBitUs = 10 us`
  (~100 kbaud) after a one-bit turnaround; the host RX samples at bit centres and
  validates parity/stop bits. Knobs: `corruptNextParity()`, `corruptNextStop()`,
  `dropNextResponse()`, `corruptNextAck()` (sends an alternate ACK byte).
- **Line control:** BREAK is a low interval >= 12 bit times (16-bit initial BREAK and
  the 40 ms/100 ms-gap double-BREAK are detected by time stamp); BREAK resets parser,
  key/session state, CTRLA/CTRLB and staged page buffer, increments `breakCount()`.
  `setRequireDoubleBreak(true)` keeps the link unresponsive until the initial BREAK
  plus two recovery BREAK pulses have been seen (threshold 3; configurable via
  `setBreakThreshold()`); `setNeverRespond(true)` models a dead/unresponsive target.
- **Data Link:** SYNCH `0x55`, opcodes LDCS/STCS/KEY/LDS/STS/LD/ST/REPEAT with
  LSB-first 16/24-bit address widths selected by SIB NVM version; ACK `0x40` after
  STS header/data and ST pointer; RSD mode (`CTRLA` bit 3 / `0x08`) suppresses ACKs
  during word streaming; REPEAT/PTR_INC byte and word streams implement pointer
  increment, ST data-phase ACK-per-byte and LD response streams. KEY writes are
  collected LSB-first (reversed ASCII) and compared against `NVMProg `, `NVMErase`
  and `NVMUs&te`; SIB request `0xE6` returns a 32-byte SIB (`setSibVersion('0'|'2'|
  '3'|'4'|'5'|'6')`, family `tinyAVR `, NVM field `2:<ver>`, 16-bit datalink for
  `'0'` and 24-bit otherwise).
- **CS/ASI and lock model:** STATUSA `0x40`; CTRLA/CTRLB store; `ASI_KEY_STATUS`
  bits 3/4/5 (chip-erase/NVMProg/UROW); `ASI_RESET_REQ` apply `0x59`/release `0x00`
  pulses trigger key actions: chip-erase key clears flash/EEPROM/userrow, clears
  `locked()` and records `unlockedViaKey()`; NVMProg key sets `NVMPROG` if unlocked
  and not blocked. `ASI_SYS_STATUS` reports LOCKSTATUS/INSLEEP/NVMPROG/UROWPROG/
  RSTSYS. Knobs: `setLocked()`, `setChipEraseKeyAllowed()`, `setNvmKeyAllowed()`,
  `setUnlockBlocked()`, `setNvmProgBlocked()`; observations include
  `nvmKeyAcceptedCount()`, `chipEraseViaKeyCount()`, `sysStatusReads()`.
- **NVMCTRL v0/v2/v3/v4/v5/v6 model:** registers at configurable `setNvmBase()`
  (default `0x1000`) with version-specific status offset/error mask; CTRLA command
  log (`nvmCmdLog()`), page buffer staging (`clear` / data load / commit), page
  erase ordering (dummy-first v0/v3/v5, command-first v2/v4/v6), EEPROM erase/page
  erase, chip erase + v3/v5 `0x1F` buffer clear, v0 fuse ADDR/DATA registers /
  `WRITE_FUSE`, and direct word/byte writes for binary versions. Memory regions:
  flash (`0x8000..0xFFFF` for 16-bit v0; `0x800000..` for 24-bit versions), EEPROM
  `0x1400`, userrow `0x1300`, fuses `0x1280`, lock `0x128A`; default read 0xFF.
  Page sizes configurable (`setFlashPageSize`, `setEepromPageSize`,
  `setUserRowPageSize`); a 512-byte flash page test verifies two 256-byte chunks
  clear once and commit once. Knobs: `setBusyPolls()`, `setBusyForever()`,
  `setStatusError()`, `setMem/setMemBytes()`; observations: `pageWriteCount()`,
  `chipEraseCount()`, `eepromEraseCount()`, `flashPageEraseCount()`,
  `eepromPageEraseCount()`, `fuseWriteCount()`, `mem()`, `statusReads()`.
- **VCC safety:** `vccEverDriven()` and the host tests' `everPinOutput(VCC)` /
  `pinDdrBit(VCC)` assertions verify the UPDI engine never drives target VCC on
  shield or bare; VCC/GND/CLK/RESET are set to input/no-op placeholders as
  appropriate for UPDI.

## 3b. JTAG fake targets (`test/host/fake_jtag_tap.h`, `fake_xmega_jtag_target.h`, `fake_jtag_ocd_target.h`)

Purpose: bit-level IEEE 1149.1 TAP + classic AVR/XMEGA JTAG targets on the
frontend `JTAG_PIN_TCK/TMS/TDI/TDO` logical pins (shield ZIF 5/6/7/8; bare
D4-D7/PG5/PE3/PH3/PH4). The fake observes port/DDR writes through
`hosthal::setPinObserver`, derives TCK/TMS/TDI levels from the fake port
registers (output enabled AND port bit set), advances a 16-state TAP on TCK
rising edges, samples TMS/TDI at rising edges, and drives TDO through
`hosthal::driveExternal` on TCK falling edges (so TDO is stable at the next
rising edge as on AVR/XMEGA hardware). Every port write also checks that the
mapped VCC pin is never output (`vccEverOutput()`).

- **Common TAP base (`FakeJtagTap`):** 16 TAP states, default IR selection
  after Test-Logic-Reset (classic `IDCODE=1`; XMEGA `IDCODE=3`), 4-bit IR
  capture pattern `0x1` and LSB-first shift, generic DR shift register with
  input accumulation, 32-bit IDCODE capture, `onTckRise` captures in
  Capture-DR/Capture-IR and updates in Update-DR/Update-IR, `onTckFall`
  drives TDO in Shift-IR/Shift-DR. Exposes TAP state, IR, rising-edge count,
  VCC-drive observation.
- **Classic AVR target (`FakeClassicJtagTarget`):** IDCODE default
  `0x0970203F` (ATmega128 part `0x9702`, Atmel `0x01F`, LSB 1), configurable;
  `PROG_ENABLE` 16-bit magic `0xA370` (clears on `0x0000`, records writes);
  `AVR_RESET` 1-bit; `PROG_COMMANDS` 15-bit register with previous-result
  capture and instruction decoding per ATmega128 Table 130: command select
  `0x2300|cmd`, address loads `0x0B00/0x0700/0x0300`, data load
  `0x1300/0x1700`, chip erase `0x2380/0x3180/0x3380/0x3380`, flash page
  write sequence `0x3700/0x3500/0x3700/0x3700`, EEPROM latch
  `0x3700/0x7700/0x3700` + page write `0x3300/0x3100/0x3300/0x3300`, fuse
  low/high/ext and lock sequences, read requests (`0x2302` flash via page
  read, `0x2303` EEPROM, `0x2304` fuse/lock, `0x2308` signature/calibration),
  result bit 9 = ready (`0x0200`) with `setBusyPolls()`/`setBusyForever()`.
  `PROG_PAGELOAD` (IR 6) accumulates bytes LSB-first into a page buffer in
  Shift-DR; `PROG_PAGEREAD` (IR 7) outputs 8 latency bits (ignored) then
  page bytes LSB-first. Also models the ATmega16U4/32U4-class 8-bit Flash Data
  Byte Register (`setFdbrMode(true)`, per-byte Update-DR/Capture-DR alternation)
  and configurable `setPageSize()`, plus `setIdcode()` for auto-config/fallback
  tests. Flash is `512 B`, EEPROM `256 B`, fuses/lock/signature/
  OSCCAL; page programming is AND-only (NOR flash) after chip erase.
  Observations: memory, erase/page/fuse/lock write counts, poll scans,
  page-load bytes/bits, page-read bits, IR/DR update counts, prog enable/reset
  writes, VCC output.
- **XMEGA JTAG target (`FakeXmegaJtagTarget`):** IDCODE default
  `0x04C9703F` (Atmel `0x01F`, LSB 1) on IR `0x3`; IR `0x7` selects the
  9-bit PDICOM data register; IR `0xF` BYPASS. PDICOM full-duplex frames:
  host frame 9 bits (LSB-first), even parity validated (inverted-parity
  frames are special: `0x1BB` BREAK resets PDI to RX and counts breaks,
  `0x1DB` DELAY repeated while a response is delayed, `0x1EB` EMPTY returned
  when PDI is in RX/no response). Response queue bytes are framed as data +
  even parity; `setDelayFrames()` injects DELAY frames before the first
  response byte, `setDropReads(true)` models a missing/EMPTY response. On
  Update-DR valid RX frames feed the PDI controller byte engine: LDCS/STCS
  STATUS/RESET/CTRL, KEY + 8-byte key check (`keyAllowed`), LDS/STS 4-byte,
  ST pointer direct, LD indirect/indirect PI, REPEAT, ST indirect PI, plus
  the NVM controller at configurable `setNvmBase()` (default `0x010001C0`)
  with the same register/page-buffer/memory model as the PDI fake (app/boot/
  usersig/fuse/lock/EEPROM regions, chip/section/page erase, flash/EEPROM
  page writes, fuse/lock byte writes, CRC DAT0..2 configurable, busy/forever).
  Observations: break/PDICOM frame counts, parity errors, delay frames sent,
  key match/NVMEN, last NVM command/log/counts, reset reg/cleared, VCC output.
- **Classic AVR boundary scan + OCD target (`FakeJtagOcdTarget`,
  `test/host/fake_jtag_ocd_target.h`):** derives from `FakeJtagTap`/works in
  `FakeJtagChain`; adds a configurable-length EXTEST/SAMPLE_PRELOAD boundary
  register with input vector, Update-DR latch and EXTEST pin drive, USERCODE
  opcode/value, and AVR_RESET 1-bit register. Models the classic AVR private
  OCD instructions **strictly per OCD revision 1..4** (`setOcdRevision(rev)`
  for raw tests; `applyDevice(ProgJtagDevice)` selects `d.ocdRev`): `0x08`
  Force Break, `0x09` Run, `0x0A` Execute AVR Instruction (rev1/2 16-bit
  opcode with exact RTI cycle counts and 32-bit `0xFFFF0000` PC read / high
  half 0x0000 flash pipeline; rev3 32-bit and rev4 38-bit opcode-high/field
  layout with nonzero-field flash reads, word wrap/alias, one-RTI-TCK
  execute and OpenMUPP PC-field +2 drift; wrong scan widths/layouts and 5-bit
  latches are recorded as `protocolErrors()` and do not fake success), `0x0B`
  Access OCD Registers (strict 21-bit two-scan reads/writes, register-echo
  pipeline, OCDR second-scan/reg-D bit4 and pending-read model, rev4 regs
  4..7 low-byte high-address storage, rev1..3 read 0), `0x0C` AVR_RESET.
  OCD register map: PSB0/PSB1/PDMSB/PDSB (+rev4 high regs 4..7), BCR
  (RUNTIMER/bit14/EN_STEP/EN_FLOW/EN_PSB0/EN_PSB1/BMASK/EN_PDMSB/EN_PDSB/
  mode bits), BSR (SOFT/FORCE/PDMSB/PDSB/PSB1/PSB0/FLOW/STEP), OCDR readback
  high byte, dynamic Control/Status (stopped bit2, running bit0 from BCR
  bit14, OCDR full bit4). RTI clocks drive pending rev1/2 instruction cycle
  counts (extra cycles drift PC) and rev3/4 one-instruction execution/field
  drift (unlike the old fake, which ignored RTI cycles); rev1 treats BREAK as
  a non-stopping no-op and rejects injected BREAK as a protocol error.
  A compact AVR CPU interpreter executes the instructions used by the
  firmware (LDI/MOV/OUT/IN/LD/ST X/SPM/ADIW/JMP/RJMP/IJMP/EIJMP/NOP/BREAK,
  plus 2-word LDS/STS in the running path); rev3 LPM reads its own opcode
  byte (OpenMUPP), rev4 reads flash; no 2-word STS is used for extended-data
  SPMCSR (one-word LDI X + ST X works). Memory model: configurable flash size
  (default 0x20000 bytes, widened to 256 KiB via `applyDevice`/`setFlashSize`),
  64 KiB SRAM, EEPROM and SPM page buffer (rev3/4 enforce boot-page SPM,
  PGERS keeps the page buffer, RWWSRE clears it, SPMCSR command bits
  self-clear); configurable I/O addresses (OCDR 0x31, SREG 0x3F, SPL 0x3D,
  SPH 0x3E, SPMCSR 0x37, RAMPZ 0x3B, EEARH/EEARL/EECR/EEDR
  0x1F/0x1E/0x1C/0x1D) and extended data-space SPMCSR
  (`setExtendedSpmcsrAddr`, e.g. 0x68 on ATmega64/128). EEPROM models
  EEMPE/EEPE, EERE with the 4-instruction-cycle read latency (EEDR updates
  only after the four NOP cycles; `eereCompletions()` observation), EEPM
  modes 0 (atomic), 1 (erase only) and 2 (write only), plus EEPE busy polling
  (`setEepromBusyPolls(n)`, `setEepromStuckBusy(true)`,
  `eepromProgramCount()`/`lastEepromMode()`/`eepromBusyPollsSeen()`/
  `eepromBusy()`).
  `applyDevice(ProgJtagDevice)` configures IDCODE, OCD revision, flash/EEPROM
  sizes, the complete I/O map, extended SPMCSR address, boot-page SPM start,
  boundary length and IR width from a generated classic JTAG table row for
  all-entry auto-config tests. Four hardware comparators implement
  program/data read/write/access modes, one-shot reg0 clear, rev4 high-byte
  matching, and the PDMSB-mask PDSB range mode (1 bits in the mask compare
  address bits, fixed strict semantics); events include change-of-flow,
  single-step (clears BCR bit13), software BREAK, reset and Force Break.
  Observations/setters cover boundary latch/input bits, PC/running/reset,
  BCR/BSR, OCD registers, I/O bytes, flash/SRAM/EEPROM, last RUN BCR,
  force-break/run/extest counts, protocol errors, RTI edge count and VCC/pin
  safety (FakeJtagTap also supports optional variable IR width via
  `setIrBits`, default 4).

## 3c. debugWIRE fake target (`test/host/fake_debugwire_target.h`)

Purpose: virtual-time bit-level classic-AVR debugWIRE target on the dedicated
single-wire open-drain pin `DEBUGWIRE_PIN_DATA` (shield logical 44 = IDC06 RESET J9 pin 5 via 4053, PB4/D10,
bare logical 39 = D2/PE4). Like the UPDI model it observes host port/DDR writes
via `hosthal::setPinObserver`, supplies the line/response level through
`hosthal::setPinReadObserver` / `driveExternal` (wired-AND: low if the host sinks
low OR the target sinks low; otherwise pulled up high), and advances async UART
sampling/TX via `hosthal::setTimeObserver`. It records host-drive-high attempts on
the dW pin and any output/DDR enable on `XPROG_PIN_VCC` so tests can assert the
open-drain and VCC-never-driven rules on both frontends.

- **Line model / RX / TX:** host TX is decoded from its open-drain drive state
  (low = 0, released = 1) as 8N1 at target `bitUs` (configurable target clock/128;
  default 8 µs = 16 MHz target). A continuous low of ≥12 bit times is a BREAK;
  on release the target queues the `0x55` response (or `0xAA` with
  `setWrongSyncByte(true)`). Target responses are generated as absolute-time
  segments (start low, 8 data bits LSB-first, stop high) with a one-bit idle gap;
  on a `0x33` instruction response the target emits BREAK low 12 bits, high 2
  bits, then `0x55` (`sync33Count()`). `setNeverRespond(true)` models a dead or
  non-DWEN target; `corruptNextStop()`, `corruptNextBit()` and
  `dropNextResponse()` inject stop/bit corruption or a missing response;
  `setHoldLineLow(true)` forces a collision during host TX.
- **debugWIRE command model:** `0x06` disable sets `debugWireActive=false`,
  `resetUsable=true`, `ispUsable=true` and clears the link state, while the DWEN
  fuse remains set (`dwenFuse()`); `powerCycle()` re-enters debugWIRE if DWEN is
  set (stage 1) or leaves normal RESET/ISP usable once DWEN was cleared via
  `clearDwenFuseViaIsp()` (stage 2). `0x66` memory-mode flag is ignored/idempotent.
  `D0`/`D1`/`D2` capture 16-bit big-endian register-range/PC/breakpoint or loaded
  instruction; `C2` captures the mode; `0x20` executes register read/write
  (`C2 01`/`0x05`, count `D1-D0`), SRAM read/write (`C2 00`/`0x04`, count
  `D1-D0-1`, Z pointer via r30/r31) and queues/expects data bytes; `0x23`/`0x33`
  execute the D2 instruction; `0xF3` returns `{signature[2], signature[1]}`
  (`setSignature`), `0xF0` returns PC.
- **Instruction/memory model:** instruction words decode IN/OUT (host-supplied
  I/O addresses default ATmega328P-like: DWDR `0x31`, SPMCSR `0x37`, EEARH
  `0x22`, EEARL `0x21`, EECR `0x1F`, EEDR `0x20`), optional RAMPZ I/O
  address (default 0 = disabled; `setRampzAddr`), LPM/ELPM Rd,Z+, ADIW and
  SPM. `in r0,DWDR` consumes the following host byte into the register; `out
  DWDR,r0` queues a response byte; OUT to the configured RAMPZ address updates
  RAMPZ. Registers r0–r31, SRAM, EEPROM (EERE/EEMPE/EEPE handshake,
  missing-EEMPE counter) and flash maps are kept in memory; LPM reads low
  16-bit Z, ELPM reads `(RAMPZ<<16)|Z` and increments Z (16-bit wrap); SPM
  uses `RAMPZ:Z` as a 24-bit byte address for page erase (`SPMEN|PGERS`),
  page-buffer word load (`r1:r0` via `SPMEN`, key `RAMPZ:Z & ~1`), page write
  (`SPMEN|PGWRT`) and `RWWSRE` no-op. Memory defaults: flash 0xFF, EEPROM
  0xFF, SRAM 0; helpers `setFlash/flash`, `setEeprom/eeprom`, `setSram/sram`,
  `setIoAddrs`, `setFlashPageSize`, `setRampzAddr`, `reg()`, `pc()`,
  `rampz()` and counters `spmCount/flashPageEraseCount/flashPageWriteCount/
  lpmCount/elpmCount/rampzWriteCount/lastSpmAddr/eepromWriteCount/
  eepromMissingEempe/corruptedResponses/breakCount/sync33Count` are exposed
  for assertions.

## 4. Model checklist for implementation

- [ ] Attached to HAL port bank; emits the trace format of §0.4; deterministic virtual time only.
- [ ] Bare HVPP entry detector counts XTAL rising edges while D40=1 and D39=0, checks ≥6 and bus-zero before D39 rise; models RDY low→high after `entryReadyUs`; invalid entry holds RDY low forever.
- [ ] Never-both-high and dead-time checks over every trace event; violation injection knobs listed in §1.2.
- [ ] Full HVPP command decode per §1.4 with configurable page_words (128 default), flash 64 KiB, eeprom 2 KiB, signature 1E 96 02, osccal 0x7F, fuse defaults; per-op `readyAfterUs` / `neverReady`.
- [x] ATmega64A fuse/lock selector mapping resolved and verified in `test_hvpp_program_sequences.cpp` and `test_hvpp_protocol_completeness.cpp` (program 0..3 = 00/01/10/11; read 0..2 = 00/11/10 for low/high/ext; lock read 01; read index 3 and index >3 rejected; legacy `deviceFuseBytes` bound). Host tests only; no bench result claimed here.
- [ ] Read bus drive only during OE low with firmware DDRA=input; contention violation detected.
- [ ] ISP full memory model not linked; host ISP tests use scripted HAL SPI responses / event traces per §2.
- [x] HVSP fake target per §3 implemented in `test/host/fake_hvsp_target.h` (bit-level 11-clock + ATtiny15 16-pulse transfer/SDO polling model).
- [x] UPDI fake target per §3a implemented in `test/host/fake_updi_target.h` (virtual-time 8E2 UART, BREAK/double-BREAK, Data Link instructions, SIB/key/lock/NVMCTRL v0/v2..v6, error injection; used by `test_updi_*.cpp` on both frontends).
- [x] JTAG fake targets per §3b implemented in `test/host/fake_jtag_tap.h` (TAP + classic AVR) and `test/host/fake_xmega_jtag_target.h` (XMEGA PDICOM/NVM) (used by `test_jtag_tap_classic.cpp` / `test_jtag_xmega.cpp` on both frontends; VCC never-driven and pin-map safety covered).
- [x] Classic AVR JTAG boundary-scan + OCD fake target implemented in `test/host/fake_jtag_ocd_target.h` (used by `test_jtag_boundary.cpp`, `test_jtag_ocd.cpp` and the classic-JTAG auto-config tests in `test_prog_device_auto.cpp` on both frontends, incl. boundary register, strict revision-parameterized OCD rev 1..4 protocol with IR 0x0A width/field/RTI/PC-drift and flash pipeline models, 21-bit two-scan register access, rev4 regs 4..7, CPU interpreter with LDS/STS, extended-data SPMCSR, four comparators/range mask/one-shot, EERE 4-cycle latency, flash/EEPROM/SPM including EEPROM EEPM modes and EEPE busy/stuck-busy ready polling, `applyDevice(ProgJtagDevice)` selecting `d.ocdRev`, strict `protocolErrors()` checks and clean leave).
### Debugger/OCD and EEPROM ready model (extension v1 tests)

The fake debugWIRE target models the debugger wire commands and EEPROM busy state
used by `test_debugwire_debug.cpp` / `test_debugwire_eeprom.cpp`:
- `0x07` reset (PC=0, stopped, cause RESET, BREAK+0x55), `0x30` GO (runs a
  small program subset NOP `0x0000`, RJMP, BREAK `0x9598`, stops on BREAK or
  the D1 hardware comparator when `0x61`/`0x41` armed, sends target BREAK+0x55),
  `0x31` single-step one instruction at PC then BREAK+0x55, `0x23` offline D2
  execution advances PC for NOP/RJMP, `0x40/0x41/0x60/0x61` execution context,
  `0xF0` PC read (returns PC+1 when `afterStop` is set after a break/step/reset/
  offline instruction, raw after D0 write; clears afterStop after one read),
  `F1` D1 hardware breakpoint read.
- Host BREAK while running stops the CPU and sends BREAK+0x55; while stopped it
  returns 0x55 (enter/LEAVE tests). `setEepromBusyUs(us)` delays EEPE clear in
  virtual time and `setEepromStuckBusy(true)` holds EEPE set for timeout tests;
  `IN EECR` returns dynamic EEPE/EEMPE bits; EECR writes capture EEPM 00/01/10
  (atomic erase+write, erase-only, write-only bitwise AND; 11 leaves the
  array unchanged), implement
  EEMPE latch and count triggers/missing EEMPE. Observers `running()`,
  `stopCause()`, `hwbp()`, `pc()` are available for assertions.

- [x] debugWIRE fake target per §3b implemented in `test/host/fake_debugwire_target.h` (virtual-time 8N1 open-drain line, BREAK/0x55 auto-baud, 0x06/D0-D2/C2/DWDR/LPM/ELPM/SPM/EEPROM instruction model with optional RAMPZ/24-bit flash/page addressing, flash/SRAM/EEPROM/registers, error/collision/DWEN power-cycle injection, VCC and drive-high checks; used by `test_debugwire_*.cpp` on both frontends).
- [ ] C++ assertion helpers for trace ordering, edge counts, pulse widths, memory snapshots; JSON trace lines printable by simulator for Python tests.
