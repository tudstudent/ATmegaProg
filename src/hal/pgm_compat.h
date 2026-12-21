/*
  pgm_compat.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  PROGMEM compatibility shims. On AVR this is <avr/pgmspace.h>; on a host
  build the tables are ordinary const arrays in RAM/flash and the accessors
  degrade to plain memory operations.
*/

#pragma once

#if defined(__AVR__)
#include <avr/pgmspace.h>
#else
#include <string.h>
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte
#define pgm_read_byte(addr) (*(const uint8_t *)(addr))
#endif
#ifndef pgm_read_word
#define pgm_read_word(addr) (*(const uint16_t *)(addr))
#endif
#ifndef memcpy_P
#define memcpy_P memcpy
#endif
#ifndef strcpy_P
#define strcpy_P strcpy
#endif
#endif
