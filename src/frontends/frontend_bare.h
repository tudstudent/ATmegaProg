/*
  frontend_bare.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bare Arduino Mega 2560 frontend for the direct-wired ATmega64A HVPP fixture
  (Phase B / Phase C rig schematic, Mega labels Mega_HVPP_* on D22-D39).

  Wiring / logical pin map (values 1..20 are the "logical pins" used by the
  fixture profile in avr_setup.h):
    1..8   DATA0..DATA7  -> D22..D29 = PA0..PA7  (PORTA)
    9      PAGEL         -> D36      = PC1
    10     XA1           -> D35      = PC2
    11     XA0           -> D34      = PC3
    12     BS1           -> D33      = PC4
    13     BS2           -> D37      = PC0
    14     OE            -> D31      = PC6
    15     WR            -> D32      = PC5
    16     RDY/BSY       -> D30      = PC7 (input)
    17     XTAL1         -> D38      = PD7
    18     RESET (HVPP)  -> dedicated reset frontend (see below), logical pin ignored here
    19     VCC           -> not driven by Mega; GPP CH2 supplies 5 V (ignored here)
    20     GND           -> common ground (ignored here)

  Reset frontend (external circuit):
    D39 = PG2 : 12 V switch enable, active HIGH (Q3/Q4 2SA1943 high-side switch)
    D40 = PG1 : reset-low sink enable, active HIGH (low-side NPN/NFET on HVPP_Reset)
    D39 and D40 are driven non-overlapping:
      hold reset low : D39=0, D40=1
      apply 12 V     : D40=0, short dead time, D39=1
      remove 12 V    : D39=0, short dead time, D40=1

  No 4053, no ZIF socket, no OLED/keys, no HV current sense on this frontend.
  Register access now goes through the portable HAL port bank so this file
  is Arduino-independent.
*/

#pragma once

#include "../config.h"
#include "../hal/hal.h"

#if defined(__AVR__) && !defined(ARDUINO_AVR_MEGA2560)
#error "Bare fixture frontend requires ATmega2560"
#endif

// The bare fixture supports HVPP only. These placeholders keep the shared
// ISP/HVSP protocol code compiling without enabling it on this frontend.
#define IDC06_PIN_RESET 0
#define IDC06_PIN_MOSI  0
#define IDC06_PIN_MISO  0
#define IDC06_PIN_SCK   0

// Logical pin IDs (must match ATMEGAPROG_BARE_FIXTURE_PACKAGE tables)
#define BARE_LP_DATA0   1
#define BARE_LP_DATA7   8
#define BARE_LP_PAGEL   9
#define BARE_LP_XA1     10
#define BARE_LP_XA0     11
#define BARE_LP_BS1     12
#define BARE_LP_BS2     13
#define BARE_LP_OE      14
#define BARE_LP_WR      15
#define BARE_LP_RDY     16
#define BARE_LP_XTAL    17
#define BARE_LP_RESET   18
#define BARE_LP_VCC     19
#define BARE_LP_GND     20

// Digital Mega pins
#define BARE_PIN_RESET_12V  39   // PG2
#define BARE_PIN_RESET_LOW  40   // PG1
#define BARE_PIN_XTAL       38   // PD7

// AVR port bit positions used by the bare fixture (same values as the AVR
// header macros PG1/PG2/PD7/PCx, defined here without Arduino headers).
#define BARE_BIT_PC0  0
#define BARE_BIT_PC1  1
#define BARE_BIT_PC2  2
#define BARE_BIT_PC3  3
#define BARE_BIT_PC4  4
#define BARE_BIT_PC5  5
#define BARE_BIT_PC6  6
#define BARE_BIT_PC7  7
#define BARE_BIT_PD7  7
#define BARE_BIT_PG1  1
#define BARE_BIT_PG2  2

// PORTC bit map for logical control pins
inline uint8_t bareCtrlMask(uint8_t pinIdx) {
  switch (pinIdx) {
    case BARE_LP_PAGEL: return (1 << BARE_BIT_PC1);  // D36
    case BARE_LP_XA1:   return (1 << BARE_BIT_PC2);  // D35
    case BARE_LP_XA0:   return (1 << BARE_BIT_PC3);  // D34
    case BARE_LP_BS1:   return (1 << BARE_BIT_PC4);  // D33
    case BARE_LP_BS2:   return (1 << BARE_BIT_PC0);  // D37
    case BARE_LP_OE:    return (1 << BARE_BIT_PC6);  // D31
    case BARE_LP_WR:    return (1 << BARE_BIT_PC5);  // D32
    case BARE_LP_RDY:   return (1 << BARE_BIT_PC7);  // D30
    default:            return 0;
  }
}

