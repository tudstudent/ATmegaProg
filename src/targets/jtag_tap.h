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

  TCK idles low; half-period delay 2 us (~250 kHz worst-case bit clock),
  conservative for classic AVR JTAG (TCK <= target clock/4) and XMEGA.
*/

#pragma once

#include <stdint.h>

struct Session;

// Safe pin entry/exit: VCC input (never driven), GND low, TCK low, TMS/TDI
// outputs idle high, TDO input high-Z.
void jtagPinsEnter();
void jtagPinsLeave();

// Hold TMS high for 6 TCK clocks (Test-Logic-Reset) then clock TMS low to
// Run-Test/Idle. TCK idle low afterwards.
void jtagTapReset();

// Load the 4-bit instruction register (LSB first) and return to Idle.
void jtagIrScan(uint8_t ir);

// Shift `bits` (1..32) through the currently selected data register, LSB
// first. Returns the captured TDO value in *out when out is non-null.
void jtagDrScan(uint32_t in, uint8_t bits, uint32_t* out);

// Stream arbitrary-length DR scan (used by classic PROG_PAGELOAD/PAGEREAD).
// inBits supplies TDI LSB-first; out receives TDO bits after skipping the
// first outSkipBits clocks (for the classic virtual page-read latency).
void jtagDrStream(const uint8_t* in, uint32_t totalBits,
                  uint8_t* out, uint32_t outSkipBits);

// Read the default 32-bit IDCODE after TAP reset (no IR load). Both classic
// AVR and XMEGA select IDCODE as the default instruction after TAP reset.
uint32_t jtagReadIdcode();

// True when an IDCODE has the mandatory LSB=1 and Atmel manufacturer 0x01F.
bool jtagIdcodeIsAtmel(uint32_t idcode);
