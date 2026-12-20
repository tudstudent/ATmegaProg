/*
  ui_u8g2.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shield-only OLED/UI implementation (U8g2 SSD1306 128x32, HW I2C) moved out
  of ATmegaProg.ino. Only compiled into the shield firmware; in the bare
  build this translation unit is empty (no U8g2/Wire dependency).
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <stdio.h>

#include "ui.h"
#include "../V2commands.h"
#include "../programmer/session.h"
#include "../frontends/frontend_shield.h"

//U8G2_SSD1312_128X64_NONAME_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
//U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
//U8G2_SH1106_128X64_NONAME_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
//U8G2_SH1107_SEEED_128X128_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

/*
  Vendor status LED latch. While active, PARAM_SCRATCHMONKEY_STATUS_LEDS owns
  LED_PROG/LED_ERR/LED_RUN: auto updates and the heartbeat PWM are suppressed
  until reboot (no protocol command releases the latch; last SET wins).
*/
static bool statusLedOverride = false;

static void applyStatusLedMask(uint8_t mask) {
  digitalWrite(LED_PROG, (mask & SCRATCHMONKEY_PGM_LED) ? HIGH : LOW);
  digitalWrite(LED_ERR,  (mask & SCRATCHMONKEY_ERR_LED) ? HIGH : LOW);
  digitalWrite(LED_RUN,  (mask & (SCRATCHMONKEY_RDY_LED | SCRATCHMONKEY_VFY_LED)) ? HIGH : LOW);
}

static void lcdClear(Session& s) {
  display.clearDisplay();
  display.setCursor(0, 8);
  s.newClear = false;
  s.viewMode = VIEW_MODE_NONE;
}

static void lcdPrintLogo() {
  display.clearBuffer();
  display.setFontMode(1);
  display.setFont(u8g2_font_lubB14_tr);  // u8g2_font_cu12_tr
  display.setCursor(0, 16);
  display.print("ATmegaProg");
  display.drawHLine(0, 18, 56);
  display.drawHLine(74, 18, 38);
  display.sendBuffer();
  display.setFont(u8g2_font_6x10_tr);   // u8g2_font_squeezed_b7_tr
}

static void lcdPrintHex(uint32_t c, char e = ' ') {
  uint16_t x = display.getCursorX();
  uint16_t y = display.getCursorY();
  if (x > 120) {
    if (y < 64) display.setCursor(0, y + 8);
    else {
      // display.clearBuffer();
      // display.setCursor(0, 8);
      return;
    }
  }
  if (c < 16) display.print(0);
  display.print(c, HEX);
  if (e == ' ')
    display.setCursor(display.getCursorX() + 4, display.getCursorY());
  else display.print(e);
  display.sendBuffer();
}

static void lcdPrintln(const char* c) {
  display.setCursor(display.getCursorX(), display.getCursorY() + 8);
  display.print(c);
  display.sendBuffer();
}

static char* calcSize(uint8_t s) {
  static char buffer[10];

  if (s < 0x8F) {
    return (char*)"-";
  } else if (s == 0x8F) {
    return (char*)"512 B";
  } else if (s < 0x9A) {
    uint16_t size = 1 << (s & 0x0F);
    sprintf(buffer, "%u kB", size);
    return buffer;
  } else {
    return (char*)"big";
  }
}

static uint8_t voltageSense() {
  pinMode(VTG_PIN, INPUT);
  delayMicroseconds(10);
  uint16_t v = analogRead(VTG_PIN);
  return v/20;
}

// --- UI sink API (ui.h) ------------------------------------------------------

void uiBegin() {
  display.begin();
}

void uiPrintLogo() {
  lcdPrintLogo();
}

void uiAnalogInit() {
  analogReference(VTG_REF);
}

void uiShowVTarget() {
  // read & display VTARGET
  display.setCursor(0, 32);
  uint8_t vtg = voltageSense();
  display.print("ISP VTARGET: ");
  display.print(vtg/10);
  display.print(".");
  display.print(vtg%10);
  display.print("V");
  display.sendBuffer();
}

