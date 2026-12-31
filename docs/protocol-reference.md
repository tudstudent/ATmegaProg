# Protocol and command reference

This document is the developer and advanced-user reference for the firmware's STK500v2 / STK600 XPROG implementation. It covers wire framing, parser behavior, every implemented command and subcommand, parameter semantics, timing/polling rules and firmware-side limits. For a user overview start with the [README](../README.md); per-device signatures, package profiles and exclusions are in [supported-ics.md](supported-ics.md); test coverage is in [test-plan.md](test-plan.md) and [test/README.md](../test/README.md); hardware wiring and safety are in [hardware/](hardware/).

Both compile-time frontends (`shield` and `bare_mega2560`) compile and enable all protocol engines described here; the frontend only changes the pin mapping, reset/HV/VCC hooks and UI. Capability flags remain in the dispatcher so a configuration that disables a protocol family rejects it cleanly with `STATUS_CMD_FAILED` and no pin activity.

## Supported protocols, commands and methods

This section describes what is implemented in the firmware and how it behaves. Per-device signatures, package profiles and exclusions are in [supported-ics.md](supported-ics.md); exact host test coverage is in [test-plan.md](test-plan.md).

### STK500v2 transport and hardened parser

Wire framing follows AVR068: `MESSAGE_START (0x1B) | seq | size_hi | size_lo | TOKEN (0x0E) | body[size] | checksum`, where the checksum is the XOR of every preceding byte including `MESSAGE_START`, sequence, size bytes, `TOKEN` and body. Responses echo the request sequence number (`frameSendResponse` writes the request seq and increments the session sequence counter afterwards); the parser accepts any sequence byte and does not reject a host for sequence ordering. Response bodies follow the STK500v2 convention used by upstream: `[command_echo, status, data...]` (XPROG responses are `[0x50, subcmd, status, data...]`).

Implemented transport/parser behavior:

- **Request body limit:** 275 bytes (`STK_MAX_REQUEST_BODY`, AVR068/STK500 hardware limit), even though `Session::msgBuffer` is 285 bytes to hold responses. Headers advertising more than 275 bytes are rejected while parsing the header, before any body is stored.
- **Inter-byte timeout:** a partial header/body is abandoned after more than 100 ms without a byte, using wrap-safe 32-bit `millis()` subtraction; the byte that triggers the timeout is processed as idle input, so a following `MESSAGE_START` starts a fresh frame.
- **Zero-length body:** after a valid `TOKEN` the parser goes directly to the checksum state. A valid zero-length frame never dispatches a handler (avoiding stale-buffer reads); it returns a 2-byte response `[0x00, STATUS_CMD_UNKNOWN]` (`0x00 0xC9`) with the request sequence and returns to idle.
- **Bad checksum:** never dispatches a command; returns the 2-byte `ANSWER_CKSUM_ERROR` body `[0xB0, 0xB0]` with the request sequence and returns to idle.
- **Safe header resynchronisation:** a `0x1B` in the sequence position is an ordinary sequence value; a `0x1B` in the high size byte (which would imply ≥ 0x1B00 > 275) or as the token restarts header parsing at that byte; an oversized combined length restarts at a current `0x1B` byte and otherwise drops to idle; a bad token other than `0x1B` drops to idle. `0x1B` inside body/checksum is ordinary data and is never treated as a mid-body resync.
- **Unknown commands:** unhandled opcodes return `[cmd, STATUS_CMD_UNKNOWN]` (`0xC9`) and latch `STKError = cmd`; there is no generic `STATUS_CMD_FAILED` for unknown opcodes. All AVR068 general commands (`0x01`–`0x07`, `0x2D`) are recognized: malformed/failed or mode-gated requests return `STATUS_CMD_FAILED` (`0xC0`) with `STKError = cmd` and no pin activity. In particular `SET_DEVICE_PARAMETERS` (`0x04`) validates its legacy 20-byte body and applies fields as documented fallbacks/gates/bounds, `OSCCAL` (`0x05`) runs the AVR053 calibration handshake on ISP/classic JTAG, and `FIRMWARE_UPGRADE` (`0x07`) validates the exact 11-byte body/`"fwupgrade"` magic and returns `STATUS_CMD_FAILED` with no side effects because ATmegaProg is not an Atmel STK500/STK600/AVRISP programmer and has no Atmel-compatible upgrade mode (Atmel software may invoke it and must receive FAILED).
- **Handler-level validation and errors:** every handler checks the active programming mode where required and validates body lengths/fields before any pin activity. Malformed/truncated/out-of-range requests return `STATUS_CMD_FAILED` (`0xC0`) with `STKError = cmd`; polling timeouts return `STATUS_RDY_BSY_TOUT` (`0x81`) or `STATUS_CMD_TOUT` (`0x80`) as appropriate. Shared helpers keep the command echo intact and set `msgLength = 2` for `[cmd, status]` replies.

Compared with the upstream single-header implementation, the request limit is tightened from the 285-byte buffer to the AVR068 275-byte limit, zero-length frames are answered instead of wedging the parser, checksum errors are acknowledged, resync is defined, unknown commands return `0xC9`, and all command families share the same validation, timeout and mode-gating rules.

### General and control commands

- **`CMD_SIGN_ON` (`0x01`):** clears `STKError` and returns 11-byte body `[0x01, 0x00, 0x08, "STK500_2"]` (command echo, OK, string length, signature string). Identity/version parameters: build high `0x01`, build low `0x10` (`0x0110`), hardware version 2, software major 2, software minor 10.
- **`CMD_SET_PARAMETER` (`0x02`):** accepts 1-byte parameters as `[cmd, param, value]` and 2-byte parameters (`param >= 0xC0`) as `[cmd, param, value_hi, value_lo]`; truncated values fail before reading. Writable/emulated parameters:
  - `PARAM_VTARGET` (`0x94`, default 50 = 5.00 V, volts x10): host-commanded compatibility value; rejected while a programming mode is active (AVR079 11.4). Shield VTG_PIN ADC sensing is reported through status/connection parameters, not used to overwrite this stored value; bare uses it as documented connection-status emulation.
  - `PARAM_VADJUST` (`0x95`, default 50 = 5.0 V, volts x10): stored compatibility value (no programmable analog reference regulator circuit).
  - `PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH` (`0x96`/`0x97`, defaults 1/80): live AVR068/STK500 clock output on D13/PB7 (below).
  - `PARAM_SCK_DURATION` (`0x98`, 1-byte AVR068 duration **0..254**, default 4; 255 rejected with `STATUS_CMD_FAILED` and no mutation) and `PARAM2_SCK_DURATION` (`0xC0`, 2-byte STK600 16-bit duration hi/lo, valid **0..4095** per AVR079 11.6 = 8 MHz down to 1,953 Hz; `>=4096` rejected with `STATUS_CMD_FAILED` and no mutation): full duration algorithms below; the last form used selects AVR068 vs STK600 interpretation (`Session::sckDurationStk600`). Both reconfigure an active ISP session live (`ispApplySckLive`).
  - `PARAM_RESET_POLARITY` (`0x9E`, default 1), `PARAM_CONTROLLER_INIT` (`0x9F`, default 0).
  - `PARAM2_AREF0`/`PARAM2_AREF1` (`0xC2`/`0xC3`, default 500 = 5.00 V, volts x100): AVR079 11.9/11.10 maximum 550 (5.50 V); >550 returns `STATUS_CMD_FAILED` without mutation. No programmable analog regulator exists (virtual validated value, coherent GET readback).
  - `PARAM2_CLOCK_CONF` (`0xC1`, default 0): AVR079 11.11 OCT[15:12]/DAC[11:2] register. On SET the firmware computes `f = 2078·2^OCT / (2 − DAC/1024)` and programs the closest achievable D13/PB7 Timer1 OC1C setting with `f_hw <= f_target` (or stops the clock if below the ~30.5 Hz Timer1 minimum); bits 1:0 are reserved/ignored for selection and read back raw.
  - `PARAM_DISCHARGEDELAY` (`0xA4`, default 0, ms): switched external 510 Ω reset-line pre-discharge time (discharge-only shunt while RESET is released; not a series resistance in the subsequent push-pull RESET drive). On every TPI RESET toggle with delay != 0 the engine releases the RESET drive, asserts the external discharge sink via `frontendDischarge(true)` on D17/PH0, waits delay ms, releases the sink, then drives the new RESET level. Delay 0 bypasses the sink/delay. TPI reset node: shield `XPROG_PIN_RESET` = ZIF pin 4/PF4/logical 4; bare D43; never IDC06 reset or 12 V `HVPP_Reset`. Circuit in `docs/hardware/schematics/discharge_sink.svg` and `docs/hardware/bare_all_protocols_wiring.md`.
  - `PARAM_RESET` (`0xB4`, values 0/1, default 1): drives the target reset line directly high/low while `progMode == NONE` (shield: active ZIF RESET pin if a package is selected, else IDC06 RESET; bare: direct IDC06 RESET D53/PB0); ignored (no pin activity, stored level unchanged) while in programming mode (AVR079 11.22); other values fail.
  - `PARAM_SCRATCHMONKEY_STATUS_LEDS` (`0x2A`, vendor): bit0 RDY, bit1 PGM, bit2 VFY, bit3 ERR; shield UI maps PGM/ERR/RDY/VFY onto its LEDs, bare has no UI.
  - `PARAM_HVPP_ENTRY_ALT` (`0x2B`, vendor, default 0; values 0/1, others rejected): generic host-selectable HVPP alternate entry selector (DS8160 §31.6.1) for any HVPP-capable AVR whose RESET is disabled by `RSTDISBL` or whose clock fuses select External Crystal/RC so qualified XTAL1 entry pulses cannot be applied; it is not a chip-specific problem or parameter. `0` = normal AVR068 entry; `1` = alternate entry with Prog_enable=0000 controls (`kInit`), target VCC and +12 V RESET applied together and a ≥100 µs wait, without XTAL1 entry pulses or an inserted RSTDELAY. Alternate entry requires a frontend that can switch target VCC (`drivesVcc` shield ZIF VCC or `hasVccSwitch` optional bare D3/PE5 switch); on a VCC-less frontend (bare default permanent external VCC) HVPP ENTER with the selector set fails with `STATUS_CMD_FAILED` and no pin activity. The selector is not chip-specific: with external permanent VCC use the host workaround (reprogram the target to External Clock `CKSEL=0000` via ISP/JTAG or use the optional D3/PE5 switch). GET returns the stored 0/1.
  - Unknown parameters return `STATUS_CMD_FAILED`.
  - **Programmable oscillator (`PARAM_OSC_PSCALE` / `PARAM_OSC_CMATCH`):** the two raw bytes are stored as sent (GET returns the raw stored value) and applied live on every SET to the AVR068/STK500 clock output. Because `SIGN_ON` identifies the firmware as `STK500_2`, the published AVR068/STK500 reference is fsys = 7.3728 MHz (avrdude `stk500v2` with `STK500_2` uses `my.xtal = 7,372,800`, not 16 MHz; only `-c scratchmonkey` assumes 16 MHz): `f_avr068 = 7,372,800 / (ps * (cmatch + 1) * 2)`, with effective `ps` masked `& 0x07` selecting `/1, /8, /32, /64, /128, /256, /1024` for 1..7 (raw 8 masks to 0 and stops; default 1/80 = **45,511.1 Hz**). The raw bytes are retained verbatim for GET; the firmware converts them to the closest ATmega2560 Timer1 divider at F_CPU = 16 MHz (total divider `ps_hw * n_hw ≈ ps * (cmatch+1) * 16,000,000/7,372,800 = ps*(cmatch+1)*625/288`; hardware prescaler selected from /1,/8,/64,/256,/1024 with 16-bit OCR1A = n_hw-1 to minimise the error; default 1/80 -> /1 cmatch 175 = 45,454.5 Hz, -0.12%; representative settings are within <0.5%, with the usual integer-divider quantisation at the very highest >1.8 MHz rates). Boot leaves the clock off until a host SET (avrdude sends pscale then cmatch) or the shield UI manual toggle; setting cmatch alone with stored effective pscale 0 does not restart it. The dedicated clock-out pin is **D13/PB7** (logical 47 on both frontends; Timer1 CTC toggle OC1C on compare match with `OCR1C = OCR1A` and no interrupt; `/32` and `/128` pscale aliases are implemented by scaled OCR on /8 and /64). On the shield, manual `xtalSetup(p)` on other ZIF logical pins uses a Timer2 CTC ISR fallback that toggles once per compare match; its `OCR2A` is clamped to 8 bits (`0..255`) and upward so `prescaler * (OCR2A + 1) >= 32` CPU cycles (manual arbitrary-pin fallback only, not the PB7 hardware path). `PARAM2_CLOCK_CONF` updates the same D13/PB7 clock path using the STK600 16 MHz target formula; a later `PARAM_OSC_*` SET takes over again. The user wires the clock-out pin to the target XTAL1/CLKI (3.3 V-class targets need a level-safe adapter).
- **`CMD_GET_PARAMETER` (`0x03`):** 1-byte values return `[cmd, OK, value]`; recognized 2-byte IDs (`PARAM2_SCK_DURATION 0xC0`, `PARAM2_CLOCK_CONF 0xC1`, `PARAM2_AREF0/1 0xC2/0xC3`, `PARAM2_RC_ID_TABLE_REV 0xC8`, `PARAM2_EC_ID_TABLE_REV 0xC9`) return `[cmd, OK, hi, lo]`. Implemented read-only/status values:
  - `PARAM_DATA` (`0x9D`): live 8-bit HVPP data-bus pin levels when an HVPP pin profile is loaded (`Session::HVPP.DATA[0] != 0`), else 0.
  - `PARAM_TOPCARD_DETECT` (`0x9A`): 0 = no STK500 expansion top card (no compatible top-card ID circuit; SET rejected).
  - `PARAM_STATUS` (`0x9C`, AVR068/avrdude `hw_status`): bit6 `STATUS_PROGMODE` set while `progMode != NONE`; bit4 `STATUS_VTG_ERROR` set when the host expects nonzero `PARAM_VTARGET` but the shield VTG_PIN ADC measures 0 V (bare has no ADC and emulates sensed = configured, so never sets this bit); bit0 AREF error, bit5 RC card error and bit7 power surge are 0 (no physical sensors).
  - `PARAM_STATUS_TGT_CONN` (`0xA1`, AVR079 3.9 / avrdude status bits): 0x00 `STATUS_ISP_READY` when target voltage >= 2.0 V (shield VTG_PIN ADC volts x10 = raw/20, same conversion as `uiShowVTarget()`; bare: `PARAM_VTARGET_VAL` >= 20), else 0x10 `STATUS_TGT_NOT_DETECTED`. Bits 0..2 (MOSI/RST/SCK short) and bit5 (reverse insertion) are 0 because those sense circuits are absent (documented board limit). `CMD_CHECK_TARGET_CONNECTION` returns the same value.
  - `PARAM_ROUTINGCARD_ID` (`0xA6`), `PARAM_SOCKETCARD_ID` (`0xA5`), `PARAM_EXPCARD_ID` (`0xA7`): deterministic virtual card IDs from the active package profile (0xFF = not present, AVR079/avrdude convention): package 0 -> RC/SC 0xFF, EC 0xFF; 28-pin (1) -> RC 0x0D `STK600-RC028M-6`; 20-pin (2/3) -> RC 0x08 `STK600-RC020T-8`; 14-pin (4/9) -> RC 0x1C `STK600-RC014T-12`; 8-pin (5/8) -> RC 0x0C `STK600-RC008T-2`; 40-pin/generic and bare HVPP/HVSP profiles (6/7/10/11/12/13) -> RC 0x05 `STK600-RC040M-5`; socket card 0xF1 `STK600-DIP` whenever a package profile is active else 0xFF; expansion card always 0xFF.
  - `PARAM_BOARD_ID_STATUS` (`0xAD`): 0x00 (virtual RC/SC combination always valid).
  - `PARAM_SW_MAJOR_PERIPHERY1/2` (`0xA8`/`0xAA`) and `PARAM_SW_MINOR_PERIPHERY1/2` (`0xA9`/`0xAB`): virtual periphery firmware versions mirror master `SWMAJOR`/`SWMINOR`.
  - `PARAM2_RC_ID_TABLE_REV` (`0xC8`) / `PARAM2_EC_ID_TABLE_REV` (`0xC9`): default 1; updated by `CMD_LOAD_RC_ID_TABLE` / `CMD_LOAD_EC_ID_TABLE` after exact length/row-size validation.
  - `PARAM_RESET` (`0xB4`): latched reset level (default 1). `DISCHARGEDELAY` (`0xA4`): read back even though AVR079 marks it W.
  - Unknown parameter IDs return `STATUS_CMD_FAILED`.
- **`CMD_SET_DEVICE_PARAMETERS` (`0x04`):** legacy AVR061/AVR068 20-byte device parameter structure with exact body length 21 (command byte + 20 data bytes). Truncated or oversized frames return `STATUS_CMD_FAILED` with no pin activity and no field mutation. All fields are stored in `Session`; when `deviceParamsLoaded` is true (and only then) they are actively used as fallbacks/gates/bounds, while explicit STK500v2 per-command fields remain authoritative and a session that never sent `0x04` behaves exactly as standard STK500v2:
  - `deviceCode` (byte 0) and `deviceRevision` (byte 1): retained identity metadata (no STK500v2 per-command equivalent).
  - `deviceProgType` (byte 2: 0 = serial+parallel, 1 = parallel only): nonzero rejects ISP ENTER and HVSP ENTER with `STATUS_CMD_FAILED` and no pin activity (`legacySerialAllowed`).
  - `deviceParMode` (byte 3: 0 = pseudo-parallel/serial only, 1 = full parallel): 0 rejects HVPP ENTER with `STATUS_CMD_FAILED` and no pin activity (`legacyParallelAllowed`).
  - `devicePolling` (byte 4) and `deviceSelfTimed` (byte 5): ENTER with pollValue=0/pollIndex=0 falls back to the AVR ISP ENTER sync value **0x53** (AVR068/AVR061: echo of command byte 2 in the `AC 53 00 00` programming-enable sequence; `flashPollVal1/2` are memory-readback poll values per AVR061 Table 5 and are never used for ENTER) and enables pollIndex 3 only when `devicePolling != 0`; PROGRAM_FLASH/EEPROM per-command poll bytes of 0 fall back to `flashPollVal1/2` / `eepromPollVal1/2` (bytes 8..11) only when polling is supported; if the mode byte omits all termination bits after a real write and `deviceSelfTimed != 0`, the firmware auto-selects value polling (when polling is supported, a legacy poll value and cmd3 exist) or timed delay `cmdDelay`; if `devicePolling == 0` a zero legacy poll value degrades value polling to timed delay. Explicit per-command poll values/modes are not overridden.
  - `deviceLockBytes` (byte 6) / `deviceFuseBytes` (byte 7): 0 rejects lock / fuse operations; HVPP and HVSP fuse indices must be `< deviceFuseBytes`; ISP PROGRAM/READ_FUSE_ISP decode the fuse index from the AVR ISP instruction bytes — write low/high/extended `0xAC 0xA0/0xA8/0xA4` and read low/high/extended `0x50 0x00`/`0x58 0x08`/`0x50 0x08` (ATmega128 datasheet doc2467 Table 129; avrdude.conf lfuse/hfuse/efuse formats; note `0xAC 0x80` is Chip Erase, not a fuse write) — and reject an out-of-range or unrecognised fuse command before any pin activity.
  - `devicePageSize` (bytes 12–13), `deviceEepromSize` (bytes 14–15), `deviceFlashSize` (bytes 16–19): big-endian sizes. Nonzero flash/eeprom sizes bound ISP/HVPP/HVSP flash (word-addressed: `address*2 + bytes <= flashSize`) and EEPROM (`address + bytes <= eepromSize`) program/read requests; nonzero page size bounds page-mode flash program chunks (`size <= devicePageSize`). Violations fail with `STATUS_CMD_FAILED` before pin activity.
- **`CMD_LOAD_RC_ID_TABLE` (`0x0E`) / `CMD_LOAD_EC_ID_TABLE` (`0x0F`):** AVR079 3.7/3.8 bodies `[cmd, num_hi, num_lo, rev_hi, rev_lo, rows...]`; RC rows are 3 bytes (RC_ID, SC_ID, MAX_VTG), EC rows 2 bytes (EC_ID, MAX_VTG). Exact `3 + num` length and row alignment are validated; the 16-bit revision updates `PARAM2_RC_ID_TABLE_REV` / `PARAM2_EC_ID_TABLE_REV`; malformed tables fail without changing the revision.
- **`CMD_OSCCAL` (`0x05`):** request is exactly `[0x05]` (body length 1; extra/missing bytes fail with `STATUS_CMD_FAILED` and no pin activity); response `[0x05, STATUS_CMD_OK|STATUS_CMD_FAILED]`. Implements the AVR053 calibration handshake on the active programming interface: target must already run the AVR053 calibration firmware (programmed over ISP or JTAG) with target VCC present. AVR053 §2.6 defines MOSI/MISO on ISP or TDI/TDO on JTAG; the C-clock is ~32.787 kHz (Timer4 CTC ISR, 244 CPU cycles = 15.25 µs half period at 16 MHz, +0.058% from 32.768 kHz; target firmware `CALIB_CLOCK_FREQ` should be set/measured to 32787; Timer4 is free on both frontends) and the target toggles MISO/TDO 8 times on success or drives it low on failure.
  - **No active session / active ISP:** selects the ISP path (shield ZIF40 package MOSI/MISO/RESET/SCK or IDC06 connector; bare direct D50–D53 header with external VCC); an active ISP session is released first (RESET high, SPI ended without ending hardware SPI when in low-speed software mode), SCK driven low, programmer MISO pull-up enabled, MOSI driven low and used as the Timer4 C-clock output.
  - **Active classic AVR JTAG (`progMode == JTAG`, `jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC`):** leaves the JTAG session cleanly via `jtagLeave()` (PROG_ENABLE cleared, AVR_RESET released, TAP reset, pins released), drives TDI low as the Timer4 C-clock output, enables the TDO pull-up and samples TDO as the response line; cleanup releases TDI/TDO and restores all JTAG pins to safe inputs/GND-low (`jtagPinsLeave`), clears `jtagActiveVariant` and `progMode`. AVR053 requires the calibration firmware to set the JTAG disable bit in MCUCSR so TDI/TDO act as GPIO.
  - **Sampling/result:** samples the sense line (MISO/TDO) every 5 µs for up to 32 ms (≈1024 C-clock cycles): 8 transitions returns `STATUS_CMD_OK`; continuous low for 160 µs (32 samples, AVR053 fail indication) or timeout returns `STATUS_CMD_FAILED` with `STKError = CMD_OSCCAL`. Active sessions are left with `progMode = NONE` and clock stopped after both success and failure. Unsupported active modes (HVPP, HVSP, TPI, PDI, UPDI, debugWIRE and XMEGA JTAG, for which AVR053 defines no calibration procedure) are rejected with `STATUS_CMD_FAILED` and no pin activity/session change.
- **`CMD_FIRMWARE_UPGRADE` (`0x07`):** AVR068 body is command + 10-byte `"fwupgrade"` field (9 ASCII characters + NUL pad, total body length 11); response `[0x07, STATUS_CMD_OK|STATUS_CMD_FAILED]`. The firmware validates exact length and magic bytes before acting. ATmegaProg is not an Atmel STK500/STK600/AVRISP programmer and has no Atmel-compatible upgrade mode, so a well-formed request deliberately returns `STATUS_CMD_FAILED` with `STKError = cmd` and no side effects (no pin activity, no reset, no jump); malformed/wrong-magic frames also return `STATUS_CMD_FAILED` with no activity. Atmel software may invoke this command and must receive FAILED. Firmware updates for the Mega 2560 use its separate Arduino STK500v2 bootloader via PlatformIO or `avrdude -c wiring`, not this application command.
- **`CMD_LOAD_ADDRESS` (`0x06`):** requires exactly body length 5 (command plus 4-byte big-endian address); a malformed frame returns `STATUS_CMD_FAILED` and leaves `STKP_address` untouched.
- **`CMD_SET_CONTROL_STACK` (`0x2D`):** requires exactly body length 33 (command plus 32 bytes); stores the uploaded stack in `Session::controlStack` and marks it loaded. The HVPP bus primitives use the uploaded stack when present; otherwise they use the built-in default ATmega8/64/ATmega328 control stack. Short/long frames fail without modifying the stack.
- **`CMD_XPROG_SETMODE` (`0x51`):** requires at least `[cmd, mode]`; accepts PDI (`0x00`), JTAG (`0x01`), TPI (`0x02`), UPDI (`0x03`) and debugWIRE (`0x04`), stores the selected XPROG mode and replies `[0x51, STATUS_CMD_OK]`. Any other mode is rejected with `STATUS_CMD_FAILED` and `STKError`, leaving the mode unchanged.
- **`CMD_XPROG` (`0x50`):** dispatches to the shared XPROG wrapper (SET_PARAM) and then the active TPI, PDI/XMEGA, UPDI, JTAG or debugWIRE engine; details are in the XPROG section below.
- **`CMD_CHECK_TARGET_CONNECTION` (`0x0D`):** body exactly `[0x0D]`; response `[0x0D, conn_status, STATUS_CMD_OK]` where `conn_status` is the same value as `PARAM_STATUS_TGT_CONN` (shield VTG_PIN ADC voltage >= 2.0 V -> `STATUS_ISP_READY 0x00`, else `STATUS_TGT_NOT_DETECTED 0x10`; bare emulated from `PARAM_VTARGET_VAL`; short-circuit/reverse bits 0 as documented). Malformed bodies fail with `STATUS_CMD_FAILED`.
- **General-command status summary:** all general commands in `V2commands.h` (`0x01`–`0x07`, `0x0D`–`0x0F`, `0x2D`, `0x50`/`0x51`) are implemented or return an honest protocol status; only genuinely unknown opcodes take the generic `STATUS_CMD_UNKNOWN` path.

### ISP — In-System Programming (`0x10`–`0x1D`)

Implemented commands: `CMD_ENTER_PROGMODE_ISP` (`0x10`), `CMD_LEAVE_PROGMODE_ISP` (`0x11`), `CMD_CHIP_ERASE_ISP` (`0x12`), `CMD_PROGRAM_FLASH_ISP` (`0x13`), `CMD_READ_FLASH_ISP` (`0x14`), `CMD_PROGRAM_EEPROM_ISP` (`0x15`), `CMD_READ_EEPROM_ISP` (`0x16`), `CMD_PROGRAM_FUSE_ISP` (`0x17`), `CMD_READ_FUSE_ISP` (`0x18`), `CMD_PROGRAM_LOCK_ISP` (`0x19`), `CMD_READ_LOCK_ISP` (`0x1A`), `CMD_READ_SIGNATURE_ISP` (`0x1B`), `CMD_READ_OSCCAL_ISP` (`0x1C`) and `CMD_SPI_MULTI` (`0x1D`). On the shield the ISP engine uses either ZIF40 bit-banged SPI through the selected package's ISP pins (when a ZIF package is active) or the IDC06 hardware-SPI header (when no package is selected); on the bare frontend it uses the hardware-SPI direct header **D50–D53** (MISO, MOSI, SCK, RESET), with external target VCC.

