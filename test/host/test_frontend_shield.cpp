/*
  test_frontend_shield.cpp
  Stock ATmegaProg shield frontend tests (frontend_shield.h/.cpp), compiled
  only for the shield frontend build (-DATMEGAPROG_FRONTEND=1).
*/

#include "config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include <vector>

#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "test_runner.h"

// HV_apply is defined in frontend_shield.cpp (internal helper not declared
// in frontend_shield.h); tests exercise it directly.
void HV_apply(uint8_t p);

namespace {

uint8_t shieldPortOf(uint8_t lp) {
  static const uint8_t map[6] = {HAL_PORTF, HAL_PORTK, HAL_PORTL,
                                 HAL_PORTC, HAL_PORTA, HAL_PORTB};
  return map[lp >> 3];
}
uint8_t shieldMaskOf(uint8_t lp) { return (uint8_t)(1 << (lp & 7)); }

// Release any clock-out pin left active by an earlier test and reset the
// fake HAL/event log (frontend static state otherwise persists across tests).
void resetShieldClockState() {
  frontendClockOutSet(0, 80);
  hosthal::reset();
}

}  // namespace

TEST_CASE(frontend_shield_capabilities) {
  CHECK_EQ(g_frontendCaps.hasIsp, true);
  CHECK_EQ(g_frontendCaps.hasHvsp, true);
  CHECK_EQ(g_frontendCaps.hasHvpp, true);
  CHECK_EQ(g_frontendCaps.hasZif, true);
  CHECK_EQ(g_frontendCaps.hasIdc06, true);
  CHECK_EQ(g_frontendCaps.drivesVcc, true);
  CHECK_EQ(g_frontendCaps.hasVccSwitch, false);
  CHECK_EQ(g_frontendCaps.hasHvFaultSense, true);
  CHECK_EQ(g_frontendCaps.hasUi, true);
  CHECK_EQ(g_frontendCaps.hasClockOut, true);
  CHECK_EQ(g_frontendCaps.hasTpi, true);
  CHECK_EQ(g_frontendCaps.hasPdi, true);
  CHECK_EQ(g_frontendCaps.hasUpdi, true);
  CHECK_EQ(g_frontendCaps.hasJtag, true);
  CHECK_EQ(g_frontendCaps.hasDebugWire, true);
  CHECK_EQ((int)DEBUGWIRE_PIN_DATA, (int)IDC06_PIN_RESET);
  CHECK_EQ((int)XPROG_PIN_VCC, 1);
  CHECK_EQ((int)XPROG_PIN_CLK, 2);
  CHECK_EQ((int)XPROG_PIN_DATA, 3);
  CHECK_EQ((int)XPROG_PIN_RESET, 4);
  CHECK_EQ((int)XPROG_PIN_GND, 40);
}

TEST_CASE(frontend_shield_rev2_schematic_idc06_key_and_debugwire_pin_map) {
  // Stock ATmegaProg Rev2 schematic (images/ATmegaProg_sch.pdf) J7/J9/U2:
  //   J9 pin 1 MISO -> R16 -> PB3 (D50)  = logical 43
  //   J9 pin 3 SCK  -> R14 -> PB1 (D52)  = logical 41
  //   J9 pin 4 MOSI -> R15 -> PB2 (D51)  = logical 42
  //   J9 pin 5 RSTH -> 4053 U2 Z output; Z1 = RST = PB4 (D10) = logical 44
  CHECK_EQ((int)IDC06_PIN_SCK, 41);
  CHECK_EQ((int)IDC06_PIN_MOSI, 42);
  CHECK_EQ((int)IDC06_PIN_MISO, 43);
  CHECK_EQ((int)IDC06_PIN_RESET, 44);
  CHECK_EQ((int)shieldPort(IDC06_PIN_SCK), (int)HAL_PORTB);
  CHECK_EQ((int)shieldMaskOf(IDC06_PIN_SCK), 0x02);   // PB1 / D52
  CHECK_EQ((int)shieldMaskOf(IDC06_PIN_MOSI), 0x04);  // PB2 / D51
  CHECK_EQ((int)shieldMaskOf(IDC06_PIN_MISO), 0x08);  // PB3 / D50
  CHECK_EQ((int)shieldMaskOf(IDC06_PIN_RESET), 0x10); // PB4 / D10
  // debugWIRE reuses IDC06 RESET pin 5 (logical 44/PB4 via the 4053).
  CHECK_EQ((int)DEBUGWIRE_PIN_DATA, 44);
  CHECK_EQ((int)shieldMaskOf(DEBUGWIRE_PIN_DATA), 0x10);
  // Keys (SW2/SW3/SW4): KEY_U=PB6/D12, KEY_D=PB5/D11, KEY_O=PJ1/D14.
  // D10/PB4 is the 4053 RST net, not OK; D14/PJ1 is the OK key net.
  CHECK_EQ((int)KEY_UP, 12);
  CHECK_EQ((int)KEY_DOWN, 11);
  CHECK_EQ((int)KEY_OK, 14);
}