void uiViewMcu(const Session& s, uint8_t pinCount, uint8_t type, bool model, const char* name) {
  display.clearBuffer();
  display.setCursor(4, 7);
  uint8_t half = pinCount / 2;
  // display.print("12345678901234567890");
  for (uint8_t i = 40; i > 20; i--) {
    display.print((half > 0) ? char((i + pinCount - 40) % 10 + 48) : char(124));
    if (half) half--;
  }
  display.drawFrame(0, 8, 128, 15);
  display.drawCircle(4, 18, 2);
  display.setCursor(4, 32);
  half = pinCount / 2;
  // display.print("12345678901234567890");
  for (uint8_t i = 1; i < 21; i++) {
    display.print((half > 0) ? char(i % 10 + 48) : char(124));
    if (half) half--;
  }
  if (s.signature[0] == 0x1E && s.progMode == 0) {
    if (model) {
      display.setCursor(24, 19);
      display.print(name);
    } else {
      display.setCursor(12, 19),
      display.print("Unknown ");
      for (uint8_t i = 0; i < 3; i++) {
        if (s.signature[i] < 16) display.print(0);
        display.print(s.signature[i], HEX);
      }
    }
  } else {
    display.setCursor(24, 19);
    display.print("DIL ");
    display.print(pinCount);
    display.print(" - ");
    display.print(type);
  }
  display.setCursor(108, 19);
  if (s.STKError) {
    display.print("E");
    display.print(s.STKError, HEX);
  }
  display.sendBuffer();
}

void uiPrintInfo(const Session& s, bool model, const char* name) {
  display.clearBuffer();
  display.setCursor(0, 8);
  if (model) {
    display.print("Model: ");
    display.print(name);
  } else { //if (signature[0] == 0x1E) {
    display.print("Model: ---");
  }
  display.setCursor(0, display.getCursorY() + 8);
  display.print("Flash: ");
  display.print(calcSize(s.signature[1]));
  display.setCursor(0, display.getCursorY() + 8);
  display.print("Sign : ");
  for (uint8_t i = 0; i < 3; i++) {
    if (s.signature[i] < 16) display.print(0);
    display.print(s.signature[i], HEX);
  }
  display.setCursor(0, display.getCursorY() + 8);
  if (s.STKError) {
    display.print("Error: ");
    display.print(s.STKError, HEX);
  }
  display.sendBuffer();
}

// this provides a heartbeat on LED, so you can tell the software is running.
void uiHeartbeat() {
  if (statusLedOverride) return;  // vendor status LED mask owns LED_RUN
  static uint8_t hbval = 128;
  static int8_t hbdelta = 8;
  static unsigned long last_time = 0;
  unsigned long now = millis();
  if ((now - last_time) < 40) {
    return;
  }
  last_time = now;
  if (hbval > 192) {
    hbdelta = -hbdelta;
  }
  if (hbval < 32) {
    hbdelta = -hbdelta;
  }
  hbval += hbdelta;
  analogWrite(LED_RUN, hbval);
}

// --- status LED parameter ----------------------------------------------------

void uiStatusLeds(Session& /*s*/, uint8_t mask) {
  statusLedOverride = true;
  applyStatusLedMask(mask);
}

void uiAutoLedProg(bool on) {
  if (!statusLedOverride) digitalWrite(LED_PROG, on ? HIGH : LOW);
}

void uiAutoLedErr(bool on) {
  if (!statusLedOverride) digitalWrite(LED_ERR, on ? HIGH : LOW);
}

// --- STKdump trace hooks -----------------------------------------------------

void uiTraceCommand(Session& s, uint8_t cmd) {
  if (s.STKdump && s.newClear) lcdClear(s);
  if (s.STKdump) lcdPrintHex(cmd);
}

void uiTraceParam(Session& s, uint8_t param) {
  if (s.STKdump) lcdPrintHex(param, 'p');
}

void uiTraceHex(Session& s, uint32_t value, char suffix) {
  if (s.STKdump) lcdPrintHex(value, suffix);
}

void uiTraceLine(Session& s, const char* text) {
  if (s.STKdump) lcdPrintln(text);
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
