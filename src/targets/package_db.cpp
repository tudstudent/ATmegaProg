/*
  package_db.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Power/ISP package table and HVPP/HVSP pin tables (PROGMEM) plus
  getOffsetPin()/setupISP()/setupHVxP(), moved from avr_setup.h.
  Behavior and table contents unchanged.
*/

#include <string.h>

#include "../hal/pgm_compat.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "package_db.h"
#include "hvpp.h"

//*****************************************************************************
//                              Power & ISP                                   *
//*****************************************************************************

// Pin definitions for individual packages
static const AVRPackage packageTable[] PROGMEM = {
  { 0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 ,   0 },  //  0 none
// ISP
// size, GND1, GND2, VCC1, VCC2, HVPP, RST , MOSI, MISO, SCK , XTAL, UPDI,
  { 28,   8 ,   22,   7 ,   0 ,   1 ,   1 ,   17,   18,   19,   9 ,   0 },  //  1 ATmega48/88/168/328
  { 20,   10,   0 ,   20,   0 ,   1 ,   1 ,   17,   18,   19,   5 ,   0 },  //  2 ATtiny2313/4313
  { 20,   6 ,   16,   5 ,   0 ,   10,   10,   1 ,   2 ,   3 ,   7 ,   0 },  //  3 ATtiny26/261/461/861
  { 14,   14,   0 ,   1 ,   0 ,   4 ,   4 ,   7 ,   8 ,   9 ,   2 ,   0 },  //  4 ATtiny24/44/84
  { 8 ,   4 ,   0 ,   8 ,   0 ,   1 ,   1 ,   5 ,   6 ,   7 ,   2 ,   0 },  //  5 ATtiny25/45/85/13
  { 40,   11,   31,   10,   0 ,   9 ,   9 ,   6 ,   7 ,   8 ,   13,   0 },  //  6 ATmega16/32/8535
  { 40,   20,   0 ,   40,   0 ,   9 ,   9 ,   6 ,   7 ,   8 ,   19,   0 },  //  7 ATmega162/8515

// TPI
// size, GND1, GND2, VCC1, VCC2, HVPP, RST ,0=TPI, DATA, CLK , XTAL, UPDI,
  { 8 ,   8 ,   0 ,   1 ,   0 ,   4 ,   4 ,   0 ,   3 ,   2 ,   0 ,   0 },  //  8 ATtiny102
  { 14,   14,   0 ,   1 ,   0 ,   4 ,   4 ,   0 ,   3 ,   2 ,   0 ,   0 },  //  9 ATtiny104

// Bare Mega 2560 direct-wired fixture profile (frontend_bare.h logical pins)
// size=40 so getOffsetPin() leaves logical pin IDs unchanged.
// GND1=20, VCC1=19 are logical placeholders ignored by frontend_bare.h
// (VDD is supplied by GPP CH2; GND is hardwired).
// HVPP=18/RESET=18 logical placeholder, XTAL=17.
  { 40,   20,   0 ,   19,   0 ,   18,   18,   0 ,   0 ,   0 ,   17,   0 },  // 10 ATmega64A bare fixture (Phase B/C)

// XPROG adapter profile (shared by TPI now and PDI next branch): logical ZIF40
// pins VCC=1, CLK=2 (SCK), DATA=3 (MISO), RESET=4, GND=40; size=40 keeps the
// pin numbers unchanged. The TPI/PDI engines use the fixed frontend_shield.h
// XPROG_PIN_* mapping; this profile is for UI/signature identification.
  { 40,   40,   0 ,   1 ,   0 ,   4 ,   4 ,   0 ,   3 ,   2 ,   0 ,   0 }   // 11 ATtiny4/5/9/10/20/40 TPI adapter
};

static const int packageCount = sizeof(packageTable) / sizeof(AVRPackage);

//*****************************************************************************
//                               HVPP / HVSP                                  *
//*****************************************************************************

