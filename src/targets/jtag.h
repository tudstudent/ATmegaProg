/*
  jtag.h
  part of ATmegaProg

  XPROG JTAG mode engine (XPRG_MODE_JTAG, CMD_XPROG_SETMODE=1). Supports:
    * XMEGA JTAG via the PDICOM instruction (IR=0x7) carrying the same PDI
      controller byte protocol as the PDI physical layer; reuses the
      targets/xmega_nvm.* NVM engine (NVMBASE/EEPPAGESIZE SET_PARAM,
      ERASE/WRITE_MEM/READ_MEM/CRC). This matches the standard STK600 XPROG
      JTAG path used by avrdude stk600_xprog_program_enable().
    * Classic AVR JTAG (IEEE 1149.1 TAP + AVR JTAG programming commands)
      selected with vendor SET_PARAM XPRG_PARAM_JTAG_VARIANT=1.
  The variant parameter defaults to XMEGA (2). Primary sources: XMEGA A/AU
  manual sections 28/29 (IEEE 1149.1 JTAG, PDICOM, frames), ATmega128
  datasheet Table 130 (JTAG programming instruction set), avrdude
  stk500v2.c / avrftdi.c / avrftdi_private.h. Independent HAL implementation.
*/

#pragma once

#include <stdint.h>

struct Session;

uint8_t jtagEnter(Session& s);
uint8_t jtagLeave(Session& s);
uint8_t jtagErase(Session& s, uint8_t eraseType, uint32_t address);
uint8_t jtagWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                        uint32_t address, const uint8_t* data, uint16_t len);
uint8_t jtagReadMemory(Session& s, uint8_t memType, uint32_t address,
                       uint8_t* out, uint16_t len);
uint8_t jtagCrc(Session& s, uint8_t crcType, uint8_t out[3]);

// XMEGA PDI-byte transport over 9-bit PDICOM frames (called by
// xmega_nvm.cpp when Session::xprogMode == XPRG_MODE_JTAG).
void jtagXmegaSendByte(Session& s, uint8_t b);
uint8_t jtagXmegaRecvByte(Session& s, uint8_t& out);
