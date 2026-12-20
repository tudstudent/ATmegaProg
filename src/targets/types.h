/*
  types.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Plain data types shared by the device/package databases, the session and
  the programming engines. Member order and sizes are unchanged from the
  former avr_setup.h (setupHVxP relies on the first 8 bytes of HVPP_Pins
  matching HVSP_Pins when it copies &HVPP into &HVSP).
*/

#pragma once

#include <stdint.h>

struct AVRDevice {
  uint8_t sig2;   // second byte signature
  uint8_t sig3;   // third  byte signature
  uint8_t pack1;  // package type 1
  uint8_t pack2;  // not used, (future)
  char name[16];  // MCU name (max 15 characters + \0)
};

struct AVRPackage {
  uint8_t size;
  uint8_t GND1;
  uint8_t GND2;
  uint8_t VCC1;
  uint8_t VCC2;
  uint8_t HVPP;

  uint8_t RESET;
  uint8_t MOSI;
  uint8_t MISO;
  uint8_t SCK;
  uint8_t XTAL;
  uint8_t UPDI;
};

struct HVSP_Pins {
  uint8_t PEN3;
  uint8_t PEN2;
  uint8_t PEN1;
  uint8_t PEN0;
  // Controls
  uint8_t SCI;
  uint8_t SDI;
  uint8_t SII;
  uint8_t SDO;
};

struct HVPP_Pins {
  // Controls
  uint8_t PAGEL;
  uint8_t XA1;
  uint8_t XA0;
  uint8_t BS1;
  uint8_t BS2;

  // State pins
  uint8_t OE;
  uint8_t WR;
  uint8_t RDY;
  //uint8_t XTAL1;

  // Data
  uint8_t DATA[8];
};
