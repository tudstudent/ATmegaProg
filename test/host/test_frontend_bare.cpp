/*
  test_frontend_bare.cpp
  Bare ATmega64A HVPP fixture frontend tests (frontend_bare.h/.cpp), compiled
  only for the bare_atmega64a frontend build (-DATMEGAPROG_FRONTEND=2).

  Exercises the real zif* and hook code through the fake HAL port bank and checks
  the D22-D40 wiring, D39/D40 dead-time sequencing and safe idle states.
*/

#include "config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

#include <vector>

#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "test_runner.h"

namespace {

const uint8_t kPg1Mask = 1 << BARE_BIT_PG1;  // D40 reset-low sink enable
const uint8_t kPg2Mask = 1 << BARE_BIT_PG2;  // D39 12 V switch enable
const uint8_t kPd7Mask = 1 << BARE_BIT_PD7;  // D38 XTAL1

void expectAllPortsZeroExcept(uint8_t port, uint8_t ddr, uint8_t out) {
  for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
    CHECK_EQ((int)hosthal::ddrReg(p), p == port ? (int)ddr : 0);
    CHECK_EQ((int)hosthal::portReg(p), p == port ? (int)out : 0);
  }
}

}  // namespace

TEST_CASE(frontend_bare_capabilities_and_pin_constants) {
  CHECK_EQ(g_frontendCaps.hasIsp, false);
  CHECK_EQ(g_frontendCaps.hasHvsp, false);
  CHECK_EQ(g_frontendCaps.hasHvpp, true);
  CHECK_EQ(g_frontendCaps.hasZif, false);
  CHECK_EQ(g_frontendCaps.hasIdc06, false);
  CHECK_EQ(g_frontendCaps.drivesVcc, false);
  CHECK_EQ(g_frontendCaps.hasHvFaultSense, false);
  CHECK_EQ(g_frontendCaps.hasUi, false);
  CHECK_EQ(g_frontendCaps.hasClockOut, false);
  CHECK_EQ(g_frontendCaps.hasTpi, false);
  CHECK_EQ(g_frontendCaps.hasPdi, false);
  CHECK_EQ((int)BARE_PIN_XTAL, 38);
  CHECK_EQ((int)BARE_PIN_RESET_12V, 39);
  CHECK_EQ((int)BARE_PIN_RESET_LOW, 40);
}

TEST_CASE(frontend_bare_data_bus_maps_to_porta) {
  for (uint8_t bit = 0; bit < 8; bit++) {
    uint8_t lp = (uint8_t)(BARE_LP_DATA0 + bit);
    uint8_t mask = (uint8_t)(1 << bit);

    hosthal::reset();
    zifMode(lp, HAL_OUTPUT);
    expectAllPortsZeroExcept(HAL_PORTA, mask, 0x00);

    zifWrite(lp, true);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTA), (int)mask);
    zifWrite(lp, false);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);

    // INPUT_PULLUP: DDR cleared, PORT bit set; INPUT clears both.
    zifWrite(lp, true);
    zifMode(lp, HAL_INPUT_PULLUP);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTA), (int)mask);
    zifMode(lp, HAL_INPUT);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  }
}

TEST_CASE(frontend_bare_control_pins_map_to_portc) {
  struct Entry {
    uint8_t lp;
    uint8_t bit;
  };
  const Entry table[] = {{BARE_LP_PAGEL, BARE_BIT_PC1}, {BARE_LP_XA1, BARE_BIT_PC2},
                         {BARE_LP_XA0, BARE_BIT_PC3},   {BARE_LP_BS1, BARE_BIT_PC4},
                         {BARE_LP_BS2, BARE_BIT_PC0},   {BARE_LP_OE, BARE_BIT_PC6},
                         {BARE_LP_WR, BARE_BIT_PC5}};
  for (const Entry& e : table) {
    uint8_t mask = (uint8_t)(1 << e.bit);
    hosthal::reset();
    zifMode(e.lp, HAL_OUTPUT);
    expectAllPortsZeroExcept(HAL_PORTC, mask, 0x00);
    zifWrite(e.lp, true);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTC), (int)mask);
    zifWrite(e.lp, false);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
    zifMode(e.lp, HAL_INPUT_PULLUP);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTC), (int)mask);
    zifMode(e.lp, HAL_INPUT);
    CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  }

  // RDY/BSY (PC7) is always an input: writes are ignored and attempts to
  // drive it clear DDR/PORT bits instead of driving it.
  hosthal::reset();
  zifWrite(BARE_LP_RDY, true);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);

  hosthal::setDdrReg(HAL_PORTC, 0xFF);
  hosthal::setPortReg(HAL_PORTC, 0xFF);
  zifMode(BARE_LP_RDY, HAL_OUTPUT);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x7F);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0x7F);
}

