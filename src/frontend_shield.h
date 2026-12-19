/*
  frontend_shield.h
  Stock ATmegaProg Mega 2560 shield frontend (ZIF40 + 4053 + OLED/keys).

  Pin mapping and hardware behaviour preserved from upstream rocob/ATmegaProg.
*/

#pragma once

#if defined(ARDUINO_AVR_MEGA2560)
  #define SELA        6
  #define SELB        7
  #define SELC        8
  #define HVxP_ON_12V 9
  #define VPP_CSENSE  2
  #define LED_RUN     5
  #define LED_ERR     4
  #define LED_PROG    3
  #define KEY_UP      12  // PB6 / 47
  #define KEY_DOWN    11  // PB5 / 46
  #define KEY_OK      10  // PB4 / 45
  #define VTG_PIN     54  // A0
  #define VTG_REF     INTERNAL2V56 // DEFAULT

  // PROGMODE_ISP External IDC6 Connector
  #define IDC06_PIN_RESET 41  // 53; // PB0
  #define IDC06_PIN_MOSI  43  // 51; // PB2
  #define IDC06_PIN_MISO  44  // 50; // PB3
  #define IDC06_PIN_SCK   42  // 52; // PB1
#else
  #error "Shield frontend requires ATmega2560"
#endif

volatile uint8_t* const DDR_REGS[]  = { &DDRF, &DDRK, &DDRL, &DDRC, &DDRA, &DDRB };
volatile uint8_t* const PORT_REGS[] = { &PORTF, &PORTK, &PORTL, &PORTC, &PORTA, &PORTB };
volatile uint8_t* const PIN_REGS[]  = { &PINF, &PINK, &PINL, &PINC, &PINA, &PINB };

volatile uint8_t  xtalPin     = 0;
volatile uint8_t* xtalPinPort = 0;
volatile uint8_t  xtalPinMask = 1;

// Direction setup (mode: 1 = OUTPUT, 0 = INPUT, 2 = INPUT_PULLUP)
inline void zifMode(uint8_t pinIdx, uint8_t mode) {
  uint8_t port = pinIdx >> 3;
  uint8_t mask = (1 << (pinIdx & 7));

  if (mode == OUTPUT)
    *DDR_REGS[port] |= mask;
  else {
    *DDR_REGS[port] &= ~mask;

    if (mode == INPUT_PULLUP)
      *PORT_REGS[port] |= mask;
    else
      *PORT_REGS[port] &= ~mask;
  }
}

// Write HIGH/LOW
inline void zifWrite(uint8_t pinIdx, bool state) {
  uint8_t port = pinIdx >> 3;
  uint8_t mask = (1 << (pinIdx & 7));

  if (state) *PORT_REGS[port] |= mask;
  else       *PORT_REGS[port] &= ~mask;
}

// Read state of pin
inline bool zifRead(uint8_t pinIdx) {
  uint8_t port = pinIdx >> 3;
  uint8_t mask = (1 << (pinIdx & 7));

  return (*PIN_REGS[port] & mask);
}

inline void xtalSetup(uint8_t p) {
  if (!p || p > 48) { // ZERO disable timer
    TIMSK2 = 0;
    zifMode(xtalPin, INPUT);
    xtalPin = 0;
    return;
  }
  zifMode(p, OUTPUT);       // Enable output clock
  xtalPin = p;
  xtalPinPort = PIN_REGS[(p >> 3)];
  xtalPinMask = 1 << (p & 7);

  cli();
  TCCR2A = (1 << WGM21);    // CTC mode
  TCCR2B = (1 << CS20);     // Prescaler = 1 (16 MHz)
  OCR2A = 80;               // ~100 kHz
  TIMSK2 = (1 << OCIE2A);
  sei();
}

ISR(TIMER2_COMPA_vect) {
  *xtalPinPort = xtalPinMask;
  *xtalPinPort = xtalPinMask;
}

// Route the 4053 to the requested ZIF socket pin while HV is disabled.
// Preserved from upstream avr_setup.h.
inline void HV_apply(uint8_t p) {
  digitalWrite(HVxP_ON_12V, HIGH);  // disable HV output

  if (p == 9) {
    digitalWrite(SELA, LOW);
    digitalWrite(SELB, LOW);
    digitalWrite(SELC, LOW);
  } else if (p == 31) {
    digitalWrite(SELA, HIGH);
    digitalWrite(SELB, LOW);
    digitalWrite(SELC, LOW);
  } else if (p == 10) {
    digitalWrite(SELA, LOW);
    digitalWrite(SELB, HIGH);
    digitalWrite(SELC, LOW);
  } else if (p == 1) {
    digitalWrite(SELA, HIGH);
    digitalWrite(SELB, HIGH);
    digitalWrite(SELC, LOW);
  } else if (p == 41) {       // used for IDC06 Connector
    digitalWrite(SELA, LOW);
    digitalWrite(SELB, LOW);
    digitalWrite(SELC, HIGH);
  } else if (p == 4) {
    digitalWrite(SELA, HIGH);
    digitalWrite(SELB, LOW);
    digitalWrite(SELC, HIGH);
  } else {
    digitalWrite(SELA, HIGH);
    digitalWrite(SELB, HIGH);
    digitalWrite(SELC, HIGH);
  }
}

// --- frontend hooks ---------------------------------------------------------

inline void frontendInit() {
  // Shield pin setup is done in the main setup() UI block, as upstream.
}

// active=true => pull target RESET low through the selected ZIF pin (4053 default path)
inline void frontendResetLow(uint8_t resetPin, bool active) {
  zifMode(resetPin, OUTPUT);
  zifWrite(resetPin, active ? LOW : HIGH);
}

inline void frontendHvOn(uint8_t hvppPin) {
  HV_apply(hvppPin);
  digitalWrite(HVxP_ON_12V, LOW);   // LOW value power switch ON 12V
}

inline void frontendHvOff() {
  digitalWrite(HVxP_ON_12V, HIGH);  // HIGH value power switch OFF 12V
}

inline bool frontendHvFault() {
  return digitalRead(VPP_CSENSE) != 0;
}

inline void frontendDisconnect() {
  // Stock shield releases all ZIF pins via setupHVxP(false).
}