inline void zifMode(uint8_t pinIdx, uint8_t mode) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    if (mode == HAL_OUTPUT) {
      halDdrSet(HAL_PORTA, halDdrGet(HAL_PORTA) | mask);
    } else {
      halDdrSet(HAL_PORTA, halDdrGet(HAL_PORTA) & ~mask);
      if (mode == HAL_INPUT_PULLUP) halPortSet(HAL_PORTA, halPortGet(HAL_PORTA) | mask);
      else                          halPortSet(HAL_PORTA, halPortGet(HAL_PORTA) & ~mask);
    }
    return;
  }

  if (pinIdx == BARE_LP_XTAL) {
    uint8_t mask = (1 << BARE_BIT_PD7);
    if (mode == HAL_OUTPUT) {
      halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) | mask);
    } else {
      halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) & ~mask);
      if (mode == HAL_INPUT_PULLUP) halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) | mask);
      else                          halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~mask);
    }
    return;
  }

  uint8_t mask = bareCtrlMask(pinIdx);
  if (!mask) return;

  // RDY (PC7) is always an input; ignore attempts to drive it.
  if (pinIdx == BARE_LP_RDY) {
    halDdrSet(HAL_PORTC, halDdrGet(HAL_PORTC) & ~mask);
    halPortSet(HAL_PORTC, halPortGet(HAL_PORTC) & ~mask);
    return;
  }

  if (mode == HAL_OUTPUT) {
    halDdrSet(HAL_PORTC, halDdrGet(HAL_PORTC) | mask);
  } else {
    halDdrSet(HAL_PORTC, halDdrGet(HAL_PORTC) & ~mask);
    if (mode == HAL_INPUT_PULLUP) halPortSet(HAL_PORTC, halPortGet(HAL_PORTC) | mask);
    else                          halPortSet(HAL_PORTC, halPortGet(HAL_PORTC) & ~mask);
  }
}

inline void zifWrite(uint8_t pinIdx, bool state) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    if (state) halPortSet(HAL_PORTA, halPortGet(HAL_PORTA) | mask);
    else       halPortSet(HAL_PORTA, halPortGet(HAL_PORTA) & ~mask);
    return;
  }

  if (pinIdx == BARE_LP_XTAL) {
    if (state) halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) | (1 << BARE_BIT_PD7));
    else       halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
    return;
  }

  uint8_t mask = bareCtrlMask(pinIdx);
  if (!mask || pinIdx == BARE_LP_RDY) return;

  if (state) halPortSet(HAL_PORTC, halPortGet(HAL_PORTC) | mask);
  else       halPortSet(HAL_PORTC, halPortGet(HAL_PORTC) & ~mask);
}

inline bool zifRead(uint8_t pinIdx) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    return (halPinGet(HAL_PORTA) & mask) != 0;
  }

  if (pinIdx == BARE_LP_RDY) {
    return (halPinGet(HAL_PORTC) & (1 << BARE_BIT_PC7)) != 0;
  }

  if (pinIdx == BARE_LP_XTAL) {
    return (halPinGet(HAL_PORTD) & (1 << BARE_BIT_PD7)) != 0;
  }

  return false;
}

/*
  Atomic data-bus fast path. The bare fixture wires DATA0..DATA7 (logical
  pins 1..8) directly to PA0..PA7 = PORTA, so the whole bus can be switched,
  written or sampled in one port operation instead of 8 per-pin zif calls
  that expose intermediate states between bits. Only the exact fixed 1..8
  data-pin list and HAL_OUTPUT/HAL_INPUT modes qualify; anything else returns
  false so the caller falls back to the per-pin loops.
*/
inline bool bareDataBusIsFixed(const uint8_t dataPins[8]) {
  for (uint8_t i = 0; i < 8; i++) {
    if (dataPins[i] != (uint8_t)(BARE_LP_DATA0 + i)) return false;
  }
  return true;
}

inline bool frontendFastDataMode(const uint8_t dataPins[8], uint8_t mode) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  if (mode == HAL_OUTPUT) {
    halDdrSet(HAL_PORTA, 0xFF);
    return true;
  }
  if (mode == HAL_INPUT) {
    halDdrSet(HAL_PORTA, 0x00);
    halPortSet(HAL_PORTA, 0x00);
    return true;
  }
  return false;
}

inline bool frontendFastDataWrite(const uint8_t dataPins[8], uint8_t value) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  halPortSet(HAL_PORTA, value);
  return true;
}

inline bool frontendFastDataRead(const uint8_t dataPins[8], uint8_t& value) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  value = halPinGet(HAL_PORTA);
  return true;
}