static const HVPP_Pins HVxPpinsTable[] PROGMEM = {
  {  0,   0,   0,   0,   0,   0,   0,   0, { 0, 0, 0, 0, 0, 0, 0, 0} }, //  0 none
//PAGEL,XA1, XA0, BS1, BS2,  OE,  WR, RDY,          DATA D0-D7
  { 13,  12,  11,   6,  25,   4,   5,   3, {14,15,16,17,18,19,23,24} }, //  1 ATmega48/88/168/328
  {  8,  11,   9,   8,  11,   6,   7,   3, {12,13,14,15,16,17,18,19} }, //  2 ATtiny2313/4313
  {  4,   3,   2,   4,   3,   8,   1,   9, {20,19,18,17,14,13,12,11} }, //  3 ATtiny26/261/461/861
// PE3, PE2, PE1, PE0, SCI, SDI, SII, SDO   // for HVSP DATA is zero
  {  0,  11,  12,  13,   2,   7,   8,   9, { 0, 0, 0, 0, 0, 0, 0, 0} }, //  4 ATtiny24/44/84
  {  0,   7,   6,   5,   2,   5,   6,   7, { 0, 0, 0, 0, 0, 0, 0, 0} }, //  5 ATtiny25/45/85/13
//PAGEL,XA1, XA0, BS1, BS2,  OE,  WR, RDY,          DATA D0-D7
  { 21,  20,  19,  18,  40,  16,  17,  15, { 1, 2, 3, 4, 5, 6, 7, 8} }, //  6 ATmega16/32/8535
  { 17,  16,  15,  14,  39,  12,  13,  11, { 1, 2, 3, 4, 5, 6, 7, 8} }, //  7 ATmega162/8515
  // TPI models
  {  0,   0,   0,   0,   0,   0,   0,   0, { 0, 0, 0, 0, 0, 0, 0, 0} }, //  8 none
  {  0,   0,   0,   0,   0,   0,   0,   0, { 0, 0, 0, 0, 0, 0, 0, 0} }, //  9 none
//PAGEL,XA1, XA0, BS1, BS2,  OE,  WR, RDY,          DATA D0-D7
  // Bare fixture logical pins: PAGEL=9, XA1=10, XA0=11, BS1=12, BS2=13,
  // OE=14, WR=15, RDY=16, DATA0..7=1..8 (see frontend_bare.h)
  {  9,  10,  11,  12,  13,  14,  15,  16, { 1, 2, 3, 4, 5, 6, 7, 8} }  // 10 ATmega64A bare fixture
};

static const int HVxPpackageCount = sizeof(HVxPpinsTable) / sizeof(HVPP_Pins);

static uint8_t getOffsetPin(const AVRPackage& mcu, uint8_t pin) {
  if (pin == 0 || mcu.size == 40) return pin;

  // upper side add offset
  if (pin > (mcu.size / 2)) {
    return pin + (40 - mcu.size);
  }
  return pin;
}

void setupISP(Session& s, uint8_t p, bool connect) {
  if (p >= packageCount) return;

  if (connect) {
    //s.currentMCUpackage = p;
    memcpy_P(&s.currentMCU, &packageTable[p], sizeof(AVRPackage));
    uint8_t* ptr = (uint8_t*)&s.currentMCU;
    for (uint8_t i = 1; i < sizeof(AVRPackage); i++) {
      ptr[i] = getOffsetPin(s.currentMCU, ptr[i]);
    }

    for (int i = 1; i < 41; i++) {    // All pins to GROUND
      zifWrite(i, false); }

      zifMode(s.currentMCU.GND1, HAL_OUTPUT);
    if (s.currentMCU.GND2) {
      zifMode(s.currentMCU.GND2, HAL_OUTPUT); }
      zifWrite(s.currentMCU.VCC1, true);
      zifMode(s.currentMCU.VCC1, HAL_OUTPUT);
    if (s.currentMCU.VCC2) {
      zifWrite(s.currentMCU.VCC2, true);
      zifMode(s.currentMCU.VCC2, HAL_OUTPUT); }

    // Setup for ISP pins
    s.ZIF40_PIN_RESET = s.currentMCU.RESET;
    s.ZIF40_PIN_MOSI  = s.currentMCU.MOSI;
    s.ZIF40_PIN_MISO  = s.currentMCU.MISO;
    s.ZIF40_PIN_SCK   = s.currentMCU.SCK;
  } else {
    // All pins OFF
    for (int i = 1; i < 41; i++) {
      zifMode(i, HAL_INPUT);
    }
  }
}

