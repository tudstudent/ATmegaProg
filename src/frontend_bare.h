/*
  frontend_bare.h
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
*/

#pragma once

#ifndef ARDUINO_AVR_MEGA2560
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

// PORTC bit map for logical control pins
inline uint8_t bareCtrlMask(uint8_t pinIdx) {
  switch (pinIdx) {
    case BARE_LP_PAGEL: return (1 << PC1);  // D36
    case BARE_LP_XA1:   return (1 << PC2);  // D35
    case BARE_LP_XA0:   return (1 << PC3);  // D34
    case BARE_LP_BS1:   return (1 << PC4);  // D33
    case BARE_LP_BS2:   return (1 << PC0);  // D37
    case BARE_LP_OE:    return (1 << PC6);  // D31
    case BARE_LP_WR:    return (1 << PC5);  // D32
    case BARE_LP_RDY:   return (1 << PC7);  // D30
    default:            return 0;
  }
}

inline void zifMode(uint8_t pinIdx, uint8_t mode) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    if (mode == OUTPUT) {
      DDRA |= mask;
    } else {
      DDRA &= ~mask;
      if (mode == INPUT_PULLUP) PORTA |= mask;
      else                      PORTA &= ~mask;
    }
    return;
  }

  if (pinIdx == BARE_LP_XTAL) {
    uint8_t mask = (1 << PD7);
    if (mode == OUTPUT) {
      DDRD |= mask;
    } else {
      DDRD &= ~mask;
      if (mode == INPUT_PULLUP) PORTD |= mask;
      else                      PORTD &= ~mask;
    }
    return;
  }

  uint8_t mask = bareCtrlMask(pinIdx);
  if (!mask) return;

  // RDY (PC7) is always an input; ignore attempts to drive it.
  if (pinIdx == BARE_LP_RDY) {
    DDRC &= ~mask;
    PORTC &= ~mask;
    return;
  }

  if (mode == OUTPUT) {
    DDRC |= mask;
  } else {
    DDRC &= ~mask;
    if (mode == INPUT_PULLUP) PORTC |= mask;
    else                      PORTC &= ~mask;
  }
}

inline void zifWrite(uint8_t pinIdx, bool state) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    if (state) PORTA |= mask;
    else       PORTA &= ~mask;
    return;
  }

  if (pinIdx == BARE_LP_XTAL) {
    if (state) PORTD |= (1 << PD7);
    else       PORTD &= ~(1 << PD7);
    return;
  }

  uint8_t mask = bareCtrlMask(pinIdx);
  if (!mask || pinIdx == BARE_LP_RDY) return;

  if (state) PORTC |= mask;
  else       PORTC &= ~mask;
}

inline bool zifRead(uint8_t pinIdx) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    uint8_t mask = 1 << (pinIdx - BARE_LP_DATA0);
    return (PINA & mask) != 0;
  }

  if (pinIdx == BARE_LP_RDY) {
    return (PINC & (1 << PC7)) != 0;
  }

  if (pinIdx == BARE_LP_XTAL) {
    return (PIND & (1 << PD7)) != 0;
  }

  return false;
}

// --- frontend hooks ---------------------------------------------------------

inline void frontendInit() {
  // Safe idle state first: 12 V OFF, low-side sink ON (target held in reset).
  PORTG &= ~(1 << PG2);   // D39 = 0, 12 V off
  DDRG  |=  (1 << PG2);

  PORTG |=  (1 << PG1);   // D40 = 1, RESET pulled low
  DDRG  |=  (1 << PG1);

  // Bus/control/XTAL start as inputs, low (no drive into target).
  DDRA = 0x00; PORTA = 0x00;
  DDRC = 0x00; PORTC = 0x00;
  DDRD &= ~(1 << PD7); PORTD &= ~(1 << PD7);
}

inline void frontendResetLow(uint8_t /*resetPin*/, bool active) {
  DDRG |= (1 << PG1);
  if (active) PORTG |=  (1 << PG1);   // sink ON  -> target RESET low
  else        PORTG &= ~(1 << PG1);   // sink OFF
}

inline void frontendHvOn(uint8_t /*hvppPin*/) {
  // Release RESET-low sink first, wait dead time, then apply 12 V.
  PORTG &= ~(1 << PG1);   // low-side sink off
  delayMicroseconds(2);
  PORTG |=  (1 << PG2);   // 12 V high-side switch on
}

inline void frontendHvOff() {
  PORTG &= ~(1 << PG2);   // 12 V switch off
  delayMicroseconds(2);
  PORTG |=  (1 << PG1);   // hold RESET low again
}

inline bool frontendHvFault() {
  // No 12 V current-sense divider is wired on the bare fixture.
  return false;
}

inline void frontendDisconnect() {
  // Keep 12 V off and RESET held low while GPP target VDD remains present.
  PORTG &= ~(1 << PG2);
  PORTG |=  (1 << PG1);
  DDRG  |=  (1 << PG2) | (1 << PG1);

  // Release programming bus/control/XTAL lines.
  DDRA = 0x00; PORTA = 0x00;
  DDRC = 0x00; PORTC = 0x00;
  DDRD &= ~(1 << PD7); PORTD &= ~(1 << PD7);
}
