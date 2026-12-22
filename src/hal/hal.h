/*
  hal.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Portable hardware abstraction boundary. This header and everything that
  includes it (programmer/, protocol/, targets/, frontends/) must stay free
  of Arduino headers so the same code can be compiled on a host with a fake
  HAL for automated tests.

  On AVR the implementation is inline in hal_avr.h / hal_avr.cpp.
  On a host build (no __AVR__) the functions are provided by a host HAL.
*/

#pragma once

#include <stdint.h>
#include "../config.h"

/* Portable level/mode constants (numeric values match Arduino HIGH/LOW/INPUT/OUTPUT/INPUT_PULLUP) */
#define HAL_LOW           0
#define HAL_HIGH          1
#define HAL_INPUT         0
#define HAL_OUTPUT        1
#define HAL_INPUT_PULLUP  2

/* AVR port identifiers used by the port-bank API (ATmega2560 ports A..L). */
enum {
  HAL_PORTA = 0,
  HAL_PORTB,
  HAL_PORTC,
  HAL_PORTD,
  HAL_PORTE,
  HAL_PORTF,
  HAL_PORTG,
  HAL_PORTH,
  HAL_PORTJ,
  HAL_PORTK,
  HAL_PORTL,
  HAL_PORT_COUNT
};

/* ---- time ---- */
uint32_t halMillis(void);
void     halDelayMs(uint32_t ms);
void     halDelayUs(uint16_t us);

/* ---- raw port bank (register-level access used by frontends) ---- */
uint8_t halPortGet(uint8_t port);
void    halPortSet(uint8_t port, uint8_t value);
uint8_t halDdrGet(uint8_t port);
void    halDdrSet(uint8_t port, uint8_t value);
uint8_t halPinGet(uint8_t port);

/* ---- Arduino-numbered pins (shield 4053/LEDs/keys/hooks) ---- */
void    halPinMode(uint8_t pin, uint8_t mode);
void    halDigitalWrite(uint8_t pin, uint8_t level);
uint8_t halDigitalRead(uint8_t pin);
uint16_t halAnalogRead(uint8_t pin);

/* ---- serial byte stream ---- */
void    halSerialBegin(uint32_t baud);
bool    halSerialAvailable(void);
uint8_t halSerialRead(void);
void    halSerialWrite(uint8_t b);

/* ---- hardware SPI (shield IDC06 path or bare direct D50-D53 header) ---- */
void    halSpiBegin(void);
void    halSpiBeginTransaction(uint32_t clockHz);
void    halSpiEnd(void);
uint8_t halSpiTransfer(uint8_t b);

/* ---- programmable AVR068/STK500 clock output ----
   port/bitMask identify the output pin. PB7 (HAL_PORTB, mask 0x80 = Arduino
   D13) uses the Timer1 OC1C hardware toggle on both frontends; other shield
   pins fall back to a Timer2 CTC ISR toggling the pin (shield only).
   pscale is the raw AVR068 prescaler selector, masked & 0x07 on hardware:
     0 stopped; 1 /1; 2 /8; 3 /32; 4 /64; 5 /128; 6 /256; 7 /1024
   cmatch is the AVR068 compare match byte. f_out = F_CPU/(ps*(cmatch+1)*2).
   pscale effective 0 stops and releases the pin. */
void    halClockOutStart(uint8_t port, uint8_t bitMask, uint8_t pscale,
                         uint16_t cmatch);
void    halClockOutStop(void);

/* ---- STK500v2 CMD_OSCCAL calibration clock output (AVR053 C-clock) ----
   Drives a ~32.7869 kHz square wave (Timer4 CTC ISR at 16 MHz: 244 cycles
   per half period) on the given port/bit (ISP MOSI pin). Timer4 is free on
   both frontends (Timer1 is the clock-output timer). The host fake records
   the requested port/mask and start/stop events for tests. */
void    halCalClockStart(uint8_t port, uint8_t bitMask);
void    halCalClockStop(void);

/* ---- optional hardware-USART synchronous PDI fast path ----
   ATmega2560 USART3: TXD3=D14/PJ1, RXD3=D15/PJ0, XCK3=PJ2 (TQFP-100 pin 65).
   The application wires TXD3 and RXD3 each through a 220 ohm resistor to
   the target PDI_DATA line, and XCK3 directly to PDI_CLK, with a common
   ground. Target VCC is always supplied externally; 3.3 V XMEGA targets
   require level-safe wiring. */
void    halPdiUsartBegin(uint32_t baudHz); // PDI enable sequence + configure sync 8E2 master at baudHz + >=24 idle clocks
void    halTpiUsartBegin(uint32_t baudHz); // TPI: configure sync 8E2 master at baudHz + >=32 idle clocks (no PDI enable sequence)
void    halPdiUsartEnd(void);              // disable USART, tristate TXD/RXD/XCK (shared by PDI and TPI fast paths)
void    halPdiUsartSendByte(uint8_t b);    // transmit one 8E2 frame (shared by PDI and TPI fast paths)
void    halPdiUsartBeginRx(void);          // switch USART to RX (release TXD; shared by PDI and TPI fast paths)
uint8_t halPdiUsartRecvByte(uint8_t& out); // 0=OK, 1=timeout, 2=framing/parity/overrun error (shared)

#if defined(__AVR__)
#include "hal_avr.h"
#endif