TEST_CASE(frontend_shield_zif_logical_pin_to_port_mapping) {
  // ZIF logical pins 0..47 map to ports F,K,L,C,A,B (8 bits each).
  for (uint8_t lp = 0; lp < 48; lp++) {
    uint8_t port = shieldPortOf(lp);
    uint8_t mask = shieldMaskOf(lp);

    hosthal::reset();
    zifMode(lp, HAL_OUTPUT);
    for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
      CHECK_EQ((int)hosthal::ddrReg(p), p == port ? (int)mask : 0);
      CHECK_EQ((int)hosthal::portReg(p), 0);
    }

    zifWrite(lp, true);
    CHECK_EQ((int)hosthal::portReg(port), (int)mask);
    zifWrite(lp, false);
    CHECK_EQ((int)hosthal::portReg(port), 0);

    zifMode(lp, HAL_INPUT_PULLUP);
    CHECK_EQ((int)hosthal::ddrReg(port), 0);
    CHECK_EQ((int)hosthal::portReg(port), (int)mask);
    zifMode(lp, HAL_INPUT);
    CHECK_EQ((int)hosthal::ddrReg(port), 0);
    CHECK_EQ((int)hosthal::portReg(port), 0);
  }
}

TEST_CASE(frontend_shield_zif_reads_pin_register_with_pullup_semantics) {
  hosthal::reset();
  const uint8_t lp = 10;  // port K bit 2
  const uint8_t port = shieldPortOf(lp);
  const uint8_t mask = shieldMaskOf(lp);

  hosthal::driveExternal(port, mask, mask);
  CHECK_EQ(zifRead(lp), true);
  hosthal::driveExternal(port, mask, 0);
  CHECK_EQ(zifRead(lp), false);
  hosthal::releaseExternal(port);

  zifMode(lp, HAL_INPUT_PULLUP);
  CHECK_EQ(zifRead(lp), true);   // internal pull-up
  zifMode(lp, HAL_INPUT);
  CHECK_EQ(zifRead(lp), false);  // floating reads low in fake model
}

TEST_CASE(frontend_shield_hv_apply_4053_truth_table) {
  struct Entry {
    uint8_t p;
    uint8_t a, b, c;
  };
  const Entry table[] = {
      {9, 0, 0, 0},   {31, 1, 0, 0},  {10, 0, 1, 0},  {1, 1, 1, 0},
      {41, 0, 0, 1},  {4, 1, 0, 1},   {0, 1, 1, 1},   {2, 1, 1, 1},
      {5, 1, 1, 1},   {8, 1, 1, 1},   {20, 1, 1, 1},  {40, 1, 1, 1},
      {48, 1, 1, 1},
  };
  for (const Entry& e : table) {
    hosthal::reset();
    HV_apply(e.p);
    CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);  // HV always disabled first
    CHECK_EQ((int)hosthal::pinOut(SELA), (int)e.a);
    CHECK_EQ((int)hosthal::pinOut(SELB), (int)e.b);
    CHECK_EQ((int)hosthal::pinOut(SELC), (int)e.c);

    const std::vector<hosthal::Event>& ev = hosthal::events();
    CHECK_EQ((size_t)ev.size(), (size_t)4);
    if (ev.size() == 4) {
      CHECK(ev[0].type == hosthal::EventType::DigitalWrite);
      CHECK_EQ((int)ev[0].a, (int)HVxP_ON_12V);
      CHECK_EQ((int)ev[0].b, (int)HAL_HIGH);
      CHECK_EQ((int)ev[1].a, (int)SELA);
      CHECK_EQ((int)ev[2].a, (int)SELB);
      CHECK_EQ((int)ev[3].a, (int)SELC);
    }
  }
}

TEST_CASE(frontend_shield_init_is_noop_and_discharge_safe) {
  hosthal::reset();
  hosthal::clearEvents();
  frontendInit();
  // frontendInit now only forces the D17/PH0 discharge sink control to
  // input/low (safe off); no other pin/port changes.
  CHECK_EQ(hosthal::events().size(), (size_t)2);
  if (hosthal::events().size() == 2) {
    CHECK(hosthal::events()[0].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)hosthal::events()[0].a, (int)HAL_PORTH);
    CHECK(hosthal::events()[1].type == hosthal::EventType::DdrWrite);
    CHECK_EQ((int)hosthal::events()[1].a, (int)HAL_PORTH);
  }
  for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
    CHECK_EQ((int)hosthal::ddrReg(p), 0);
    CHECK_EQ((int)hosthal::portReg(p), 0);
  }
}

