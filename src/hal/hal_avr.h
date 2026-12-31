/*
  hal_avr.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Inline AVR implementation of the portable HAL (Arduino core + direct
  register access). Included from hal.h when compiling for AVR.
  The non-inline AVR-only parts (hardware SPI, Timer1 OC1C / Timer2 clock
  output, Timer4 calibration clock) live in hal_avr.cpp.
*/

#pragma once

#include <Arduino.h>
#include "hal.h"

/* Serial port selection (was in ATmegaProg.ino before the split). */
#undef SERIAL
#ifdef SERIAL_PORT_USBVIRTUAL
  #define SERIAL SERIAL_PORT_USBVIRTUAL
#else
  #define SERIAL Serial
#endif

/* ---- time ---- */
inline uint32_t halMillis(void) { return millis(); }
inline void halDelayMs(uint32_t ms) { delay(ms); }
inline void halDelayUs(uint16_t us) {
  // Arduino AVR delayMicroseconds(1) returns immediately (the busy loop
  // needs >= 2 us worth of cycles at 16 MHz), so a requested 1 us settle
  // would be a no-op. Use the smallest real delay (2 us) for 1 us requests
  // so HVPP control/XTAL strobe setup, hold and access waits are real.
  if (us == 1) delayMicroseconds(2);
  else if (us > 1) delayMicroseconds(us);
}

/* ---- port bank ---- */
inline uint8_t halPortGet(uint8_t port) {
  switch (port) {
    case HAL_PORTA: return PORTA;
    case HAL_PORTB: return PORTB;
    case HAL_PORTC: return PORTC;
    case HAL_PORTD: return PORTD;
    case HAL_PORTE: return PORTE;
    case HAL_PORTF: return PORTF;
    case HAL_PORTG: return PORTG;
    case HAL_PORTH: return PORTH;
    case HAL_PORTJ: return PORTJ;
    case HAL_PORTK: return PORTK;
    case HAL_PORTL: return PORTL;
    default: return 0;
  }
}

inline void halPortSet(uint8_t port, uint8_t value) {
  switch (port) {
    case HAL_PORTA: PORTA = value; break;
    case HAL_PORTB: PORTB = value; break;
    case HAL_PORTC: PORTC = value; break;
    case HAL_PORTD: PORTD = value; break;
    case HAL_PORTE: PORTE = value; break;
    case HAL_PORTF: PORTF = value; break;
    case HAL_PORTG: PORTG = value; break;
    case HAL_PORTH: PORTH = value; break;
    case HAL_PORTJ: PORTJ = value; break;
    case HAL_PORTK: PORTK = value; break;
    case HAL_PORTL: PORTL = value; break;
    default: break;
  }
}

inline uint8_t halDdrGet(uint8_t port) {
  switch (port) {
    case HAL_PORTA: return DDRA;
    case HAL_PORTB: return DDRB;
    case HAL_PORTC: return DDRC;
    case HAL_PORTD: return DDRD;
    case HAL_PORTE: return DDRE;
    case HAL_PORTF: return DDRF;
    case HAL_PORTG: return DDRG;
    case HAL_PORTH: return DDRH;
    case HAL_PORTJ: return DDRJ;
    case HAL_PORTK: return DDRK;
    case HAL_PORTL: return DDRL;
    default: return 0;
  }
}

inline void halDdrSet(uint8_t port, uint8_t value) {
  switch (port) {
    case HAL_PORTA: DDRA = value; break;
    case HAL_PORTB: DDRB = value; break;
    case HAL_PORTC: DDRC = value; break;
    case HAL_PORTD: DDRD = value; break;
    case HAL_PORTE: DDRE = value; break;
    case HAL_PORTF: DDRF = value; break;
    case HAL_PORTG: DDRG = value; break;
    case HAL_PORTH: DDRH = value; break;
    case HAL_PORTJ: DDRJ = value; break;
    case HAL_PORTK: DDRK = value; break;
    case HAL_PORTL: DDRL = value; break;
    default: break;
  }
}

inline uint8_t halPinGet(uint8_t port) {
  switch (port) {
    case HAL_PORTA: return PINA;
    case HAL_PORTB: return PINB;
    case HAL_PORTC: return PINC;
    case HAL_PORTD: return PIND;
    case HAL_PORTE: return PINE;
    case HAL_PORTF: return PINF;
    case HAL_PORTG: return PING;
    case HAL_PORTH: return PINH;
    case HAL_PORTJ: return PINJ;
    case HAL_PORTK: return PINK;
    case HAL_PORTL: return PINL;
    default: return 0;
  }
}

/* ---- Arduino-numbered pins ---- */
inline void halPinMode(uint8_t pin, uint8_t mode) { pinMode(pin, mode); }
inline void halDigitalWrite(uint8_t pin, uint8_t level) { digitalWrite(pin, level); }
inline uint8_t halDigitalRead(uint8_t pin) { return digitalRead(pin) ? HAL_HIGH : HAL_LOW; }

/* ---- serial ---- */
inline void halSerialBegin(uint32_t baud) { SERIAL.begin(baud); }
inline bool halSerialAvailable(void) { return SERIAL.available() != 0; }
inline uint8_t halSerialRead(void) { return (uint8_t)SERIAL.read(); }
inline void halSerialWrite(uint8_t b) { SERIAL.print((char)b); }
