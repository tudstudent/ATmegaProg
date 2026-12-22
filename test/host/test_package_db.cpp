/*
  test_package_db.cpp
  Package / HVPP / HVSP pin-profile tests (src/targets/package_db.cpp) run
  against the real frontend mapping code in both frontend builds.
*/

#include <cstring>
#include <vector>

#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "programmer/session.h"
#include "targets/package_db.h"
#include "test_runner.h"

namespace {

Session fresh() {
  Session s;
  sessionInitDefaults(s);
  hosthal::reset();
  return s;
}

}  // namespace

TEST_CASE(package_db_setupISP_pkg1_atmega328_shield_profile) {
  Session s = fresh();
  setupISP(s, 1, true);
  CHECK_EQ((int)s.currentMCU.size, 28);
  CHECK_EQ((int)s.currentMCU.GND1, 8);
  CHECK_EQ((int)s.currentMCU.GND2, 34);  // 22 + (40-28) upper-row offset
  CHECK_EQ((int)s.currentMCU.VCC1, 7);
  CHECK_EQ((int)s.currentMCU.VCC2, 0);
  CHECK_EQ((int)s.currentMCU.HVPP, 1);
  CHECK_EQ((int)s.currentMCU.RESET, 1);
  CHECK_EQ((int)s.currentMCU.MOSI, 29);  // 17 + 12
  CHECK_EQ((int)s.currentMCU.MISO, 30);  // 18 + 12
  CHECK_EQ((int)s.currentMCU.SCK, 31);   // 19 + 12
  CHECK_EQ((int)s.currentMCU.XTAL, 9);
  CHECK_EQ((int)s.ZIF40_PIN_RESET, (int)s.currentMCU.RESET);
  CHECK_EQ((int)s.ZIF40_PIN_MOSI, 29);
  CHECK_EQ((int)s.ZIF40_PIN_MISO, 30);
  CHECK_EQ((int)s.ZIF40_PIN_SCK, 31);
  CHECK_EQ((int)s.ZIF40_PIN_RESET, 1);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // GND1=8 (K bit0), GND2=34 (A bit2), VCC1=7 (F bit7 driven high).
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0x01);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x04);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0x00);
#else
  // Bare fixture: logical 34 is out of range (no-op), 8 = DATA7, 7 = DATA6.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0xC0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x40);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x00);
#endif
}

TEST_CASE(package_db_setupISP_pkg2_attiny4313_offset_20pin) {
  Session s = fresh();
  setupISP(s, 2, true);
  CHECK_EQ((int)s.currentMCU.size, 20);
  CHECK_EQ((int)s.currentMCU.GND1, 10);   // not > 10
  CHECK_EQ((int)s.currentMCU.VCC1, 40);   // 20 + 20
  CHECK_EQ((int)s.currentMCU.MOSI, 37);   // 17 + 20
  CHECK_EQ((int)s.currentMCU.MISO, 38);
  CHECK_EQ((int)s.currentMCU.SCK, 39);
  CHECK_EQ((int)s.currentMCU.XTAL, 5);
}

TEST_CASE(package_db_setupISP_disconnect_releases_all_logical_pins) {
  Session s = fresh();
  setupISP(s, 1, true);
  setupISP(s, 1, false);
  for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
    CHECK_EQ((int)hosthal::ddrReg(p), 0);
  }
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Logical pins 1..40 span F(1..7), K, L, C, A and B bit0; all released.
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
#endif
}

TEST_CASE(package_db_setupISP_out_of_range_is_noop) {
  Session s = fresh();
  setupISP(s, 1, true);
  const AVRPackage before = s.currentMCU;
  const int ddrF = hosthal::ddrReg(HAL_PORTF);
  setupISP(s, 14, true);  // 0..13 are defined (12/13 are bare HVSP profiles)
  CHECK_EQ(std::memcmp(&before, &s.currentMCU, sizeof(AVRPackage)), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), ddrF);
}

TEST_CASE(package_db_setupISP_pkg11_tpi_adapter_profile) {
  Session s = fresh();
  setupISP(s, 11, true);
  CHECK_EQ((int)s.currentMCU.size, 40);
  CHECK_EQ((int)s.currentMCU.GND1, 40);
  CHECK_EQ((int)s.currentMCU.GND2, 0);
  CHECK_EQ((int)s.currentMCU.VCC1, 1);
  CHECK_EQ((int)s.currentMCU.VCC2, 0);
  CHECK_EQ((int)s.currentMCU.RESET, 4);
  CHECK_EQ((int)s.currentMCU.MOSI, 0);
  CHECK_EQ((int)s.currentMCU.MISO, 3);
  CHECK_EQ((int)s.currentMCU.SCK, 2);
  CHECK_EQ((int)s.currentMCU.XTAL, 0);
  CHECK_EQ((int)s.ZIF40_PIN_RESET, 4);
  CHECK_EQ((int)s.ZIF40_PIN_MISO, 3);
  CHECK_EQ((int)s.ZIF40_PIN_SCK, 2);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Adapter pins: GND logical 40 -> PORTB bit0 output low; VCC logical 1 ->
  // PORTF bit1 output high; other adapter pins are left as inputs by setupISP.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x01);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0x00);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x1E), 0x02);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTF) & 0x1E), 0x02);
#endif
}

