/*
  classic_jtag.h
  part of ATmegaProg

  Classic AVR JTAG programming engine (JTAG TAP instructions IDCODE=1,
  PROG_ENABLE=4, PROG_COMMANDS=5, PROG_PAGELOAD=6, PROG_PAGEREAD=7,
  AVR_RESET=0xC, BYPASS=0xF). Programming command sequences and the 15-bit
  instruction words follow the ATmega128 datasheet Table 130 ("JTAG
  Programming Instruction Set") and avrdude avrftdi.c:avrftdi_jtag_*.
  The caller has already selected the JTAG pins, reset the TAP and validated
  the Atmel IDCODE.
*/

#pragma once

#include <stdint.h>

struct Session;

uint8_t classicJtagEnter(Session& s);
void classicJtagLeave(Session& s);
uint8_t classicJtagChipErase(Session& s);
uint8_t classicJtagWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                               uint32_t address, const uint8_t* data,
                               uint16_t len);
uint8_t classicJtagReadMemory(Session& s, uint8_t memType, uint32_t address,
                              uint8_t* out, uint16_t len);
