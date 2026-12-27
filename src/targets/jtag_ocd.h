/*
  jtag_ocd.h
  part of ATmegaProg

  Classic AVR JTAG on-chip debug (OCD) engine: IR 0x08 Force Break, 0x09
  Run, 0x0A Execute AVR Instruction, 0x0B Access OCD Registers, 0x0C
  AVR_RESET plus CPU data/register/flash/EEPROM access through the AVR
  internal instruction path and OCDR.  Wire sequences and register bit
  definitions are documented with primary sources in
  docs/protocol-reference.md (ATmega128/ATmega16/ATmega64/ATmega32
  datasheets, FreeICE AVR-OCD-Documentation + JOSMA/JTAGICE traces,
  AVR060, Cornell ATmega644 JTAG debugger, PyAvrOCD jtag1backend measured
  break status bits).

  The engine is generic across classic AVR OCD revisions 1..4 (profile
  keyed only by ocdRev from the generated table or JTAG_OCD_REVISION; no
  device-name branches). Revision 2 is the hardware-validated ATmega64A
  profile; revision 1 is an experimental rev2-like profile without BREAK
  software-breakpoint support; revisions 3/4 follow the OpenMUPP 32/38-bit
  IR 0x0A, PC-field and nonzero-field flash-read sequences and are
  host-model-tested only. An unknown IDCODE requires an explicit revision
  override; ENTER resolves the revision before any Force Break/OCD/PC wire
  operation.

  All public entry points validate state/lengths/configuration before pin
  activity.  Debug memory/register/PC operations preserve the target CPU
  context (including EIND on rev3/4) and restore PC with the profile PC
  write (rev1/2 one-word LDI Z + IJMP + restore; rev3/4 Z=PC-11, WDR, EIND,
  EIJMP and five restore instructions), never a 2-word JMP or injected
  LPM/ELPM flash read.  Wire-scans stay in Update-xR except the rev3/4
  field-0 instruction-execute scan, which crosses exactly one RTI TCK.
*/

#pragma once

#include <stdint.h>

struct Session;

uint8_t jtagOcdEnter(Session& s);
uint8_t jtagOcdLeave(Session& s);
// Vendor debug extension dispatch for XPRG_CMD_JTAG_OCD_* (0x40..0x4F).
// req points after the subcommand byte; out holds up to 8 response bytes.
uint8_t jtagOcdDebugCommand(Session& s, uint8_t subcmd, const uint8_t* req,
                            uint16_t reqLen, uint8_t* out, uint8_t& outLen);
// Debug memory access (XPROG READ_MEM/WRITE_MEM while OCD session active).
uint8_t jtagOcdReadMemory(Session& s, uint8_t memType, uint32_t address,
                          uint8_t* out, uint16_t len);
uint8_t jtagOcdWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                           uint32_t address, const uint8_t* data,
                           uint16_t len);