TEST_CASE(package_db_setupHVxP_fixture_pkg10_session_and_pins) {
  Session s = fresh();
  uint8_t kind = setupHVxP(s, ATMEGAPROG_BARE_HVPP_PROFILE, true);
  CHECK_EQ((int)kind, 1);  // HVPP
  CHECK_EQ((int)s.currentMCU.size, 40);
  CHECK_EQ((int)s.currentMCU.GND1, 20);
  CHECK_EQ((int)s.currentMCU.GND2, 0);
  CHECK_EQ((int)s.currentMCU.VCC1, 19);
  CHECK_EQ((int)s.currentMCU.VCC2, 0);
  CHECK_EQ((int)s.currentMCU.HVPP, 18);
  CHECK_EQ((int)s.currentMCU.RESET, 18);
  CHECK_EQ((int)s.currentMCU.MOSI, 0);
  CHECK_EQ((int)s.currentMCU.MISO, 0);
  CHECK_EQ((int)s.currentMCU.SCK, 0);
  CHECK_EQ((int)s.currentMCU.XTAL, 17);
  CHECK_EQ((int)s.currentMCU.UPDI, 0);

  CHECK_EQ((int)s.HVPP.PAGEL, 9);
  CHECK_EQ((int)s.HVPP.XA1, 10);
  CHECK_EQ((int)s.HVPP.XA0, 11);
  CHECK_EQ((int)s.HVPP.BS1, 12);
  CHECK_EQ((int)s.HVPP.BS2, 13);
  CHECK_EQ((int)s.HVPP.OE, 14);
  CHECK_EQ((int)s.HVPP.WR, 15);
  CHECK_EQ((int)s.HVPP.RDY, 16);
  for (int i = 0; i < 8; i++) CHECK_EQ((int)s.HVPP.DATA[i], i + 1);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  // Bare fixture after setupHVxP: control pins PC0..PC6 outputs, RDY PC7 input,
  // data bus PA0..7 inputs, XTAL1 PD7 output, RESET-low sink PG1 on.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x7F);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x02);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
#else
  // Shield mapping of the same logical pins 1..20.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0xFE);   // logical 9..15 outputs
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0x1E);   // 17,18,19,20 outputs; 16 input
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x00);
#endif
}

TEST_CASE(package_db_setupHVxP_disconnect_releases_pins) {
  Session s = fresh();
  setupHVxP(s, ATMEGAPROG_BARE_HVPP_PROFILE, true);
  uint8_t kind = setupHVxP(s, ATMEGAPROG_BARE_HVPP_PROFILE, false);
  CHECK_EQ((int)kind, 0);
  for (uint8_t p : {HAL_PORTA, HAL_PORTC, HAL_PORTD, HAL_PORTF, HAL_PORTK, HAL_PORTL}) {
    CHECK_EQ((int)hosthal::ddrReg(p), 0);
  }
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD) & 0x80, 0);
#endif
}

TEST_CASE(package_db_setupHVxP_shield_hvpp_profiles) {
  Session s = fresh();
  CHECK_EQ((int)setupHVxP(s, 1, true), 1);
  CHECK_EQ((int)s.currentMCU.size, 28);
  CHECK_EQ((int)s.HVPP.PAGEL, 13);
  CHECK_EQ((int)s.HVPP.XA1, 12);
  CHECK_EQ((int)s.HVPP.XA0, 11);
  CHECK_EQ((int)s.HVPP.BS1, 6);
  CHECK_EQ((int)s.HVPP.BS2, 37);   // 25 + 12
  CHECK_EQ((int)s.HVPP.OE, 4);
  CHECK_EQ((int)s.HVPP.WR, 5);
  CHECK_EQ((int)s.HVPP.RDY, 3);
  const uint8_t expectedData[8] = {14, 27, 28, 29, 30, 31, 35, 36};
  for (int i = 0; i < 8; i++) CHECK_EQ((int)s.HVPP.DATA[i], (int)expectedData[i]);

  Session s6 = fresh();
  CHECK_EQ((int)setupHVxP(s6, 6, true), 1);  // 40-pin ATmega16/32/8535
  CHECK_EQ((int)s6.currentMCU.size, 40);
  CHECK_EQ((int)s6.HVPP.PAGEL, 21);
  CHECK_EQ((int)s6.HVPP.BS2, 40);
  CHECK_EQ((int)s6.HVPP.RDY, 15);
  for (int i = 0; i < 8; i++) CHECK_EQ((int)s6.HVPP.DATA[i], i + 1);
}

