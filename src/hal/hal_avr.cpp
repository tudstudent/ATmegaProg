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


/* ---- ATmega2560 USART3 synchronous XPROG fast path (PDI and TPI) ----
   USART3: TXD3 = PJ1 (Arduino D14), RXD3 = PJ0 (Arduino D15),
   XCK3 = PJ2 (ATmega2560 TQFP-100 pin 65, not on the Arduino headers).
   Synchronous USART master, 8 data bits LSB-first, even parity, 2 stop bits,
   UCPOL=1 (data changes on falling XCK edge, sampled on rising edge; clock
   idle low). Sync master baud = F_CPU/(2*(UBRR+1)), so the ATmega2560 at
   16 MHz reaches at most 8 MHz (UBRR=0). TXD and RXD are tied externally
   through 220 ohm resistors to the single-wire PDI/TPI data line; XCK3
   drives PDI_CLK/TPICLK. Both PDI and TPI use the identical 8E2 frame
   format (AVRISP-MKII XPROGTarget_EnableTargetPDI/TPI). */
static bool halPdiUsartRxMode = false;

static void halPdiUsartTxMode(void) {
  if (!halPdiUsartRxMode) return;
  // Wait for the last TX frame to complete before switching direction.
  while (!(UCSR3A & (1 << TXC3))) {}
  UCSR3A |= (1 << TXC3);
  UCSR3B &= ~(1 << RXEN3);
  UCSR3B |= (1 << TXEN3);
  DDRJ |= (1 << PJ1);
  PORTJ |= (1 << PJ1);
  halPdiUsartRxMode = false;
}

// Configure USART3 as an 8E2 synchronous master at <= baudHz. UBRR is
// rounded up (ceil(F_CPU/(2*baudHz))-1) so the actual bit rate never exceeds
// the requested value; UBRR=0 gives F_CPU/2 (8 MHz at 16 MHz), the hardware
// maximum for synchronous master operation.
static void halUsart3Configure(uint32_t baudHz) {
  PRR1 &= (uint8_t)~(1 << PRUSART3);  // ensure USART3 clock is enabled
  uint32_t ubrr = 0;
  if (baudHz > 0) {
    const uint32_t denom = 2UL * baudHz;
    const uint32_t div = (F_CPU + denom - 1UL) / denom;
    if (div > 0) ubrr = div - 1UL;
    if (ubrr > 4095UL) ubrr = 4095UL;
  }
  UBRR3 = (uint16_t)ubrr;
  UCSR3A = (1 << TXC3) | (1 << RXC3);
  // UMSEL=01 synchronous USART; UPM=10 even parity (UPM31=1, UPM30=0);
  // USBS=1 two stop bits; UCSZ=11 8 data bits; UCPOL=1 data changes on
  // falling XCK and is sampled on rising XCK.
  UCSR3C = (1 << UMSEL30) | (1 << UPM31) |
           (1 << USBS3) | (1 << UCSZ31) | (1 << UCSZ30) | (1 << UCPOL3);
  UCSR3B = (1 << TXEN3);
  PORTJ |= (1 << PJ1);
  halPdiUsartRxMode = false;
}

// With TXEN set in synchronous master mode the clock runs continuously; hold
// TXD high for >= 32 idle clocks (>= 16 required by both PDI and TPI).
static void halUsart3IdleClocks(uint32_t baudHz, uint16_t minUs) {
  uint32_t idleUs = minUs;
  if (baudHz > 0) {
    const uint32_t scaled = (32000000UL + baudHz - 1UL) / baudHz;
    if (scaled > idleUs) idleUs = scaled;
  }
  if (idleUs > 65535UL) idleUs = 65535UL;
  halDelayUs((uint16_t)idleUs);
}

void halPdiUsartBegin(uint32_t baudHz) {
  // Ensure the USART releases the pins while we run the PDI enable sequence.
  UCSR3B = 0;
  UCSR3A = (1 << TXC3) | (1 << RXC3);
  UCSR3C = 0;
  DDRJ |= (1 << PJ1) | (1 << PJ2);   // TXD3, XCK3 outputs
  DDRJ &= ~(1 << PJ0);               // RXD3 input
  PORTJ |= (1 << PJ1) | (1 << PJ2);  // DATA high, clock high
  PORTJ &= ~(1 << PJ0);
  // XMEGA PDI physical enable: clock high + DATA low >= 100 us, then DATA
  // high >= 20 us (AVR079 / AVRISP-MKII XPROGTarget_EnableTargetPDI).
  PORTJ &= ~(1 << PJ1);
  halDelayUs(100);
  PORTJ |= (1 << PJ1);
  halDelayUs(20);

  halUsart3Configure(baudHz);
  // PDI needs >= 24 idle clocks (>= 16 required); keep >= 20 us.
  halUsart3IdleClocks(baudHz, 20);
}

