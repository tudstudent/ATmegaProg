/*
  app_shield.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shield frontend application logic: setup() body, loop() UI state machine
  (keys, package detection, MCU info view, LEDs, heartbeat, serial pump) and
  the ZIF package detection routine. Moved from ATmegaProg.ino / avr_setup.h.
  Only compiled into the shield firmware; empty in the bare build.
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include <stdint.h>

#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../protocol/parser.h"
#include "../protocol/commands.h"
#include "../targets/device_db.h"
#include "app_shield.h"

/* UI state (shield only; dropped from the bare build). */
static bool detectedPins[41];
static char deviceNameText[15];
static uint32_t detectTime = 0;

//*****************************************************************************
//                                Detect MCU                                  *
//*****************************************************************************
static uint8_t detectMCUsize() {
  bool pin;

  // Step 1 - all pins to ground
  for (uint8_t i = 1; i < 41; i++) {
    zifWrite(i, false);
    zifMode(i, HAL_OUTPUT);
    detectedPins[i] = false;
  }

  // Step 2 - detect bottom row
  for (uint8_t i = 20; i > 0; i--) {
    zifMode(i, HAL_INPUT_PULLUP);
    //delayMicroseconds(10);
    pin = zifRead(i);
    detectedPins[i] = pin;
    zifMode(i, HAL_OUTPUT);
    //delay(10);
  }

  // Step 3 - detect upper row
  for (uint8_t i = 21; i < 41; i++) {
    zifMode(i, HAL_INPUT_PULLUP);
    //delayMicroseconds(10);
    pin = zifRead(i);
    detectedPins[i] = pin;
    zifMode(i, HAL_OUTPUT);
    //delay(10);
  }

  // Step 4 - calculate DIL package
  uint8_t dpin = 0;
  for (uint8_t i = 21; i < 41; i++) {
    pin = detectedPins[i];
    if (!pin && !dpin) dpin = (41 - i) * 2;
    pin = detectedPins[41 - i];
    if (!pin && !dpin) dpin = (41 - i) * 2;
  }

  // Step 5 - all pins OFF
  for (uint8_t i = 1; i < 41; i++) {
    zifMode(i, HAL_INPUT);
  }
  return dpin;
}

void appShieldInit(Session& s) {
  // (SERIAL.begin(BAUDRATE) is done by appInit before this call)

  frontendInit();   // safe idle state for the D17/PH0 discharge sink
  halDelayMs(250); // wait for the OLED to power up
  uiBegin();
  uiPrintLogo();

  // High Voltage Selector setup
  halDigitalWrite(HVxP_ON_12V, HAL_HIGH);  // Disable HIGH VOLTAGE
  halPinMode(SELA, HAL_OUTPUT);
  halPinMode(SELB, HAL_OUTPUT);
  halPinMode(SELC, HAL_OUTPUT);
  halPinMode(HVxP_ON_12V, HAL_OUTPUT);

  // Voltage & Currency Sense setup
  halPinMode(VTG_PIN, HAL_INPUT);
  halPinMode(VPP_CSENSE, HAL_INPUT);
  uiAnalogInit();
  // analogReadResolution(10);

  // LEDs setup
  halDigitalWrite(LED_ERR, HAL_LOW);
  halDigitalWrite(LED_PROG, HAL_LOW);
  halPinMode(LED_RUN, HAL_OUTPUT);
  halPinMode(LED_ERR, HAL_OUTPUT);
  halPinMode(LED_PROG, HAL_OUTPUT);

  // Keys setup
  halPinMode(KEY_UP  , HAL_INPUT_PULLUP);
  halPinMode(KEY_DOWN, HAL_INPUT_PULLUP);
  halPinMode(KEY_OK  , HAL_INPUT_PULLUP);

  // ZIF40 setup
  for (uint8_t i = 1; i < 41; i++) {
    zifWrite(i, false);
    zifMode(i, HAL_INPUT);
  }

  // setup ATmega328
  s.currentMCUpackage = 0;

  // manual clock-out test helper (dedicated D13/PB7 clock output; the host
  // STK500 OSC_PSCALE/CMATCH parameters start/update it automatically)
  //xtalSetup(47);
  //delay(2000);
  //xtalSetup(0);

  // read & display VTARGET
  uiShowVTarget();
}

void appShieldPoll(Session& s) {
  uint32_t now = halMillis();
  // is pmode active?
  if (s.progMode) {
    uiAutoLedProg(true);
  } else {
    if (s.viewMode == VIEW_MODE_NONE)
      uiAutoLedProg(false);

    if (halDigitalRead(KEY_UP) == HAL_LOW) {
      // key up
      if (s.viewMode == VIEW_MODE_NONE)
        s.viewMode = VIEW_MODE_PACKAGE;
      else if (s.viewMode == VIEW_MODE_PACKAGE)
        s.viewMode = VIEW_MODE_MCUINFO;
      else {
        s.viewMode = VIEW_MODE_PACKAGE; //VIEW_MODE_NONE;
        if (xtalPin) xtalSetup(0);
        else xtalSetup(47);
      }
      halDelayMs(300);

    } else if (s.viewMode == VIEW_MODE_MCUINFO && \
      detectTime + 1000 < now) {
      detectTime = now;
      bool model = findDevice(s.signature[1], s.signature[2], deviceNameText);
      uiPrintInfo(s, model, deviceNameText);
      uiAutoLedProg(false);

    } else if (s.viewMode == VIEW_MODE_PACKAGE && \
      detectTime + 1000 < now) { // detection every 1 second
      detectTime = now;
      uint8_t sz = detectMCUsize();
      if (sz) {
        if (sz == 28) {
          s.currentMCUpackage = 1;
        } else if (sz == 20) {
          if (detectedPins[5] == HAL_LOW && detectedPins[36] == HAL_LOW) {
            s.currentMCUpackage = 3;
          } else {
            s.currentMCUpackage = 2;
          }
        } else if (sz == 14) {
          s.currentMCUpackage = 4;
        } else if (sz == 8) {
          s.currentMCUpackage = 5;
        }
        if (s.signature[0] != 0x1E) {
          s.STKError = 0;
          halDigitalWrite(13, HAL_HIGH);
          signatureReadISP(s);
          s.viewMode = VIEW_MODE_PACKAGE;
          halDigitalWrite(13, HAL_LOW);
        }
        bool model = findDevice(s.signature[1], s.signature[2], deviceNameText);
        uiViewMcu(s, sz, s.currentMCUpackage, model, deviceNameText);
        if (!s.STKError)
          uiAutoLedProg(halDigitalRead(LED_PROG) == HAL_LOW);
      } else {
        uiAutoLedProg(false);
        s.currentMCUpackage = 0;
        s.signature[0] = 0;
        s.signature[1] = 0;
        s.signature[2] = 0;
        //viewMCU(0, 0);
        //delay(1000);
        uiPrintLogo();
      }
      //delay(300);
    }
  } // end if progMode

  // is there an error?
  uiAutoLedErr(s.STKError != 0);

  // light the heartbeat LED
  uiHeartbeat();

  while (halSerialAvailable()) {
    stk500v2Process(s, halSerialRead());
  }
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
