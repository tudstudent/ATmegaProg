/*
  hal_avr.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  AVR-only, non-inline HAL pieces: Arduino hardware SPI wrapper, the
  programmable AVR068/STK500 clock output (Timer1 OC1C hardware toggle on
  PB7/D13 for both frontends; shield-only Timer2 CTC ISR fallback for
  arbitrary ZIF pins) and the CMD_OSCCAL AVR053 calibration clock (Timer4).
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

uint16_t halAnalogRead(uint8_t pin) {
  // 10-bit ADC reading (0..1023), used by the shield VTG_PIN target-voltage
  // sense (stock voltageSense(): volts x10 = raw / 20). Bare has no VTG
  // sense circuit and frontendReadVTarget() returns its emulated value
  // without calling this.
  return (uint16_t)analogRead(pin);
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
   Timer4 CTC compare-match ISR toggles the selected MOSI pin via PINx.
   At 16 MHz OCR4A=243 gives a compare match every 244 CPU cycles
   (15.25 us half period -> 32,786.9 Hz, +0.058% from 32,768 Hz, well
   inside the AVR053 +/-1% target accuracy). Timer4 is free on both
   frontends: Timer1 drives the PB7 clock output, Timer0 is the Arduino
   millis/micros timebase and Timer3 is used for the shield LED_RUN PWM. */
static volatile uint8_t* halCalPinReg = 0;
static volatile uint8_t  halCalPinMask = 1;

void halCalClockStart(uint8_t port, uint8_t bitMask) {
  halCalPinReg = halAvrPinReg(port);
  halCalPinMask = bitMask;
  uint8_t sreg = SREG;
  cli();
  TCCR4A = 0;
  TCCR4B = 0;
  TCNT4 = 0;
  OCR4A = 243;                         // 244 cycles = 15.25 us half period
  TIFR4 = (1 << OCF4A) | (1 << TOV4);
  TIMSK4 = (1 << OCIE4A);
  TCCR4B = (1 << WGM42) | (1 << CS40); // CTC, prescaler 1 (16 MHz), start last
  SREG = sreg;
}

void halCalClockStop(void) {
  uint8_t sreg = SREG;
  cli();
  TIMSK4 = 0;
  TCCR4B = 0;
  TCCR4A = 0;
  TCNT4 = 0;
  TIFR4 = (1 << OCF4A) | (1 << TOV4);
  SREG = sreg;
}

ISR(TIMER4_COMPA_vect) {
  *halCalPinReg = halCalPinMask;       // writing 1 to PINx toggles PORTx
}

/* ---- programmable AVR068/STK500 clock output ----
   PB7 (Arduino D13) is OC1C (ATmega2560 DS 2549Q Table 13-6 / section
   13.3.2). Timer1 CTC mode (WGM13:12 = 01, TOP = OCR1A) with non-PWM
   COM1C1:0 = 01 toggles OC1C on compare match; OCR1C = OCR1A makes the C
   comparator match once per timer cycle, giving a 50% duty square wave
   with no CPU/interrupt load:
       f_out = F_CPU / (ps * (cmatch + 1) * 2)
   AVR068 prescalers 3 (/32) and 5 (/128) are realised exactly by keeping
   a smaller Timer1 prescaler and scaling OCR1A (4*cmatch+3 / 2*cmatch+1),
   so OCR1A stays <= 1023 for every cmatch byte. */
static bool halOc1cActive = false;