TEST_CASE(package_db_setupHVxP_hvsp_profile_pkg4_attiny84) {
  Session s = fresh();
  uint8_t kind = setupHVxP(s, 4, true);
  CHECK_EQ((int)kind, 2);  // HVSP
  CHECK_EQ((int)s.currentMCU.size, 14);
  CHECK_EQ((int)s.currentMCU.GND1, 40);  // 14 + 26
  CHECK_EQ((int)s.currentMCU.VCC1, 1);
  CHECK_EQ((int)s.currentMCU.RESET, 4);
  CHECK_EQ((int)s.currentMCU.MOSI, 7);   // not > 7
  CHECK_EQ((int)s.currentMCU.MISO, 34);  // 8 + 26
  CHECK_EQ((int)s.currentMCU.SCK, 35);   // 9 + 26
  CHECK_EQ((int)s.currentMCU.XTAL, 2);

  // HVSP_Pins copies the first 8 bytes of HVxPpinsTable[4] after offset.
  CHECK_EQ((int)s.HVSP.PEN3, 0);
  CHECK_EQ((int)s.HVSP.PEN2, 37);  // 11 + 26
  CHECK_EQ((int)s.HVSP.PEN1, 38);  // 12 + 26
  CHECK_EQ((int)s.HVSP.PEN0, 39);  // 13 + 26
  CHECK_EQ((int)s.HVSP.SCI, 2);
  CHECK_EQ((int)s.HVSP.SDI, 7);
  CHECK_EQ((int)s.HVSP.SII, 34);   // 8 + 26
  CHECK_EQ((int)s.HVSP.SDO, 35);   // 9 + 26
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // HVSP pin modes: PEN0/1/2 and SII/SII outputs low on PORTA (0xE4);
  // SDO (PORTA bit3 = 0x08) is the target's data output and must be input.
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTA) & 0x08), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTA) & 0x08), 0);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTA) & 0xE4), 0xE4);
  // SCI (PORTF bit2) and SDI (PORTF bit7) are outputs low.
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x84), 0x84);
#endif
}