- **Enter (`0x10`):** body length ≥ 12; captures timeout, stabDelay, cmdexeDelay, synchLoops, byteDelay, pollValue, pollIndex and the 4-byte programming command (`AC 53 00 00` for AVR). It sets up target pins/VCC/reset, initialises the SPI path, waits 20 ms, then honors `stabDelay` ms (if nonzero) before the sync loop. Each loop iteration pulses reset (100 µs low/high phases) and clocks the 4-byte command with `byteDelay` ms between each of the 4 bytes (3 gaps per transaction in both the normal loop and software-SPI limp retries), looping up to `synchLoops` (minimum 1). `pollIndex == 3` polls the third transferred response byte against `pollValue`; `pollIndex == 4` polls the fourth byte; other pollIndex values follow the legacy single-attempt no-poll path. On successful entry (normal poll, no-poll or limp success) `cmdexeDelay` ms (if nonzero) is waited before OK. `timeout` is stored as `STKP_timeout` and bounds value-polling (fallback 200 ms) and RDY/BSY polling in program commands; chip-erase polling keeps its fixed 100 ms bound. If normal polling fails, it falls back to software-SPI limp mode (below). Success sets `progMode = ISP`; exhausted limp retries release pins and return `STATUS_CMD_FAILED`.
- **Leave (`0x11`):** requires an active ISP session; AVR068 body `[cmd, preDelay ms, postDelay ms]` (short frames default missing fields to 0). `preDelay` ms is waited before releasing pins, `postDelay` ms after release; then reset is released, the active SPI path ended, ISP pins driven to inputs, package disconnected and `progMode` cleared.
- **Chip erase (`0x12`):** body length ≥ 7 (`eDelay`, `method`, 4-byte erase command); `method` must be 0 (delay) or 1 (RDY/BSY), other values fail before pin activity. `method == 1` polls `0xF0 00 00 00` until a nonzero byte is read with a fixed bounded 100 ms timeout; otherwise it delays `eDelay` ms (a zero `eDelay` skips the delay). Timeout returns `STATUS_RDY_BSY_TOUT`.
- **Program flash/EEPROM (`0x13`/`0x15`):** body length ≥ 10; flash requires an even size and both families require `10 + size <= msgLength`. Flash transfers word pairs (`cmd1` low, `cmd1 | 0x08` high at the same address); EEPROM transfers one `cmd1` byte per address. Page mode (`mode & 0x01`) commits the page via `cmd2` at the captured start address only when `(mode & 0x81) == 0x81`; page-load-only requests terminate without a commit. Termination bits after page shift (`mode >> 3`) or word mode bits implement: timed delay `cmdDelay` ms (bit1), value polling via `cmd3` at the start address until different from `pollVal1` (flash) / `pollVal2` (EEPROM) (bit2; if the poll value equals the first data byte it waits `cmdDelay` instead, matching the AVR068/upstream host convention), and RDY/BSY polling via `0xF0` (bit3). All polls are bounded with wrap-safe `millis()` deadlines and 10 µs gaps; a zero `STKP_timeout` falls back to 200 ms for value polling and 100 ms for RDY/BSY polling, and a failed poll returns `STATUS_RDY_BSY_TOUT` with `STKError = cmd`. The extended-address helper sends `0x4D 00 (highBits & 0x7F) 00` and normalises the address high bits for parts above 128 KiB (word address ≥ 0x10000).
- **Read flash/EEPROM (`0x14`/`0x16`):** body length ≥ 4; flash requires an even size and both require at most **272 data bytes** (`cmd + data + trailing status <= 275`). Reads word pairs (`cmd`, `cmd | 0x08`) for flash and bytes for EEPROM, advancing `STKP_address`, and returns `[cmd, OK, data..., OK]`.
- **Fuse/lock/signature/OSCCAL reads (`0x18`, `0x1A`, `0x1B`, `0x1C`):** body length ≥ 6 and `pollIndex` must be 1..4; the 4-byte transaction is taken from body bytes 2..5 and the response byte is captured at relative index `pollIndex - 1`; response is `[cmd, OK, value, OK]`. Signature reads store `signature[addr]` for indices 0..2 (UI use).
- **Fuse/lock programming (`0x17`, `0x19`):** body length ≥ 5; sends the 4-byte host command from body bytes 1..4, waits 20 ms and returns `[cmd, OK, OK]`.
- **`CMD_SPI_MULTI` (`0x1D`):** validates `4 + numTX <= msgLength`, `rxStart <= numTX` and `3 + numRX <= 275`; transfers `numTX` bytes, captures responses from `rxStart` up to `numRX`, then clocks extra zero bytes until `numRX` bytes are captured, returning `[cmd, OK, data..., OK]`.
- **SCK duration mapping (full AVR068 §5.7.10 / AVR079 §11.6):** 1-byte `PARAM_SCK_DURATION` uses the STK500 7.3728 MHz reference: `0` -> 1,843,200 Hz (period 4/fsys), `1` -> 460,800 Hz (16/fsys), `2` -> 115,200 Hz (64/fsys), `3` -> 57,600 Hz (128/fsys), `4..254` -> `7,372,800 / (24·duration + 20)` Hz (default 4 = 63,558 Hz; 76 = 3,998 Hz ≈ 4 kHz documented lower end; 254 = 1,205 Hz; CalcSckDur caps at 254). 2-byte `PARAM2_SCK_DURATION` selects the STK600 formula `period = (duration + 1) / 8 µs`, i.e. `8,000,000 / (duration + 1)` Hz for the AVR079 §11.6 range `0..4095` (`0` = 8 MHz, `63` = 125 kHz, `1999` = 4 kHz, `4095` = 1,953 Hz per AVR079's documented minimum; `>=4096` is illegal and rejected with `STATUS_CMD_FAILED` without mutation). 1-byte `PARAM_SCK_DURATION=255` is likewise rejected (AVR068 range 0..254). On the IDC06/bare path the firmware picks the largest ATmega2560 hardware SPI divider clock <= requested from 8/4/2/1 MHz, 500/250/125 kHz; below 125 kHz it uses the GPIO software-SPI path on the same pins with quarter-cycle delay `ceil(250000 / requestedHz)` µs (ZIF40 virtual SPI uses `ceil(500000 / requestedHz)` µs half-period). Both round delays up so the actual SCK is never faster than requested. Live `PARAM_SCK_DURATION`/`PARAM2_SCK_DURATION` SET during an active ISP session reconfigures the hardware divider, software delay, virtualSPI settings or leaves limp mode via `ispApplySckLive()`; a settings change outside an ISP session applies at the next ENTER.
- **Software-SPI limp mode:** after a failed normal ENTER poll, the active SPI path (IDC06 hardware SPI, low-speed GPIO software SPI or ZIF40 virtual SPI) is released and replaced by GPIO bit-banged mode-0 MSB-first SPI on the same pins. Retries run at steps 2..7 with a 50 ms reset-high + 50 ms reset-low pulse per retry. The first retry quarter-cycle delay is `max(4 µs, normal SCK quarter delay)` and doubles per retry (hardware/high-rate SCK: 4, 8, 16, 32, 64, 128 µs; slow SCK keeps its requested quarter delay or slower, saturated at 65535 µs), so limp mode never uses a faster SCK than requested. Exhausting the bounded retries restores inputs and fails.
- **Validation and gating:** all ISP commands except ENTER require `progMode == ISP`; every handler validates its minimum length, size bounds and even-size rules before touching pins. Both frontends enable ISP: the shield uses ZIF40 bit-banged SPI or the IDC06 hardware-SPI header, and the bare frontend uses the hardware-SPI direct header D50–D53. The dispatcher and capability flags still reject ISP commands with `STATUS_CMD_FAILED` and no pin activity if a configuration disables ISP. The programmable AVR068/STK500 clock output (`PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`, see above) is not auto-enabled on ISP ENTER; hosts start it explicitly on the dedicated D13/PB7 clock-out pin (logical 47 on both frontends) for wiring to target XTAL1/CLKI. The shield UI manual `xtalSetup()` helper remains available; D11/`KEY_DOWN` is no longer used for clock output, and the `CMD_OSCCAL` calibration clock uses Timer4 so it does not conflict with Timer1 clock-out.

### HVPP — High-Voltage Parallel Programming (`0x20`–`0x2D`)

Implemented commands: `CMD_ENTER_PROGMODE_PP` (`0x20`), `CMD_LEAVE_PROGMODE_PP` (`0x21`), `CMD_CHIP_ERASE_PP` (`0x22`), `CMD_PROGRAM_FLASH_PP` (`0x23`), `CMD_READ_FLASH_PP` (`0x24`), `CMD_PROGRAM_EEPROM_PP` (`0x25`), `CMD_READ_EEPROM_PP` (`0x26`), `CMD_PROGRAM_FUSE_PP` (`0x27`), `CMD_READ_FUSE_PP` (`0x28`), `CMD_PROGRAM_LOCK_PP` (`0x29`), `CMD_READ_LOCK_PP` (`0x2A`), `CMD_READ_SIGNATURE_PP` (`0x2B`), `CMD_READ_OSCCAL_PP` (`0x2C`), plus the general `CMD_SET_CONTROL_STACK` (`0x2D`).

**Control-stack engine.** HVPP bus cycles are driven by the 32-byte AVR068/avrdude `pp_controlstack` control stack: 8 operation groups (`kLoadAddr`, `kLoadData`, `kLoadCommand`, `kDone`, `kCommitData`, `kEnableRead`, `kPageLoad`, `kInit`) × 4 byte-select entries (low, high, ext, ext2). The built-in default is the standard ATmega8/64/ATmega328 table `0e 1e 0f 1f 2e 3e 2f 3f 4e 5e 4f 5f 6e 7e 6f 7f 66 76 67 77 6a 7a 6b 7b be fd 00 01 00 00 00 00`. A 32-byte stack uploaded via `CMD_SET_CONTROL_STACK` overrides the default. Stack bits are signal levels (bit0 BS2, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL; bit1 unused). Control updates are strobe-safe/phased: any active strobe from the previous pattern is released first while holding BS/XA, non-strobe BS/XA fields are updated with all strobes inactive, then new strobes are asserted; every phase settles with a real ≥1 µs delay (the AVR `halDelayUs(1)` wrapper uses a real 2 µs minimum because Arduino `delayMicroseconds(1)` is a no-op). The bare fixed-signal fixture updates all seven controls (PORTC bits 0..6) in one atomic port write per phase via `frontendFastControlWrite()`; the shield and nonstandard pin maps fall back to ordered per-pin writes (BS2, BS1, XA0, XA1 first, then PAGEL, OE, WR). This covers DS8160 Table 32-7 setup/hold/width minima for standard and custom stacks (including BS1 changes during EEPROM `pageLoad(low)`). Load operations pulse XTAL1 with data/control setup ≥1 µs, high width ≥1 µs, low/hold ≥1 µs (covers tDVXH/tXHXL/tXLXH/tXLDX). `readByte()` tri-states DATA, loads the data pattern, enables read (OE low), waits ≥1 µs for target access (covers tOLDV), reads the 8-bit bus, returns to the Done pattern (≥1 µs release covers tOHDZ), and restores DATA to output/idle 0x00. `kInit` is applied during entry before HV with DATA tri-stated; `kDone` low is applied as the post-entry idle pattern. `controlStack` remains opaque 32-byte data (AVR068 §5.3.14); the group convention matches ScratchMonkey/avrdude.

**Enter (`0x20`) and leave (`0x21`) timing.** ENTER requires body length ≥ 8. On the shield an active ZIF package profile must be selected (otherwise `STATUS_CMD_FAILED`); on the bare frontend HVPP always uses the target-independent fixed-signal fixture (D22–D40, profile 10 routing) and selects profile 10 as the active session package (`Session::currentMCUpackage = 10`) so virtual card/status queries deterministically report the fixture profile (RC `0x05`/SC `0xF1`) and stale HVSP preset 12/13 state never carries over; a host-selected target package is not required. It captures `stabDelay` (ms), `progModeDelay` (ms), `latchCycles`, `toggleVtg` (0 = no, nonzero = yes), `powerOffDelay` (ms), `resetDelayMs` and `resetDelayUs` (units of 0.1 ms, implemented as ×10 µs). After switching/settling target VCC (and before XTAL1 entry pulses/HV on the normal path, or after the simultaneous VCC+HV wait on alternate entry), HVPP ENTER rejects a target voltage below 4.5 V (shield VTG_PIN ADC senses the switched rail; bare emulated `PARAM_VTARGET`) with `STATUS_CMD_FAILED` and safe cleanup (DS8160 VCC 4.5–5.5 V / STK600 HV minimum). Sequence (normal path): set up package pins (or the bare fixed-signal fixture), tri-state the data bus and apply stack `kInit` (default 0x00 = Prog_enable 0000), hold target RESET low; when `toggleVtg != 0` and the frontend can switch target VCC, power-cycle VCC off → delay `powerOffDelay` ms (if nonzero) → on, using the shield ZIF VCC pins (`drivesVcc`, package `VCC1`/`VCC2`) or the optional bare D3/PE5 external load switch (`hasVccSwitch`, build `-DATMEGAPROG_BARE_VCC_SWITCH=1`; active-high default, `-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1` for an active-low external switch); when `toggleVtg == 0` VCC is simply powered on with no off pulse; bare without the optional switch has permanent external VCC and ignores the toggle (no switch control pin). Wait 100 µs plus `stabDelay` ms, pulse XTAL1 exactly `latchCycles` times (host-supplied count honored exactly, including 0/1/5/6/255; hosts supply each part's required minimum, e.g. 6 for ATmega64A and 5 for ATmega8 family), then honor RSTDELAY (`resetDelayMs` + `resetDelayUs * 10 µs`) **before** RESET goes high — i.e. between VTG on/XTAL pulses and the RESET-high/+12 V transition (AVR068 Table 5-33 / AVR079 Table 5-1); apply 12 V through the frontend, wait 10 µs, check `frontendHvFault()` (shield `VPP_CSENSE`; bare false), apply stack `kDone` low idle and restore DATA output 0, wait up to 50 ms (5000 × 10 µs) for RDY high. On an HV fault or RDY timeout failed entry returns `STATUS_CMD_FAILED` (AVR068 §5.3.1 / AVR079 §5.1 allow only OK/FAILED for ENTER_PP), sets `STKError`, leaves `progMode = NONE`, and releases HV/reset/bus via the safe cleanup path; on successful entry honor `progModeDelay` ms before responding OK. Alternate entry (`PARAM_HVPP_ENTRY_ALT=1`, VCC-switch frontend only) turns VCC off, applies VCC and +12 V to RESET together with `kInit` controls (no XTAL1 entry pulses, no inserted RSTDELAY), waits ≥100 µs, then shares `kDone`/RDY/progModeDelay completion. The target-specific HVPP signalling is taken from the 32-byte control stack (built-in default or uploaded via `CMD_SET_CONTROL_STACK`, typically avrdude's `pp_controlstack` for the selected part). LEAVE requires an active HVPP session; body `[cmd, stabDelay ms, resetDelayMs ms]` (short frames default missing fields to 0): `stabDelay` ms before shutdown when present, then HV off/disconnect (on bare: D39 12 V off → 2 µs dead time → D40 reset-low sink on; on shield: 12 V switch off and pins released), clear `progMode`, optionally wait `resetDelayMs` from body byte 2 and return OK.

**Memory and fuse commands:**

- **Chip erase (`0x22`):** body length ≥ 3 (`pulseWidth`, `pollTimeout` ms); loads command `0x80`, pulses WR for `pulseWidth` ms (or 1 µs when 0) and polls RDY with `ppWaitReady()`. A `pollTimeout` of 0 skips polling and succeeds; otherwise the wait is bounded to exactly the requested milliseconds with a 10 µs check interval, returning `STATUS_RDY_BSY_TOUT` on expiry.
- **Extended address (>64 KiB, AVR068 §5.1.5 / AVR079 §3.5):** `CMD_LOAD_ADDRESS` bit31 marks a following read/write on memory >64 KiB: the low 16 bits are the low/high word/byte address and bits 23..16 are the extended address byte. `STKP_address` preserves bit31 across command address increments. PP flash/EEPROM program/read sequences load the extended byte through the stack `kLoadAddr` EXT entry (`HVPP_BS_EXT`) on demand and reload it whenever it changes (including crossing a 64 KiB window/0x1FFFF→0x20000 boundary); ≤64 KiB (bit31 clear, e.g. ATmega64A) keeps the existing byte traces and page caching unchanged.
- **Program flash (`0x23`):** body length ≥ 5; size must be even and fit the body; the start address is captured before loading; `loadCommand(0x10)` enters flash mode. **Word/byte mode (`mode & 0x01 == 0`, e.g. ATtiny28 with `page_size=2`):** per ATtiny28 datasheet "Programming the Flash", loads the high address byte initially and on each 256-word boundary (and the extended byte when >64 KiB), then for each word loads the low address byte, data low byte, pulses WR with BS low (`kDone`/`kCommitData` low), loads data high byte and pulses WR with BS high; `mode & 0x80` gates the WR writes, `pollTimeout` polls RDY after each byte write, `STKP_address` advances by `size/2` words, and command `0x00` is always loaded at the end. **Page mode (`mode & 0x01 == 1`):** for each word it loads the low address byte (`start + i`, low byte) with ext-byte reload when needed, the low and high data bytes and pulses PAGEL via the page-load/done stack patterns. If `mode & 0x80` (write page), it reloads the page start ext byte/high address from the **start** address and commits with WR low; `ppWaitReady(pollTimeout)` follows. `STKP_address` advances by `size / 2` words. The firmware always loads command `0x00` to leave flash programming mode (the mode bit `0x40` last-page hint is accepted for compatibility but no longer gates this).
- **Read flash (`0x24`):** body length ≥ 3; even size, at most **272 bytes**; zero-size is a bus no-op. It loads command `0x02` once, reloads the extended byte when the >64 KiB window changes and the high address byte only when the 256-address page changes, loads the low address byte and reads the low and high data bytes per word using the low/high byte selects; `STKP_address` advances by words (bit31 preserved). Response is `[cmd, OK, data..., OK]`.
- **Program EEPROM (`0x25`):** body length ≥ 5; size must fit the body; mode must have page-load (`0x01`) or commit (`0x80`) set (this also accepts the buggy `0xC0` commit-only mode from some hosts). It loads command `0x11`, then per byte reloads the extended byte/high address byte when they change, loads the low address byte, loads data and pulses PAGEL (low byte select), advancing the byte address. On commit (`mode & 0x80`) it pulses WR and waits with `ppWaitReady(pollTimeout)`. It always exits with command `0x00`.
- **Read EEPROM (`0x26`):** body length ≥ 3; size ≤ 272; loads command `0x03` once, caches the extended byte and high page byte, reads one data byte per address, returning data plus trailing OK.
- **Program fuse (`0x27`):** body length ≥ 5; indices 0..3 = fuse low/high/ext/ext2 (AVR068 Table 5-47 / AVR079 Table 5-15; other indices rejected, and legacy `deviceFuseBytes` bounds apply when device parameters are loaded). Loads command `0x40`, loads the value on the low byte select, commits with the stack byte select low/high/ext/ext2 (`BS2/BS1` = 00/01/10/11), restores the idle Done pattern so BS1/BS2 return to 0 after the write as required by the datasheet, and waits with `ppWaitReady(pollTimeout)`.
- **Read fuse (`0x28`):** body length ≥ 2; indices 0..2 only (low/high/ext; bounded by `deviceFuseBytes` when legacy parameters are loaded); index 3 is rejected with `STATUS_CMD_FAILED` and no pin activity instead of aliasing the lock-bit selector (lock is read with `0x2A`). Loads command `0x04` and reads using the fuse read byte selects: low `00` (byteSel low), high `11` (byteSel ext2 slot), ext `10` (byteSel ext). Returns `[cmd, OK, value]`.
- **Program lock (`0x29`):** body length ≥ 5; uses data byte 2, pulse width byte 3, poll timeout byte 4 (byte 1 is ignored, matching upstream/AVR068); loads command `0x20`, low-byte data, commits with the low byte select and polls RDY.
- **Read lock (`0x2A`):** body length ≥ 2; loads command `0x04`, selects `BS2=0, BS1=1` (high byte select) and returns `[cmd, OK, value]`.
- **Read signature (`0x2B`) and OSCCAL (`0x2C`):** body length ≥ 2 (address byte). Signature loads command `0x08`, loads the low address byte, reads on the low byte select and stores `signature[addr]` for `addr <= 2`; OSCCAL uses the same command/address path but reads on the high byte select. Both return `[cmd, OK, value]`.
- **Bus/control fast paths:** when the session's data pins are the bare fixture's logical 1..8, `dataMode`, `dataWrite` and `dataRead` use single atomic PORTA/DDR operations; other layouts (shield, nonstandard profiles) fall back to per-pin logical pin operations. When the seven HVPP controls are the bare fixture logical set, `applyHvppControls()` writes the whole control byte atomically to PORTC (PC0=BS2, PC1=PAGEL, PC2=XA1, PC3=XA0, PC4=BS1, PC5=WR, PC6=OE; PC7 remains RDY input); other layouts use the ordered per-pin phased fallback. RDY is always input/no-pull-up; an external 10 kΩ RDY pulldown is recommended on the bare fixture so a missing/disabled target does not float the input (failure path returns FAILED and never relies on floating RDY for success).
- **Gating and validation:** all PP data/control commands and LEAVE require `progMode == HVPP`; ENTER validates length, target voltage ≥4.5 V, legacy parallel mode, alternate-entry VCC capability and (shield) an active ZIF package; every handler validates lengths, sizes, modes and index ranges before any pin activity and rejects malformed requests with `STATUS_CMD_FAILED` without changing state.

### HVSP — High-Voltage Serial Programming (`0x30`–`0x3C`, STK600 `0x3D`/`0x3E`)

Implemented commands: `CMD_ENTER_PROGMODE_HVSP` (`0x30`, plus STK600 alias `0x3D`), `CMD_LEAVE_PROGMODE_HVSP` (`0x31`/`0x3E`), `CMD_CHIP_ERASE_HVSP` (`0x32`), `CMD_PROGRAM_FLASH_HVSP` (`0x33`), `CMD_READ_FLASH_HVSP` (`0x34`), `CMD_PROGRAM_EEPROM_HVSP` (`0x35`), `CMD_READ_EEPROM_HVSP` (`0x36`), `CMD_PROGRAM_FUSE_HVSP` (`0x37`), `CMD_READ_FUSE_HVSP` (`0x38`), `CMD_PROGRAM_LOCK_HVSP` (`0x39`), `CMD_READ_LOCK_HVSP` (`0x3A`), `CMD_READ_SIGNATURE_HVSP` (`0x3B`) and `CMD_READ_OSCCAL_HVSP` (`0x3C`). Shield profiles are 4 (ATtiny24/44/84) and 5 (ATtiny25/45/85/13 and other 8-pin HVSP parts). The bare frontend uses the direct HVSP header D44–D49/A8 and the `HVPP_Reset` driver with external target VCC; profiles **12** (default) and **13** (`-DATMEGAPROG_BARE_HVSP_PACKAGE=13`) are wiring presets for the 8-pin and 14-pin pin positions. Any HVSP-capable part can be connected to the chosen header preset through a passive adapter.

- **Low-level transfer:** `doubleTransfer(d, i)` sends the 11-bit HVSP frame (leading 0 P0, eight data/instruction bits MSB-first on SDI/SII P1..P8, two trailing zero stop bits P9/P10). In the default 11-clock mode SDO is sampled into bits 7..0 on the leading clock plus P1..P7, using a 4 µs pulse width (standard HVSP per Microchip datasheet HVSP timing and AVR068). When `hvspAttiny15Mode(s)` is active (`STK_latchCycles >= 16`, set by HVSP ENTER for ATtiny15L; avrdude `t15` sets `latchcycles = 16`), each of the 11 logical bits is clocked by **16 SCI pulses** on PB3 (physical pin 2 on DIP8): SDI/SII are set before the 8th rising edge and latched there, SDO is sampled after the 9th rising edge, so one 11-bit transfer uses 176 SCI pulses (ATtiny15L datasheet DS1187H Tables 25/26, Figures 30/31). The output accumulator is initialized to zero. `toggleSCI()` produces one 10 µs high/low synchronization pulse per logical sync cycle in standard mode, or 16 such pulses per logical sync cycle in ATtiny15 mode. Frame/bit order, multi-pulse timing and SDO sampling are covered by host tests against a bit-level fake HVSP target.
- **Enter (`0x30`/`0x3D`):** body length ≥ 9; fields are `stabDelay`, `cmdexeDelay`, `synchCycles` (`synchLoops`), `latchCycles`, `toggleVtg`, `powerOffDelay`, `resetDelayMs`, `resetDelayUs`. On shield, no package returns `STATUS_CMD_TOUT`; on bare, ENTER automatically uses the compile-time direct-header wiring preset and requires no host package selection. The handler loads the package/preset, drives PEN0..PEN3, SCI, SDI and SII low explicitly (keeping PEN2/SDO low when shared on ATtinyX5 until entry completes), holds RESET low through the frontend, and when `toggleVtg != 0` switches target VCC off → `powerOffDelay` ms (if nonzero) → on via shield ZIF VCC pins (`drivesVcc`) or the optional bare D3/PE5 external load switch (`hasVccSwitch`); `toggleVtg == 0` leaves VCC on without an off pulse, and bare without the optional switch ignores the toggle (permanent external VCC, no switch control pin). It waits 100 µs, then `stabDelay` ms (if nonzero), emits `synchCycles` logical SCI sync cycles (16 pulses each when `latchCycles >= 16`), applies HV with a 10 µs delay and fault check (fault powers down, disconnects and returns `STATUS_CMD_FAILED`), honors `resetDelayMs` + `resetDelayUs * 10 µs`, waits 300 µs (≥ 50 µs), releases PEN2/SDO to inputs, then waits `cmdexeDelay` ms (if nonzero) before setting `progMode = HVSP` and returning OK. `latchCycles >= 16` selects the ATtiny15L 16-pulse SCI mode, otherwise the standard 11-clock HVSP PHY is used.
- **Leave (`0x31`/`0x3E`):** requires an active HVSP session; AVR068 body `[cmd, stabDelay ms, resetDelay ms]` (short frames default missing fields to 0): `stabDelay` ms before shutdown, HV off, SCI low, RESET low, pins released/disconnected, `progMode = NONE`, then optional `resetDelay` ms after safe idle.
- **Chip erase (`0x32`):** body length ≥ 3 (`pollTimeout`, `eraseTime`); sends command `0x80` (`doubleTransfer(0x80, 0x4C)`), then `0x64`, `0x6C`. If `pollTimeout` is nonzero it polls SDO ready with exact millisecond timeout; if zero it delays `eraseTime` ms instead (no false timeout for zero), then returns OK or `STATUS_RDY_BSY_TOUT`.
- **Program/read flash (`0x33`/`0x34`):** program requires even size that fits the body. Page mode (`mode & 0x01`) loads word addresses and low/high data with the address/latch instruction sequence, commits with the page start high address if `mode & 0x80`, and advances the address by words; word mode (`mode & 0x01 == 0`, ATtiny11/12 style) loads the high address once and commits/polls per word. Command `0x00` always exits flash mode at the end. Read requires even size ≤ **272 bytes**, loads command `0x02`, caches the high address per 256-word page, and reads low/high bytes per word with trailing OK.
- **Program/read EEPROM (`0x35`/`0x36`):** program requires size fit; page mode (`mode & 0x01`) loads low+high addresses, data and latches, commits with `mode & 0x80`, and advances per byte; byte mode (`mode & 0x01 == 0`, ATtiny12 style) loads only the low address and writes/polls per byte. Command `0x00` exits EEPROM mode. Read requires size ≤ 272, loads command `0x03`, and reads one byte per address with trailing OK.
- **Fuses/lock/signature/OSCCAL (`0x37`–`0x3C`):** fuse program/read indices 0..2 only (low/high/extended; index 3 rejected). Program fuse uses command `0x40` and commit instruction pairs low `0x64`/`0x6C`, high `0x74`/`0x7C`, extended `0x66`/`0x6E`; read fuse uses command `0x04` with pairs low `0x68`/`0x6C`, high `0x7A`/`0x7C`, extended `0x6A`/`0x6E`. Program lock uses command `0x20`, data, `0x64`/`0x6C` commit and poll; read lock uses command `0x04`, `0x78`, `0x6C`. Signature loads command `0x08`, address on `0x0C`, `0x68`, reads on `0x6C` and stores `signature[addr]` for `addr <= 2`; OSCCAL loads command `0x08`, `0x0C`/`0x78`, reads on `0x7C`. Read replies are `[cmd, OK, value]`.
- **Polling and gating:** `hvspWaitReady(pollTimeout)` skips polling and returns ready when `pollTimeout == 0`, otherwise polls SDO every 10 µs up to exactly `pollTimeout` ms and returns `STATUS_RDY_BSY_TOUT` on expiry. All commands except ENTER require `progMode == HVSP`, validate lengths/sizes/indices before pin activity and reject malformed requests with `STATUS_CMD_FAILED`; both frontends enable HVSP (shield ZIF profiles 4/5; bare direct-header wiring presets 12/13), and the dispatcher rejects `0x30`–`0x3E` with `STATUS_CMD_FAILED` and no pin activity if a configuration disables HVSP.

### XPROG wrapper (`0x50`/`0x51`) — TPI, PDI/XMEGA, UPDI, JTAG and debugWIRE

XPROG commands are accepted on the shield through the fixed XPROG adapter pins (or the IDC06 RESET pin for debugWIRE) and on the bare frontend through the direct XPROG/debugWIRE headers. `CMD_XPROG_SETMODE` (`0x51`) selects PDI (`XPRG_MODE_PDI = 0`), JTAG (`XPRG_MODE_JTAG = 1`), TPI (`XPRG_MODE_TPI = 2`), UPDI (`XPRG_MODE_UPDI = 3`) or debugWIRE (`XPRG_MODE_DEBUGWIRE = 4`); unknown modes are rejected with `STATUS_CMD_FAILED`. `CMD_XPROG` (`0x50`) responses use XPROG framing `[0x50, subcmd, xprog_status, data...]`, where `xprog_status` is `XPRG_ERR_OK` (0), `XPRG_ERR_FAILED` (1), `XPRG_ERR_COLLISION` (2), `XPRG_ERR_TIMEOUT` (3), `XPRG_ERR_ILLEGAL_PARAM` (4), `XPRG_ERR_LOCKED` (5) or `XPRG_ERR_CRC` (6). A request with no subcommand echoes subcommand 0 with FAILED.
- **Subcommands:** `XPRG_CMD_ENTER_PROGMODE` (`0x01`), `XPRG_CMD_LEAVE_PROGMODE` (`0x02`), `XPRG_CMD_ERASE` (`0x03`), `XPRG_CMD_WRITE_MEM` (`0x04`), `XPRG_CMD_READ_MEM` (`0x05`), `XPRG_CMD_CRC` (`0x06`), `XPRG_CMD_SET_PARAM` (`0x07`), the JTAG vendor extension `XPRG_CMD_JTAG_GET_IDCODE` (`0x10`, JTAG mode only, response `[0x50, 0x10, status, idcode_be32]` while a JTAG session is active), the per-device-table query extension `XPRG_CMD_GET_DEVICE` (`0x11`, accepted in any active XPROG programming mode and also during an active classic boundary-scan session when `progMode == NONE`; request must be exactly `[0x50, 0x11]`, response `[0x50, 0x11, OK, kind, index_be16, name[20]]` = 26-byte body where `kind` is `1` XMEGA, `2` UPDI, `3` debugWIRE or `4` classic AVR JTAG, `index` is the big-endian table row index and `name` is the NUL-padded 20-byte table name; returns `XPRG_ERR_FAILED` with a 3-byte body when no table row is selected or no session is active), and the classic AVR JTAG boundary-scan (`0x30`?`0x34`: `BS_ENTER/LOAD_IR/SCAN_DR/SCAN_IR/LEAVE`) and OCD debugger (`0x40`?`0x4F`: `OCD_ENTER/LEAVE/GET_STATUS/HALT/CONTINUE/STEP/RESET/READ_PC/WRITE_PC/RUN_TO/SET_HWBP/GET_HWBP/READ_OCD_REG/WRITE_OCD_REG/EXEC_INSTR/WAIT_STOP`) vendor extensions documented in the classic AVR boundary-scan/OCD sections below.
- **`XPRG_CMD_SET_PARAM` (`0x07`):** shared across modes with exact body lengths validated before storing: `NVMBASE` (`0x01`, 4-byte big-endian, total body length 7, default `0x010001C0`), `EEPPAGESIZE` (`0x02`, 2-byte big-endian, body length 5, default 32), `NVMCMD` register address (`0x03`, 1 byte, body length 4, default `0x33` for TPI), `NVMCSR` register address (`0x04`, 1 byte, body length 4, default `0x32` for TPI), `FLPAGESIZE` (`0x05`, 2-byte big-endian, body length 5, default 64; legacy AVR Studio id `UNKNOWN_1` now stores this value), `NVMCMD_ADDRX` (`0x06`, 2-byte big-endian UPDI NVMCTRL base, body length 5, default `0x1000`), `12V_UPDI_ACTIVATION` (`0x07`, 1 byte, body length 4: 0 clears / 1 arms a one-shot 12 V HV-UPDI pulse for the next UPDI ENTER, other values `XPRG_ERR_ILLEGAL_PARAM`; the flag is consumed by ENTER and cleared on LEAVE/cleanup), `CHIP_ERASE_TO_ENTER` (`0x08`, 1 byte, body length 4: 0 clears / 1 sets a one-shot unlock flag, other values `XPRG_ERR_ILLEGAL_PARAM`), `JTAG_VARIANT` (`0x09`, 1 byte, body length 4: `1` = classic AVR JTAG, `2` = XMEGA JTAG default; other values `XPRG_ERR_ILLEGAL_PARAM`), `JTAG_PAGESIZE` (`0x0A`, 2-byte big-endian classic AVR flash page size, body length 5, default `256`; must be a power of two `1..256`, otherwise `XPRG_ERR_ILLEGAL_PARAM`), `JTAG_CHAIN_LEN` (`0x0B`, 1 byte, body length 4, valid `1..16`, default `1`; zero/`>16` returns `XPRG_ERR_ILLEGAL_PARAM`, and a new length `<=` the current `JTAG_CHAIN_POS` is also rejected with `XPRG_ERR_ILLEGAL_PARAM` so `0 <= pos < len` always holds), `JTAG_CHAIN_POS` (`0x0C`, 1 byte, body length 4, valid `0..chainLen-1`, default `0`; position is counted from TDO, so `0` is the device closest to TDO whose data is shifted out first; out-of-range returns `XPRG_ERR_ILLEGAL_PARAM`), `JTAG_PAGE_MODE` (`0x0D`, 1 byte, body length 4: `1` = ATmega128/64/32/16/162-class virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` page registers (default), `2` = ATmega16U4/32U4/AT90USB-class 8-bit Flash Data Byte Register; any other value returns `XPRG_ERR_ILLEGAL_PARAM`), `JTAG_HALF_US` (`0x0E`, 1 byte, body length 4, valid `1..50` µs TCK half-period, default `2` (~250 kHz); zero or `>50` returns `XPRG_ERR_ILLEGAL_PARAM`), debugWIRE `DW_DWDR_ADDR` (`0x10`, 1-byte I/O address 0..0x3F, body length 4), `DW_SPMCSR_ADDR` (`0x11`, 1-byte I/O address 0..0x3F, body length 4), `DW_EEPROM_REGS` (`0x12`, 4 bytes `[EEARH, EEARL, EECR, EEDR]` each <=0x3F, body length 7), `DW_SPM_PC` (`0x13`, 2-byte big-endian full 16-bit word PC 0..0xFFFF, body length 5; 0 is stored but rejected as unconfigured for flash page writes), `DW_RAMPZ_ADDR` (`0x14`, 1-byte I/O address 0..0x3F, body length 4: 0 clears/disables RAMPZ and is the 64 KiB-only default, 1..0x3F stores the part's RAMPZ I/O address for >64 KiB flash, >0x3F returns `XPRG_ERR_ILLEGAL_PARAM`), `DW_SPM_DELAY_MS` (`0x15`, 1 byte post-SPM delay 0..50 ms, body length 4, default 5), `DW_EEPROM_DELAY_MS` (`0x16`, 1 byte EEPROM settle/poll interval 0..50 ms, body length 4, default 5), `DW_EEPROM_PAGE_SIZE` (`0x17`, 2-byte big-endian EEPROM page size 0..256 power of two, body length 5, default 1 = byte fallback), `DW_EEPROM_MODE` (`0x1F`, 1 byte EEPM mode 0=atomic/1=erase-only/2=write-only, body length 4, default 0), `DW_EEPROM_READY_TIMEOUT_MS` (`0xE7`, 2-byte big-endian EEPE ready poll timeout 0..60000 ms, body length 5, default 20; 0 = delay-only), UPDI section geometry `UPDI_APP_BASE` (`0x18`), `UPDI_APP_SIZE` (`0x19`), `UPDI_BOOT_BASE` (`0x1A`), `UPDI_BOOT_SIZE` (`0x1B`), `UPDI_FLASH_BASE` (`0x1C`) and `UPDI_FLASH_SIZE` (`0x1D`) (each 4-byte big-endian, body length 7, default 0 = unset; stored verbatim and validated at CRC/erase use before pin activity), `UPDI_HV_PULSE_US` (`0x1E`, 2-byte big-endian 12 V HV-UPDI pulse width 100..1000 us, body length 5, default 500; outside range `XPRG_ERR_ILLEGAL_PARAM`), and vendor transport-timing parameters `PDI_USART` (`0xE0`, 1 byte, body length 4: 0 = default bit-bang PDI transport, 1 = optional ATmega2560 USART3 synchronous fast path; other values `XPRG_ERR_ILLEGAL_PARAM`), `PDI_BIT_US` (`0xE1`, 1 byte PDI bit-bang half-bit delay 1..50 us, body length 4, default 1 = ~500 kHz), `PDI_USART_BAUD_KHZ` (`0xE2`, 2-byte big-endian USART3 synchronous PDI baud 50..8000 kHz, body length 5, default 2000 = 2 MHz), `UPDI_BIT_US` (`0xE3`, 1 byte UPDI 8E2 bit time 4..100 us, body length 4, default 10 = ~100 kbaud) and `TPI_DELAY_US` (`0xE4`, 1 byte TPI bit-bang phase delay 1..20 us, body length 4, default 1 = ~333 kbit/s), `TPI_USART` (`0xE5`, 1 byte, body length 4: 0 = default bit-bang TPI transport, 1 = optional ATmega2560 USART3 synchronous fast path; other values `XPRG_ERR_ILLEGAL_PARAM`) and `TPI_USART_BAUD_KHZ` (`0xE6`, 2-byte big-endian USART3 synchronous TPI baud 50..2000 kHz, body length 5, default 1000 = 1 MHz), plus classic AVR JTAG `JTAG_OCD_REVISION` (`0x2D`, 1 byte, body length 4: `0` = auto/use generated device table, `1..4` = explicit classic JTAG OCD revision override, `>4` returns `XPRG_ERR_ILLEGAL_PARAM`) and classic AVR JTAG boundary-scan/OCD parameters `JTAG_OCDR_ADDR` (`0x20`) .. `JTAG_EEPROM_READY_TIMEOUT_MS` (`0x2C`) and `JTAG_BSDL_IR_LEN` (`0x30`) .. `JTAG_BSDL_PART` (`0x33`) (payloads, ranges and defaults in the classic AVR boundary-scan/OCD sections below). Unknown parameters or wrong lengths return `XPRG_ERR_FAILED`; out-of-range values return `XPRG_ERR_ILLEGAL_PARAM` without changing the stored value.
- **Built-in per-device tables and host override precedence:** the firmware ships PROGMEM tables (`src/targets/prog_device_db.*`, generated by `tools/gen_device_tables.py`) for XMEGA PDI/JTAG (38 unique signatures / 50 avrdude parts), UPDI (131 / 140), debugWIRE (54 / 87) and classic AVR JTAG programming/boundary-scan/OCD (55 / 81, of which 54 rows / 80 parts carry BSR/IR/opcodes and ATmega406 stores `bs_bsr_bits = 0`; BSDL/IR/opcode/page-mode metadata from the cited `tools/classic_jtag_bsdl.json` manifest plus `avrdude.conf.in`/`avrintel.c` register maps). At `ENTER_PROGMODE` (and for classic JTAG also at `BS_ENTER`/`OCD_ENTER`) the firmware identifies the target by signature/IDCODE/SIB and calls `progDbApply*()` (`src/targets/prog_device_apply.cpp`) to populate the relevant Session parameters without any host `SET_PARAM` traffic: memory geometry/page sizes/page mode, register addresses, SPM PC, EEPROM mode/page size, classic JTAG OCD revision (`ocdRev`) and classic BSDL BSR/IR/opcodes (including the extended data-space SPMCSR for ATmega64/128, written in the OCD debug path with one-word `LDI r27/r26` + `ST X,r16`). Every accepted `XPRG_CMD_SET_PARAM` sets a 64-bit per-parameter bit in `Session::xprogParamOverrides` (classic JTAG page size/mode, OCD register addresses, SPM PC/delays/pages and BSDL IR/BSR/opcode bits included); table application writes only fields whose bit is clear, so **host overrides always win** (including an explicit host `DW_DWDR_ADDR`, host-cleared EEPROM registers, section geometry, `FLPAGESIZE`, classic JTAG `JTAG_PAGESIZE`/`JTAG_PAGE_MODE` or a host `USERCODE` opcode). Transport/variant/chain parameters (`PDI_BIT_US`, `PDI_USART*`, `UPDI_BIT_US`, `JTAG_VARIANT`, `JTAG_CHAIN_*`, `JTAG_HALF_US`, delays and EEPROM ready timeout) are never overwritten by the table. Unknown signatures, unknown Atmel IDCODE part numbers, and UPDI signatures whose SIB NVM version does not match the table row leave the table selection empty (`XPRG_CMD_GET_DEVICE` -> `FAILED`) and preserve the legacy family-level defaults plus host-supplied parameters. Selection clears on `LEAVE` and failed enters.
- **Memory and erase type codes:** memory types are `DATA` (0, UPDI direct data-space access / debugWIRE SRAM), `APPL` (1), `BOOT` (2), `EEPROM` (3), `FUSE` (4), `LOCKBITS` (5), `USERSIG` (6), `FACTORY_CALIBRATION` (7, read-only), `SIB` (8, UPDI read-only System Information Block), `DEBUGWIRE_ID` (`0x09`, debugWIRE 3-byte signature/ID), `DEBUGWIRE_REGS` (`0x0A`, debugWIRE CPU r0..r31) and `JTAG_REGS` (`0x0B`, classic AVR JTAG OCD CPU r0..r31; during active OCD `DATA` addresses the AVR data space and `APPL`/`BOOT`/`EEPROM` route to the OCD engine). Erase types are `CHIP` (1), `APP` (2), `BOOT` (3), `EEPROM` (4), `APP_PAGE` (5), `BOOT_PAGE` (6), `EEPROM_PAGE` (7), `USERSIG` (8) and `CONFIG` (9, TPI only). Write-mode bits are `XPRG_WRITE_MODE_ERASE = 1 << 0` (erase page buffer) and `XPRG_WRITE_MODE_WRITE = 1 << 1` (write/commit page). CRC types are `APP` (1), `BOOT` (2) and `FLASH` (3).
- **Gating:** TPI `ERASE`/`WRITE_MEM`/`READ_MEM` require `progMode == TPI`; PDI `WRITE_MEM`/`READ_MEM`/`CRC`/`LEAVE` require `progMode == PDI`; UPDI `ERASE`/`WRITE_MEM`/`READ_MEM`/`CRC` require `progMode == UPDI` (and an active NVM session), while UPDI `LEAVE` is idempotent and pin-silent without an active session; JTAG `ERASE`/`WRITE_MEM`/`READ_MEM`/`CRC`/`LEAVE`/`GET_IDCODE` require `progMode == JTAG` (with active OCD, debug `READ_MEM`/`WRITE_MEM` route to the OCD engine and `ERASE`/`CRC` are rejected; `OCD_LEAVE` and `LEAVE_PROGMODE` clean-leave the OCD session); classic JTAG boundary-scan (`BS_*` 0x30–0x34) and OCD (`OCD_*` 0x40–0x4F) commands require an active boundary/OCD session (`BS_ENTER`/`OCD_ENTER` require `progMode == NONE`, no overlapping session), and `BS_LEAVE`/`OCD_LEAVE` are idempotent/pin-silent when inactive; debugWIRE data commands require `progMode == DEBUGWIRE` and active debugWIRE LEAVE sends `0x06` (inactive LEAVE is idempotent/pin-silent). `ENTER` is not gated. `GET_DEVICE` requires `progMode != NONE` or an active classic boundary-scan session (`jtagBsActive`). Malformed/truncated/out-of-range requests are rejected before pin activity with `XPRG_ERR_FAILED`; XPROG errors do not modify `STKError`.

### TPI — reduced-core tinyAVR through XPROG

TPI is implemented for the reduced-core ATtiny family with TPI: ATtiny4, 5, 9, 10, 20, 40, 102 and 104 (profiles 8, 9 and 11). On the shield the XPROG adapter uses fixed logical ZIF pins 1 VCC, 2 CLK, 3 DATA, 4 RESET and 40 GND, driving 5 V on pin 1 (TPI tinyAVRs accept 1.8–5.5 V); the bare frontend uses the direct XPROG header **D41 = CLK, D42 = DATA, D43 = TPI RESET** with external target VCC.

- **Physical layer:** 12-bit frames with a low start bit, 8 data bits LSB-first, even parity and two high stop bits; DATA is half-duplex (driven while sending, input with pull-up while reading). GPIO bit-bang uses 1 µs phase delays by default (roughly 3 µs per transmitted bit, ~333 kbit/s nominal); the phase delay is runtime-selectable with `XPRG_PARAM_TPI_DELAY_US` (`0xE4`, 1..20 µs, default 1). Receive scans up to 256 clock slots for the start bit, verifies parity and both stop bits, and distinguishes timeout (no start bit) from framing failure (`FAILED`).
- **Optional hardware-USART TPI fast path (`XPRG_PARAM_TPI_USART=1`):** runs the same TPI engine over ATmega2560 USART3 in synchronous master mode (8E2, UCPOL=1; identical frame format to PDI) at a runtime-selectable baud (`XPRG_PARAM_TPI_USART_BAUD_KHZ` `0xE6`, 50..2000 kHz, default 1000 kHz = 1 MHz). The upper bound is the TPI target limit: ATtiny4/5/9/10 datasheet DS40002060A Table 17-9 (repo-cited; see `src/protocol/cmd_xprog.cpp`) specifies a maximum TPICLK frequency of 2 MHz. Wiring is the same USART3 method as the PDI fast path: TXD3=D14/PJ1 and RXD3=D15/PJ0 each through a 220 Ω resistor to TPIDATA, XCK3=PJ2 (ATmega2560 TQFP-100 pin 65) to TPICLK, while the normal XPROG RESET (shield pin 4 / bare D43) and VCC wiring are kept for TPI entry/leave. ENTER still performs the TPI VCC/RESET sequencing on those logical pins, then `halTpiUsartBegin()` configures USART3 and holds TPIDATA high for >= 32 TPICLK cycles (>= 16 required); the bit-bang XPROG DATA/CLK header pins remain inputs. Hardware RX timeout maps to `XPRG_ERR_TIMEOUT`, framing/parity/overrun errors to `XPRG_ERR_FAILED`, and LEAVE tristates TXD3/RXD3/XCK3 and drives RESET high. Shield pin sharing: D14/PJ1 is the OK key net KEY_O (`SW4` to GND; `KEY_OK`=14); do not press OK while the fast path drives TXD3. D15/PJ0 is free; bare D14/D15 are free of keys.
- **Enter (`XPRG_CMD_ENTER_PROGMODE` in TPI mode):** drives GND low, VCC low, waits 150 ms, drives RESET/CLK/DATA outputs with RESET high and VCC high, waits 150 ms, drives RESET low, waits 10 ms, clocks 32 high bits on DATA (at least 16 required), writes `TPIPCR (0x02) <- 0x07` to remove excess guard bits, reads `TPIIR (0x0F)` and requires identity `0x80`, sends `SKEY (0xE0)` plus the 8-byte NVM key `FF 88 D8 CD 45 AB 89 12`, then polls `TPISR (0x00)` bit 1 (`NVMEN`) up to 100 times. Any failure runs leave/reset cleanup and returns `FAILED` or `TIMEOUT`; success sets `progMode = TPI`. Each RESET toggle in Enter/Leave (both asserted and deasserted) honors `PARAM_DISCHARGEDELAY` (`0xA4`, ms) by releasing the RESET drive, switching the external 510 Ω discharge sink via `frontendDischarge(true)`, waiting the programmed time, releasing the sink and then driving the new RESET level; with delay 0 neither sink nor extra delay is used. `tpiWriteReset()` latches the PORT output bit to the intended level before enabling the DDR output driver, so enabling the driver cannot emit a spurious active-low glitch on shield ZIF pin 4/PF4 or bare D43 after the discharge phase.
- **Leave (`XPRG_CMD_LEAVE_PROGMODE`):** performs the discharge-sink/reset toggle to drive RESET high, releases DATA and CLK to inputs, defensively releases the discharge sink and clears `progMode`; VCC and GND remain as set (AVR068 stop-state parity). No protocol frames are sent.
- **Erase (`XPRG_CMD_ERASE`):** body length ≥ 7 `[eraseType, address_be32]`, active TPI session required. Sets the 16-bit pointer from the low address bits, writes NVM command `0x14` (section erase) for `XPRG_ERASE_CONFIG` or `0x10` (chip erase) for other erase types, triggers with `SST` + dummy `0xFF`, polls `NVMCSR.NVMBSY` (bit 7, up to 200 reads), writes NVM command `0x00` and polls again.
- **Write memory (`XPRG_CMD_WRITE_MEM`):** body length ≥ 10 `[memType, writeMode, address_be32, len_be16, data...]`; length must be ≤ 256 and even and fit the frame; active TPI session required. Sets pointer (low 16 bits), NVM command `0x1D` (word write) at NVMCMD (`0x33` default), then for each word sends `SST_PI`/data twice and polls `NVMCSR` busy; finally writes NVM command `0x00` and polls. `NVMCMD`/`NVMCSR` I/O addresses can be relocated with `XPRG_CMD_SET_PARAM`.
- **Read memory (`XPRG_CMD_READ_MEM`):** body length ≥ 9 `[memType, address_be32, len_be16]`; length ≤ 256; active TPI session required. Sets pointer, sends `SLD_PI` per byte and streams data; response body is `[0x50, 0x05, XPRG_ERR_OK, data...]` of length `3 + len`. Zero length is accepted.
- **Other TPI limits:** `XPRG_CMD_CRC` returns `XPRG_ERR_FAILED` (TPI has no CRC command); unknown subcommands return FAILED. `PARAM_DISCHARGEDELAY` (`0xA4`, AVR069 3.4.10 / AVR079 11.8: "time period for which the reset line has a higher resistance for each time it is toggled ... a resistor of 510ohm will be switched in"; delay should be `t > 510Ω·C`) is implemented as a real switched external 510 Ω **discharge-only shunt** to GND: `tpiWriteReset()` in `targets/tpi.cpp` releases the RESET drive, calls `frontendDischarge(true)` on free pin D17/PH0 for the programmed wait, releases the sink, and then drives the new RESET level push-pull. Because the 510 Ω resistor is not in series with the push-pull driver, it pre-discharges the reset capacitor but does not limit recharge current on the following active RESET edge; the full AVR079 "higher resistance each toggle" behaviour is only partially emulated. The external NPN/MOSFET switch + 510 Ω resistor circuit and safe wiring (TPI reset node: shield `XPROG_PIN_RESET` = ZIF pin 4/PF4/logical 4, bare D43; never IDC06 reset or 12 V `HVPP_Reset`) are documented in `docs/hardware/schematics/discharge_sink.svg` and `docs/hardware/bare_all_protocols_wiring.md`; the pin initializes input/low in `frontendInit()` and is released after each pulse. With the host/avrdude value 232 ms this applies on each TPI reset toggle (not unrelated HVPP/HVSP/ISP reset paths, which have their own reset timing fields). Host tests verify sink assertion timing/order on leave and entry, the delay-0 bypass, cleanup, and that no active-low RESET glitch occurs when the driver is enabled after the sink releases (PORT latch written before DDR).

### PDI/XMEGA — XMEGA NVM programming through XPROG

PDI/XMEGA is an XMEGA NVM engine with a built-in table of 38 unique signatures covering 50 avrdude ATxmega parts (`src/targets/prog_device_db.cpp`). At `ENTER_PROGMODE`, after the NVMEN poll succeeds, the engine reads the 3-byte signature at absolute XMEGA memory address `0x01000090` (temporarily writing NVM command `READNVM 0x43` at the current `NVMBASE`, then `LDS` byte reads), looks up the signature, and applies the row (`NVMBASE`, `EEPPAGESIZE`, `FLPAGESIZE`; the full geometry including signature/jtag part fields lives in the table). A recognized part therefore needs **zero per-device `SET_PARAM` calls**, while any explicit host `SET_PARAM` (`NVMBASE`, `EEPPAGESIZE`, `FLPAGESIZE`) takes precedence over the table value. An unrecognized signature leaves the selection empty and keeps the host/default family-level flow (`NVMBASE` default `0x010001C0`, `EEPPAGESIZE` 32, `FLPAGESIZE` 64). On the shield, the XPROG adapter uses logical pins 2 (PDI_CLK), 3 (PDI_DATA) and 40 (GND); **logical pin 1 (VCC) is kept high-Z and never drives XMEGA VCC** because XMEGA is a 3.3 V class device. On the bare frontend PDI uses the XPROG header D41–D43 with external 3.3 V XMEGA VCC and a level-safe adapter, because Mega 2560 I/O is 5 V.

- **Physical layer:** 12-bit PDI frames (start 0, 8 data bits LSB-first, even parity, two stop bits) with clock idling low; data changes on the falling clock edge and is sampled on the rising edge. The default transport is a 1 µs half-bit software bit-bang (~500 kHz nominal, well above the PDI minimum); the half-bit delay is runtime-selectable with `XPRG_PARAM_PDI_BIT_US` (`0xE1`, 1..50 µs, default 1). DATA is half-duplex (output during TX, input pull-up during RX), each TX frame is preceded by an IDLE high bit for RX-to-TX turnaround, and multi-byte repeat responses stream back-to-back after one guard; receive scans up to 256 slots for the start bit and checks parity/stop bits (missing response -> `TIMEOUT`, framing error -> `FAILED`). The enable sequence keeps its 100 µs/20 µs phases and 24 idle clocks at any bit delay.
- **Optional hardware-USART PDI fast path (`XPRG_PARAM_PDI_USART=1`):** runs the same PDI engine over ATmega2560 USART3 in synchronous master mode at a runtime-selectable baud (`XPRG_PARAM_PDI_USART_BAUD_KHZ` `0xE2`, 50..8000 kHz, default 2000 kHz = 2 MHz; 8E2, UCPOL=1; TXD3=D14/PJ1 and RXD3=D15/PJ0 each through a 220 Ω resistor to PDI_DATA, XCK3=PJ2/ATmega2560 TQFP-100 pin 65 to PDI_CLK, common ground). ENTER drives XCK3 high with DATA low for 100 µs, DATA high for 20 µs, configures USART3 (UMSEL=01 synchronous USART, UPM=10 even parity, USBS=1 two stop bits, 8 data bits, UCPOL=1) with `UBRR = ceil(F_CPU/(2*baud)) - 1` (clamped to 0..4095, so the actual baud never exceeds the requested value; the ATmega2560 at 16 MHz reaches at most 8 MHz = F_CPU/2 at UBRR=0, hence the 8000 kHz upper bound) and clocks at least 24 idle frames (idle delay `max(20 µs, ceil(32e6/baud))`); TX/RX direction switching releases TXD before receive. Hardware RX framing/parity/overrun flags map to `XPRG_ERR_FAILED`, missing response to `XPRG_ERR_TIMEOUT`. AVR079 and AVRISP-MKII `XPROGTarget_EnableTargetPDI` describe the same USART PDI method. XPROG header pins stay inputs in this mode; target VCC remains external and 3.3 V targets need level-safe wiring. Shield pin sharing: D14/PJ1 is the OK key net KEY_O (`SW4` to GND; `KEY_OK`=14); do not press OK while the fast path drives TXD3. D15/PJ0 is free; bare D14/D15 are free of keys.
- **Enable sequence (`XPRG_CMD_ENTER_PROGMODE` in PDI mode):** forces logical VCC to input/high-Z, drives GND low, sets DATA high and CLK high then DATA low for 100 µs (disables /RESET), DATA high for 20 µs, drives two IDLE frames (24 clocks; ≥16 required; the 100 µs/20 µs enable phases stay fixed at any `PDI_BIT_US`), switches DATA to input pull-up for RX, then sends `STCS RESET (0x01) <- 0x59`, `STCS CTRL (0x02) <- 0x02` (guard time 32 bits; default 128), `KEY (0xE0)` plus the 8-byte key `FF 88 D8 CD 45 AB 89 12`, and polls `LDCS STATUS (0x00)` bit 1 (`NVMEN`) with a 50 ms deadline plus 2000-attempt cap. Failure releases the reset key, tristates pins, clears `progMode` and returns the error; success sets `progMode = PDI`.
- **Leave (`XPRG_CMD_LEAVE_PROGMODE`):** requires an active PDI session; best-effort bounded NVM-ready poll, then up to 10 loops of `STCS RESET <- 0x00` followed by `LDCS RESET` until 0 (some XMEGA silicon needs retries), tristates DATA/CLK/VCC to inputs while GND stays low, clears `progMode` and returns OK.
- **PDI/NVM access method:** PDI instructions use 4-byte LSB-first addresses: `LDS(4,1)` (`0x0C`), `STS(4,1)` (`0x4C`), store pointer direct (`0x6B`), indirect load (`0x20`, post-increment `0x24`), `REPEAT` (`0xA0`), indirect store post-increment (`0x64`), `LDCS` (`0x80`), `STCS` (`0xC0`) and `KEY` (`0xE0`). NVM register offsets relative to `NVMBASE` (default `0x010001C0`): `DAT0` `0x04`, `CMD` `0x0A`, `CTRLA` `0x0B`, `STATUS` `0x0F`; `CTRLA.CMDEX` is bit 0 and `STATUS.BUSY` is bit 7; the NVM key is the same 8 bytes as TPI. NVM status busy and PDI NVMEN polls share the 50 ms + 2000-attempt bound.
- **Read memory (`XPRG_CMD_READ_MEM`):** body length ≥ 9 `[memType, address_be32, len_be16]`; length ≤ 256; active PDI session required; zero length returns OK with no PDI frames. It waits for the NVM controller, sets NVM command `READNVM` (`0x43`), uses `LDS(4,1)` for a single byte or store-pointer + `REPEAT(len-1)` + indirect load post-increment to stream bytes, and returns `[0x50, 0x05, OK, data...]` of length `3 + len`. Memory type is not filtered by `READ_MEM`; the host supplies the byte address (application/boot flash, EEPROM, fuses, lockbits, user signature and factory calibration reads all use this host-addressed path).
- **Write memory (`XPRG_CMD_WRITE_MEM`):** body length ≥ 10 `[memType, writeMode, address_be32, len_be16, data...]`; length ≤ 256 and must fit the frame; active PDI session required; `memType` must be `APPL` (1), `BOOT` (2), `EEPROM` (3), `FUSE` (4), `LOCKBITS` (5) or `USERSIG` (6) — `FACTORY_CALIBRATION` and others are rejected. Fuse/lock writes require nonzero length. Write-mode bit 0 erases the page buffer first, bit 1 loads/commits the page as applicable. Application/boot/user-signature pages use flash page-buffer load `0x23`, erase page buffer `0x26` and write page commands `0x24`/`0x2C`/`0x1A`; EEPROM uses EEPROM page-buffer erase `0x36`, load `0x33` and erase+write EEPROM page `0x35`; fuses use single-byte `WRITEFUSE` (`0x4C`) and lockbits `WRITELOCK` (`0x08`) via the byte-write path (write-mode bits do not apply to those single-byte writes).
- **Erase (`XPRG_CMD_ERASE`):** body length ≥ 7 `[eraseType, address_be32]`; active PDI session required; PDI accepts `CHIP` (1 → `0x40` with CMDEX), `APP` (2 → `0x20`), `BOOT` (3 → `0x68`), `EEPROM` (4 → `0x30` special sequence), `APP_PAGE` (5 → `0x22`), `BOOT_PAGE` (6 → `0x2A`), `EEPROM_PAGE` (7 → `0x32`) and `USERSIG` (8 → `0x18`); `CONFIG` (9, TPI only) and unknown types return `XPRG_ERR_FAILED`. EEPROM erase validates `EEPPAGESIZE` (1..256, else FAILED before pin activity), erases/loads the EEPROM page buffer with `EEPPAGESIZE` zero bytes at the address, then issues the EEPROM erase command. Section/page erases trigger by writing zero to the address; all wait for NVMEN ready and controller not-busy.
- **CRC (`XPRG_CMD_CRC`):** body length ≥ 3 `[crcType]`; active PDI session required; `APP` → `0x38`, `BOOT` → `0x39`, `FLASH` or other → `0x78`. It waits for the controller, issues the CRC command with CMDEX, waits for NVMEN ready and controller not-busy, reads `DAT0..DAT2` via pointer direct + `REPEAT(2)` + indirect load post-increment, and returns `[0x50, 0x06, OK, c0, c1, c2]` where `c0 = DAT2` (CRC bits 16+), `c1 = DAT0` (low 16 bits little-endian first byte) and `c2 = DAT1`, matching LUFA/XPROG response order.

### UPDI — tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related parts through XPROG

UPDI is implemented as a family-level engine with a built-in per-device table (`src/targets/updi.*` PHY/Data Link and `src/targets/updi_nvm.*` session/NVMCTRL) on **both** frontends. It is enabled by `CMD_XPROG_SETMODE` with `XPRG_MODE_UPDI = 3` and uses only the single-wire **XPROG DATA** pin: shield logical ZIF pin 3 (PF3) or bare **D42** (PL7). On the shield logical VCC pin 1 is forced input/high-Z and never driven; on bare logical VCC=19/GND=20 are no-op placeholders. The CLK/RESET pins are set to inputs and are not used by UPDI. **The target VCC must be supplied externally** at the voltage required by the part (5 V or 3.3 V) with common ground; the Mega never drives target VCC. The table covers 131 unique signatures / 140 avrdude UPDI parts (85 AVR-Dx/AVR8X, 47 tinyAVR incl. 9 `*auto` aliases, 8 megaAVR 0). The firmware detects the NVMCTRL generation from the target SIB, then after NVM programming is entered reads the 3-byte signature and auto-populates `FLPAGESIZE`, `EEPPAGESIZE`, `NVMCMD_ADDRX` (`nvmBase` 0x1000), the APP/BOOT/FLASH section geometry and the category; the host still supplies these values only for unknown/new parts, for an overridden field, or when the SIB NVM version differs from the table row.

**Primary references.** Protocol facts were verified against primary/authoritative sources only: avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/stk500v2.c`: `stk600_xprog_program_enable`, `stk600_updi_program_enable`, `stk600_updi_enter_progmode`, `stk600_updi_read_sib`, `stk600_updi_unlock`, `stk600_xprog_paged_load/paged_write/write_byte/read_byte/page_erase/chip_erase`; `src/serialupdi.c`: `serialupdi_initialize`, `serialupdi_enter_progmode`, `serialupdi_leave_progmode`, `serialupdi_unlock`, `serialupdi_write_userrow`, `serialupdi_decode_sib`; `src/updi_constants.h`; `src/updi_link.c`; `src/updi_readwrite.c`; `src/updi_nvm_v0.c`..`updi_nvm_v6.c`; `src/jtag3_private.h` XPRG constants) and Microchip official documentation: ATtiny1624/1626/1627 tinyAVR 2 Family data sheet section 31 UPDI (31.3.1 Principle of Operation: DATA/IDLE/BREAK/SYNCH/ACK frames; 31.3.2 Operation and 31.3.2.4 Direction Change; 31.3.3 Instruction Set; 31.3.7 System Information Block; 31.3.8 Enabling of Key Protected Interfaces; 31.5.3 Control A, 31.5.4 Control B, 31.5.5 ASI Key Status, 31.5.8 ASI System Control A, 31.5.9 ASI System Status) and Microchip *AVR Programming Adapter User Guide* section 2.4 UPDI (single-wire half-duplex pinout, external VCC, 12 V RESET/UPDI warning); family datasheets for AVR-DA/DB/DD, tinyAVR 0/1/2 and megaAVR 0 cover device-specific NVMCTRL/pin details. Independent implementation, no GPL code copied.

**Physical layer.** UPDI uses asynchronous 8E2 frames: start bit 0, 8 data bits LSB-first, one even-parity bit, two stop bits high (12 bit times per byte). The line idles high (>= 12 high bits), a BREAK is >= 12 low bit times, and every new instruction is preceded by a SYNCH byte `0x55`. The host bit-bangs open-drain signalling on DATA: it drives low for 0 and releases to input pull-up (with an external pull-up to target VDD recommended) for 1; target responses are driven by the target while the host releases the line. Default host bit time is `10 µs` (~100 kbaud) and is runtime-selectable with `XPRG_PARAM_UPDI_BIT_US` (`0xE3`, 4..100 µs; TX bit timing, RX sample timing, BREAK length of 16 bit times and the post-stop guard all scale), well inside the UPDI auto-baud range; the target locks to the SYNCH `0x55` edge pattern at any legal rate. The 300-baud-style double-BREAK recovery remains fixed at 40 ms low / 4 ms high / 100 ms gap. RX polls for the low start edge every 2 µs with a bounded **5 ms** timeout, samples data/parity/stop at bit centres, adds a half-bit guard after stop 2, returns `XPRG_ERR_TIMEOUT` if no start bit arrives and `XPRG_ERR_FAILED` on parity or stop-bit errors. ACK is byte `0x40`.

- **Initial BREAK/recovery:** ENTER sends one BREAK (16 low bit times + 2 high bits). Link initialization writes `STCS CTRLB(0x03) <- 0x08` (CCDETDIS), `STCS CTRLA(0x02) <- 0x80` (IBDLY), then reads `LDCS STATUSA(0x00)` and requires a nonzero value (UPDIREV). On timeout, zero or framing error it sends a 300-baud-style double BREAK (40 ms low, 4 ms high, 100 ms gap, 40 ms low, 4 ms high) and retries the initialization once.
- **Key/instruction bytes:** KEY sends SYNCH `0x55`, `KEY|KEY|64-bit = 0xE0`, then the 8 key bytes in reverse order (LSB-first): `NVMProg ` = `20 67 6F 72 50 4D 56 4E`, `NVMErase` = `65 73 61 72 45 4D 56 4E`, `NVMUs&te` = `65 74 26 73 55 4D 56 4E`. SIB request is SYNCH `0x55`, `KEY|SIB|32 bytes = 0xE6`, followed by 32 response bytes (no ACK). `LDCS` = `0x80|(reg&0x0F)` then 1 byte; `STCS` = `0xC0|(reg&0x0F)` plus value (no response). `LD`/`LDS`/`STS`/`ST`/`REPEAT` opcodes follow the UPDI Data Link set (`LDS 0x00|addr|size`, `STS 0x40|addr|size`, `LD 0x20|ptr|size`, `ST 0x60|ptr|size`, `LDCS 0x80`, `STCS 0xC0`, `REPEAT 0xA0|mode` + count-1, `KEY 0xE0|type`); each instruction starts with `0x55`.
- **Address/datalink width:** SIB NVM version `'0'` uses the 16-bit datalink (2-byte addresses; NVM v0 parts), versions `'2'`..`'6'` use the 24-bit datalink (3-byte addresses). `LDS`/`STS` use `ADDRESS_16=0x04`/`ADDRESS_24=0x08`; `ST PTR_ADDRESS` encodes pointer width with `DATA_16=0x01` (`0x69`) or `DATA_24=0x02` (`0x6A`). Direct `ST`/`STS` header waits for `0x40` ACK, then data byte(s), then a second `0x40` ACK.
- **Bulk access:** one-byte read uses direct `LDS`; multi-byte read sets the pointer (`ST PTR_ADDRESS`, ACK), optionally `REPEAT(len)` and streams via `LD PTR_INC DATA_8 (0x24)`. One/two-byte writes use direct `ST`; longer byte writes use pointer + `REPEAT` + `ST PTR_INC DATA_8 (0x64)` with an ACK after every data byte. Word writes (`ST PTR_INC DATA_16 0x65`) for >2 bytes use avrdude's RSD streaming: `STCS CTRLA <- 0x0E` (Response Signature Disable + guard time GTVAL=6), `REPEAT(words)`, `ST 0x65` plus data stream with no ACKs, then `STCS CTRLA <- 0x06` restoring RSD off/GTVAL=6; a single word uses direct `STS DATA_16` with two ACKs.
- **SIB and NVM version:** SIB format has an 8-byte Family_ID, then a 3-byte NVM field at bytes 8..10 containing `':'` followed by the NVM version character (`'0'`, `'2'`, `'3'`, `'4'`, `'5'`, `'6'`). The engine scans bytes 8..9 for `':'` and takes the next byte (same rule as avrdude `serialupdi_decode_sib`; cf. Microchip SIB Figure 31-19). Unknown/malformed SIB returns `XPRG_ERR_FAILED`; the version selects the datalink width and NVMCTRL commands below.
- **ENTER (`XPRG_CMD_ENTER_PROGMODE` in UPDI mode):** sets pins safe (GND low, VCC/CLK/RESET inputs, DATA released high); if the one-shot `12V_UPDI_ACTIVATION` flag was armed, applies the external-circuit 12 V HV-UPDI pulse for `UPDI_HV_PULSE_US` (shield: stock 4053 route to logical pin 4 `XPROG_PIN_RESET` + `VPP_CSENSE` fault check, bare: shared D39/D40 reset driver with sink off and high-Z release), waits 1 ms, then sends BREAK, runs link initialization (with double-BREAK fallback), releases RSTSYS if set (`STCS ASI_RESET_REQ 0x00`), reads SIB (32 bytes), parses NVM version, reads `ASI_SYS_STATUS (0x0B)`, and checks `LOCKSTATUS` (bit 0). If locked and `CHIP_ERASE_TO_ENTER` is not set, cleanup runs and returns **`XPRG_ERR_LOCKED`** with no active session. If locked with the one-shot flag, it writes the `NVMErase` key, requires `ASI_KEY_STATUS (0x07)` bit 3, pulses reset (`STCS ASI_RESET_REQ <- 0x59` then `0x00`), polls lock clear for up to 500 ms (`TIMEOUT` maps to `XPRG_ERR_LOCKED`), re-runs link init, then enters NVM programming. NVM programming first checks `ASI_SYS_STATUS.NVMPROG` (bit 3); if clear it pulses reset (`0x59`), writes `NVMProg ` key, requires `ASI_KEY_STATUS` bit 4, pulses reset (`0x59` then `0x00`), polls unlock (100 ms; timeout -> `XPRG_ERR_LOCKED`) and `NVMPROG` set (500 ms; timeout -> `XPRG_ERR_TIMEOUT`). Once NVM programming is active, ENTER reads the 3-byte signature at the table `sigBase` (`0x1100` for SIB NVM `'0'`/`'2'`/`'3'`, `0x1080` for `'4'`/`'5'`/`'6'`), looks it up and applies the row only when the row's expected NVM version equals the SIB version; mismatch or unknown signature leaves the host/default family-level values (including unset section geometry 0) in place. Success sets `progMode = STK_PROGMODE_UPDI`; every failure clears `progMode`/NVM version/selection/the one-shot flag and returns pins to safe inputs.
- **LEAVE (`XPRG_CMD_LEAVE_PROGMODE`):** if active, pulses reset (`0x59`, `0x00`), writes `STCS CTRLB <- 0x0C` (UPDIDIS|CCDETDIS), releases DATA/CLK/RESET/VCC to inputs (GND remains low on shield) and clears `progMode`/NVM version/ADDR24; if a 12 V HV-UPDI pulse was used this session the frontend HV path is released to high-Z/12 V off. Before ENTER or after a failed ENTER it is idempotent; it also clears any stale one-shot flags without pin activity. The chip-erase-to-enter and 12 V activation flags are consumed by ENTER and cleared on LEAVE/cleanup.
- **NVMCTRL register model:** controller registers are at `NVMCMD_ADDRX` (default `0x1000`): `CTRLA`/command at `+0x00`, status at `+0x02` (v0/v2), `+0x06` (v3/v4/v5) or `+0x07` (v6); error mask `0x04` (v0), `0x30` (v2), `0x70` (v3..v6); busy mask `0x03` (EEPROM/Flash busy). v0 fuse writes use `ADDRL +0x08`, `ADDRH +0x09`, `DATAL +0x06`. Polling is bounded to 500 reads and a 200 ms deadline (`XPRG_ERR_TIMEOUT`); a status error bit returns `XPRG_ERR_FAILED`. `NOCMD 0x00` is written after operations on v2..v6 (not v0).

**NVMCTRL versions and commands** (all SIB versions detect automatically; host configures page sizes/NVM base):

| SIB NVM | Parts / NVMCTRL style | Flash | EEPROM | User row | Fuses / lockbits | Erase specifics |
|---|---|---|---|---|---|---|
| `'0'` | tinyAVR 0/1, megaAVR 0; 16-bit datalink | page buffer clear `0x04`, word load, `WRITE_PAGE 0x01` (or `ERASE_WRITE_PAGE 0x03` when writeMode erase) | clear `0x04`, byte load, `ERASE_WRITE_PAGE 0x03` | EEPROM path | `ADDR/DATA` regs + `WRITE_FUSE 0x07` | `CHIP_ERASE 0x05`, `ERASE_EEPROM 0x06`, `ERASE_PAGE 0x02` (dummy write first) |
| `'2'` | 24-bit, word-oriented | direct word `FLASH_WRITE 0x02` | direct `EEPROM_ERASE_WRITE 0x13` | byte `FLASH_WRITE 0x02` | via EEPROM write | `CHIP_ERASE 0x20`, `EEPROM_ERASE 0x30`, `FLASH_PAGE_ERASE 0x08` (command first, then dummy write) |
| `'3'` | 24-bit, page-oriented | clear `0x0F`, word load, `PAGE_WRITE 0x04` (or `0x05` with erase) | clear `0x0F`, byte load, `EEPROM_PAGE_ERASE_WRITE 0x15` | page-buffer word path (`0x04`) | via EEPROM write | `CHIP_ERASE 0x20` then `NOCMD`, `EEPROM_PAGE_BUFFER_CLEAR 0x1F` then `NOCMD`; `EEPROM_ERASE 0x30`; flash page `0x08` dummy-first; EEPROM page `0x17` dummy-first |
| `'4'` | 24-bit, word-oriented | direct word `FLASH_WRITE 0x02` | direct `EEPROM_ERASE_WRITE 0x13` | byte `FLASH_WRITE 0x02` | via EEPROM write | as v2 (`0x20`/`0x30`/`0x08`), status `0x06` |
| `'5'` | 24-bit, page-oriented | as v3 (`0x0F`/`0x04`/`0x05`) | as v3 (`0x15`) | page-buffer word path (`0x04`) | via EEPROM write | as v3 (`0x20` + `0x1F` clear, `0x30`, `0x08` dummy-first, EEPROM page `0x17` dummy-first) |
| `'6'` | 24-bit, word-oriented | direct word `FLASH_WRITE 0x02` | direct `EEPROM_ERASE_WRITE 0x13` | byte `FLASH_WRITE 0x02` | via EEPROM write | as v2/v4 (`0x20`/`0x30`/`0x08`), status `0x07` |

For v0/v3/v5 flash pages larger than the 256-byte XPROG transfer limit (AVR-Dx-class 512-byte pages), avrdude sends consecutive 256-byte `WRITE_MEM` chunks with the same writeMode; the engine clears the page buffer only on the chunk whose offset in `FLPAGESIZE` is 0 and commits only when the chunk reaches/exceeds the page end (so a 512-byte page is loaded in two chunks and committed once). Flash writes require even length `<= FLPAGESIZE` (power-of-two page sizes; default 64); EEPROM writes require `1 <= len <= EEPPAGESIZE` (default 32, max 256).

**Firmware-emulated section geometry, CRC and section erase.** The UPDI NVMCTRL silicon has no native CRC or section-erase command (and CRCSCAN is a separate peripheral not exposed through the UPDI NVM interface). Section geometry comes from the six vendor `SET_PARAM` parameters `UPDI_APP_BASE`/`UPDI_APP_SIZE` (`0x18`/`0x19`), `UPDI_BOOT_BASE`/`UPDI_BOOT_SIZE` (`0x1A`/`0x1B`) and `UPDI_FLASH_BASE`/`UPDI_FLASH_SIZE` (`0x1C`/`0x1D`): all four-byte big-endian data-space byte ranges with exact body length 7 and default 0 (= unset). For table-covered parts ENTER populates all six from the device row (APP = flash minus `boot_section_size`, FLASH = full flash range), so zero `SET_PARAM` calls are needed; explicit host `SET_PARAM` values override individual fields, and unknown/unmatched parts start unset (0) as before. The app/boot/flash geometry split follows `avrdude.conf` memory blocks; hosts can still override it for custom layouts. The firmware emulates `XPRG_CMD_CRC` and `APP`/`BOOT` section erase through real UPDI data-space reads and normal UPDI NVM page-erase operations respectively; these are not fake registers. Geometry is validated at use **before any pin activity**: `size > 0`, `base < datalink_limit` and `size <= datalink_limit - base` (overflow-safe, with `datalink_limit = 0x10000` for the 16-bit v0 datalink and `0x1000000` for 24-bit v2..v6); section erase additionally requires `FLPAGESIZE` to be a power of two in `2..512` (covering tinyAVR 64, megaAVR 0 128 and AVR-Dx 512-byte pages) and `base` and `size` to be multiples of it. Unset/zero/overflowing/out-of-datalink geometry, invalid page sizes and unknown CRC types return `XPRG_ERR_FAILED` with no pin activity. Malformed SET_PARAM lengths return `XPRG_ERR_FAILED` with no partial mutation.

**XPROG UPDI command mapping:**

- **`READ_MEM` (`0x05`):** `[0x50,0x05,memType,addr_be32,len_be16]`, `len <= 256`, active UPDI session. `memType = SIB (8)` reads the 32-byte SIB and returns the requested slice (`addr + len <= 32`; full SIB is addr 0 len 32). Memory types `DATA (0)` and standard `APPL`/`BOOT`/`EEPROM`/`FUSE`/`LOCKBITS`/`USERSIG`/`FACTORY_CALIBRATION` (0..7) use direct data-space addressing at `addr` (host supplies the absolute memory-map offset). `len = 0` returns OK with no pin activity. `len = 1` uses direct `LDS`; `len > 1` uses pointer + `REPEAT(len)` + `LD PTR_INC`. Address bounds are checked against the 16/24-bit datalink width before pin activity. Response body is `[0x50,0x05,status,data...]`.
- **`WRITE_MEM` (`0x04`):** `[0x50,0x04,memType,writeMode,addr_be32,len_be16,data...]`, `1 <= len <= 256` and `10 + len <= frame body`, active UPDI session. `DATA (0)` writes direct data-space bytes; `APPL (1)`/`BOOT (2)` write flash pages (both map to the flash array; even length, `<= FLPAGESIZE`, writeMode bit 0 selects erase-write where supported); `EEPROM (3)` writes EEPROM with version-specific erase-write (len `<= EEPPAGESIZE`); `FUSE (4)`/`LOCKBITS (5)` write each byte through the version-specific fuse path; `USERSIG (6)` writes the user row (v0 EEPROM path, v3/v5 page-buffer word path, v2/v4/v6 byte flash-write path). `FACTORY_CALIBRATION` and `SIB` writes are rejected with `XPRG_ERR_FAILED` before pin activity; zero length and odd flash/userrow lengths (where word access applies) are rejected before activity.
- **`ERASE` (`0x03`):** `[0x50,0x03,eraseType,addr_be32]`, active UPDI session. Supported: `CHIP` (1), `APP_PAGE` (5), `BOOT_PAGE` (6, same flash page erase), `EEPROM` (4), `EEPROM_PAGE` (7, requires valid `EEPPAGESIZE`, v3/v5 use `0x17`, v0 uses dummy `0xFF` bytes + `ERASE_PAGE`, v2/v4/v6 use `EEPROM_ERASE_WRITE` of `0xFF` bytes), `USERSIG` (8; v0 page-buffer/EEPROM erase with `EEPPAGESIZE`, v2..v6 flash page erase). `APP` (2) and `BOOT` (3) section erases are **firmware-emulated**: the request address field is ignored (as on PDI), the host-supplied `UPDI_APP_*` or `UPDI_BOOT_*` geometry is validated against the datalink/page size, then the engine iterates the normal version-specific UPDI NVM page-erase operation once per flash page over `base..base+size` in ascending address order (v0: dummy write + `ERASE_PAGE 0x02`; v2/v4/v6: `FLASH_PAGE_ERASE 0x08` + dummy write; v3/v5: dummy write + `FLASH_PAGE_ERASE 0x08`), stopping on the first error and returning its XPROG status. Pages outside the geometry (including the other section) are untouched and no page writes are performed. `CONFIG` (9) remains `XPRG_ERR_FAILED` with no pin activity because UPDI NVMCTRL has no CONFIG section (that erase type is TPI-only) — a target hardware limitation, not a firmware shortcut; unknown erase types also return `XPRG_ERR_FAILED` with no pin activity.
- **`CRC` (`0x06`):** request `[0x50,0x06,crcType]` (body length >= 3), active UPDI session. UPDI NVMCTRL has no native CRC command; the firmware **emulates** `CRC` read-only through real UPDI data-space reads: `APP` (1) uses `UPDI_APP_BASE`/`UPDI_APP_SIZE`, `BOOT` (2) uses `UPDI_BOOT_BASE`/`UPDI_BOOT_SIZE`, `FLASH` (3) uses `UPDI_FLASH_BASE`/`UPDI_FLASH_SIZE`; unknown `crcType` values are rejected strictly with `XPRG_ERR_FAILED` with no pin activity (no PDI-style default mapping). Geometry is validated (non-zero size, within the active 16/24-bit datalink, overflow-safe) before any pin activity. The engine polls NVM status ready (bounded; busy -> `XPRG_ERR_TIMEOUT`, status error -> `XPRG_ERR_FAILED`), reads the section bytes in ascending address order via the normal UPDI data-space read path (`updiReadData`, 64-byte chunks within the <=256-byte transfer limit) and computes **CRC-16/CCITT-FALSE**: polynomial `0x1021`, initial value `0xFFFF`, no input/output reflection, xorout `0x0000` (standard check value for ASCII `"123456789"` is `0x29B1`). It issues no NVM commands and changes no page buffers. Response framing matches PDI/LUFA order: `[0x50, 0x06, XPRG_ERR_OK, c0, c1, c2]` with `c0 = 0x00` (CRC bits 23:16; the CRC is 16-bit), `c1 = crc & 0xFF` (low byte) and `c2 = crc >> 8` (high byte). Read/parity/stop/busy/timeout errors return the corresponding XPROG error with no response data and leave the UPDI session active.
- **Locked behaviour and HV-UPDI:** ENTER on a locked device without `CHIP_ERASE_TO_ENTER` returns `XPRG_ERR_LOCKED` and leaves `progMode = NONE`. The host can set `CHIP_ERASE_TO_ENTER=1` and re-issue ENTER to unlock by chip erase (the key flow erases flash/EEPROM/user row and clears the lock), then program normally; the flag is one-shot. `12V_UPDI_ACTIVATION=1` arms the one-shot 12 V HV-UPDI pulse (Microchip UPDI 12 V override of the RESET/UPDI pin; recommended 100 us..1 ms, default 500 us, `UPDI_HV_PULSE_US` 0x1E). The pulse is **never applied to the UPDI DATA pin**: shield routes the built-in 12 V switch through the 4053 to ZIF logical pin 4 (`XPROG_PIN_RESET`) and requires the external HV-UPDI protection adapter; bare reuses the shared all-MOSFET D39/D40 reset-driver output (`HVPP_Reset`) through the same external R_HV/R_DATA/clamp/pull-up adapter. Target VDD must be present and POR released before ENTER; a shield `VPP_CSENSE` fault aborts the pulse, cleans up and returns `XPRG_ERR_FAILED` with no UPDI frames sent. After tri-stating, UPDI stays in reset until the normal BREAK drives the line low and releases it (the standard enable sequence follows).

**Source and hardware caveats.** The firmware is host-tested only with the bit-level `FakeUpdiTarget` (no real-chip bring-up yet); `tools/xprog_pdi_smoke.py` is PDI-only and stock avrdude 8.3 cannot select XPROG over the firmware's serial `STK500_2` identity, so UPDI hardware checks currently require a custom/generic STK500v2/XPROG client (or a future read-only helper) in addition to the host tests. External target VCC (5 V or 3.3 V per part), external DATA pull-up and level-safe wiring for 3.3 V parts are mandatory (Mega 2560 I/O is 5 V only; use a TXS0108E-like auto-direction level shifter or equivalent for 3.3 V parts, a wiring requirement rather than a protocol limitation); never apply 12 V directly to the UPDI DATA pin. Remaining UPDI limitations are target-side facts: UPDI NVMCTRL has no native CONFIG section erase (TPI-only) and no native CRC/section-erase instruction (firmware-emulated over real UPDI reads/page erases with table-populated geometry, or host-supplied for unknown parts/overrides, as above). 12 V HV-UPDI activation is implemented in firmware and requires the documented external HV-UPDI pulse/protection adapter (shield ZIF pin 4 4053 route or bare D39/D40 reset-driver output through R_HV/R_DATA/clamp/pull-up); the hardware pulse is not host-bench-validated yet.

### JTAG — classic AVR and XMEGA through XPROG mode 1

`CMD_XPROG_SETMODE` mode `1` enables the JTAG engine (`src/targets/jtag_tap.*`, `jtag.*`, `classic_jtag.*`) on both frontends (`FrontendCaps.hasJtag = true`). JTAG uses four signals plus ground (shield logical ZIF pins 5 TCK/PF5, 6 TMS/PF6, 7 TDI/PF7, 8 TDO/PK0 input, 40 GND; bare D4 TCK/PG5, D5 TMS/PE3, D6 TDI/PH3, D7 TDO/PH4 input). Target VCC is never driven: shield logical VCC pin 1 and bare VCC placeholder 19 are forced input/no-op, and the target requires an external supply (3.3 V XMEGA, 5 V classic AVR). Wiring and level-safety rules are in [`hardware/jtag_adapter.md`](hardware/jtag_adapter.md) and [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md). **Required bias:** a 10 kΩ pull-up from target TDO to target VDD (TDO is tri-stated outside Shift-IR/Shift-DR and has no internal pull-up; without it standalone Mega JTAG IDCODE entry fails). Optional 10 kΩ pull-ups on TMS/TDI to target VDD; optional 10 kΩ pull-down on TCK to GND (not a pull-up). For 3.3 V XMEGA pull TDO to 3.3 V or the level-shifter 3.3 V side, never 5 V.

**Common TAP layer.** The bit-banged IEEE 1149.1 TAP uses `XPRG_PARAM_JTAG_HALF_US` as the TCK half-period (default 2 µs, ~250 kHz; 1..50 µs, rejected out of range with `XPRG_ERR_ILLEGAL_PARAM`), TCK idle low, TMS/TDI changed before the rising edge and TDO sampled at the rising edge. Every TAP operation (reset, IR/DR/stream scans, IDCODE, classic and XMEGA engines) uses the configured half-period. `ENTER` forces VCC input, GND low, drives TCK/TMS/TDI idle, leaves TDO input, holds TMS high for at least 5 TCK cycles plus one idle cycle (Test-Logic-Reset → Run-Test/Idle), then reads the default 32-bit IDCODE data register without loading IR (both AVR and XMEGA select IDCODE as the default instruction after TAP reset). The IDCODE must have LSB=1 and Atmel manufacturer ID `0x01F` in bits 11:1; otherwise `ENTER` releases the pins and returns `XPRG_ERR_FAILED` with `progMode = NONE`. The captured value is stored in `Session::jtagIdcode` and returned by vendor `XPRG_CMD_JTAG_GET_IDCODE`. `XPRG_PARAM_JTAG_VARIANT` selects the engine: default `2` = XMEGA (standard STK600 XPROG JTAG behavior used by avrdude `stk600_xprog_program_enable()` with `is_xmegajtag(p)`), `1` = classic AVR (host must send this parameter before `ENTER`). For XMEGA variant `2`, after the Atmel IDCODE validation the engine maps IDCODE part bits 27:12 (revision bits 31:28 ignored) to the shared XMEGA per-device table (`progDbFindXmegaByJtagPart`; 16 JTAG-flagged rows) and applies `NVMBASE`/`EEPPAGESIZE`/`FLPAGESIZE` with zero per-device `SET_PARAM` calls; host `SET_PARAM` overrides win, and an unknown Atmel IDCODE part keeps the host/default fallback. The XMEGA IDCODE part number is `DEVID1:DEVID2 = (sig[1] << 8) | sig[2]` (not byte-swapped; e.g. ATxmega128A1 sig `1E 97 4C` -> BSDL IDCODE part `0x974C`/IDCODE `0xX974C03F`, ATxmega128A1revD sig `1E 97 41` -> `0x9741`, ATxmega64A1 -> `0x964E`, ATxmega128A3 -> `0x9742`, ATxmega256A3 -> `0x9842`). On success `progMode = JTAG`.

**Multi-device scan chains.** `XPRG_PARAM_JTAG_CHAIN_LEN` (`0x0B`, default 1, 1..16) and `XPRG_PARAM_JTAG_CHAIN_POS` (`0x0C`, default 0) configure a chain of N devices in series. Position is counted from TDO: `pos = 0` is the device closest to TDO whose data is shifted out first, `pos = N-1` is closest to TDI. The invariant `0 <= pos < N` is enforced at `SET_PARAM` time (setting `chainLen <= chainPos` or `chainPos >= chainLen` returns `XPRG_ERR_ILLEGAL_PARAM` without changing state). Chain semantics for every TAP operation:
- TAP reset clocks all devices (five TMS-high cycles plus idle).
- IR scan clocks `4*N` bits: the target at `chainPos` receives the 4-bit instruction at TDI stream offset `4*pos`; every other device's 4-bit IR slice receives `BYPASS = 0xF`.
- A target DR scan of `W` bits clocks `W + (N-1)` bits total. Non-target devices are in BYPASS (1-bit DR). Target input data is placed in the TDI stream at offset `pos` and target captured data is extracted from the TDO stream at the same offset `pos` (the `pos` devices closer to TDO contribute `pos` leading bypass bits).
- Streaming virtual-page scans (`PROG_PAGELOAD`/`PROG_PAGEREAD`, classic page mode 1) are only valid when the target AVR is the **first device in the scan chain**, i.e. closest to TDI (`pos == N-1`), because its internal byte/page state machine starts on the first Shift-DR clock it receives (ATmega128 datasheet doc2467 pp. 306–307; standard IEEE 1149.1 chain order). For that first-in-chain case the firmware emits target TDI bits from stream index 0, clocks `targetBits + (N-1)` bits, and extracts target TDO at TDO offset `pos` (the `N-1` devices closer to TDO are in BYPASS and delay it by `pos` clocks). With `chainLen > 1` and `pos != N-1`, classic page-mode-1 flash `WRITE_MEM`/`READ_MEM` are rejected with `XPRG_ERR_FAILED` before pin activity; use page mode 2 (FDBR, separate 8-bit DR scans) or single-device operation.
- IDCODE read after TAP reset clocks `32*N` bits (all devices assumed to expose a 32-bit IDCODE after reset), extracts the target IDCODE at TDO offset `32*pos` and validates only that selected IDCODE as Atmel; other devices' IDCODE values are ignored.
- XMEGA 9-bit PDICOM frames and classic 15-bit `PROG_COMMANDS`/`PROG_ENABLE`/`AVR_RESET` scans pass through the same chain layer unchanged for N = 1 and at the configured offset for N > 1. Hosts should set chain parameters before `ENTER`.

**XMEGA JTAG (variant 2).** The 4-bit IR is loaded with `PDICOM = 0x7` (IDCODE is `0x3`, BYPASS `0xF`; LSB first). The PDICOM data register is the 9-bit PDI communication register: 8 data bits LSB-first plus one even-parity bit (bit 8 = XOR of the 8 data bits). Each DR scan exchanges one frame full-duplex on TDI/TDO; target TDO changes on falling TCK and is sampled on rising TCK. Special frames with inverted parity are `BREAK = 0xBB+P1` (frame `0x1BB`), `EMPTY = 0xEB+P1` (`0x1EB`, PDI in RX mode/no response pending) and `DELAY = 0xDB+P1` (`0x1DB`, target TX response not ready). `ENTER` loads IR=PDICOM, sends two BREAK frames to synchronize the PDI controller in RX mode, then runs the normal PDI-programming sequence: `STCS RESET (0x01) <- 0x59`, `STCS CTRL (0x02) <- 0x02` (guard time 32), `KEY (0xE0)` + key `FF 88 D8 CD 45 AB 89 12`, then `LDCS STATUS` (`NVMEN` bit 1) polling. Transmit frames carry command/operand bytes; after a load instruction the receive loop scans dummy `0x00` frames, retries `DELAY` frames up to 256 attempts/50 ms without retransmitting the instruction, returns `XPRG_ERR_FAILED` on `EMPTY` or parity/framing errors, and sends two BREAK frames to resynchronize on failure/timeout (`XPRG_ERR_TIMEOUT` after 50 ms). Because the PDI controller byte protocol is identical to the PDI physical layer, the shared `xmega_nvm` engine is reused over JTAG: `NVMBASE`/`EEPPAGESIZE` parameters, `READ_MEM`/`WRITE_MEM` for APPL/BOOT/EEPROM/FUSE/LOCKBITS/USERSIG (256-byte max), all PDI erase types (CHIP/APP/BOOT/EEPROM/APP_PAGE/BOOT_PAGE/EEPROM_PAGE/USERSIG), and `CRC` (APP/BOOT/FLASH with LUFA byte order) behave as documented in the PDI section above. `LEAVE` runs the bounded PDI reset-clear/NVM-ready sequence, resets the TAP and releases all JTAG pins (GND stays low, VCC input). Primary sources: XMEGA A/AU Manual sections 28/29 (doc8077 / Atmel-8331: JTAG IR/IDCODE/PDICOM, 9-bit frame format, special characters, timing, BREAK resync) and avrdude `stk500v2.c`.

**Classic AVR JTAG (variant 1).** Uses the 4-bit IR with AVR instructions `IDCODE = 0x1`, `PROG_ENABLE = 0x4`, `PROG_COMMANDS = 0x5`, `PROG_PAGELOAD = 0x6`, `PROG_PAGEREAD = 0x7`, `AVR_RESET = 0xC`, `BYPASS = 0xF` (LSB first). `ENTER` (after TAP reset/IDCODE validation) applies the generated classic JTAG table row matching IDCODE part number `idcode[27:12]` (`progDbApplyJtag`: flash page size, page mode, EEPROM page size, OCD revision, OCD register map, SPM PC and BSDL geometry/opcodes; explicit host `SET_PARAM` override bits win, unknown IDCODE leaves the host-supplied defaults and no table selection), then loads `AVR_RESET` with a 1-bit DR value 1 (holds the target in reset) and `PROG_ENABLE` with the 16-bit magic `0xA370`. `LEAVE` enters `PROG_COMMANDS`, issues the two NOP words `0x2300` and `0x3300`, clears `PROG_ENABLE` (`0x0000`, 16 bits), clears `AVR_RESET` (0, 1 bit), resets the TAP, releases the pins and clears the table selection. Programming commands use the 15-bit `PROG_COMMANDS` register (LSB first): `0x2300|cmd` enters a command (`0x02` flash read, `0x03` EEPROM read, `0x04` fuse/lock read, `0x08` signature/calibration read, `0x10` flash write, `0x11` EEPROM write, `0x20` lock write, `0x40` fuse write, `0x80` chip erase), `0x0B00|b`/`0x0700|b`/`0x0300|b` load address high/mid/low bytes, `0x1300|b` loads data low byte, and the four-word write trigger sequences are `0x3700,0x3500,0x3700,0x3700` (flash page / fuse high), `0x3300,0x3100,0x3300,0x3300` (EEPROM page / fuse low / lock) and `0x3B00,0x3900,0x3B00,0x3B00` (fuse extended). Completion polling scans the same instruction and waits for result bit 9 (`0x0200`) with a 50 ms deadline and 1000-attempt cap (`XPRG_ERR_TIMEOUT`). XPROG memory mapping:

- **`APPL` (1) — flash.** `WRITE_MEM` requires `writeMode` bit 1 (`XPRG_WRITE_MODE_WRITE`), nonzero `len <= pageSize`, `address` aligned to the configured `JTAG_PAGESIZE` (power of two 1..256; pre-enter default 256, table-filled from avrdude flash page_size for the detected IDCODE), pads the page to `pageSize` with `0xFF`, enters flash write (`0x2310`), loads the flash word address (`address >> 1`), selects `PROG_PAGELOAD`, loads the page, returns to `PROG_COMMANDS`, triggers the page write (`0x3700,0x3500,0x3700,0x3700`) and polls `0x3700`. `READ_MEM` rejects `len > pageSize` or a range crossing the page boundary; it loads flash read (`0x2302`) with the page base word address, selects `PROG_PAGEREAD`, reads and returns the requested slice from the page. Zero-length read returns OK without pin activity. Chip erase (below) is required before programming a page.
  - **Page mode 1 (default, `XPRG_PARAM_JTAG_PAGE_MODE=1`) — ATmega128/64/32/16/162-class virtual page registers.** `PROG_PAGELOAD` is one continuous DR scan of `pageSize*8` bits (LSB-first byte stream); `PROG_PAGEREAD` is one continuous scan of `pageSize*8 + 8` bits where the first 8 bits are ignored (virtual page-read register latency, ATmega128 datasheet Table 130). Per doc2467 pp. 306–307 these virtual registers can only be used when the AVR is the **first device in the scan chain (closest to TDI, `chainPos == chainLen-1`)**; the firmware rejects mode-1 `WRITE_MEM`/`READ_MEM` with `XPRG_ERR_FAILED` before pin activity for any other chain position, while first-in-chain streaming emits the page bits from stream index 0 and extracts TDO at offset `chainPos`. The built-in classic JTAG table classifies ATmega16/16A/32/32A/64/64A/128/128A/S128/162 and ATmega324PB as mode 1 (datasheet virtual flash page registers), so mode 1 is selected automatically for these IDCODEs.
  - **Page mode 2 (`XPRG_PARAM_JTAG_PAGE_MODE=2`) — ATmega16U4/32U4/AT90USB-class 8-bit Flash Data Byte Register (FDBR).** `PROG_PAGELOAD` selects the 8-bit Flash Data Byte Register; the host performs one separate 8-bit DR scan per page byte (`jtagDrScan 8` through Update-DR), shifting the padded page low byte first, high byte next, LSB first. Each Update-DR copies the byte into the temporary register and initiates the page-buffer load; the target automatically alternates low/high bytes starting with the low byte and pre-increments PC before each low byte except the first. A normal 8-bit scan gives 13 TCK cycles between Update-DR states, satisfying the datasheet minimum of 11 TCK cycles. For `PROG_PAGEREAD`, each Capture-DR captures the selected Flash byte immediately (no 8-bit latency); the target alternates low/high bytes starting with low and post-increments PC after each high byte. The host scans `offset + len` separate 8-bit DR scans from the page base (PCWORD = 0) and returns bytes at `offset..offset+len-1`, so odd start offsets and unaligned lengths work. The built-in table selects mode 2 for all remaining tabulated classic JTAG parts (AT90CAN/USB, ATmega164A/P/324A/P/644/644A/P/1284/P, ATmega165/169/325/329/645/649 families, ATmega16U4/32U4, ATmega640/1280/2560, ATmega1281/2561, ATmega406, ATmega128RFA1 and ATmega64/128/256/644/1284/2564RFR2), citing the primary datasheet per group in `tools/classic_jtag_bsdl.json`; host `JTAG_PAGE_MODE` still overrides the table value.
- **`EEPROM` (3).** `WRITE_MEM` requires the WRITE bit; chunks the data on `EEPPAGESIZE` boundaries (pre-enter default 32, table-filled from avrdude EEPROM page_size for the detected IDCODE, max 256), loads `0x0700|addrHigh`, `0x0300|addrLow`, `0x1300|data` and latches each byte with `0x3700,0x7700,0x3700`, then writes the EEPROM page with `0x3300,0x3100,0x3300,0x3300` and polls `0x3300`. `READ_MEM` reads each byte with `0x2303`, address load, `0x3300|low`, `0x3200`, then reads result via `0x3300` (low byte).
- **`FUSE` (4).** Address 0 = low fuse, 1 = high fuse, 2 = extended fuse (`address + len <= 3`). Write enters `0x2340`, loads data with `0x1300|value`, writes low with `0x3300,0x3100,0x3300,0x3300` (poll `0x3300`), high with `0x3700,0x3500,0x3700,0x3700` (poll `0x3700`) or extended with `0x3B00,0x3900,0x3B00,0x3B00` (poll `0x3B00`). Read enters `0x2304` and uses low: `0x3200` → read `0x3300`; high: `0x3E00` → read `0x3F00`; extended: `0x3A00` → read `0x3B00` (low byte of result).
- **`LOCKBITS` (5).** Address 0, `len = 1`. Write enters `0x2320`, loads `0x1300 | value | 0xC0`, writes with `0x3300,0x3100,0x3300,0x3300` and polls `0x3300`. Read enters `0x2304`, `0x3600`, reads result via `0x3700`.
- **`FACTORY_CALIBRATION` (7, read-only).** Classic extension address map: addresses `0..2` are the three signature bytes (`0x2308`, load address `0x0300|addr`, `0x3200`, read `0x3300`); address `0x100` is the calibration/OSCCAL byte (`0x2308`, load address 0, `0x3600`, read `0x3700`). Writes are rejected with `XPRG_ERR_FAILED` before pin activity.
- **`ERASE`.** Classic JTAG supports only `XPRG_ERASE_CHIP` (`1`): `PROG_COMMANDS` words `0x2380`, `0x3180`, `0x3380`, `0x3380`, then poll `0x3380` until result bit 9 is set (erases flash and EEPROM and resets lock bits; fuses are unaffected). Other erase types return `XPRG_ERR_FAILED`. Classic has no CRC command (`XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`).

Classic AVR `WRITE_MEM` rejects zero length, wrong memory types, missing WRITE bit, unaligned flash pages, out-of-range fuse/lock addresses and oversized lengths before pin activity; `READ_MEM` validates memory type/ranges similarly. Primary sources: ATmega128 datasheet (doc2467) "Programming Via the JTAG Interface" Table 130 (JTAG programming instruction set, virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` registers and first-8-bits read latency, entering/leaving programming mode, chip erase/flash/EEPROM/fuse/lock/signature/calibration sequences); ATmega16U4/32U4 datasheet (doc7766F) §28.9.5 `PROG_PAGELOAD`, §28.9.6 `PROG_PAGEREAD`, §28.9.11 "Flash Data Byte Register" and §28.9.16/28.9.17 programming/reading algorithms (8-bit Flash Data Byte Register, Update-DR/Capture-DR per byte, low/high alternation, 11 TCK cycles between Update-DR states); AT90USB-class parts use the same FDBR scheme; and avrdude git `src/avrftdi.c` (`avrftdi_jtag_*`, `avrftdi_jtag_paged_write`/`avrftdi_jtag_paged_read` 8-bit FDBR byte scans; lines 1331-1341 note that avrftdi's FDBR sequence is not for older ATmega128/64/32/16/162-style parts) / `src/avrftdi_private.h` JTAG opcodes. The host selects mode 1 for virtual-page-register parts and mode 2 for FDBR parts; the built-in classic JTAG table fills the correct mode and page size automatically at ENTER (host `SET_PARAM` still overrides), and the firmware does not claim either mode works for the other class. Primary source per part/group for the generated table (BSR/IR/opcodes, IDCODE part numbers and page-mode classification) is recorded in `tools/classic_jtag_bsdl.json`.

#### Classic AVR JTAG boundary scan (vendor extension v1, `0x30`–`0x34`)

The classic AVR JTAG mode also implements complete IEEE 1149.1 boundary scan
over the same TAP pins, using vendor subcommands in `XPROG_MODE_JTAG` framing
(`[0x50, subcmd, ...]` request, `[0x50, subcmd, status, data...]` response).
Boundary scan is a separate session from JTAG programming/OCD: `BS_ENTER`
requires `progMode == STK_PROGMODE_NONE` and no active OCD session, and
`ENTER_PROGMODE` is rejected while a boundary-scan session is active. It works
on both frontends with the shared `XPRG_PARAM_JTAG_CHAIN_LEN`/`_POS` chain
configuration and `XPRG_PARAM_JTAG_HALF_US` TCK timing. All configuration and
request shapes are validated before any pin is driven; on IDCODE/config
failure the pins are released to inputs and `progMode` stays `NONE`.

BSDL/chain metadata is supplied with `SET_PARAM`:

| Param | Name | Payload / validation | Default |
|---|---|---|---|
| `0x30` | `JTAG_BSDL_IR_LEN` | 1 byte, `1..32`; values other than 4 are rejected while `JTAG_CHAIN_LEN > 1` (multi-device chains use the 4-bit AVR IR/BYPASS convention); sets the host-override bit | `4` (table value applied by IDCODE) |
| `0x31` | `JTAG_BSDL_BSR_LEN` | 2 bytes BE, `0..1024` bits; `0` = resolve from the built-in table selected by PART/IDCODE; sets the host-override bit | `0` (table value applied by IDCODE) |
| `0x32` | `JTAG_BSDL_OPCODE` | 1 byte instruction class `0..5` + 4 bytes BE opcode; opcode must fit the configured IR length; sets the host-override valid bit | AVR public opcodes for classes 0/1/2/3/5 from the table; USERCODE host-supplied |
| `0x33` | `JTAG_BSDL_PART` | 1 byte: `0` = auto IDCODE, `1` = expect ATmega128, `2` = expect ATmega16 | `0` |

Instruction classes for `LOAD_IR`/`OPCODE`: `0` EXTEST (`0x0`), `1` IDCODE
(`0x1`), `2` SAMPLE/PRELOAD (`0x2`), `3` BYPASS (`0xF`), `4` USERCODE
(**not defined by the cited AVR BSDL/datasheet sources**, so it stays
host-supplied via `JTAG_BSDL_OPCODE`), `5` AVR_RESET (`0xC`). HIGHZ is not
implemented by AVR silicon (ATmega128 datasheet §"IEEE 1149.1 (JTAG)
Boundary-scan" lists EXTEST/IDCODE/SAMPLE_PRELOAD/AVR_RESET/BYPASS and notes
AVR_RESET tri-states pins). The built-in classic JTAG table covers all 55
unique signatures / 81 avrdude `PM_JTAG` classic parts; 54 rows / 80 parts
supply BSR length, 4-bit IR length and public opcodes (valid mask `0x2F`) from
the cited primary BSDL/datasheet manifest `tools/classic_jtag_bsdl.json`: e.g. ATmega128
(IDCODE part `0x9702`) = **205 bits** (ATmega128 datasheet doc2467 Table 106,
bits 0..204), ATmega64/64A (`0x9602`) = 205, ATmega16/16A (`0x9403`) and
ATmega32/32A (`0x9502`) = **141 bits** (ATmega16/atmega32 BSDL and FreeICE
JAM `scanlen = 141`), ATmega162 (`0x9404`) = 106, AT90CAN32/64/128 = 201,
ATmega164/324/644/1284 family = 57, ATmega324PB = 59, 64-pin
ATmega165/169/325/329/645/649 family = 198, their 100-pin `*0` variants = 243,
ATmega16U4/32U4 and AT90USB64/128 = 89, ATmega640/1280/2560 = 165,
ATmega1281/2561 = 101 and ATmega128RFA1/RFR2 = 72. ATmega406
(`0x9507`) row carries `bs_bsr_bits = 0`: the cited ATmega406 datasheet 2548F
§26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no boundary-scan
chain/BSDL (repo-cited, not independently re-checked), so `BS_ENTER` fails
cleanly with `XPRG_ERR_ILLEGAL_PARAM` unless the host supplies
`JTAG_BSDL_BSR_LEN`.
Boundary-scan data is shifted raw, LSB-first; mapping a shifted bit to a
device pin comes from the device BSDL, which the firmware does not embed.

| Subcmd | Name | Request | Response data | Behavior |
|---|---|---|---|---|
| `0x30` | `BS_ENTER` | length 0 | none | Validates config (`progMode == NONE`, no active OCD, IR/BSR/opcode bounds), clears any previous table selection, enters TAP pins, resets TAP, reads IDCODE and requires an Atmel IDCODE (`bit0=1`, manufacturer `0x01F`). With `PART=1/2` the IDCODE part number bits 27..12 must match `0x9702`/`0x9403`. On a valid IDCODE the matching classic JTAG table row is applied (`progDbApplyJtag`, host `SET_PARAM` override bits retained) so BSR length, IR length and opcodes are filled with zero per-device `SET_PARAM` traffic; `GET_DEVICE` (kind 4) reports the selected row while `jtagBsActive` is set even though `progMode == NONE`. BSR length then resolves in order: explicit host `BSR_LEN` (or other host override) > table/IDCODE entry; no match with `BSR_LEN=0` (e.g. ATmega406 or an untabulated IDCODE) returns `XPRG_ERR_ILLEGAL_PARAM` and releases the pins. |
| `0x31` | `BS_LOAD_IR` | 1 byte: instruction class `0..5` | none | Active session only. Rejects classes whose opcode was not supplied (`USERCODE` by default) with `XPRG_ERR_ILLEGAL_PARAM`. Loads the class opcode (masked to the IR length) through the chain-aware IR scan. |
| `0x32` | `BS_SCAN_DR` | 2 bytes BE `bits` (`1..1024`) + `ceil(bits/8)` TDI bytes, LSB-first | `ceil(bits/8)` TDO bytes, LSB-first, unused upper bits zero | Active session only. Shifts exactly `bits` through the currently selected DR (IDCODE 32, BYPASS 1, boundary length, USERCODE 32, or any raw width up to 1024); in a chain of N devices, other devices add N-1 BYPASS bits and the target window is extracted at `chainPos`. Wrong byte count -> `XPRG_ERR_FAILED`; `bits` out of range -> `XPRG_ERR_ILLEGAL_PARAM`. |
| `0x33` | `BS_SCAN_IR` | `ceil(IR_LEN/8)` TDI bytes, LSB-first | same count TDO bytes, LSB-first, unused upper bits zero | Active session only. Raw IR scan of the configured IR length (1..32 single device; 4-bit only with chains, other devices loaded with BYPASS `0xF`), returning the captured IR bits (in practice bit 0 = 1 from Capture-IR). |
| `0x34` | `BS_LEAVE` | length 0 | none | Idempotent and pin-silent if no boundary session is active; otherwise TAP reset, release all JTAG pins (ground stays low, VCC input/high-Z) and clear the table selection. |

Successful `BS_ENTER`/`BS_SCAN_DR`/`BS_SCAN_IR` responses carry the requested
data after the status byte; all other responses are `[0x50, subcmd, status]`.
A boundary-scan session and a classic programming/OCD session cannot overlap;
after `BS_LEAVE` the same pins can be used for programming, OCD, or another
boundary session.

#### Classic AVR JTAG OCD debugger (vendor extension v1, `0x40`–`0x4F`)

The classic AVR JTAG TAP exposes on-chip debug through the AVR private JTAG
instructions `0x08` Force Break, `0x09` Run, `0x0A` Execute AVR Instruction,
`0x0B` Access OCD Registers and `0x0C` AVR_RESET (4-bit IR). This firmware
implements the complete debugger surface built on those instructions: attach,
halt/run/single-step/reset, word PC read/write, the four hardware comparators
(two program, two data/range) with change-of-flow/step/software-BREAK stop
causes, raw OCD register access, one-word instruction execution, and data
space/SRAM/CPU-register/EEPROM memory access through AVR instructions plus
OCDR, and direct IR `0x0A` flash-word reads. It is selected with
`XPROG_MODE_JTAG` (mode 1) and `XPRG_PARAM_JTAG_VARIANT=1`;
`XPRG_MODE_JTAG` variant `2` (XMEGA) returns `XPRG_ERR_FAILED`.

**OCD revision profiles (1..4).** The engine is generic and keyed only by
the OCD revision number (`ProgJtagDevice::ocdRev`, generated from the vendored
avrdude/ATDF `ocdrev` metadata; host override `JTAG_OCD_REVISION` `0x2D`),
with no device-name or part-number branches. The classic JTAG table row is
resolved and applied **immediately after Atmel IDCODE validation and before
any Force Break/OCD-register/PC wire operation** at `OCD_ENTER`; explicit
host `SET_PARAM` overrides always win. An unknown IDCODE with no valid
explicit revision override fails cleanly (pins released, no table selection,
no revision-2 assumption). Revision is never derived from IDCODE silicon
version bits or flash size.

| Profile | IR `0x0A` execute / field | PC field | Flash read | PC write | BCR idle / step | Software BREAK | Evidence |
|---|---|---|---|---|---|---|---|
| 1 | 16-bit opcode, exact RTI cycle counts (rev2-like) | 16-bit; PC+1 bias after stop | 32-bit two-scan pipeline, high half `0x0000`, low half word address | `LDI Z=PC-2`, `IJMP`, restore Z | rev2-like (no implicit upper bits; step `0x2000`) | rejected by `EXEC_INSTR`; running `BREAK` does not stop (ATmega128[A] cannot use `BREAK` software breakpoints) | experimental, rev2-like; **no hardware validation** |
| 2 | 16-bit opcode, exact RTI cycle counts | 16-bit; PC+1 bias after stop | 32-bit two-scan pipeline, high half `0x0000`, low half word address | `LDI Z=PC-2`, `IJMP`, restore Z | rev2-validated bits (no implicit upper bits; step `0x2000` + timers) | supported | **hardware-validated on ATmega64A** |
| 3 | 32-bit: opcode bits 31..16, field bits 15..0 | 16-bit; PC+1 at stop; PC write ends with field = PC | two IR `0x0A` scans with nonzero field; word 0 via flash-size-in-words alias | `Z=PC-11`, `LDI r31/r30`, `WDR`, `LDI r16`+`OUT EIND`, `EIJMP`, then 5 restore instructions | idle `0xC000`; keep mask `0x9FFC`; step `0xA000` | supported | OpenMUPP rev3 hardware evidence; this firmware is host-model-tested only |
| 4 | 38-bit: opcode bits 37..22, field bits 21..0 | 22-bit field; same OpenMUPP rules | two IR `0x0A` scans; full 22-bit flash-word addresses | same rev3 sequence over the 22-bit field mask | idle `0xC000`; keep mask `0x9FFC`; step `0xA000` | supported | OpenMUPP rev4 hardware evidence; this firmware is host-model-tested only |

Only revision 2 has firmware bench evidence (ATmega64A, see
`docs/hardware/atmega64a_jtag_validation.md`). Revision 1 is an experimental
rev2-like profile, and revisions 3/4 follow the OpenMUPP reference sequences
with strict host fake-model tests.

**OCD register wire protocol (IR `0x0B`).** The DR is 21 bits LSB-first:
bit 20 = RW (`1` write, `0` read), bits 19..16 = register address, bits
15..0 = data. A write is one 21-bit scan with RW=1. A read is two 21-bit
scans: the first sends the read command (register in bits 19..16, bit 20=0);
each scan returns the result of the scan before it, so the second scan
returns `register << 16 | data` in TDO and the engine validates the register
echo. After reading register `0xC` (OCDR) the second scan uses register 0 so
a pending OCDR read is not left armed (the firmware never emits the
AVR-Studio-style 5-bit read latch). Register map: `0x0` PSB0 comparator,
`0x1` PSB1 comparator, `0x2` PDMSB (X comparator / PDSB range mask), `0x3`
PDSB (Y comparator), `0x4..0x7` rev4-only breakpoint address bits 23..16 for
regs 0..3 (writes store the low byte; reads return `0x00xx`; rev1..3 have no
such registers and read 0), `0x8` BCR (Break Control Register), `0x9` BSR
(Break Status Register), `0xC` OCDR (readback high byte of the last
`out OCDR`), `0xD` Control/Status (bit 2 stopped, bit 4 OCDR full, bit 15
`EN_OCDR` on rev1/2 writes). All non-execute OCD scans stay in
Update-DR/Update-IR, so no Run-Test/Idle TCK is clocked. Raw
`READ_OCD_REG`/`WRITE_OCD_REG` expose this 16-bit register interface directly
(register address 0..0xF).

**Revision 1/2 execution and PC handling.** IR `0x0A` selects a 16-bit
instruction-execute DR; the opcode occupies TDI bits 15..0 and TDO bits
15..0 return the PC field. The core executes the queued opcode during
Run-Test/Idle TCK cycles using the exact AVR cycle count: 1-cycle
LDI/MOV/OUT/IN, 2-cycle LD/ST/ADIW/IJMP, 4-cycle SPM. The firmware supplies
the exact cycle count and keeps all other scans in Update-xR; extra RTI
clocks after completion would advance the stopped PC by one word. A rev1/2
PC write uses only one-word instructions: `LDI r31`, `LDI r30`, 2-cycle
`IJMP` to `PC-2`, then `LDI r31/r30` to restore Z and land at the requested
16-bit word PC (no 2-word `JMP` path). PC read performs a 32-bit IR `0x0A`
scan with TDI `0xFFFF0000`; the low 16 TDO bits are the word PC field.
After a RUN/breakpoint/step/Force Break stop this field is architectural
PC+1; the firmware tracks the bias and debugger PC writes clear it. This was
verified on ATmega64A hardware: single-step from word `0x100` reports
`0x101`, then `0x102`, etc., with context reads not shifting PC. On rev1/2,
flash is read directly through two 32-bit IR `0x0A` scans with high half
`0x0000` and low half word address: TDO bits 31..16 return the previous
scan's flash word and bits 15..0 the PC field; `0xFFFF0000` stays reserved
for the PC read. Injected `LPM`/`ELPM` is never used for flash reads.

**Revision 3/4 execution, PC field and flash reads (OpenMUPP).** IR `0x0A`
selects a 32-bit (rev3: opcode bits 31..16, field bits 15..0) or 38-bit
(rev4: opcode bits 37..22, field bits 21..0) DR. A field of 0 executes the
16-bit opcode in Run-Test/Idle: exactly one RTI TCK executes one injected
instruction and the next scan leaves RTI; all other scans stay
Update-DR/Update-IR. At a stop the first IR `0x0A` scan's PC field is PC+1;
each injected instruction adds 2 to the PC field; every extra RTI TCK of the
stopped core also drifts the PC field by +2 (so TAP hygiene is critical).
`READ_PC` uses one nonzero-field IR `0x0A` scan (staying in Update-DR) to
return the raw field, then applies the tracked stop bias (PC = field-1 after
stop) or exact field after a PC write; if the core was already stopped on
attach, the two RTI clocks of the IDCODE/first-register attach scans are
compensated (4 field units). A rev3/4 PC write follows OpenMUPP exactly:
`Z = (PC - 11) & fieldMask`, `LDI r31`, `LDI r30`, `WDR`, `LDI r16` +
`OUT EIND (0x3C)`, `EIJMP`, then the five restore instructions `LDI r31`,
`LDI r30`, `LDI r16` + `OUT EIND`, `LDI r16`; the five instructions after
`EIJMP` add 10 to `Z+1` so the final PC field equals the target word PC and
the core starts at the PC field on RUN/STEP. Before every rev3/4
RUN/STEP/flash-SPM writeback the engine re-writes the cached architectural
PC (normalizing attach compensation and injected-instruction field drift);
the context save/restore also preserves EIND.

Rev3/4 flash reads use two IR `0x0A` scans per word, both ending in
Update-DR. Scan 1 sends a nonzero field equal to the word address (word 0 is
sent as the flash size in words because field 0 executes) with instruction
bits `0xFFFF`; its TDO field is the current PC field. Scan 2 sends the
captured PC field (or the address again if it is 0) and returns the requested
word in the high 16 TDO instruction bits. No instruction executes and no PC
field drift occurs; injected `LPM`/`ELPM` is never used (on rev3 an injected
`LPM` reads a byte of its own opcode, OpenMUPP hardware test). Rev3 has a
16-bit field: word addresses above `0xFFFF` cannot be read, and a 128 KiB
rev3 part (64K words) cannot represent its word-0 alias `0x10000` — those
reads fail cleanly before pin activity (OpenMUPP issue #105, unverified
upstream). Rev3/4 flash reads are range-checked against the table flash size
and reject out-of-range addresses instead of silently aliasing; rev4 uses
the full 22-bit word address and does not truncate words above `0xFFFF`.
Known OpenMUPP issue #123 (stop on the last flash word wraps the PC field)
remains an upstream limitation; the 22-bit PC field wrap is handled modulo
the field mask.

The vendor XPROG extension's PC/status fields remain 16-bit (`uint16_t`) for
all profiles, so on >64K-word parts (rev4 ATmega2560/2561/256RFR2/2564RFR2)
the top boot page cannot be addressed through the 16-bit PC/SPM_PC API and
the table keeps `JTAG_SPM_PC = 0` so debug flash writes fail cleanly; rev4
flash reads still address the full 22-bit flash word range. BCR bit 14 is
recorded by FreeICE (rev2 traces) as a break PC-read offset selector (+4/+2,
repo-cited measurement, not independently re-verified); OpenMUPP treats BCR
bits 15/14 as opaque upper bits written by the reference debugger (idle
`0xC000`, step `0xA000`, keep mask `0x9FFC`).

**Break Control Register (`0x8`) and Break Status Register (`0x9`).**

| BCR bit | Mask | Meaning |
|---|---|---|
| 15 | `0x8000` | `RUNTIMER` on rev1/2 (timers run while stopped; debug flag `XPRG_JTAG_FLAG_TIMERS`). Rev3/4 OpenMUPP writes it as part of the opaque idle/step upper bits (idle `0xC000`, step `0xA000`). |
| 14 | `0x4000` | Recorded by FreeICE (rev2 traces) as break PC-read offset selector (`+4` vs `+2`, repo-cited measurement, not independently re-verified). Rev3/4 OpenMUPP: opaque upper bit written by the reference debugger (set in idle, cleared for step; preserved via keep mask `0x9FFC`), not a PC-width selector. |
| 13 | `0x2000` | `EN_STEP`: single-step mode |
| 12 | `0x1000` | `EN_FLOW`: break on change of program flow (debug flag `XPRG_JTAG_FLAG_FLOW`) |
| 11 | `0x0800` | `EN_PSB0` comparator enable |
| 10 | `0x0400` | `EN_PSB1` comparator enable |
| 9 | `0x0200` | `BMASK`: PDMSB holds the PDSB range mask |
| 8 | `0x0100` | `EN_PDMSB` comparator X enable |
| 7 | `0x0080` | `EN_PDSB` comparator Y enable |
| 6:5 | `0x0060` | PDMSB mode: `00` data read, `01` data write, `10` data access, `11` program |
| 4:3 | `0x0018` | PDSB mode: same encoding |

| BSR bit | Mask | Stop cause (`XPRG_JTAG_CAUSE_*`) |
|---|---|---|
| 0 | `0x0001` | AVR `BREAK` opcode `0x9598` -> `SW_BREAK` (1) |
| 1 | `0x0002` | Force Break instruction `0x08` -> `FORCE` (6) |
| 2 | `0x0004` | PDMSB (X) comparator match -> `HWBP` (2) |
| 3 | `0x0008` | PDSB (Y) comparator match -> `HWBP` (2) |
| 4 | `0x0010` | PSB1 comparator match -> `HWBP` (2) |
| 5 | `0x0020` | PSB0 comparator match -> `HWBP` (2) |
| 6 | `0x0040` | change-of-flow break -> `FLOW` (5) |
| 7 | `0x0080` | single-step break -> `STEP` (4) |

Cause priority when decoding BSR: software BREAK, then any comparator bit,
then step, then flow, then Force Break, else the command-specific fallback
(`STOP` for normal runs, `FORCE` for halt). Hardware comparator roles
(ATmega128 datasheet §"On-chip Debug System" pp. 249–250, AVR060 pp. 14–15):
PSB0/PSB1 are program-address (word PC) breakpoints; PDMSB (X) and PDSB (Y)
are data-address comparators programmable as read, write, access
(read-or-write) or program break. When `BCR.BMASK` is set, PDMSB instead
holds the mask for a PDSB range comparison, so **range mode on PDSB is
mutually exclusive with using PDMSB as an independent comparator** (the
firmware rejects enabling slot 2 while slot 3 is in a range mode, and rejects
range modes on slot 3 while slot 2 is enabled).

**Status record.** Control commands return a 4-byte record
`[state, cause, pc_hi, pc_lo]`: `state` = `0` STOPPED or `1` RUNNING;
`cause` = `0` STOP, `1` SW_BREAK, `2` HWBP, `3` RESET, `4` STEP, `5` FLOW,
`6` FORCE; `pc` = cached 16-bit big-endian word PC (refreshed on attach,
stop events, reset, PC read/write and `EXEC_INSTR`; the wire PC field is
16 bits on rev1..3 and 22 bits on rev4, but the vendor status/PC API remains
16-bit). Debug flags are a bitmask: `0x01` TIMERS (`BCR.RUNTIMER`), `0x02`
FLOW (`BCR.EN_FLOW`); unknown bits are rejected with
`XPRG_ERR_ILLEGAL_PARAM`. All `wait_ms` fields are 16-bit big-endian
milliseconds `0..60000`, where `0` means "return immediately without
polling" (except `HALT`, which has its own 1000 ms timeout; profile stop
timeouts are 1000 ms halt, 2000 ms step and 1000 ms reset, adequate for
~70 ms FORCE_BREAK and ~140 ms step at 200 kHz). Stop polling is BSR-based
on rev1/2 (bench-validated rev2) and Control/Status bit 2 + BSR cause on
rev3/4 (OpenMUPP), always in Update-xR scans without RTI clocks.

**OCD configuration parameters (`SET_PARAM`).** Classic AVR I/O addresses
are 0..0x3F. For all 55 tabulated classic JTAG signatures (81 avrdude parts)
the firmware fills these fields automatically at `OCD_ENTER` from the row
selected by IDCODE (`progDbApplyJtag`), so no per-device `SET_PARAM` is
needed: OCDR (`idr` = 0x22 on ATmega128/64 vs 0x31 on most others), SREG/SP,
SPL/SPH, SPMCSR (low-I/O register number via `OUT`, or the extended
data-space address e.g. 0x68 on ATmega64/128 written with one-word
`LDI r27/r26` + `ST X,r16`, never 2-word `STS`), RAMPZ, EEARH/EEARL/EECR/EEDR,
SPM PC (top flash page word address; 0 for >128 KiB flash parts because the
vendor XPROG PC/status/SPM_PC API is 16-bit and the >64K-word top boot page
cannot be addressed through it — see "OCD revision profiles" above), the
EEPROM page size, and the OCD revision (`ocdRev`, from avrdude/ATDF
`ocdrev`). Explicit host `SET_PARAM` values set the corresponding override
bit and always win; an explicit `JTAG_SPMCSR_ADDR` clears any tabulated
extended-data address. For an unknown Atmel IDCODE the classic JTAG table
selection stays empty, but `OCD_ENTER` additionally requires an explicit
valid `JTAG_OCD_REVISION` override (`1..4`) or fails cleanly before any wire
operation; classic programming/BSDL unknown fallback is unchanged. Invalid
values return `XPRG_ERR_ILLEGAL_PARAM`, wrong lengths `XPRG_ERR_FAILED`:

| Param | Name | Payload / validation | Pre-enter default / table-filled |
|---|---|---|---|
| `0x20` | `JTAG_OCDR_ADDR` | 1 byte I/O addr `0..0x3F`; `0` = unset (required for all CPU/memory access) | `0`; table `idr` (e.g. 0x22 ATmega64/ATmega128, 0x31 ATmega16/32/328-class) |
| `0x21` | `JTAG_SREG_ADDR` | 1 byte I/O addr `1..0x3F` | `0x3F`; table 0x3F |
| `0x22` | `JTAG_SPL_ADDR` | 1 byte I/O addr `1..0x3F` | `0x3D`; table 0x3D |
| `0x23` | `JTAG_SPH_ADDR` | 1 byte I/O addr `0..0x3F`; `0` = 8-bit SP (no SPH) | `0x3E`; table 0x3E |
| `0x24` | `JTAG_SPMCSR_ADDR` | 1 byte I/O addr `0..0x3F`; `0` = unset (required for flash writes unless the table supplies an extended data address); host override clears any table extended-data SPMCSR | `0`; table low-I/O address or `0` with extended data address (`0x68` ATmega64/128) |
| `0x25` | `JTAG_RAMPZ_ADDR` | 1 byte I/O addr `0..0x3F`; `0` = no RAMPZ (flash access limited to 64 KiB) | `0`; table 0x3B for >64 KiB flash parts, else 0 |
| `0x26` | `JTAG_EEPROM_REGS` | 4 bytes: I/O addresses of EEARH, EEARL, EECR, EEDR (`0..0x3F`; all nonzero required for EEPROM) | `0,0,0,0`; table from avrdude/`avrintel` (e.g. `0x1F,0x1E,0x1C,0x1D` ATmega128, `0x22,0x21,0x1F,0x20` newer parts) |
| `0x27` | `JTAG_SPM_PC` | 2 bytes BE word PC where SPM executes (boot/NRWW section; nonzero required for flash writes) | `0`; table top-page word PC (`(flashSize/2)-(pageSize/2)`) for ≤128 KiB parts, `0` for >128 KiB parts |
| `0x28` | `JTAG_SPM_DELAY_MS` | 1 byte `0..50` ms post-SPM delay | `5` (host/default; not table-overwritten) |
| `0x29` | `JTAG_EEPROM_DELAY_MS` | 1 byte `0..50` ms EEPROM settle/poll interval | `5` (host/default; not table-overwritten) |
| `0x2A` | `JTAG_EEPROM_PAGE_SIZE` | 2 bytes BE `0..256`, `0` or power of two; host-configured page grouping boundary for EEPROM writes (`0`/`1` = per-byte fallback; chunks split at page boundaries and are committed byte-by-byte through EECR because the CPU EEPROM interface has no page buffer) | `1`; table avrdude `eeprom` page size (4/8) |
| `0x2B` | `JTAG_EEPROM_MODE` | 1 byte EEPM `0` atomic (`00`), `1` erase-only (`01`), `2` write-only (`10`) | `0` |
| `0x2C` | `JTAG_EEPROM_READY_TIMEOUT_MS` | 2 bytes BE `0..60000` ms EEPE poll timeout; `0` = legacy delay only | `20` (host/default; not table-overwritten) |
| `0x2D` | `JTAG_OCD_REVISION` | 1 byte: `0` = auto/use generated device table, `1..4` = explicit classic JTAG OCD revision override; `>4` rejected | `0`; table `ocdRev` generated from vendored avrdude/ATDF `ocdrev` for classic JTAG parts |

**OCD debugger commands (`[0x50, subcmd, payload...]`).**

| Subcmd | Name | Request payload | Response data | Behavior / gating |
|---|---|---|---|---|
| `0x4E` | `OCD_ENTER` | none | 4-byte status | Requires variant `1`, `progMode == NONE`, no active BS/OCD session, Atmel IDCODE. After IDCODE validation it applies the matching classic JTAG table row (`progDbApplyJtag`; host override bits respected), resolving the OCD revision and all OCD/SPMCSR/RAMPZ/EEPROM/SPM_PC/flash-size metadata **before any Force Break/register/PC wire operation**; unknown IDCODE requires explicit `JTAG_OCD_REVISION` else fails cleanly (pins released, table selection cleared). Rev1/2: asserts Force Break (`IR 0x08`), sets Control/Status bit 15 (`EN_OCDR`), writes BCR=0 and clears PSB0/PSB1/PDMSB/PDSB. Rev3/4: reads Control/Status, Force Break, polls bit 2 bounded by the 1000 ms halt timeout, writes BCR idle `0xC000` (no reg-D enable write), clears PSB0..PDSB and rev4 regs 4..7, compensates already-stopped attach PC-field drift. Reads BSR and PC, sets `progMode = JTAG`, classic variant; `GET_DEVICE` returns kind 4. Failure releases pins and clears session/table selection. |
| `0x4F` | `OCD_LEAVE` | none | none | Idempotent pin-silent when no OCD session is active. Otherwise, if running, issues Force Break and waits for stop (BSR on rev1/2; Control/Status bit 2 on rev3/4); writes BCR=0, clears Control/Status bit 15 on rev1/2 only, issues Run (`IR 0x09`) so the target is left running, resets the TAP, releases pins and clears session/progMode/table selection/flash-size metadata. `LEAVE_PROGMODE` (`0x04`) routes to the same clean leave while OCD is active. |
| `0x40` | `OCD_GET_STATUS` | none | 4-byte status | Active session only (all commands below require an active session; exact payload lengths are enforced). |
| `0x41` | `OCD_HALT` | none | 4-byte status | If running: rev1/2 Force Break and poll BSR until nonzero (1000 ms -> `XPRG_ERR_TIMEOUT`); rev3/4 read BCR, write `(BCR & 0x9FFC) | 0x4000`, Force Break, poll Control/Status bit 2 (1000 ms), clear BCR bits 9..5 then write idle `0xC000`, read BSR cause/PC. If already stopped: returns current status. |
| `0x42` | `OCD_CONTINUE` | `flags` (1), `wait_ms` (2 BE) | 4-byte status | Fails if already running. Rev3/4 re-write cached PC first (normalizing field drift); programs comparator registers/BCR from persistent Session state plus flags (rev3/4 idle baseline `0xC000`; rev4 also loads regs 4..7 high bytes, always 0 from the 16-bit API), issues Run, sets state RUNNING. `wait_ms=0` returns status RUNNING immediately; otherwise polls for stop (BSR on rev1/2; Control/Status bit 2 then BSR cause on rev3/4) until stop or deadline. On stop updates cause/PC and returns RUNNING after deadline. |
| `0x43` | `OCD_STEP` | `flags` (1, TIMERS only) | 4-byte status | Fails if running. Rev1/2 write BCR = `EN_STEP` `0x2000` (+ `RUNTIMER` if flagged); rev3/4 re-write cached PC and write BCR step `0xA000` (keep mask `0x9FFC`; bit 14 clear, bit 13 set). Comparators are disabled during the step; Run and wait up to 2000 ms (BSR on rev1/2; Control/Status bit 2 on rev3/4; `XPRG_ERR_TIMEOUT` if still running), then restore the persistent comparator configuration. Cause is normally STEP (4). |
| `0x44` | `OCD_RESET` | none | 4-byte status | If running, halts first. Rev1/2: assert `AVR_RESET`, PSB0=0, BCR=`EN_PSB0`, release reset, poll BSR up to 1000 ms for reset-vector breakpoint. Rev3/4 (OpenMUPP): BCR idle `0xC000`, assert reset, BCR reset-break `0xC298` (mask mode + reg3 mode 3), reg2=reg3=0 (and rev4 reg6=7=0), release reset, poll Control/Status bit 2 up to 1000 ms, write BCR idle. Reports STOPPED/cause RESET with PC read back and restores persistent comparator configuration. |
| `0x45` | `OCD_READ_PC` | none | 2 bytes BE word PC | Stopped only; rev1/2 32-bit IR `0x0A` `0xFFFF0000` scan; rev3/4 nonzero-field IR `0x0A` scan (Update-DR, no drift), applying tracked bias/attach compensation; cached PC updated. API result remains 16-bit even though the rev4 wire field is 22-bit. |
| `0x46` | `OCD_WRITE_PC` | 2 bytes BE word PC | none | Stopped only; rev1/2 one-word `LDI Z=PC-2` + `IJMP` + Z restore; rev3/4 OpenMUPP `Z=PC-11`, `LDI r31/r30`, `WDR`, `LDI r16`+`OUT EIND`, `EIJMP`, five restore instructions (preserves r16/r30/r31/EIND; 22-bit field wrap on rev4). Updates cached PC; wire field ends equal to the word PC (stop bias cleared). |
| `0x47` | `OCD_RUN_TO` | `flags` (1), `word` (2 BE), `wait_ms` (2 BE) | 4-byte status | Stopped only. Flags TIMERS/FLOW only. Borrows the first free comparator slot (mode OFF; PDMSB is skipped when slot 3 range mode is using it as mask), programs it temporarily as a program breakpoint at `word`, runs and waits like CONTINUE. Fails (`XPRG_ERR_FAILED`) if all four slots are busy. Restores persistent Session breakpoint state; if the target stopped, persistent hardware BCR is restored, while if still running the temporary comparator remains in hardware until a later run/stop rewrites BCR (documented behavior). |
| `0x48` | `OCD_SET_HWBP` | `slot` (1), `mode` (1), `addr` (2 BE), `mask` (2 BE) | none | Stopped only. Slots `0` PSB0 / `1` PSB1 accept modes `0` OFF or `1` PROGRAM only and require `mask=0`. Slot `2` PDMSB accepts modes `0..4` with `mask=0` and cannot be enabled while slot `3` is in a range mode. Slot `3` PDSB accepts modes `0..8`; range modes `5` PROGRAM_RANGE, `6` DATA_READ_RANGE, `7` DATA_WRITE_RANGE, `8` DATA_ACCESS_RANGE require slot `2` OFF and use `mask`; non-range modes require `mask=0`. Modes `2`/`3`/`4` are DATA_READ/DATA_WRITE/DATA_ACCESS. Writes comparators and BCR immediately (flags TIMERS/FLOW are supplied per run command, not stored in BCR here). |
| `0x49` | `OCD_GET_HWBP` | `slot` (1) | 5 bytes: `mode`, `addr` (2 BE), `mask` (2 BE) | Reads persistent Session comparator state; `mask` is returned only for slot 3 in a range mode, otherwise 0. |
| `0x4A` | `OCD_READ_OCD_REG` | `reg` (1, 0..0xF) | 2 bytes BE value | Stopped only; raw IR `0x0B` two 21-bit read scans (register echo validated; reg 0 second scan after OCDR); rev4 regs 4..7 return low byte, rev1..3 read 0. |
| `0x4B` | `OCD_WRITE_OCD_REG` | `reg` (1, 0..0xF), `value` (2 BE) | none | Stopped only; raw IR `0x0B` 21-bit write (bit 20 = 1). |
| `0x4C` | `OCD_EXEC_INSTR` | `opcode` (2 BE) | 4-byte status | Stopped only. Rejects `BREAK` (`0x9598`) on every profile (rev1 has no BREAK software-breakpoint support) and two-word opcodes (LDS/STS/LDD/STD/JMP/CALL families; the second word would be fetched from flash at the debug PC) with `XPRG_ERR_ILLEGAL_PARAM`. Rev1/2 execute the one-word opcode via 16-bit IR `0x0A` with exact cycle counts; rev3/4 use 32/38-bit IR `0x0A`, field 0, exactly one RTI TCK, and follow the OpenMUPP PC-field rules (an injected instruction adds 2 to the PC field, so the reported PC follows the field; flash/scan drift is normalized by later PC writes). Reads back PC, updates cached PC, sets state STOPPED/cause STOP and returns status. |
| `0x4D` | `OCD_WAIT_STOP` | `wait_ms` (2 BE) | 4-byte status | Polls for a running target up to `wait_ms` (BSR on rev1/2; Control/Status bit 2 then BSR cause on rev3/4); when already stopped or `wait_ms=0` returns current status immediately. |

**Debug memory access (`READ_MEM` `0x05` / `WRITE_MEM` `0x04`) while OCD is
active.** The standard XPROG commands are routed to the OCD engine instead of
the classic programming engine; they require an active, stopped OCD session.
Accepted memory types: `DATA` (0) — 16-bit AVR data space (register file
`0x00..0x1F`, I/O `0x20..0x5F`, SRAM/extended I/O), max 256 bytes per request,
0/1..256 read (zero-length read returns an empty OK response; zero-length
write is rejected before dispatch); `JTAG_REGS` (`0x0B`) — CPU `r0..r31`
(address 0..31); `APPL` (1) and `BOOT` (2) — byte-address flash; `EEPROM` (3)
— EEPROM bytes. Other types (FUSE, LOCKBITS, signature, etc.) are rejected
during debug because the classic JTAG OCD CPU-instruction path does not cover
fuse/lock programming; leave OCD and use classic JTAG programming
(`ENTER_PROGMODE`) for fuses/lock/signature/chip erase. `writeMode` is
accepted without extra gating for these debug memory types.

- **CPU context preservation.** Except for `JTAG_REGS` (which reads/writes
  `r0..r31` directly and restores the PC), data/flash/EEPROM operations save
  PC, all 32 general registers, SREG, SP (SPL/SPH as configured), RAMPZ (if
  configured), and on rev3/4 EIND (`0x3C`) through `OUT OCDR`/`IN` and
  restore them afterwards with `LDI`/`MOV`/`OUT` and the profile PC write
  (rev1/2 `LDI Z=PC-2` + `IJMP` + Z restore; rev3/4 `Z=PC-11`, `WDR`,
  `EIND`, `EIJMP`, five restore instructions). `JTAG_REGS` read on rev3/4
  also preserves r16/EIND around its PC restore. A `DATA` write to
  r0..r31/SREG/SPL/SPH/RAMPZ/EIND updates the saved context so the requested
  register/SP/EIND change persists while everything else is restored; other
  I/O and SRAM bytes are written using `OUT`/`ST X,r16` debug instructions.
- **Flash.** Reads use the profile's IR `0x0A` flash-read path described
  above (rev1/2 direct 32-bit pipeline; rev3/4 two nonzero-field scans, no
  injected `LPM`/`ELPM`), range-checked against the 24-bit/RAMPZ bounds, the
  table flash size and the profile word-address field; rev4 widens the
  internal word address to 22 bits so >`0xFFFF` words never alias, while rev3
  rejects words above its 16-bit field and the unrepresentable word-0 alias of
  128 KiB rev3 parts. Flash writes require a configured `SPMCSR` address
  (low-I/O register number written with `OUT`, or an extended data-space
  address such as 0x68 on ATmega64/128 written with one-word `LDI r27/r26` +
  `ST X,r16`) and nonzero `SPM_PC`, `JTAG_PAGESIZE` (2..256, power of two)
  and a request lying entirely inside one page (byte address aligned to
  `JTAG_PAGESIZE` on the page base; `len` 1..pageSize). Full-page writes
  erase/program directly; partial/unaligned in-page writes read the existing
  page through the profile flash-read path and merge first
  (read-modify-write). Programming moves the debug PC to `SPM_PC`, executes
  `SPMCSR=SPMEN|PGERS; SPM`, fills the temporary page buffer with `r1:r0`
  words (`SPMCSR=SPMEN; SPM; ADIW r30,2` on rev1/2; per-word PC/Z reload on
  rev3/4 because each injected instruction drifts the PC field), writes with
  `SPMCSR=SPMEN|PGWRT; SPM`, re-enables the RWW section with
  `SPMCSR=SPMEN|RWWSRE; SPM` (with the configured post-SPM delay around the
  operations and RAMPZ written when configured), then restores the full CPU
  context and PC. `SpmPc` must point into a section from which SPM can
  execute (boot/NRWW section) on the real part; rev3/4 re-issue the PC write
  before each SPM so the field stays inside the boot page. For the >128 KiB
  flash parts (ATmega2560/2561/256RFR2/2564RFR2) the vendor XPROG PC/status
  and `JTAG_SPM_PC` fields remain 16-bit (see "OCD revision profiles" above),
  so the table sets `JTAG_SPM_PC = 0` and flash writes fail cleanly before pin
  activity (rev4 flash reads still work over the full 22-bit word range; the
  host may still supply `JTAG_SPM_PC` explicitly, e.g. for a different
  mapping).
- **EEPROM.** Requires all four `JTAG_EEPROM_REGS` addresses nonzero. Each
  byte waits for `EECR.EEPE` clear (bounded by `JTAG_EEPROM_READY_TIMEOUT_MS`
  polling at `JTAG_EEPROM_DELAY_MS`; timeout 0 skips polling and uses only
  the delay), writes EEARH/EEARL and, for writes, EEDR then EECR `EEMPE`
  followed by `EEPE` with `EEPM` bits from `JTAG_EEPROM_MODE`
  (`00` atomic erase+write, `01` erase-only, `10` write-only), delays, and
  polls ready; reads set `EERE` and read EEDR through OCDR. EEPROM is
  byte-addressed (`0..0xFFFF`). Classic AVR CPU EEPROM is byte-programmable:
  EECR.EEPM[1:0] selects atomic erase+write (`00`), erase-only (`01`) or
  write-only (`10`) and hardware clears EEPE when done (ATmega328P datasheet
  DS40002061B §8.4/§8.6.3; ATmega128/16/32/64 datasheets EEPROM section);
  the 4/8-byte EEPROM page buffer and page programming exist only in the
  parallel/SPI/JTAG **programming** interfaces (DS40002061B §28.7.5), which
  this CPU-instruction debug path does not enter (the CPU interface has no
  page register/EEMPE page commit). `JTAG_EEPROM_PAGE_SIZE` therefore drives
  host-configured chunking of EEPROM `WRITE_MEM` requests exactly like the
  debugWIRE full implementation: requests are split at page-size boundaries
  and each chunk is committed byte-by-byte with the EEMPE/EEPE sequence and
  EEPE ready polling (same byte/read-modify-write is unnecessary because a
  byte operation touches only the addressed byte; partial/unaligned/cross-page
  writes preserve neighboring bytes). Page size `0`/`1` selects byte-at-a-time
  fallback.

**Primary sources for classic AVR JTAG boundary scan and OCD.** ATmega128
datasheet doc2467 §"JTAG Interface and On-chip Debug System" (4-bit IR
opcodes including `AVR_RESET=0xC`, `EXTEST=0x0`, `IDCODE=0x1`,
`SAMPLE_PRELOAD=0x2`, `BYPASS=0xF`; HIGHZ not implemented; OCDR; four
comparators pp. 249–250; boundary-scan instruction/BSR description pp. 254–255
and Table 106 pp. 265–271 bits 0..204); ATmega16/ATmega32/ATmega64A
datasheets §"JTAG Interface and On-chip Debug System" (OCDR I/O address,
comparator registers and OCDEN/lock-bit requirements); AVR060 "JTAG ICE
Communication Protocol" (2524B-AVR-12/03) pp. 4–5, 14–15 (16-bit PC, comparator
roles/range mask, data read/write/access/program modes); FreeICE
"AVR-OCD-Documentation" (2003) and JOSMA/JTAGICE traces
(`Results-030401` etc.: IR `0x08`/`0x09`/`0x0A`/`0x0B`/`0x0C` sequences,
21-bit OCD register write, raw AVR-Studio 5-bit read-latch/16-bit traces
(not emitted by this firmware, which uses the 21-bit two-scan read),
`0xFFFF0000` PC read, `out OCDR` OCDR readback high byte, Control/Status bit
15); Cornell University ATmega644 JTAG Debugger (same PC/OCD sequences and
word-PC scaling; its 16-bit rev3 execute claim conflicts with OpenMUPP);
PyAvrOCD `jtag1backend.py` (measured BSR bits X=bit2, Y=bit3, PSB0=bit5,
step=bit7; `MKI_PARTS` scope = 16-bit-PC parts, ATmega2560 excluded) and AVR
Studio/JTAGICE traces for BCR/BSR layout. Rev3/4 protocol facts and the
OpenMUPP sequences (32/38-bit IR `0x0A`, 22-bit rev4 field, regs 4..7,
nonzero-field flash reads, word-0 alias, OCdr second scan reg0, PC-11
`WDR`/`EIND`/`EIJMP` + 5-instruction writeback, idle/step BCR values, BREAK
and flash-write sequences) are from the local OpenMUPP clone's
`docs/avr-jtag-ocd.md` and `src/avr/AvrJtagOcd.h`/`AvrJtagDebug.h`
(hardware-tested on ATmega2560/ATmega32U4 by OpenMUPP; verified here only
against the strict host model). OpenMUPP open issues #105 (rev3 128 KiB
word 0) and #123 (stop on last flash word PC wrap) are recorded limitations;
Cornell's 16-bit rev3 scan report remains an unresolved conflict. OpenOCD has
no classic AVR JTAG OCD implementation and is not a protocol source. AVR
instruction set/datasheets for `SPM`/`OUT`/`IN`/`LD`/`ST`/`EIJMP` and
SPMCSR/EEPROM semantics. The generated classic JTAG per-device table is
sourced from `avrdude.conf.in` (signature, IDCODE part number
`sig[1]:sig[2] = (sig[1]<<8)|sig[2]` for both classic AVR and XMEGA,
`idr`, `spmcr`, `eecr`, `rampz`, memory sizes/page sizes) and `avrintel.c`
(OCDR/SREG/SP/SPMCSR/EEPROM/RAMPZ register maps and `ocdrev` OCD revision),
cross-checked with
`tools/classic_jtag_bsdl.json` (19 primary-source groups covering all 55
unique signatures / 81 avrdude `PM_JTAG` classic parts): Atmel AVR BSDL
files (AT90CAN32/64/128, ATmega16/32/64/128/162/164P/165/165P/169/324P/325/
3250/329/3290/640/644P/645/6450/649/6490/1280/1281/2560/2561; BOUNDARY_LENGTH,
4-bit IR, IDCODE, EXTEST/IDCODE/SAMPLE/PRIVATE0-3/AVR_RESET/BYPASS opcodes) and
cited datasheet boundary-scan order/instruction tables for parts without a
BSDL file (ATmega16U4/32U4 Atmel-7766J §26.7 Table 26-1; AT90USB64/128
doc7593L §28.7 Table 28-3; ATmega164A/324A/644A/1284 DS40002070B Table 25-1;
ATmega324PB 40001908A Table 29-2; ATmega165A/325A/645A Atmel-8285F §25.6;
ATmega169A/329A/649A Atmel-8284F §26.6; ATmega128RFA1 8266F §29.8 Table 29-1;
ATmega64/128/256RFR2 8393C §29.8; ATmega644/1284/2564RFR2 42073B §29.8;
ATmega406 2548F §26/§28.7.5). Page-mode classification (`1` virtual page
registers vs `2` 8-bit Flash Data Byte Register) cites the same group source
(the datasheet `PROG_PAGELOAD` section or avrdude `src/avrftdi.c` lines
1331-1341 excluding the older virtual-register parts). `tools/check_device_tables.py`
verifies table completeness, unique signatures/part numbers, ranges,
page-power-of-two invariants, extended SPMCSR and >64K-word invariants, and
manifest/source equality. **Genuine limits:** four comparator slots with
PDMSB/range-mask mutual exclusion; OCDEN fuse must be programmed and lock bits
clear for OCD to operate (ATmega128 datasheet p. 250: otherwise Force
Break/OCD are disabled); the classic AVR JTAG OCD engine is generic over OCD
revisions 1..4 (only revision 2 is hardware-validated on ATmega64A; rev1 is
experimental rev2-like with no BREAK software breakpoints; rev3/4 follow
OpenMUPP host-model test sequences; OpenMUPP issues #105 rev3 128 KiB word 0
and #123 last-word PC wrap remain documented); the vendor XPROG PC/status and
`JTAG_SPM_PC` API remains 16-bit, so for the >64K-word parts
ATmega2560/2561/256RFR2/2564RFR2 the top boot page cannot be addressed
through the PC/SPM_PC API and OCD flash writes fail cleanly because
`JTAG_SPM_PC = 0`, while rev4 flash reads use the full 22-bit wire word
address and do not alias; rev3 flash reads reject word addresses above its
16-bit field (and word 0 of 128 KiB rev3 parts);
USERCODE opcode and BSDL cell-to-pin mapping are not defined by the cited AVR
BSDL/datasheet sources and remain host-supplied/raw scans; boundary scans
are capped at 1024 bits; ATmega406 row stores `bs_bsr_bits = 0` (its cited
datasheet 2548F §26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no
boundary-scan chain/BSDL; repo-cited, not independently re-checked;
`BS_ENTER` needs a host `JTAG_BSDL_BSR_LEN`); device I/O
register addresses (`OCDR`, `SPMCSR`, EEPROM, `RAMPZ`, SPM PC) and BSDL
geometry/opcodes are auto-populated for all tabulated parts and only need
host `SET_PARAM` values for unknown/custom parts or explicit overrides;
classic AVR CPU-accessible EEPROM has no page-buffer register (byte
EEMPE/EEPE operations with EEPM modes only; the 4/8-byte page buffer is in
the parallel/SPI/JTAG programming interface per DS40002061B §8.4/§8.6.3 vs
§28.7.5), so `JTAG_EEPROM_PAGE_SIZE` (table-filled from avrdude's EEPROM page
size, host-overridable) groups write chunks at the configured boundary and
commits each chunk byte-by-byte.

**GDB RSP stub helper (`tools/avr_jtag_gdbstub.py`).** Host-side Python
implementing the GDB Remote Serial Protocol over `XPROG_MODE_JTAG` variant 1
plus the OCD vendor extension: registers `g`/`G` (r0..r31, SREG, SP, PC),
`m/M` using the standard AVR GDB memory map (flash `<0x800000`; SRAM/data
`0x800000..0x80FFFF`; EEPROM `0x810000..0x81FFFF` via `XPRG_MEM_TYPE_EEPROM`;
`0x82xxxx` and negative/out-of-window addresses rejected with `E01`), four
hardware breakpoint slots mapped to the comparators, watchpoints using the
data comparators (slots 2/3, kind 1 only), software `BREAK` (`0x9598`)
breakpoint management with step-over handling for two-word instructions,
`Ctrl-C` interrupt, reset and clean detach. `--self-test` runs an in-memory
fake-target GDB session offline. **Default main/enter path sends no
per-device register/page overrides**: it selects the required classic JTAG
variant and calls `OCD_ENTER`, letting firmware IDCODE auto-detection fill
the built-in table for all 55 tabulated signatures / 81 parts (the optional
`GET_DEVICE` query logs the selected table name). Optional CLI overrides
(`--flash-page`, `--ocdr`, `--sreg`, `--spl`, `--sph`, `--eeprom-regs`,
`--spmcsr`, `--rampz`, `--spm-pc`, `--spm-delay-ms`, `--eep-delay-ms`,
`--eep-page-size`, `--eep-mode`, `--eep-timeout-ms`, `--ocd-revision 1..4`)
default to unset and are sent with `SET_PARAM` before `OCD_ENTER` only when
explicitly supplied, for unknown/custom parts or deliberate overrides (an
unknown IDCODE additionally requires `--ocd-revision` /
`XPRG_PARAM_JTAG_OCD_REVISION`; table-covered parts need none); `--flash-size` (default 32768; pass `131072` for ATmega128) only sizes
the host GDB flash map. The ATmega128 example uses `--flash-size 131072`
WITHOUT a `--spmcsr` override because the ATmega128 table SPMCSR is the
extended data-space address `0x68` (written with the one-word `ST X,r16`
workaround), not low-I/O `0x37`. Hardware mode requires `--allow-debug` plus `--port` and
host-side memory-map options where needed. Incoming RSP packets validate
framing, maximum length and checksum (bad/oversized frames receive `-`
NACK/retransmit request); malformed/negative/overflowing packet arguments
return `E01` without crashing. Connect GDB with `target remote :3333` after
starting `avr_jtag_gdbstub.py --tcp 3333 --port COMx --allow-debug ...`.

### debugWIRE — classic AVR single-wire RESET/dW through XPROG mode `4`

debugWIRE is the classic AVR on-chip debug interface on the single RESET/dW pin.
This firmware implements the complete debugWIRE programming **and** on-chip
debug (OCD) capability exposed by classic AVR silicon: signature/ID, CPU
registers r0–r31, SREG/SP/SRAM/data space, flash page erase/program/readback
(including >64 KiB RAMPZ/ELPM and partial-page read-modify-write), EEPROM
modes/ready/page handling, **halt/run/single-step/reset, word PC read/write,
offline instruction execution, the single hardware comparator (run-to), and
software BREAK breakpoints (via flash)**, plus a host-side GDB Remote Serial
Protocol stub helper (`tools/avr_dw_gdbstub.py`). It is a classic-AVR engine
(`src/targets/debugwire.*`) with a built-in PROGMEM table
of 54 unique signatures covering 87 avrdude `PM_debugWIRE` parts, on both
frontends, selected
with `CMD_XPROG_SETMODE` `XPRG_MODE_DEBUGWIRE = 4`. At `ENTER_PROGMODE` the
engine reads the `0xF3` signature (two signature bytes returned MSB-first plus
the fixed `0x1E` first byte), looks up the table row and auto-populates
`FLPAGESIZE`, `DW_DWDR_ADDR`, `DW_SPMCSR_ADDR`, `DW_EEPROM_REGS`
(`EEARH, EEARL, EECR, EEDR`), `DW_SPM_PC` (top flash page word PC
`(flashSize/2) - (flashPage/2)`), `DW_RAMPZ_ADDR` (0 for all current ≤64 KiB
parts), `DW_EEPROM_PAGE_SIZE` (avrdude EEPROM `page_size`, 1 when absent) and
`DW_EEPROM_MODE` (0), so table-covered parts need **zero per-device
`SET_PARAM` calls**. Explicit host `SET_PARAM` values override table fields
(including an explicit `DW_DWDR_ADDR`, which disables the ambiguous-signature
probe, and host-cleared EEPROM registers); delays and
`DW_EEPROM_READY_TIMEOUT_MS` are never touched by the table. Unknown
signatures keep the legacy host-supplied flow. Two merged-signature details:
**ATtiny2313 vs ATtiny2313A** share signature `1E 91 0A` but avrdude places
DWDR at I/O `0x1F` vs `0x27`; the row stores `0x1F` and alternative `0x27`
(`PROG_DW_FLAG_DWDR_PROBE`), and ENTER probes both via offline D2 `OUT DWDR,r0`
execution (restoring PC through D0) before continuing. Parts with ≤256-byte
EEPROM where the sources omit EEARH store `dwEepRegs[0]=0`; the engine skips
the EEARH write and EEPROM access only requires DWDR, EEARL, EECR and EEDR.
It uses a dedicated
single-wire open-drain pin `DEBUGWIRE_PIN_DATA`: **shield** logical ID 44 =
`IDC06_PIN_RESET` (IDC06 connector J9 pin 5 RESET/dW, PB4/D10 via 4053 U2 Z1),
**bare** logical ID 39 =
D2/PE4. In debugWIRE mode the engine sets `XPROG_PIN_VCC` to input/high-Z
(never drives target VCC), never drives the dW pin high (only sinks low or
releases to input with no internal pull-up), and touches no other protocol
pins. The target must be powered externally (external target VDD, common
ground) and needs an external 10–20 kΩ pull-up from RESET/dW to target VDD;
any capacitor on RESET or external reset source must be removed. Level-safe
wiring is required for 3.3 V targets because Mega 2560 I/O is 5 V. debugWIRE
activation requires the **DWEN fuse programmed and lock bits unprogrammed**;
the target clock is the CKSEL-selected clock and default debugWIRE baud is
target clock/128 (Microchip ATmega48A/PA/88A/PA/168A/PA/328/P datasheet
DS40002061B §25.3). Stock avrdude has no serial STK500v2 debugWIRE programmer
type, so a custom/generic STK500v2/XPROG client (or the included GDB stub
helper) is required.

**Primary references and verified/derived breakdown.**
- **Datasheets:** Microchip ATmega48A/PA/88A/PA/168A/PA/328/P datasheet
  DS40002061B §25 "debugWIRE On-chip Debug System" (DWEN fuse, open-drain
  RESET/dW wire-AND with pull-up ≥ 10 kΩ, no RESET capacitor/external reset,
  clock = CKSEL, baud = clock/128, software breakpoints via the AVR BREAK
  instruction stored/replaced in flash, DWDR register, flash programming);
  ATtiny25/45/85, ATtiny2313/4313, ATmega16U4/32U4, ATmega128/2560 datasheets
  for the same debugWIRE electrical/programming model, EEPROM EECR/EEPM
  semantics and SPM/ELPM opcodes.
- **avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea`**:
  `src/pickit5_lut_dw.c` generated PICkit5 debugWIRE scripts and
  `src/pickit5.c` `pickit5_read_dev_id` debugWIRE branch. Verified wire
  commands from those scripts: BREAK entry/0x55 sync (`EnterProgMode_dw_0`
  `{0x1e,0x4a}`), disable/restore-ISP `0x06` (`switchtoISP_dw_0`),
  memory-mode `0x66`, 3-byte big-endian D-register commands `D0/D1/D2, hi,
  lo` (`1e 43`), register write mode `C2 05` + GO `0x20`
  (`WriteMem8_dw_0`/`WriteProgmem_dw`), SRAM read/write `C2 00`/`C2 04`
  (`ReadMem8_dw_0`/`WriteMem8_dw_0`), single-step execute D2 with `0x23` and
  with BREAK/0x55 sync `0x33`, `D2` instruction words
  `out SPMCSR,rN`/`spm`/`adiw r30,2`, `in r0,DWDR` + wire byte and
  `out DWDR,r0` response, and `0xF3` signature read returning two bytes
  (low byte then middle byte; first `0x1E` implicit).
- **debugWIRE wire protocol (reverse-engineered primary protocol description):**
  RikusW "The debugWire protocol" (ruemohr.org/docs/debugwire.html, mirrored
  in dw-link `docs/debugWireprotocol.html`) and independent implementations
  dcwbrown/dwire-debug (`src/dwire/DwPort.c`), felias-fogg/dw-link
  (`examples/dw-link/src/dwprim.cpp`, `target.cpp`, `mkii.cpp`) and dwtk
  (`debugwire/adapters/usbserial/*`). These document the flow-control,
  configuration, baud, and register commands listed below; none of the wire
  bytes used here are invented. Derived by this implementation from those
  sources/datasheets: 8N1 open-drain framing/auto-baud; symmetric register
  read `C2 01` (LUT has write `C2 05`); SRAM count fields `D0=0,D1=len+1`
  (read) and `D0=1,D1=len+2` (write); flash read mode `C2 02` semantics kept
  compatible with the existing LPM/ELPM+SPM implementation; PC correction and
  host-side PC caching (F0 returns PC+1 after a stop; memory/instruction
  operations clobber D0/PC, so the engine caches the architectural word PC in
  `Session::dwPc` and restores D0 when required, matching dw-link's
  `ctx.wpc`/dwire-debug `PC`).
- **Hardware/instruction encodings:** classic AVR instruction set/datasheets
  for IN/OUT/LPM/ELPM/SPM/ADIW/BREAK and EEPROM EEAR/EEDR/EECR.

**Wire command set used by the engine (8N1, host→target bytes unless noted).**
- `0x06` — disable debugWIRE, restore RESET/ISP until next power cycle
  (`switchtoISP_dw_0`); sent by `LEAVE`.
- `0x07` — target reset, stopped at reset vector; target responds BREAK +
  `0x55` (RikusW dump `07 -> 00 55`; dwire-debug `DwReset`, dw-link
  `targetReset`).
- `0x20` — GO in memory/register mode (already used for C2 transfers);
  `0x21` single-register single-step (not needed by this engine, which uses
  `0x20`/`C2 05`).
- `0x23` — execute the instruction loaded in D2 (`D2, hi, lo, 0x23`), used
  for SPM/LPM/IN/OUT primitives and offline instruction execution.
- `0x30` — GO resume normal CPU execution at D0 with context configured by
  `0x60/0x61/0x40/0x41`.
- `0x31` — single-step one CPU instruction at D0/PC; target responds
  BREAK+`0x55` (dw-link `targetStep`, dwtk `Step`).
- `0x33` — execute D2 instruction with BREAK+`0x55` sync (used after SPM;
  avrdude LUT `D2 95 E8 33`).
- `0x40/0x41/0x60/0x61` — execution context flags: `0x60` normal, `0x61`
  enable the single hardware comparator at D1 (run-to), bit 5 clear
  (`0x40`/`0x41`) = run timers; `0x66` memory mode; `0x64` single-step
  instruction mode (used by the LUT scripts).
- `0xC2 00` read SRAM (`ld r?,Z+; out DWDR`), `0xC2 01` read registers
  (`out DWDR,r0..r31`), `0xC2 02` read flash (`lpm r?,Z+`),
  `0xC2 04` write SRAM (`in r?,DWDR; st Z+`), `0xC2 05` write registers
  (`in r0..r31,DWDR`); `D0`/`D1` hold range start/end or count, `0x20` starts.
- `D0 hh ll` — set word PC (D0); `D1 hh ll` — set hardware comparator
  breakpoint word address; `D2 hh ll` — set offline instruction register.
- `F0` — read word PC (2 bytes big-endian; returns PC+1 immediately after a
  stop/step/reset, corrected by the engine); `F1` — read D1 hardware
  breakpoint word; `F3` — read signature (2 bytes low/mid; `0x1E` implicit).
- `break/0x55` — host BREAK stops a running CPU; target-initiated stops
  (HALT/BREAK instruction/comparator) send BREAK (long low ≥10 bit times)
  followed by `0x55`, which resets the baud to clock/128 and lets the host
  resynchronise. `receiveStopSync` accepts either the target BREAK+0x55 or a
  direct `0x55` start bit, with bounded timeouts and a stuck-low bound.
- No debugWIRE command programs fuses/lock bits/usersig or performs chip
  erase (avrdude `jtag3.c` `jtag3_chip_erase_dw`, `pickit5.c` switches to ISP
  for fuses); `XPRG_CMD_ERASE` and `XPRG_CMD_CRC` return FAILED.

**Hardware/OCD capabilities and classic-AVR limits (spec facts).** Classic
debugWIRE exposes **one hardware comparator shared with run-to-cursor and
single-step**; there is **no multi-comparator hardware breakpoint set** (no
separate user hardware-breakpoint comparator bank) (Microchip ATmega328P
datasheet §25.4 and Microchip/Atmel megaAVR/tinyAVR debugWIRE OCD
documentation "Software Breakpoints": the debugWIRE OCD is drastically scaled
down compared to JTAG, and its single comparator is shared between
run-to-cursor/single-step and the D1 hardware-breakpoint command). The
firmware therefore exposes that one comparator through `DW_SET_HWBP`/
`DW_GET_HWBP`/`DW_RUN_TO` and the `HWBP` continue flag, and the GDB stub maps
GDB `Z1` to that single shared comparator (a second different `Z1` fails
with E01). Consequently:
- **Software breakpoints** are implemented the documented AVR way: write the
  BREAK opcode `0x9598` (little-endian bytes `98 95`) into flash at the target
  word via the existing flash partial-page RMW path; save the original word
  and restore it on remove. The host/breakpoint manager owns this table; the
  firmware exposes flash read/write and offline step-over primitives.
- **The single hardware comparator** is D1, shared with run-to-cursor and
  single-step and armed with `0x61`/`0x41` on GO; the firmware exposes
  `SET_HWBP`, `GET_HWBP`, `CONTINUE`/`RUN_TO` with the `HWBP` flag and reports
  `XPRG_DW_CAUSE_HWBP` when the stop PC matches it. There is no separate
  multi-comparator hardware breakpoint set.
- **Stepping over a software BREAK** can execute the saved original word
  offline through `D2 + 0x23` (`DW_EXEC_INSTR`, one-word instructions only;
  dw-link does the same and rejects BREAK/two-word opcodes). Two-word
  instructions (LDS/STS/JMP/CALL) must be stepped by temporarily restoring
  the original word in flash, single-stepping, and reinserting BREAK — the
  standard Atmel Studio/dw-link approach; `DW_EXEC_INSTR` rejects them because
  the second word is fetched from flash and a breakpoint at a two-word
  instruction is explicitly discouraged by the datasheet §25.4. The GDB stub
  implements both paths.
- Software BREAK stops are not distinguished by a hardware cause code; the
  host reads the word at the stopped PC and checks for `0x9598` (dw-link
  `mkiiTargetStopped` does the same).
- There is no public vendor specification of the debugWIRE wire commands;
  the commands above are from the primary reverse-engineering/implementation
  references listed above. Everything the debugWIRE module exposes is
  implemented (run/stop/step/PC/registers/SRAM/flash/EEPROM/BREAK/one
  comparator); nothing is left as a programming-only subset.

**EEPROM: modes, ready polling and page handling (hardware fact + implementation).**
Classic AVR CPU-accessible EEPROM is byte-programmable. ATmega328P datasheet
DS40002061B §8.4/§8.6.3 defines EECR.EEPM[1:0]: `00` erase+write atomic
(3.4 ms typ.), `01` erase only (1.8 ms), `10` write only (1.8 ms), `11`
reserved; the write sequence is wait EEPE=0 (and SPMEN=0 if bootloader uses
SPM), write EEAR/EEDR, write EEMPE=1 with EEPE=0, then within four CPU cycles
write EEPE=1; hardware clears EEPE when done and software polls it. The
4-byte (ATmega328P) / 8-byte (ATmega128/2560) **EEPROM page buffer and page
programming are only in the parallel/SPI/JTAG programming interfaces** —
datasheet §28.7.5 "Programming the EEPROM" is inside "Memory Programming"
and uses `PAGEL`/`WR`/SPI command `C1`/`C2`, while the CPU interface has no
page register or EEPAGE/EEPM=11 flush; debugWIRE can only execute CPU
instructions through DWDR and cannot enter the ISP/JTAG/parallel programming
state (the dW/RESET pin is the debug line; avrdude/LUT use ISP for fuses and
there is no debugWIRE programming-interface command). Therefore a hardware
EEPROM page-buffer write/commit does **not exist** on classic debugWIRE AVR
silicon and cannot honestly be emulated as a hardware command. The firmware
implements everything the CPU interface exposes:
- `XPRG_PARAM_DW_EEPROM_PAGE_SIZE` (`0x17`, 2-byte BE, `0..256`, default 1):
  EEPROM page size for host page-size grouping (power of two; 0/1 selects
  per-byte fallback; auto-populated from the per-device table at ENTER for
  table parts, e.g. ATmega328P = 4, host `SET_PARAM` overrides). The
  engine splits EEPROM `WRITE_MEM` requests at these page boundaries and
  commits each page chunk byte-by-byte with the datasheet EEMPE/EEPE sequence
  and ready polling; full, partial, unaligned and cross-page requests are
  accepted and preserve neighboring bytes. No read-modify-write is required
  because an atomic (or erase-only/write-only) EEPROM byte operation touches
  only the addressed byte.
- `XPRG_PARAM_DW_EEPROM_MODE` (`0x1F`, 1-byte, default 0): selects EEPM
  bits: `0`=`00` atomic, `1`=`01` erase-only, `2`=`10` write-only; `3` and
  values >2 return `XPRG_ERR_ILLEGAL_PARAM`. The EECR OUT values are
  `(mode<<4)|0x04` (EEMPE) and `(mode<<4)|0x02` (EEPE), preserving EEPM.
- `XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS` (`0xE7`, 2-byte BE, `0..60000`,
  default 20): after each trigger the engine executes real `IN r0,EECR` and
  polls EEPE (bit 1) until clear or timeout -> `XPRG_ERR_TIMEOUT`. `0`
  selects the legacy delay-only fallback (no polling). Ready is also polled
  before a byte write/read.
- `XPRG_PARAM_DW_EEPROM_DELAY_MS` (`0x16`, 1-byte, `0..50`, default 5):
  initial settle delay after triggering EEPE and subsequent poll interval
  while EEPE is still set (if 0, polling uses 1 ms steps); with timeout `0`
  it is the only delay applied. This preserves the previous timing behavior
  (`countMs` tests) while adding bounded ready polling.

**Physical layer and ENTER/LEAVE.** Pin starts input/released (external
pull-up high). `ENTER` releases VCC/dW, sends a 3 ms BREAK low, releases, and
polls (1 µs resolution, 10 ms bound) for the target's `0x55` response at
target clock/128. The 0x55 alternating pattern yields 9 edges; the engine
measures total 9-bit duration, rounds to a bit time 4..200 µs, verifies each
transition interval is within ±max(T/2, 2 µs), checks the stop bit high, and
stores `dwBitUs`. Timeout returns `XPRG_ERR_TIMEOUT`; malformed/wrong-pattern
sync returns `XPRG_ERR_FAILED`; up to 2 BREAK attempts are attempted. After
sync the engine reads F0 (corrected PC) to establish the tracked word PC. TX
drives low for 0 and releases for 1 (never drives high); each released 1/stop
bit is sampled for collision and returns `XPRG_ERR_COLLISION` if the line is
held low. RX polls a low start edge with a bounded timeout (`64*bitUs+64`
µs), samples at bit centres, validates the stop bit (8N1 has no parity bit;
framing/stop violations return `XPRG_ERR_FAILED`), and consumes the stop
half-bit without accumulating drift. `LEAVE` requires an active session; if
the target is running it first sends BREAK and waits for stop sync
(best-effort), then sends `0x06` (disable debugWIRE, restoring RESET/ISP),
waits 2 ms, releases the dW pin and forces VCC input, clears
`progMode`/`dwBitUs`/debug state and returns OK. `LEAVE` before ENTER or
after a failed ENTER is idempotent, returns OK and touches no pins.
**Two-stage DWEN behavior:** `0x06` exits active debugWIRE and makes
RESET/ISP usable without a power cycle, but the DWEN fuse remains programmed,
so the next power-on re-activates debugWIRE; to stay out of debugWIRE clear
DWEN over ISP (or use HVPP/HVSP) after leaving, then power-cycle. The engine
never programs fuses, lock bits or user signature over debugWIRE; those
writes return `XPRG_ERR_FAILED`.

**Host command mapping (XPROG mode `4`; data/debug commands require active
`progMode = STK_PROGMODE_DEBUGWIRE`).**

- `ENTER_PROGMODE` (`0x01`): no body fields; runs BREAK/0x55 sync and reads
  F0 PC; sets `progMode`; returns `XPRG_ERR_OK`, `XPRG_ERR_TIMEOUT` or
  `XPRG_ERR_FAILED` (cleanup on failure).
- `LEAVE_PROGMODE` (`0x02`): active session halts if running, sends `0x06`
  and releases pins (OK, or `COLLISION` if stuck); inactive returns OK with
  no pin activity.
- `READ_MEM` (`0x05`): `[0x50,0x05,memType,addr_be32,len_be16]`, `len <= 256`;
  success `[0x50,0x05,0x00,data...]` (`len=0` returns OK with no wire
  activity). **Writes/reads are rejected with FAILED while the target is
  RUNNING** (debugWIRE memory access is only valid stopped). Memory types:
  `DEBUGWIRE_ID (0x09)` `addr 0..2`, `len <= 3-addr`, `0xF3` returns
  `{0x1E,sig1,sig2}`; `DEBUGWIRE_REGS (0x0A)` r0–r31 via `C2 01`
  (`addr 0..31`, `len <= 32-addr`); `DATA (0x00)` SRAM/data space via Z +
  `C2 00` (`addr+len <= 0x10000`); `APPL (0x01)`/`BOOT (0x02)` flash read via
  Z + D2 `lpm r0,Z+` (`0x9005`) + D2 `out DWDR,r0` for ranges ≤64 KiB; with
  `DW_RAMPZ_ADDR` configured and a range >0xFFFF, D2 `elpm r0,Z+` (`0x9007`)
  with `out RAMPZ,r16`, RAMPZ reloaded at each 64 KiB chunk boundary, 24-bit
  byte addresses 0..0xFFFFFF; `EEPROM (0x03)` byte reads via EERE/EEDR/DWDR
  after ready polling (needs `DW_DWDR_ADDR` + `DW_EEPROM_REGS`).
  `FUSE`/`LOCKBITS`/`FACTORY_CALIBRATION`/`USERSIG`/`SIB`/unknown return
  FAILED before pin activity.
- `WRITE_MEM` (`0x04`): `[0x50,0x04,memType,writeMode,addr_be32,len_be16,data...]`,
  `1 <= len <= 256`, frame fits; `writeMode` ignored. `DATA` SRAM via Z +
  `C2 04` (`D0=1,D1=len+2`); `DEBUGWIRE_REGS` via `C2 05`
  (`D0=start,D1=start+len`); `APPL`/`BOOT` flash page program requires
  `FLPAGESIZE` power-of-two 2..256, `1 <= len <= FLPAGESIZE`, request inside
  one page (cross-page rejected before activity; host splits), full page
  fits flash space (`pageBase<=0xFFFFFF`, `pageBase+FLPAGESIZE<=0x1000000`;
  >0xFFFF requires `DW_RAMPZ_ADDR`), and configured `DW_DWDR_ADDR`/
  `DW_SPMCSR_ADDR`/`DW_SPM_PC`. Full aligned page uses the direct path;
  partial/unaligned page reads the existing page via LPM/ELPM (RMW) into a
  static 256-byte scratch buffer, merges host bytes at `offset`, and programs
  the full page. Sequence: D0=`DW_SPM_PC`; page erase SPMCSR `0x03`
  (SPMEN|PGERS)+SPM with `0x33` sync; load page buffer word-by-word with two
  `in r,DWDR` into r0/r1, `out SPMCSR,r27` (`0x01` SPMEN), SPM `0x23`,
  `adiw r30,2`; commit SPMCSR `0x05` (SPMEN|PGWRT)+SPM `0x33` sync; re-enable
  RWW SPMCSR `0x11` (SPMEN|RWWSRE)+SPM `0x33` sync; `DW_SPM_DELAY_MS` delay
  after each blocking SPM (skipped if 0). With `DW_RAMPZ_ADDR` configured,
  RAMPZ is written `(pageBase>>16)&0xFF` before each SPM phase (including
  low pages); aligned ≤256-byte pages never cross 64 KiB. `EEPROM` writes
  use the mode/ready/page rules above: EEARH/EEARL, EEDR via DWDR,
  EECR=(mode<<4)|0x04 (EEMPE), EECR=(mode<<4)|0x02 (EEPE), settle/poll EEPE
  to timeout, page chunks split by `DW_EEPROM_PAGE_SIZE`; FUSE/LOCKBITS/
  USERSIG/FACTORY_CALIBRATION/DEBUGWIRE_ID/unknown FAILED without activity;
  `len=0` rejected.
- `ERASE` (`0x03`): validates length ≥7 then returns FAILED (no debugWIRE
  erase; flash page writes erase their page). `CRC` returns FAILED.
- `SET_PARAM` debugWIRE IDs: `FLPAGESIZE` `0x05`; `DW_DWDR_ADDR` `0x10`
  (1 byte I/O `0..0x3F`); `DW_SPMCSR_ADDR` `0x11`; `DW_EEPROM_REGS` `0x12`
  (4 bytes EEARH,EEARL,EECR,EEDR); `DW_SPM_PC` `0x13` (2-byte BE full
  16-bit word PC; 0 remains unconfigured for SPM); `DW_RAMPZ_ADDR` `0x14`
  (0=disabled default, 1..0x3F); `DW_SPM_DELAY_MS` `0x15` (0..50 default 5);
  `DW_EEPROM_DELAY_MS` `0x16` (0..50 default 5); `DW_EEPROM_PAGE_SIZE`
  `0x17` (2-byte BE power-of-two 0..256 default 1); `DW_EEPROM_MODE` `0x1F`
  (1 byte 0..2 default 0); `DW_EEPROM_READY_TIMEOUT_MS` `0xE7` (2-byte BE
  0..60000 default 20). Exact lengths; malformed/truncated -> FAILED,
  out-of-range -> ILLEGAL_PARAM without mutation, no pin activity.

**debugWIRE debugger/OCD vendor extension v1 (`XPRG_CMD_DW_*`, 0x20..0x2B).**
All commands require an active debugWIRE session, exact request length and
no pin activity on malformed requests. Control commands that succeed return
the 4-byte status record `[state, cause, word_pc_hi, word_pc_lo]`:
`state` `0`=STOPPED, `1`=RUNNING; `cause` `0`=HALT/external/software-BREAK
stop (host checks flash `0x9598`), `2`=hardware comparator match,
`3`=reset; PC is the architectural word address (tracked in `Session::dwPc`;
reads/writes/instruction execution clobbering D0 set a dirty bit and the
engine restores D0 from the cached PC before READ_PC). While RUNNING only
`GET_STATUS`, `HALT`, `WAIT_STOP` (and `LEAVE`) are accepted; memory, PC,
step, run, comparator, instruction and reset commands return FAILED without
wire activity (RESET while running halts first).

- `DW_GET_STATUS` (`0x20`, len 2): no wire activity; returns status record.
- `DW_HALT` (`0x21`, len 2): if RUNNING drives BREAK low 3 ms, releases and
  waits up to 1000 ms for target BREAK+0x55 (or direct 0x55), updates F0 PC
  with PC+1 correction, clears running; idempotent pin-silent when already
  stopped. Returns status record; TIMEOUT/FAILED on malformed stop or
  stuck-low; collision handling as PHY.
- `DW_CONTINUE` (`0x22`, len 5 `[flags, wait_ms_be16]`): `flags` bits
  `0x01` TIMERS (`0x40/0x41` instead of `0x60/0x61`), `0x02` HWBP (require
  `dwHwbp` valid; send D1 and `0x61/0x41`), other bits illegal; `wait_ms`
  0..60000. Rejects if already RUNNING or no PC. Sends config, optional D1,
  D0=PC, `0x30` GO, then if `wait_ms>0` waits for target stop with bounded
  polling (a pending host serial byte aborts the wait early so a HALT frame
  can interrupt; returns state RUNNING) and returns status record. Immediate
  BREAK at PC/comparator is caught inside the same command wait window.
- `DW_STEP` (`0x23`, len 3 `[flags]`): flags bit `0x01` TIMERS only; requires
  STOPPED + PC. Sends config, D0=PC, `0x31`; waits up to 2000 ms for
  BREAK+0x55; returns status record with corrected next PC (TIMEOUT if still
  running). Stepping over a BREAK/saved instruction is done by the host with
  `DW_EXEC_INSTR` or flash restore.
- `DW_RESET` (`0x24`, len 2): if RUNNING halts first; sends `0x07`; waits up
  to 1000 ms for target BREAK+0x55; reads corrected PC (reset vector 0);
  returns status record cause RESET.
- `DW_READ_PC` (`0x25`, len 2): requires STOPPED; if D0 was clobbered by a
  memory op restores D0 from cached PC, sends `F0`, applies PC+1 correction
  when `DW_STATE_AFTER_BREAK` is set, stores/returns word PC (2 bytes BE).
- `DW_WRITE_PC` (`0x26`, len 4 `[pc_be16]`): requires STOPPED; sends D0=pc,
  clears dirty/after-break, returns OK (no data).
- `DW_RUN_TO` (`0x27`, len 7 `[flags, addr_be16, wait_ms_be16]`): flags bit
  `0x01` TIMERS only; requires STOPPED; sets `dwHwbp=addr`, sends D1 with
  `0x61/0x41`, D0=PC, `0x30` GO and waits `wait_ms`; returns status record
  (normally cause HWBP at addr).
- `DW_SET_HWBP` (`0x28`, len 4 `[addr_be16]`): requires STOPPED; sends D1,
  marks comparator valid; OK no data. `DW_GET_HWBP` (`0x29`, len 2):
  requires STOPPED; sends `F1`, returns 2-byte BE word.
- `DW_EXEC_INSTR` (`0x2A`, len 4 `[opcode_be16]`): requires STOPPED + PC;
  rejects BREAK `0x9598` and two-word opcodes (LDS/STS/JMP/CALL masks from
  dw-link) with ILLEGAL_PARAM before wire activity; sends D0=PC, D2=opcode,
  `0x23` offline execute; reads F0 with PC+1 correction and returns status
  record. Used to step over a one-word software breakpoint without flash
  rewrite.
- `DW_WAIT_STOP` (`0x2B`, len 4 `[wait_ms_be16]`): if not running returns
  stopped record immediately; otherwise waits up to `wait_ms` (0..60000) for
  target stop with serial-abort; returns status record (state RUNNING on
  wait timeout, not a protocol error).
- `memory READ_MEM`/`WRITE_MEM` notes: debugWIRE memory operations use CPU
  transfer registers (r0/Z/r28–r31) and D0/D1/PC; firmware preserves the
  architectural PC in `dwPc`, and debugWIRE flash page writes preserve the
  target SREG explicitly around the `ADIW r30,2` page-buffer loop (`IN
  r16,SREG` before / `OUT SREG,r16` after, including error cleanup), so a
  flash write or breakpoint RMW never leaves SREG flags corrupted. The host
  GDB stub additionally saves and restores CPU registers **and SREG** around
  DATA/flash/EEPROM accesses (`tools/avr_dw_gdbstub.py`
  `_save_cpu/_restore_cpu`), matching dw-link/dwire-debug behavior.

**Host-side GDB RSP helper (`tools/avr_dw_gdbstub.py`).** Dependency-free
host helper using `test/py/stk500v2.py` framing:
- `XprogDwSession`: STK500v2/XPROG client for mode 4 configure/enter/leave,
  memory read/write and all `DW_*` commands above.
- `DwGdbStub`: GDB RSP packets `?`, `qSupported`
  (`PacketSize=400;swbreak+;hwbreak+`), `qAttached`, `qOffsets`, `Hg/Hc`,
  `g/G` (39-byte AVR layout r0–r31,SREG,SPL,SPH,PCL,PCH,0,0; PC=word*2 byte
  address), `m/M` using the standard AVR GDB memory map: flash `<0x800000`,
  SRAM/data `0x800000..0x80FFFF` (local `addr & 0xFFFF`), EEPROM
  `0x810000..0x81FFFF` via `XPRG_MEM_TYPE_EEPROM` with local `addr & 0xFFFF`;
  `0x82xxxx` reserved space, negative addresses and window/overflowing lengths
  return `E01`; `Z/z` type 0 software breakpoints (BREAK 0x9598 written into
  flash via firmware RMW, original word restored on remove), type 1 single
  shared hardware comparator (one slot; a second different address returns
  E01), `c/C`, `s/S`, `R` target reset, `D`/`k` restore breakpoints + LEAVE,
  `v*` empty; stop replies `S05`, `T05swbreak:;`, `T05hwbreak:;`, `S02` on
  interrupt/ctrl-C -> HALT. Software breakpoints are stepped over with
  `DW_EXEC_INSTR` for one-word instructions and remove/step/reinsert for
  two-word/BREAK, matching Atmel Studio/dw-link; the stub snapshots/restores
  SREG together with r0..r31 and PC around flash/data/EEPROM operations, and
  the firmware also preserves SREG internally around its ADIW page loop.
  Packet framing validates incoming `$body#xx` checksums and maximum packet
  size via an incremental framer (`RspFramer`): bad/oversized frames are NAKed
  with `-` and not dispatched, malformed/negative/overflowing arguments return
  `E01` without crashing, and the TCP server loop (`--tcp`) uses this framer.
  **Default main/enter path sends no `SET_PARAM` before ENTER**: firmware
  debugWIRE signature auto-detection (`0xF3`) fills `FLPAGESIZE`,
  `DW_DWDR_ADDR`, `DW_SPMCSR_ADDR`, `DW_EEPROM_REGS`, `DW_SPM_PC`,
  `DW_RAMPZ_ADDR` and EEPROM page size/mode from the built-in table; optional
  CLI overrides (`--flash-page`, `--dwdr`, `--spmcsr`, `--eeprom-regs`,
  `--spm-pc`, `--rampz`, `--spm-delay-ms`, `--eep-delay-ms`,
  `--eep-page-size`, `--eep-mode`, `--eep-timeout-ms`) default to unset and
  are sent only when explicitly supplied before ENTER; `--sreg`/`--spl`/
  `--sph` and `--flash-size` only configure the host stub map. Hardware use
  requires `--allow-debug`. Offline tests cover the full GDB flow against a
  fake target and the XPROG client against pseudo firmware frames.

**Host interface example (custom/generic STK500v2 client or GDB stub):** set
mode 4 (`51 04`), then `ENTER` (the default GDB stub path sends no overrides;
for supported parts the table auto-configures
`FLPAGESIZE`/`DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/`DW_EEPROM_REGS`/`DW_SPM_PC`/
`DW_RAMPZ_ADDR`/EEPROM page size/mode, e.g. ATmega328P: `128`, `0x31`, `0x37`,
`{0x22,0x21,0x1F,0x20}`, SPM word PC `0x3FC0`; optionally `SET_PARAM`
`FLPAGESIZE`/`DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/`DW_EEPROM_REGS`/`DW_SPM_PC`
for unknown parts or overrides, >64 KiB part also `DW_RAMPZ_ADDR`, e.g.
`0x3B` on ATmega128/2560, plus
`DW_EEPROM_PAGE_SIZE`/`DW_EEPROM_MODE`/`DW_EEPROM_READY_TIMEOUT_MS`),
then `READ_MEM`/`WRITE_MEM` and/or `DW_*` debug commands (or
`python tools\avr_dw_gdbstub.py --port COMx --tcp 3333 --allow-debug` then
`avr-gdb -ex "target remote localhost:3333"`), finally `LEAVE`. Stock
avrdude 8.3 cannot issue this serial XPROG sequence; its debugWIRE support is
through USB JTAGICE3/Dragon programmer types only.

### Hardware notes and stock-avrdude host tooling

- **Stock avrdude 8.3 cannot select XPROG over a serial `STK500_2` identity** (`stk500v2_use_xprog()` only enables XPROG for its USB STK600/AVRISP-MKII/JTAGICE-MKII programmer types); this applies to TPI, PDI, UPDI, JTAG and debugWIRE. Generic STK600-over-serial support was merged upstream in [avrdudes/avrdude PR #2260](https://github.com/avrdudes/avrdude/pull/2260) (merged 2026-12-30; use the merged mainline/PR build for serial STK600/XPROG support). The read-only PDI helper [`tools/xprog_pdi_smoke.py`](../tools/xprog_pdi_smoke.py) (requires `--allow-pdi-read`) provides a documented read-only hardware check, and exact invocations are in [`docs/hardware/bringup_checklist.md`](hardware/bringup_checklist.md). UPDI, JTAG and debugWIRE are affected by the same stock-avrdude XPROG-selection gap. Classic AVR JTAG and debugWIRE have dedicated host-side GDB RSP stub/XPROG helpers (`tools/avr_jtag_gdbstub.py`, `tools/avr_dw_gdbstub.py`, with offline `--self-test`); **only UPDI** has no dedicated read-only helper yet, so UPDI hardware checks need a custom/generic STK500v2/XPROG client.
- **Bare frontend:** all protocol engines are available through the direct-wire headers (HVPP fixed-signal fixture D22-D40, ISP D50-D53, XPROG D41-D43 including UPDI on D42 only, HVSP D44-D49/A8), see [`docs/hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md). Any HVPP-capable target/package can be wired to the fixed D22-D40 signals through a passive adapter; any HVSP-capable part can be wired to the D44-D49/A8 header matching the selected wiring preset. The package/HVxP tables are pin-routing presets, not target restrictions. Target VCC is never generated by the Mega: all interfaces require external VCC; XMEGA PDI and 3.3 V-class UPDI parts require external 3.3 V plus level-safe wiring because Mega I/O is 5 V; UPDI also needs an external DATA pull-up.
- **Hardware validation status:** host-side verification covers all engines/tests; bench evidence is on one bare Mega 2560 R3: **ATmega64A ISP full end-to-end validation on both stock 16U2 (115200) and custom fixed-1 Mbaud 16U2 (1,000,000), 3/3 back-to-back cycles each (2026-12-25/26)**, classic AVR JTAG read/write/verify/boundary-scan/OCD + fuse/lock PASS, and **ATmega64A HVPP Q2.3 read-only/full verify, Q2.4 erase/blank/full flash+EEPROM write/verify, Q2.5-HVPP fuses + locks `EF`/`FE`/`FC`, and Q2.10 PR-vs-baseline `-c stk600pp` PASS (2026-12-30/31, generic alternate entry for `lfuse=0xBF` + normal entry validated, on both P2 stock 115200 and P1 custom 1 Mbaud profiles; current bench left on P1 custom 1 Mbaud)** — see [`docs/hardware/atmega64a_hvpp_validation.md`](hardware/atmega64a_hvpp_validation.md), [`docs/hardware/atmega64a_isp_validation.md`](hardware/atmega64a_isp_validation.md), [`docs/hardware/atmega64a_jtag_validation.md`](hardware/atmega64a_jtag_validation.md). XMEGA JTAG read/write PASS; XMEGA PDI and other physical bring-up remain pending per [`docs/hardware/bringup_checklist.md`](hardware/bringup_checklist.md). Numeric helpers follow AVR068/XPROG frame sizes: ISP/HVPP/HVSP reads are capped at 272 data bytes and XPROG TPI/PDI/UPDI/JTAG/debugWIRE reads/writes at 256 bytes per request (XPROG protocol frame limit).
- **STK600 transport/dialect boundary:** the firmware enumerates only as a serial STK500v2 (`STK500_2`) device over the 16U2 COM port; USB-native STK600 enumeration (Atmel VID/PID and raw USB bulk endpoints) is **not emulatable** on this hardware and is not claimed. Serial STK600-dialect PP uses the identical AVR068/AVR079 Chapter 5 command bytes/fields/statuses as stk500pp (verified by host response/event parity tests); `stk600pp`/`stk600` over serial needs a host/avrdude build with STK600-over-serial support (stock avrdude 8.3 uses `stk500pp` for HVPP). Physical STK600-only facilities (below) are outside emulation.
- **STK600 board-management facilities** (physical socket/routing/expansion cards, relay rails, programmable VCC/AREF regulators, card/status/short-circuit sensors) do not exist on the shield or bare fixture. Firmware emulation covers the protocol-visible state: deterministic virtual card IDs/periphery versions derived from the package profile, `CMD_LOAD_RC_ID_TABLE`/`CMD_LOAD_EC_ID_TABLE` validated table revisions, `PARAM2_AREF0/1` validated <=550 virtual values, `PARAM2_CLOCK_CONF` OCT/DAC mapped to the real D13/PB7 Timer1 clock output (closest setting <= target frequency, ~30.5 Hz lower limit), `PARAM_RESET` idle line control, `PARAM_DATA` live HVPP bus, `PARAM_STATUS` (PROGMODE bit + shield ADC-derived VTG error bit) and `PARAM_STATUS_TGT_CONN`/`CMD_CHECK_TARGET_CONNECTION` using the shield VTG_PIN ADC conversion (`raw / 20`, same as `uiShowVTarget()`) with a 2.0 V powered threshold, or bare's documented deterministic emulation from `PARAM_VTARGET_VAL` (no ADC on bare). `PARAM_VTARGET`/`PARAM_VADJUST` remain host-commanded compatibility values (target VCC is switched 5 V on shield ZIF or external on bare; bare optional D3/PE5 load switch only gates that external supply; no programmable regulator circuit). `PARAM_TOPCARD_DETECT` reads 0 (no STK500 expansion top card). `PARAM_DISCHARGEDELAY` drives a real external switched 510 Ω discharge-only shunt on D17/PH0 (pre-discharge while RESET is released; see schematic/wiring docs); `frontendDischarge(false)`/`frontendInit()` keep the control input/low when inactive.

### Primary source references for the full-protocol branch

- **AVR068** *STK500 Communication Protocol* (doc2591C, 06/06): §5.7.10 `PARAM_SCK_DURATION` (T_STK500=135.63 ns, B=12, 4 kHz..1.8 MHz, 0..254 algorithm), §5.7.11 `PARAM_TOPCARD_DETECT`, §5.7.12–5.7.14, §5.2.4 mode/poll fields and termination semantics.
- **AVR079** *STK600 Communication Protocol* (doc8133A, 04/08): §3.7/3.8 `CMD_LOAD_RC_ID_TABLE`/`CMD_LOAD_EC_ID_TABLE`, §3.9 `CMD_CHECK_TARGET_CONNECTION`, §11 parameters: §11.4 `PARAM_VTARGET` (not settable in programming mode), §11.5 `PARAM_STATUS_TGT_CONN`, §11.6 `PARAM2_SCK_DURATION` (`ceil(16e6/(2·freq))-1`, 1,953 Hz..8 MHz), §11.8 `PARAM_DISCHARGEDELAY` (510 Ω switched reset resistance, `t > 510 Ω × C`), §11.9/11.10 `PARAM2_AREF0/1` (<=5.50 V), §11.11 `PARAM2_CLOCK_CONF` OCT/DAC oscillator formula, §11.12–11.22 card IDs/periphery versions/table revisions/board ID status/reset; appendix `hw_status`/connection bit definitions.
- **AVR053** *Calibration of the internal RC oscillator* (doc2555G, 05/06): §2.6 calibration protocol (C-clock on MOSI/MISO for ISP or TDI/TDO for JTAG; JTAG disable bit in MCUCSR; 32.768 kHz-class C-clock; 1024-cycle timeout; 8 toggles success / MISO-or-TDO low failure; JTAG re-enable and cleanup steps).
- **AVR061** *STK500 Communication Protocol* / avrdude reference source `src/stk500.c` (`stk500_initialize`) and `src/stk500_private.h`: legacy 20-byte `CMD_SET_DEVICE_PARAMETERS` field meanings (progType/parMode/polling/selfTimed/lock/fuse counts/poll values/page/eeprom/flash sizes); avrdude `src/stk500v2.c`, `src/stk500v2_private.h`: STK600 parameter IDs, `stk600_set_sck_period`, `stk600_varef_*`, `stk500v2_fosc_value`, `stk500v2_translate_conn_status`, virtual card names/IDs.
- **ATmega2560** datasheet DS2549Q: SPI prescaler table (SPI2X/SPR: F_CPU/2../128), Timer1 OC1C/Timer4 resources, pin mapping; board wiring/hardware documents for the external 510 Ω discharge sink and shield VTG_PIN ADC (`ui_u8g2.cpp` `voltageSense()` raw/20 conversion).