uint8_t setupHVxP(Session& s, uint8_t p, bool connect) {
  if (p >= HVxPpackageCount) return false;

  if (connect) {
    memcpy_P(&s.currentMCU, &packageTable[p], sizeof(AVRPackage));
    if (p == 0) return false;
    uint8_t* ptp = (uint8_t*)&s.currentMCU;
    for (uint8_t i = 1; i < sizeof(AVRPackage); i++) {
      ptp[i] = getOffsetPin(s.currentMCU, ptp[i]);
    }

    memcpy_P(&s.HVPP, &HVxPpinsTable[p], sizeof(HVPP_Pins));
    uint8_t* ptr = (uint8_t*)&s.HVPP;
    for (uint8_t i = 0; i < sizeof(HVPP_Pins); i++) {
      ptr[i] = getOffsetPin(s.currentMCU, ptr[i]);
    }

    for (int i = 1; i < 41; i++) {    // All pins to GROUND
      zifWrite(i, false); }

    // Connect Ground pins
    zifMode(s.currentMCU.GND1, HAL_OUTPUT);
    if (s.currentMCU.GND2) {
       zifMode(s.currentMCU.GND2, HAL_OUTPUT); }
    // Connect VCC pins
    zifMode(s.currentMCU.VCC1, HAL_OUTPUT);
    if (s.currentMCU.VCC2) {
      zifMode(s.currentMCU.VCC2, HAL_OUTPUT); }
    // Connect Reset pin (and hold target RESET low before HV is applied)
    zifMode(s.currentMCU.RESET, HAL_OUTPUT);
    frontendResetLow(s.currentMCU.RESET, true);

    if (s.HVPP.DATA[0]) {
      // HVPP - High Voltage Paralel programing
      if (s.HVPP.PAGEL) zifMode(s.HVPP.PAGEL, HAL_OUTPUT);
      if (s.HVPP.XA1)   zifMode(s.HVPP.XA1,   HAL_OUTPUT);
      if (s.HVPP.XA0)   zifMode(s.HVPP.XA0,   HAL_OUTPUT);
      if (s.HVPP.BS1)   zifMode(s.HVPP.BS1,   HAL_OUTPUT);
      if (s.HVPP.BS2)   zifMode(s.HVPP.BS2,   HAL_OUTPUT);
      if (s.HVPP.OE)    zifMode(s.HVPP.OE,    HAL_OUTPUT);
      if (s.HVPP.WR)    zifMode(s.HVPP.WR,    HAL_OUTPUT);

      zifMode(s.HVPP.RDY, HAL_INPUT);
      zifMode(s.currentMCU.XTAL, HAL_OUTPUT);
      dataMode(s, HAL_INPUT); // Default as Input
      return 1;

    } else {
      // HVSP - High Voltage Serial programing
      memcpy(&s.HVSP, &s.HVPP, sizeof(HVSP_Pins));
      if (s.HVSP.PEN0) zifMode(s.HVSP.PEN0, HAL_OUTPUT);
      if (s.HVSP.PEN1) zifMode(s.HVSP.PEN1, HAL_OUTPUT);
      if (s.HVSP.PEN2) zifMode(s.HVSP.PEN2, HAL_OUTPUT);
      if (s.HVSP.PEN3) zifMode(s.HVSP.PEN3, HAL_OUTPUT);
      if (s.HVSP.SCI)  zifMode(s.HVSP.SCI, HAL_OUTPUT);
      if (s.HVSP.SII)  zifMode(s.HVSP.SII, HAL_OUTPUT);
      if (s.HVSP.SDI)  zifMode(s.HVSP.SDI, HAL_OUTPUT);
      // SDO is the target's data output -> input. On parts where SDO shares
      // a pin with PEN2 (ATtinyX5), ENTER re-drives PEN2 low until the post-HV
      // release, then releases both PEN2/SDO back to inputs.
      if (s.HVSP.SDO)  zifMode(s.HVSP.SDO, HAL_INPUT);
      return 2;
    }
  } else {
    // All pins OFF
    for (int i = 1; i < 41; i++) {
      zifMode(i, HAL_INPUT);
    }
    return false;
  }
}