TEST_CASE(package_db_setupHVxP_pkg0_and_out_of_range_behavior) {
  Session s = fresh();
  std::memset(&s.HVPP, 0xAA, sizeof(s.HVPP));
  std::memset(&s.currentMCU, 0x55, sizeof(s.currentMCU));
  CHECK_EQ((int)setupHVxP(s, 0, true), 0);
  // p==0 copies package 0 then returns early before touching HVPP.
  CHECK_EQ((int)s.currentMCU.size, 0);
  CHECK_EQ((int)s.HVPP.PAGEL, 0xAA);

  Session s2 = fresh();
  std::memset(&s2.HVPP, 0xBB, sizeof(s2.HVPP));
  std::memset(&s2.currentMCU, 0x66, sizeof(s2.currentMCU));
  CHECK_EQ((int)setupHVxP(s2, 11, true), 0);  // XPROG adapter identity profile only
  CHECK_EQ((int)s2.currentMCU.size, 0x66);
  CHECK_EQ((int)s2.HVPP.PAGEL, 0xBB);

  Session s3 = fresh();
  std::memset(&s3.HVPP, 0xCC, sizeof(s3.HVPP));
  std::memset(&s3.currentMCU, 0x77, sizeof(s3.currentMCU));
  CHECK_EQ((int)setupHVxP(s3, 14, true), 0);  // out of range
  CHECK_EQ((int)s3.currentMCU.size, 0x77);
  CHECK_EQ((int)s3.HVPP.PAGEL, 0xCC);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
TEST_CASE(package_db_bare_hvsp_profiles_12_and_13) {
  for (uint8_t profile = 12; profile <= 13; profile++) {
    Session s = fresh();
    uint8_t kind = setupHVxP(s, profile, true);
    CHECK_EQ((int)kind, 2);  // HVSP
    CHECK_EQ((int)s.currentMCU.size, 40);
    CHECK_EQ((int)s.currentMCU.GND1, 20);   // placeholder (hardwired)
    CHECK_EQ((int)s.currentMCU.GND2, 0);
    CHECK_EQ((int)s.currentMCU.VCC1, 19);   // placeholder (external supply)
    CHECK_EQ((int)s.currentMCU.VCC2, 0);
    CHECK_EQ((int)s.currentMCU.HVPP, 18);
    CHECK_EQ((int)s.currentMCU.RESET, 18);
    CHECK_EQ((int)s.currentMCU.XTAL, 0);
    CHECK_EQ((int)s.currentMCU.MOSI, 0);
    CHECK_EQ((int)s.currentMCU.MISO, 0);
    CHECK_EQ((int)s.currentMCU.SCK, 0);
    CHECK_EQ((int)s.currentMCU.UPDI, 0);

    // Shared serial pins D44..D47 (SCI/SDI/SII/SDO).
    CHECK_EQ((int)s.HVSP.SCI, 31);
    CHECK_EQ((int)s.HVSP.SDI, 32);
    CHECK_EQ((int)s.HVSP.SII, 33);
    CHECK_EQ((int)s.HVSP.SDO, 34);
    CHECK_EQ((int)s.HVSP.PEN3, 0);
    if (profile == 12) {
      CHECK_EQ((int)s.HVSP.PEN0, 32);  // DIP5 PEN0/SDI
      CHECK_EQ((int)s.HVSP.PEN1, 33);  // DIP6 PEN1/SII
      CHECK_EQ((int)s.HVSP.PEN2, 34);  // DIP7 PEN2/SDO
    } else {
      CHECK_EQ((int)s.HVSP.PEN0, 35);  // D13 D48/PL1
      CHECK_EQ((int)s.HVSP.PEN1, 36);  // D12 D49/PL0
      CHECK_EQ((int)s.HVSP.PEN2, 37);  // D11 A8/PK0
    }

    // Bare pin state: SCI/SDI/SII are PL5..PL3 outputs low; SDO (PL2) is the
    // target's data output -> input. Profile 12 uses PEN0/1/2 aliases on
    // PL4/PL3/PL2, so PL1/PL0 stay inputs. Profile 13 drives PEN0/PEN1 on
    // PL1/PL0 and PEN2 on PK0.
    const int expectedDdrL = (profile == 12) ? 0x38 : 0x3B;
    CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTL) & 0x3F), expectedDdrL);
    CHECK_EQ((int)(hosthal::portReg(HAL_PORTL) & 0x3F), 0x00);
    CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTL) & 0x04), 0x00);  // SDO PL2 input
    CHECK_EQ((int)(hosthal::portReg(HAL_PORTL) & 0x04), 0x00);
    if (profile == 13) {
      CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTK) & 0x01), 0x01);  // PEN2 PK0
      CHECK_EQ((int)(hosthal::portReg(HAL_PORTK) & 0x01), 0x00);
    } else {
      CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTK) & 0x01), 0x00);
    }
    CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTK) & 0x02), 0x00);  // PEN3/A9 reserved
    // VCC/GND placeholders are never driven; reset driver holds RESET low.
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);  // no ISP pins touched by HVSP setup
    CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);  // D40 sink on, D39 off
    // setupHVxP holds reset low through D40/PG1 (D39/PG2 is configured by
    // frontendInit, not by setupHVxP itself).
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG) & 0x02, 0x02);

    // Disconnect returns all active HVSP pins to inputs low; reset stays safe.
    CHECK_EQ((int)setupHVxP(s, profile, false), 0);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
  }
}
#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(package_db_setupISP_pkg0_never_drives_pf0_vtg_and_releases_it) {
  // Regression: package 0 (IDC06 / no package) has all-zero GND/VCC fields.
  // Logical pin 0 is NOT a ZIF contact: on shield it is PF0/A0 = VTG_PIN
  // (target-voltage ADC divider). setupISP(0, true) must init ZIF contacts
  // 1..40 low/inputs, never treat 0 as a real GND/VCC pin, and release PF0
  // to a plain input (no output, no pull-up) even if it was driven before.
  Session s = fresh();
  hosthal::setDdrReg(HAL_PORTF, 0x01);
  hosthal::setPortReg(HAL_PORTF, 0x01);
  setupISP(s, 0, true);
  CHECK_EQ((int)s.currentMCU.size, 0);
  CHECK_EQ((int)s.ZIF40_PIN_RESET, 0);
  CHECK_EQ((int)s.ZIF40_PIN_MOSI, 0);
  CHECK_EQ((int)s.ZIF40_PIN_MISO, 0);
  CHECK_EQ((int)s.ZIF40_PIN_SCK, 0);
  // PF0/A0 is input low (no drive, no pull-up); other ZIF contacts 1..40
  // remain inputs low (F bit7, K/L/C/A, B bit0 all released by this profile).
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTF) & 0x01), 0);
  for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
    CHECK_EQ((int)hosthal::ddrReg(p), 0);
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0);
  // VTG ADC sensing remains functional after package-0 setup and release.
  hosthal::setAnalogValue(VTG_PIN, 800);
  CHECK_EQ((int)frontendReadVTarget(50), 40);  // 4.0 V (raw/20)
  setupISP(s, 0, false);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0x01), 0);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTF) & 0x01), 0);
}
#endif
