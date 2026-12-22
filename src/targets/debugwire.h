/*
  debugwire.h
  part of ATmegaProg-fixture

  Classic-AVR debugWIRE programming engine over the single-wire open-drain
  target RESET/dW pin (DEBUGWIRE_PIN_DATA: shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053,
  bare dedicated D2/PE4 logical pin 39). Physical layer is 8N1 asynchronous
  serial, open-drain host signalling (drive low / release input, never drive
  high), bit time auto-bauded from the 0x55 response to a BREAK; the target
  clock/128 default baud is assumed. VCC is never driven.

  Protocol facts verified against avrdude git cd9a696 src/pickit5_lut_dw.c
  (EnterProgMode_dw, switchtoISP_dw, WriteMem8_dw/ReadMem8_dw, WriteProgmem_dw,
  WriteDataEEmem_dw/ReadDataEEmem_dw) and src/pickit5.c (debugWIRE signature
  script) plus Microchip AVR datasheets (debugWIRE section: DWEN fuse, open-
  drain RESET/dW, external pull-up, clock/128, programming NVM). >64 KiB
  classic flash uses the host-configured RAMPZ I/O register with ELPM/SPM,
  and partial flash page writes use debugWIRE read-modify-write. See
  docs/protocol-reference.md for the verified/derived breakdown.
*/

#pragma once

#include <stdint.h>

struct Session;

// XPROG debugWIRE engine entry points (XPRG_MODE_DEBUGWIRE). Enter/leave
// manage the session and pins; data commands require an active session.
uint8_t dwEnter(Session& s);
uint8_t dwLeave(Session& s);
uint8_t dwErase(Session& s, uint8_t eraseType, uint32_t address);
uint8_t dwWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                      uint32_t address, const uint8_t* data, uint16_t len);
uint8_t dwReadMemory(Session& s, uint8_t memType, uint32_t address,
                     uint8_t* out, uint16_t len);
// debugWIRE debugger/OCD vendor extension (XPRG_CMD_DW_* 0x20..0x2B).
// req points at the payload after the subcommand byte (reqLen bytes); out
// receives 0..4 response data bytes in outLen. Returns an XPRG_ERR_* code.
uint8_t dwDebugCommand(Session& s, uint8_t subcmd, const uint8_t* req,
                       uint16_t reqLen, uint8_t* out, uint8_t& outLen);