TEST_CASE(frontend_bare_xtal_pin_maps_to_portd7) {
  hosthal::reset();
  zifMode(BARE_LP_XTAL, HAL_OUTPUT);
  expectAllPortsZeroExcept(HAL_PORTD, kPd7Mask, 0x00);
  zifWrite(BARE_LP_XTAL, true);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), (int)kPd7Mask);
  zifWrite(BARE_LP_XTAL, false);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0);
  zifMode(BARE_LP_XTAL, HAL_INPUT);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0);
}

TEST_CASE(frontend_bare_reserved_and_out_of_range_pins_are_noops) {
  const uint8_t ignored[] = {0, BARE_LP_RESET, BARE_LP_VCC, BARE_LP_GND, 21, 25, 36, 40};
  for (uint8_t lp : ignored) {
    hosthal::reset();
    zifMode(lp, HAL_OUTPUT);
    zifWrite(lp, true);
    zifMode(lp, HAL_INPUT_PULLUP);
    zifWrite(lp, false);
    for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
      CHECK_EQ((int)hosthal::ddrReg(p), 0);
      CHECK_EQ((int)hosthal::portReg(p), 0);
    }
  }
}

TEST_CASE(frontend_bare_reads_data_bus_rdy_and_xtal_from_pin_registers) {
  hosthal::reset();
  hosthal::driveExternal(HAL_PORTA, 0xFF, 0xA5);
  hosthal::driveExternal(HAL_PORTC, 1 << BARE_BIT_PC7, 1 << BARE_BIT_PC7);
  hosthal::driveExternal(HAL_PORTD, kPd7Mask, kPd7Mask);
  for (uint8_t bit = 0; bit < 8; bit++) {
    CHECK_EQ(zifRead((uint8_t)(BARE_LP_DATA0 + bit)), (((0xA5 >> bit) & 1) != 0));
  }
  CHECK_EQ(zifRead(BARE_LP_RDY), true);
  CHECK_EQ(zifRead(BARE_LP_XTAL), true);
  // Control outputs are not readable through zifRead.
  for (uint8_t lp = 9; lp <= 15; lp++) CHECK_EQ(zifRead(lp), false);
  CHECK_EQ(zifRead(0), false);
  CHECK_EQ(zifRead(18), false);
  CHECK_EQ(zifRead(40), false);

  hosthal::driveExternal(HAL_PORTA, 0xFF, 0x5A);
  hosthal::driveExternal(HAL_PORTC, 1 << BARE_BIT_PC7, 0);
  hosthal::driveExternal(HAL_PORTD, kPd7Mask, 0);
  for (uint8_t bit = 0; bit < 8; bit++) {
    CHECK_EQ(zifRead((uint8_t)(BARE_LP_DATA0 + bit)), (((0x5A >> bit) & 1) != 0));
  }
  CHECK_EQ(zifRead(BARE_LP_RDY), false);
  CHECK_EQ(zifRead(BARE_LP_XTAL), false);
}

TEST_CASE(frontend_bare_input_reads_pullup_and_floating_levels) {
  hosthal::reset();
  zifMode(BARE_LP_DATA0, HAL_INPUT_PULLUP);
  CHECK_EQ(zifRead(BARE_LP_DATA0), true);   // pulled up internally
  zifMode(BARE_LP_DATA0, HAL_INPUT);
  CHECK_EQ(zifRead(BARE_LP_DATA0), false);  // floating reads low in fake model

  hosthal::driveExternal(HAL_PORTA, 0x01, 0x00);
  zifMode(BARE_LP_DATA0, HAL_INPUT_PULLUP);
  CHECK_EQ(zifRead(BARE_LP_DATA0), false);  // strong external low wins
}

TEST_CASE(frontend_bare_init_sets_safe_idle_state) {
  hosthal::reset();
  // Dirty port state before init: idle must force 12 V off and sink on.
  hosthal::setDdrReg(HAL_PORTA, 0xFF);
  hosthal::setPortReg(HAL_PORTA, 0xFF);
  hosthal::setDdrReg(HAL_PORTC, 0xFF);
  hosthal::setPortReg(HAL_PORTC, 0xFF);
  hosthal::setDdrReg(HAL_PORTD, 0xFF);
  hosthal::setPortReg(HAL_PORTD, 0xFF);
  hosthal::setDdrReg(HAL_PORTG, 0x00);
  hosthal::setPortReg(HAL_PORTG, 0x00);

  frontendInit();
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), (int)(kPg1Mask | kPg2Mask));
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg2Mask, 0);   // D39 = 0 (12 V off)
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg1Mask, kPg1Mask);  // D40 = 1 (reset held low)
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0x7F);  // other bits preserved
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0x7F);
}

