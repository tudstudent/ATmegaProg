/*
  hal_avr.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  AVR-only, non-inline HAL pieces: Arduino hardware SPI wrapper and the
  shield Timer2 clock output (100 kHz on an arbitrary ZIF pin, previously
  inline in frontend_shield.h).
*/

#include "hal.h"

#if defined(__AVR__)

#include <Arduino.h>
#include <SPI.h>

void halSpiBegin(void) {
  SPI.begin();
}

void halSpiBeginTransaction(uint32_t clockHz) {
  SPI.beginTransaction(SPISettings(clockHz, MSBFIRST, SPI_MODE0));
}

void halSpiEnd(void) {
  SPI.end();
}

uint8_t halSpiTransfer(uint8_t b) {
  return SPI.transfer(b);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
/*
  Timer2 CTC clock output. The ISR toggles the output pin by writing the bit
  mask to PINx (writing 1 to PINx toggles PORTx), same as the original
  frontend_shield.h implementation.
*/
static volatile uint8_t* halXtalPinPort = 0;
static volatile uint8_t  halXtalPinMask = 1;

static volatile uint8_t* halAvrPinReg(uint8_t port) {
  if (port == HAL_PORTA) return &PINA;
  if (port == HAL_PORTB) return &PINB;
  if (port == HAL_PORTC) return &PINC;
  if (port == HAL_PORTD) return &PIND;
  if (port == HAL_PORTE) return &PINE;
  if (port == HAL_PORTF) return &PINF;
  if (port == HAL_PORTG) return &PING;
  if (port == HAL_PORTH) return &PINH;
  if (port == HAL_PORTJ) return &PINJ;
  if (port == HAL_PORTK) return &PINK;
  if (port == HAL_PORTL) return &PINL;
  return &PINB;
}

void halClockOutStart(uint8_t port, uint8_t bitMask) {
  halXtalPinPort = halAvrPinReg(port);
  halXtalPinMask = bitMask;

  cli();
  TCCR2A = (1 << WGM21);    // CTC mode
  TCCR2B = (1 << CS20);     // Prescaler = 1 (16 MHz)
  OCR2A = 80;               // ~100 kHz
  TIMSK2 = (1 << OCIE2A);
  sei();
}

void halClockOutStop(void) {
  TIMSK2 = 0;
}

ISR(TIMER2_COMPA_vect) {
  *halXtalPinPort = halXtalPinMask;
  *halXtalPinPort = halXtalPinMask;
}
#else
/* Bare fixture: no clock output hardware. */
void halClockOutStart(uint8_t /*port*/, uint8_t /*bitMask*/) {}
void halClockOutStop(void) {}
#endif

#endif /* __AVR__ */
