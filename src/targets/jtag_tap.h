/*
  jtag_tap.h
  part of ATmegaProg

  Bit-banged IEEE 1149.1 TAP physical layer on the frontend JTAG_PIN_* map
  (shield ZIF pins 5/6/7/8 = TCK/TMS/TDI/TDO, GND=40; bare D4/D5/D6/D7 =
  TCK/TMS/TDI/TDO, external supply). TAP state machine and 4-bit IR/DR scan
  conventions follow IEEE 1149.1 and the AVR/XMEGA datasheets (LSB shifted
  first; TMS/TDI sampled and TDO changed on TCK rising/falling edges per
  device timing). Target VCC is never driven; VCC is forced to input at
  every pin entry.

  TCK idles low; the half-period delay comes from Session::xprogJtagHalfUs
  (default 2 us, ~250 kHz; XPRG_PARAM_JTAG_HALF_US 1..50).

  Multi-device scan chains use Session::xprogJtagChainLen (1..16) and
  xprogJtagChainPos (0 = device closest to TDO whose data shifts out first).
  Target data is placed/extracted at TDO-offset pos; all other devices are
  treated as BYPASS (4-bit IR 0xF, 1-bit DR except the post-reset 32-bit
  IDCODE read where every device is assumed to expose IDCODE).
*/

#pragma once

#include <stdint.h>

struct Session;

// Safe pin entry/exit: VCC input (never driven), GND low, TCK low, TMS/TDI
// outputs idle high, TDO input high-Z.
void jtagPinsEnter();
void jtagPinsLeave();

// Hold TMS high for 6 TCK clocks (Test-Logic-Reset) then clock TMS low to
// Run-Test/Idle. TCK idle low afterwards. Clocked to every device in chain.
void jtagTapReset(Session& s);

// Load the 4-bit instruction register (LSB first) and return to Idle. In a
// chain of N devices, clocks 4*N bits: the target at chainPos gets `ir`;
// every other device's 4-bit IR slice gets BYPASS (0xF).
void jtagIrScan(Session& s, uint8_t ir);

// Generic IR scan for boundary scan: shifts the low `irBits` (1..32) of `ir`
// LSB-first and returns the target's captured IR TDO bits in the low bits.
// Multi-device chains keep the 4-bit AVR IR/BYPASS convention (irBits must be
// 4 and other devices receive 0xF); single-device scans accept any 1..32.
uint32_t jtagIrScanBits(Session& s, uint32_t ir, uint8_t irBits);

// Like jtagIrScanBits but optionally stops in Update-IR instead of returning
// to Run-Test/Idle. Used by classic JTAG OCD so idle TCK cycles do not move
// the stopped core's PC.
uint32_t jtagIrScanBitsEnd(Session& s, uint32_t ir, uint8_t irBits,
                           bool endIdle);

// Shift `bits` (1..32) through the currently selected data register, LSB
// first, returning the target's captured TDO value in *out when non-null.
// In a chain of N devices, clocks bits + (N-1) bits (other devices BYPASS).
void jtagDrScan(Session& s, uint32_t in, uint8_t bits, uint32_t* out);

// Like jtagDrScan but optionally stops in Update-DR instead of returning to
// Run-Test/Idle.
void jtagDrScanEnd(Session& s, uint32_t in, uint8_t bits, uint32_t* out,
                   bool endIdle);

// 64-bit wide variant for scans up to 64 bits (classic AVR OCD revision 4
// IR 0x0A uses a 38-bit DR). Legal shift lengths 1..64; endIdle has the same
// meaning as jtagDrScanEnd.
void jtagDrScan64End(Session& s, uint64_t in, uint8_t bits, uint64_t* out,
                     bool endIdle);

// Stream arbitrary-length target DR scan (used by boundary-scan BSR scans
// and classic FDBR-style normal data registers). inBits supplies target TDI
// LSB-first; out receives target TDO bits after skipping the first
// outSkipBits target bits. In a chain, total clocks are totalBits + (N-1)
// with target data at TDO offset chainPos and other devices in BYPASS.
void jtagDrStream(Session& s, const uint8_t* in, uint32_t totalBits,
                  uint8_t* out, uint32_t outSkipBits);

// True when the configured chain target is the first device in the scan
// chain in the IEEE 1149.1 / AVR datasheet sense: closest to TDI (pos ==
// chainLen - 1, counted from TDO). Classic ATmega128-style virtual page
// registers (PROG_PAGELOAD/PROG_PAGEREAD, page mode 1) start their internal
// shift state at the first Shift-DR clock and therefore require this.
bool jtagChainTargetIsFirst(const Session& s);

// Stream for the first-in-chain virtual page registers: target TDI is
// sampled from stream index 0 (the device at chainPos == chainLen-1 receives
// host TDI directly from the first Shift-DR clock), the scan clocks
// totalBits + (N-1) bits and target TDO is extracted at TDO offset chainPos
// (the N-1 devices closer to TDO are in BYPASS and delay it by chainPos
// clocks). outSkipBits skips the leading virtual page-read latency bits.
void jtagDrStreamFirst(Session& s, const uint8_t* in, uint32_t totalBits,
                       uint8_t* out, uint32_t outSkipBits);

// Read the target's default 32-bit IDCODE after TAP reset (no IR load).
// Both classic AVR and XMEGA select IDCODE as the default instruction after
// TAP reset. In a chain every device is assumed to expose a 32-bit IDCODE;
// total clocked bits = 32*chainLen and the target's IDCODE is extracted at
// offset 32*chainPos. Other devices' IDCODE values are ignored.
uint32_t jtagReadIdcode(Session& s);

// True when an IDCODE has the mandatory LSB=1 and Atmel manufacturer 0x01F.
bool jtagIdcodeIsAtmel(uint32_t idcode);