TEST_CASE(frontend_bare_reset_low_hook_controls_d40_only) {
  hosthal::reset();
  frontendInit();
  hosthal::clearEvents();

  frontendResetLow(BARE_LP_RESET, false);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG) & kPg1Mask, kPg1Mask);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg1Mask, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg2Mask, 0);

  frontendResetLow(BARE_LP_RESET, true);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg1Mask, kPg1Mask);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG) & kPg2Mask, 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG) & kPg1Mask, kPg1Mask);
}

TEST_CASE(frontend_bare_hv_on_orders_sink_release_deadtime_then_12v) {
  hosthal::reset();
  frontendInit();
  hosthal::clearEvents();
  CHECK(hosthal::delayEvents().empty());

  frontendHvOn(0);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ((size_t)ev.size(), (size_t)3);
  if (ev.size() == 3) {
    CHECK(ev[0].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[0].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[0].b, 0x00);  // D40 off, D39 still off
    CHECK(ev[1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[1].a, 2);     // 2 us dead time
    CHECK(ev[2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[2].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[2].b, (int)kPg2Mask);  // D39 on
    CHECK_EQ(ev[0].time_us, (uint64_t)0);
    CHECK_EQ(ev[1].time_us, (uint64_t)0);
    CHECK_EQ(ev[2].time_us, (uint64_t)2);
  }
  const std::vector<hosthal::DelayEvent>& delays = hosthal::delayEvents();
  CHECK_EQ((size_t)delays.size(), (size_t)1);
  if (delays.size() == 1) {
    CHECK_EQ((int)delays[0].value, 2);
    CHECK_EQ(delays[0].is_ms, false);
    CHECK_EQ(delays[0].time_us, (uint64_t)0);
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg2Mask);
}

TEST_CASE(frontend_bare_hv_off_orders_12v_off_deadtime_then_sink_on) {
  hosthal::reset();
  frontendInit();
  frontendHvOn(0);
  hosthal::clearEvents();

  frontendHvOff();
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ((size_t)ev.size(), (size_t)3);
  if (ev.size() == 3) {
    CHECK(ev[0].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[0].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[0].b, 0x00);  // D39 off
    CHECK(ev[1].type == hosthal::EventType::DelayUs);
    CHECK_EQ((int)ev[1].a, 2);
    CHECK(ev[2].type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)ev[2].a, (int)HAL_PORTG);
    CHECK_EQ((int)ev[2].b, (int)kPg1Mask);  // D40 on
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
  CHECK_EQ((int)hosthal::delayEvents().size(), (size_t)1);
}

TEST_CASE(frontend_bare_hv_on_and_off_never_have_d39_and_d40_high_together) {
  hosthal::reset();
  frontendInit();
  hosthal::clearEvents();
  frontendResetLow(BARE_LP_RESET, false);
  frontendResetLow(BARE_LP_RESET, true);
  frontendHvOn(0);
  frontendHvOff();
  frontendHvOn(0);
  frontendHvOff();
  frontendDisconnect();

  int gWrites = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type != hosthal::EventType::PortWrite || e.a != HAL_PORTG) continue;
    gWrites++;
    if ((e.b & (kPg1Mask | kPg2Mask)) == (kPg1Mask | kPg2Mask)) {
      FAIL_MSG("D39 (PG2) and D40 (PG1) were driven high simultaneously");
    }
  }
  CHECK(gWrites >= 8);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
}

TEST_CASE(frontend_bare_disconnect_returns_to_safe_state_and_releases_bus) {
  hosthal::reset();
  hosthal::setDdrReg(HAL_PORTA, 0xFF);
  hosthal::setPortReg(HAL_PORTA, 0x5A);
  hosthal::setDdrReg(HAL_PORTC, 0xFF);
  hosthal::setPortReg(HAL_PORTC, 0x7F);
  hosthal::setDdrReg(HAL_PORTD, 0x81);
  hosthal::setPortReg(HAL_PORTD, 0x81);
  hosthal::setDdrReg(HAL_PORTG, kPg1Mask | kPg2Mask);
  hosthal::setPortReg(HAL_PORTG, kPg2Mask);  // 12 V on, sink released

  frontendDisconnect();
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), (int)(kPg1Mask | kPg2Mask));
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTD), 0x01);  // PD7 released, other bits kept
  CHECK_EQ((int)hosthal::portReg(HAL_PORTD), 0x01);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);     // unrelated ports untouched
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
}

TEST_CASE(frontend_bare_hv_fault_is_always_false) {
  hosthal::reset();
  CHECK_EQ(frontendHvFault(), false);
  hosthal::setPinInput(2, true);  // shield VPP_CSENSE pin number, unused on bare
  CHECK_EQ(frontendHvFault(), false);
}

#endif /* ATMEGAPROG_FRONTEND_BARE_MEGA2560 */