void halTpiUsartBegin(uint32_t baudHz) {
  // TPI enable sequencing (VCC/RESET) is performed by the TPI engine through
  // the XPROG logical pins; here we only take over the USART3 TXD/RXD/XCK
  // pins, configure 8E2 synchronous master and provide the >= 16 (32 used)
  // TPICLK cycles with TPIDATA held high required by the TPI physical layer
  // (ATtiny4/5/9/10 DS40002060A section 15.3.1).
  PRR1 &= (uint8_t)~(1 << PRUSART3);
  UCSR3B = 0;
  UCSR3A = (1 << TXC3) | (1 << RXC3);
  UCSR3C = 0;
  DDRJ |= (1 << PJ1) | (1 << PJ2);   // TXD3, XCK3 outputs
  DDRJ &= ~(1 << PJ0);               // RXD3 input
  PORTJ |= (1 << PJ1) | (1 << PJ2);  // TPIDATA high, clock high
  PORTJ &= ~(1 << PJ0);
  halUsart3Configure(baudHz);
  halUsart3IdleClocks(baudHz, 16);
}

void halPdiUsartEnd(void) {
  UCSR3B = 0;
  UCSR3C = 0;
  UCSR3A = (1 << TXC3) | (1 << RXC3);
  DDRJ &= ~((1 << PJ1) | (1 << PJ2) | (1 << PJ0));
  PORTJ &= ~((1 << PJ1) | (1 << PJ2) | (1 << PJ0));
  halPdiUsartRxMode = false;
}

void halPdiUsartSendByte(uint8_t b) {
  halPdiUsartTxMode();
  while (!(UCSR3A & (1 << UDRE3))) {}
  UCSR3A |= (1 << TXC3);
  UDR3 = b;
}

void halPdiUsartBeginRx(void) {
  if (halPdiUsartRxMode) return;
  while (!(UCSR3A & (1 << TXC3))) {}
  UCSR3A |= (1 << TXC3);
  UCSR3B &= ~(1 << TXEN3);
  UCSR3B |= (1 << RXEN3);
  DDRJ &= ~(1 << PJ1);   // release PDI_DATA
  PORTJ &= ~(1 << PJ1);
  halPdiUsartRxMode = true;
}

uint8_t halPdiUsartRecvByte(uint8_t& out) {
  halPdiUsartBeginRx();
  const uint32_t start = halMillis();
  while (!(UCSR3A & (1 << RXC3))) {
    if ((uint32_t)(halMillis() - start) >= 5) return 1;
  }
  const uint8_t status = UCSR3A;
  const bool err = (status & ((1 << FE3) | (1 << DOR3) | (1 << UPE3))) != 0;
  out = UDR3;
  UCSR3A |= (1 << RXC3);
  return err ? 2 : 0;
}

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

/* ---- STK500v2 CMD_OSCCAL calibration clock (AVR053 C-clock) ----
   Timer1 CTC compare-match ISR toggles the selected MOSI pin via PINx.
   At 16 MHz OCR1A=243 gives a compare match every 244 CPU cycles
   (15.25 us half period -> 32,786.9 Hz, +0.058% from 32,768 Hz, well
   inside the AVR053 +/-1% target accuracy). Timer1 is not used elsewhere. */
static volatile uint8_t* halCalPinReg = 0;
static volatile uint8_t  halCalPinMask = 1;

void halCalClockStart(uint8_t port, uint8_t bitMask) {
  halCalPinReg = halAvrPinReg(port);
  halCalPinMask = bitMask;
  cli();
  TCCR1A = 0;
  TCCR1B = (1 << WGM12) | (1 << CS10);  // CTC, prescaler 1 (16 MHz)
  TCNT1 = 0;
  OCR1A = 243;                         // 244 cycles = 15.25 us half period
  TIFR1 = (1 << OCF1A);
  TIMSK1 = (1 << OCIE1A);
  sei();
}

void halCalClockStop(void) {
  TIMSK1 = 0;
  TCCR1B = 0;
  TCCR1A = 0;
}

ISR(TIMER1_COMPA_vect) {
  *halCalPinReg = halCalPinMask;       // writing 1 to PINx toggles PORTx
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
/*
  Timer2 CTC clock output. The ISR toggles the output pin by writing the bit
  mask to PINx (writing 1 to PINx toggles PORTx), same as the original
  frontend_shield.h implementation.
*/
static volatile uint8_t* halXtalPinPort = 0;
static volatile uint8_t  halXtalPinMask = 1;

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
