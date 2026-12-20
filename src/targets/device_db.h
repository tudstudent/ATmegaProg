/*
  device_db.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Signature database (formerly in avr_setup.h).
*/

#pragma once

#include <stdint.h>

/*
  Look up a device by signature bytes 2 and 3 (byte 1 is 0x1E for all parts).
  On a match copies the name from flash into nameOut (caller provides the
  same 15-byte buffer the original deviceNameText used) and returns true.
  On AVR the 139-entry table lives in PROGMEM and is dropped by --gc-sections
  when findDevice() is not referenced (bare_atmega64a build).
*/
bool findDevice(uint8_t s2, uint8_t s3, char* nameOut);