TEST_CASE(frontend_shield_discharge_hook_pin_timing) {
  hosthal::reset();
  hosthal::clearEvents();
  frontendDischarge(true);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTH) & DISCHARGE_MASK,
           (int)DISCHARGE_MASK);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTH) & DISCHARGE_MASK,
           (int)DISCHARGE_MASK);
  // Latch low before DDR output, then drive high (glitch-free on sequence).
  const std::vector<hosthal::Event>& onEv = hosthal::events();
  CHECK_EQ(onEv.size(), (size_t)3);
  if (onEv.size() == 3) {
    CHECK(onEv[0].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)(onEv[0].b & DISCHARGE_MASK), 0);
    CHECK(onEv[1].type == hosthal::EventType::DdrWrite);
    CHECK_EQ((int)(onEv[1].b & DISCHARGE_MASK), (int)DISCHARGE_MASK);
    CHECK(onEv[2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)(onEv[2].b & DISCHARGE_MASK), (int)DISCHARGE_MASK);
  }
  hosthal::clearEvents();
  frontendDischarge(false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTH) & DISCHARGE_MASK, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTH) & DISCHARGE_MASK, 0);
  CHECK_EQ(hosthal::events().size(), (size_t)2);
}

TEST_CASE(frontend_shield_vtarget_read_uses_vtg_adc) {
  hosthal::reset();
  hosthal::setAnalogValue(VTG_PIN, 1023);
  CHECK_EQ((int)frontendReadVTarget(10), 51);  // 1023/20 = 51 -> 5.1 V
  hosthal::setAnalogValue(VTG_PIN, 800);
  CHECK_EQ((int)frontendReadVTarget(10), 40);  // 4.0 V
  hosthal::setAnalogValue(VTG_PIN, 0);
  CHECK_EQ((int)frontendReadVTarget(50), 0);   // 0 V (target absent)
}

TEST_CASE(frontend_shield_reset_low_hook_drives_zif_pin) {
  hosthal::reset();
  frontendResetLow(5, true);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), 0x20);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0x00);  // active low = LOW
  frontendResetLow(5, false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), 0x20);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0x20);  // inactive high

  hosthal::reset();
  frontendResetLow(18, true);  // logical 18 = port L bit 2
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0x04);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0x00);
}

TEST_CASE(frontend_shield_hv_on_applies_4053_then_switches_12v_low_active) {
  hosthal::reset();
  hosthal::clearEvents();
  frontendHvOn(9);
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_LOW);  // LOW = 12 V on
  CHECK_EQ((int)hosthal::pinOut(SELA), 0);
  CHECK_EQ((int)hosthal::pinOut(SELB), 0);
  CHECK_EQ((int)hosthal::pinOut(SELC), 0);

  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ((size_t)ev.size(), (size_t)5);
  if (ev.size() == 5) {
    CHECK(ev[0].type == hosthal::EventType::DigitalWrite);
    CHECK_EQ((int)ev[0].a, (int)HVxP_ON_12V);
    CHECK_EQ((int)ev[0].b, (int)HAL_HIGH);  // disable HV before re-routing
    CHECK_EQ((int)ev[4].a, (int)HVxP_ON_12V);
    CHECK_EQ((int)ev[4].b, (int)HAL_LOW);   // then enable 12 V
  }

  hosthal::reset();
  frontendHvOn(31);  // 31 -> SEL 1,0,0
  CHECK_EQ((int)hosthal::pinOut(SELA), 1);
  CHECK_EQ((int)hosthal::pinOut(SELB), 0);
  CHECK_EQ((int)hosthal::pinOut(SELC), 0);
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_LOW);
}

TEST_CASE(frontend_shield_hv_off_switches_12v_high_inactive) {
  hosthal::reset();
  frontendHvOn(9);
  hosthal::clearEvents();
  frontendHvOff();
  CHECK_EQ((int)hosthal::pinOut(HVxP_ON_12V), (int)HAL_HIGH);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ((size_t)ev.size(), (size_t)1);
  if (ev.size() == 1) {
    CHECK(ev[0].type == hosthal::EventType::DigitalWrite);
    CHECK_EQ((int)ev[0].a, (int)HVxP_ON_12V);
    CHECK_EQ((int)ev[0].b, (int)HAL_HIGH);
  }
}

TEST_CASE(frontend_shield_hv_fault_reads_vpp_csense_pin2) {
  hosthal::reset();
  CHECK_EQ(frontendHvFault(), false);
  hosthal::setPinInput(VPP_CSENSE, true);
  CHECK_EQ(frontendHvFault(), true);
  hosthal::setPinInput(VPP_CSENSE, false);
  CHECK_EQ(frontendHvFault(), false);
}