static void halClockOutDisconnectTimersLocked(void) {
  // Stop and disconnect Timer1 (OC1C output compare released).
  TIMSK1 = 0;
  TCCR1B = 0;
  TCCR1A = 0;
  TCNT1 = 0;
  TIFR1 = (1 << OCF1A) | (1 << OCF1B) | (1 << OCF1C) | (1 << TOV1);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  TIMSK2 = 0;
  TCCR2B = 0;
  TCCR2A = 0;
  TCNT2 = 0;
  TIFR2 = (1 << OCF2A) | (1 << TOV2);
#endif
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
/*
  Timer2 CTC fallback clock output for arbitrary shield ZIF pins. The ISR
  toggles the output pin once per compare match by writing the bit mask to
  PINx (writing 1 to PINx toggles PORTx). TCCR2B CS bits 1..7 use the same
  /1.. /1024 prescaler table as AVR068. OCR2A is clamped upward so the
  timer period is at least ~32 CPU cycles (avoids interrupt storms on
  manual high-frequency requests); the PB7/Timer1 hardware path above is
  never clamped.
*/
static volatile uint8_t* halXtalPinPort = 0;
static volatile uint8_t  halXtalPinMask = 1;

static uint8_t halClockOutTimer2MinOcr(uint8_t ps) {
  // Minimum OCR2A so that ps * (OCR2A + 1) >= 32 CPU cycles.
  if (ps >= 3) return 0;
  if (ps == 2) return 3;   // /8:  4 ticks (OCR2A+1=4) -> 32 cycles
  return 31;               // /1: 32 ticks (OCR2A+1=32) -> 32 cycles
}

ISR(TIMER2_COMPA_vect) {
  *halXtalPinPort = halXtalPinMask;    // single toggle per compare match
}
#endif

void halClockOutStart(uint8_t port, uint8_t bitMask, uint8_t pscale,
                      uint16_t cmatch) {
  const uint8_t ps = (uint8_t)(pscale & 0x07);
  if (ps == 0) {
    halClockOutStop();
    return;
  }

  const uint8_t sreg = SREG;
  cli();
  halClockOutDisconnectTimersLocked();

  if (port == HAL_PORTB && bitMask == 0x80) {
    uint8_t cs = 1;
    uint16_t ocr = cmatch;
    switch (ps) {
      case 1: cs = 1; ocr = cmatch; break;                        // /1
      case 2: cs = 2; ocr = cmatch; break;                        // /8
      case 3: cs = 2; ocr = (uint16_t)(4u * cmatch + 3u); break;  // /8 * (4n)
      case 4: cs = 3; ocr = cmatch; break;                        // /64
      case 5: cs = 3; ocr = (uint16_t)(2u * cmatch + 1u); break;  // /64 * (2n)
      case 6: cs = 4; ocr = cmatch; break;                        // /256
      default: cs = 5; ocr = cmatch; break;                       // /1024
    }
    // Drive PB7 low before the compare output takes over, then configure
    // Timer1 CTC toggle OC1C with OCR1C = OCR1A; start TCCR1B last.
    PORTB &= (uint8_t)~(1u << 7);
    DDRB |= (uint8_t)(1u << 7);
    TCCR1A = 0;
    TCCR1B = 0;
    TCNT1 = 0;
    OCR1A = ocr;
    OCR1C = ocr;
    TIFR1 = (1 << OCF1A) | (1 << OCF1B) | (1 << OCF1C) | (1 << TOV1);
    TIMSK1 = 0;
    TCCR1A = (1 << COM1C0);               // toggle OC1C on compare match
    TCCR1B = (uint8_t)((1 << WGM12) | cs); // CTC, prescaler bits, start
    halOc1cActive = true;
  } else {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
    // Release PB7 if the hardware OC1C output was previously active.
    if (halOc1cActive) {
      DDRB &= (uint8_t)~(1u << 7);
      PORTB &= (uint8_t)~(1u << 7);
      halOc1cActive = false;
    }
    halXtalPinPort = halAvrPinReg(port);
    halXtalPinMask = bitMask;
    uint16_t ocr2 = cmatch > 255u ? 255u : cmatch;
    const uint8_t minOcr = halClockOutTimer2MinOcr(ps);
    if (ocr2 < minOcr) ocr2 = minOcr;
    TCCR2A = 0;
    TCCR2B = 0;
    TCNT2 = 0;
    OCR2A = ocr2;
    TIFR2 = (1 << OCF2A) | (1 << TOV2);
    TCCR2A = (1 << WGM21);   // CTC mode
    TIMSK2 = (1 << OCIE2A);
    TCCR2B = ps;              // CS22:20 = AVR068 prescaler 1..7, start last
#else
    // Bare frontend: only the PB7/Timer1 OC1C hardware path exists.
    if (halOc1cActive) {
      DDRB &= (uint8_t)~(1u << 7);
      PORTB &= (uint8_t)~(1u << 7);
      halOc1cActive = false;
    }
    (void)port;
    (void)bitMask;
#endif
  }
  SREG = sreg;
}

void halClockOutStop(void) {
  const uint8_t sreg = SREG;
  cli();
  halClockOutDisconnectTimersLocked();
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  halXtalPinPort = 0;
  halXtalPinMask = 0;
#endif
  if (halOc1cActive) {
    DDRB &= (uint8_t)~(1u << 7);   // release PB7 to input when stopped
    PORTB &= (uint8_t)~(1u << 7);
    halOc1cActive = false;
  }
  SREG = sreg;
}

#endif /* __AVR__ */
