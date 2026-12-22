/*
  jtag_bsdl.h
  part of ATmegaProg

  Classic AVR IEEE 1149.1 boundary-scan engine (XPRG_MODE_JTAG vendor
  extension commands 0x30..0x34).  Separate from programming: uses the raw
  TAP primitives (IDCODE/BYPASS/EXTEST/SAMPLE_PRELOAD/USERCODE/AVR_RESET),
  supports single devices with table or host-supplied BSDL metadata and
  multi-device chains (non-target devices held in 4-bit BYPASS), and never
  drives target VCC. The built-in classic AVR JTAG table covers 55 unique
  signatures / 81 avrdude PM_JTAG parts (tools/classic_jtag_bsdl.json +
  avrdude.conf.in): ENTER selects the row by IDCODE and fills BSR/IR lengths
  and opcodes (e.g. ATmega128 205 bits, ATmega16 141 bits). Explicit
  XPRG_PARAM_JTAG_BSDL_* values override the table; custom/unknown parts and
  ATmega406 (no published BSR) still use host-supplied metadata (BSR length,
  IR length, opcodes) or need JTAG_BSDL_BSR_LEN. All validation happens
  before pin activity; ENTER leaves the pins released if IDCODE/config
  verification fails.
*/

#pragma once

#include <stdint.h>

struct Session;

// Built-in part table lookup by IDCODE part number (bits 27..12).  Returns
// true and fills bsrBits/irBits when a built-in entry exists.
bool jtagBsdlLookup(uint16_t partNumber, uint16_t& bsrBits, uint8_t& irBits);

// Boundary-scan command handlers; return XPRG_ERR_* codes.
uint8_t jtagBsEnter(Session& s);
uint8_t jtagBsLeave(Session& s);
uint8_t jtagBsLoadIr(Session& s, uint8_t instrClass);
uint8_t jtagBsScanDr(Session& s, const uint8_t* tdi, uint16_t bits,
                     uint8_t* tdo);
// Raw IR scan: shifts the configured IR length (1..32) LSB-first; tdi/tdo
// byte buffers hold ceil(irBits/8) bytes, unused upper bits zero.
uint8_t jtagBsScanIr(Session& s, const uint8_t* tdi, uint8_t* tdo);