TEST_CASE(frontend_shield_disconnect_releases_discharge_only) {
  hosthal::reset();
  hosthal::setPortReg(HAL_PORTF, 0xA5);
  hosthal::setDdrReg(HAL_PORTF, 0x5A);
  hosthal::setPortReg(DISCHARGE_PORT, DISCHARGE_MASK);
  hosthal::setDdrReg(DISCHARGE_PORT, DISCHARGE_MASK);
  hosthal::clearEvents();
  frontendDisconnect();
  // Only the D17/PH0 discharge sink control is released; ZIF port F and
  // other state remain untouched.
  CHECK_EQ(hosthal::events().size(), (size_t)2);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTF), 0xA5);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTF), 0x5A);
  CHECK_EQ((int)hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
  CHECK_EQ((int)hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK, 0);
}

TEST_CASE(frontend_shield_xtal_setup_maps_pin_and_controls_clock_out) {
  resetShieldClockState();
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);

  hosthal::clearEvents();
  xtalSetup(47);  // logical 47 -> port B bit 7 (OC1C hardware)
  CHECK_EQ((int)xtalPin, 47);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0x00);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 80);
  CHECK_EQ(hosthal::clockOutStartCount(), 1);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ((size_t)ev.size(), (size_t)2);
  if (ev.size() == 2) {
    CHECK(ev[0].type == hosthal::EventType::DdrWrite);
    CHECK(ev[1].type == hosthal::EventType::ClockOutStart);
    CHECK_EQ((int)ev[1].a, (int)HAL_PORTB);
    CHECK_EQ((int)ev[1].b, 0x80);
    CHECK_EQ((int)ev[1].c, (int)((1 << 8) | 80));
  }

  xtalSetup(0);  // disable
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0x00);

  xtalSetup(9);  // logical 9 -> port K bit 1 (Timer2 ISR fallback)
  CHECK_EQ((int)xtalPin, 9);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0x02);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTK);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x02);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 80);

  xtalSetup(49);  // out of range (> 48) -> disable
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 2);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0x00);
}

TEST_CASE(frontend_shield_clockout_set_starts_updates_masks_and_stops) {
  resetShieldClockState();
  CHECK_EQ(hosthal::clockOutActive(), false);

  frontendClockOutSet(3, 200);
  CHECK_EQ((int)xtalPin, 47);  // D13/PB7 dedicated clock-out pin
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0x00);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  CHECK_EQ((int)hosthal::clockOutPscale(), 3);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 200);
  CHECK_EQ(hosthal::clockOutStartCount(), 1);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  bool sawStart = false;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::ClockOutStart) {
      sawStart = true;
      CHECK_EQ((int)e.a, (int)HAL_PORTB);
      CHECK_EQ((int)e.b, 0x80);
      CHECK_EQ((int)e.c, (int)((3 << 8) | 200));
    }
  }
  CHECK(sawStart);

  // Live update on the active pin: no release/re-init, new pscale/cmatch.
  hosthal::clearEvents();
  frontendClockOutSet(2, 100);
  CHECK_EQ((int)xtalPin, 47);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x80);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 2);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 100);
  CHECK_EQ(hosthal::clockOutStartCount(), 2);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  bool sawDdr = false;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DdrWrite ||
        e.type == hosthal::EventType::ClockOutStop) {
      sawDdr = true;
    }
  }
  CHECK(!sawDdr);

  // Raw pscale is stored masked to its low 3 bits: 0x0A -> 2.
  frontendClockOutSet(0x0A, 50);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 2);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 50);

  // Effective pscale 0 stops the clock and releases the pin to input.
  frontendClockOutSet(0, 50);
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);

  // Raw pscale 8 also masks to 0 and stops/releases; raw 0x0B starts as 3.
  frontendClockOutSet(1, 10);
  CHECK_EQ(hosthal::clockOutActive(), true);
  frontendClockOutSet(8, 10);
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 2);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);

  frontendClockOutSet(0x0B, 20);
  CHECK_EQ((int)xtalPin, 47);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 3);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 20);
  frontendClockOutSet(0, 80);
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
}

TEST_CASE(frontend_shield_clockout_manual_xtal_uses_configured_params) {
  resetShieldClockState();
  frontendClockOutSet(4, 120);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 4);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 120);

  // Host stops the clock (effective pscale 0) but leaves cmatch 120 stored.
  frontendClockOutSet(0, 120);
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);

  // Manual UI start overrides the stopped prescaler to 1, keeps cmatch.
  xtalSetup(47);
  CHECK_EQ((int)xtalPin, 47);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 120);

  // Switching pins releases the previous pin to input.
  xtalSetup(9);
  CHECK_EQ((int)xtalPin, 9);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0x02);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTK);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x02);
  CHECK_EQ((int)hosthal::clockOutPscale(), 1);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 120);

  xtalSetup(47);
  CHECK_EQ((int)xtalPin, 47);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK) & 0x02, 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x80);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);

  xtalSetup(0);
  CHECK_EQ((int)xtalPin, 0);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
