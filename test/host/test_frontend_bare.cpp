/*
  test_frontend_bare.cpp
  Bare direct-wire frontend tests (frontend_bare.h/.cpp): generic fixed-signal
  HVPP fixture D22-D40, ISP, XPROG, HVSP, reset hooks; compiled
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
#include "commands_test_utils.h"
#include "test_runner.h"

namespace {

const uint8_t kPg0Mask = 1 << BARE_BIT_PG0;  // D41 XPROG_CLK
const uint8_t kPg1Mask = 1 << BARE_BIT_PG1;  // D40 reset-low sink enable
const uint8_t kPg2Mask = 1 << BARE_BIT_PG2;  // D39 12 V switch enable
const uint8_t kPd7Mask = 1 << BARE_BIT_PD7;  // D38 XTAL1

void expectAllPortsZeroExcept(uint8_t port, uint8_t ddr, uint8_t out) {
  for (uint8_t p = 0; p < HAL_PORT_COUNT; p++) {
    CHECK_EQ((int)hosthal::ddrReg(p), p == port ? (int)ddr : 0);
    CHECK_EQ((int)hosthal::portReg(p), p == port ? (int)out : 0);
  }
}

void resetBareClockState() {
  frontendClockOutSet(0, 80);
  hosthal::reset();
}

}  // namespace

TEST_CASE(frontend_bare_capabilities_and_pin_constants) {
  // Bare direct-wired frontend enables all protocol engines; only ZIF/UI/
  // VCC switching/fault sense remain unavailable by default.
  CHECK_EQ(g_frontendCaps.hasIsp, true);
  CHECK_EQ(g_frontendCaps.hasHvsp, true);
  CHECK_EQ(g_frontendCaps.hasHvpp, true);
  CHECK_EQ(g_frontendCaps.hasZif, false);
  CHECK_EQ(g_frontendCaps.hasIdc06, true);
  CHECK_EQ(g_frontendCaps.drivesVcc, false);
  CHECK_EQ(g_frontendCaps.hasVccSwitch, false);  // optional -D...SWITCH=1
  CHECK_EQ(g_frontendCaps.hasHvFaultSense, false);
  CHECK_EQ(g_frontendCaps.hasUi, false);
  CHECK_EQ(g_frontendCaps.hasClockOut, true);
  CHECK_EQ(g_frontendCaps.hasTpi, true);
  CHECK_EQ(g_frontendCaps.hasPdi, true);
  CHECK_EQ(g_frontendCaps.hasUpdi, true);
  CHECK_EQ(g_frontendCaps.hasJtag, true);
  CHECK_EQ(g_frontendCaps.hasDebugWire, true);
  CHECK_EQ((int)DEBUGWIRE_PIN_DATA, 39);
  CHECK_EQ((int)BARE_PIN_XTAL, 38);
  CHECK_EQ((int)BARE_PIN_RESET_12V, 39);
  CHECK_EQ((int)BARE_PIN_RESET_LOW, 40);
  CHECK_EQ((int)BARE_LP_CLOCKOUT, 47);
  CHECK_EQ((int)BARE_BIT_PB7, 7);

  CHECK_EQ((int)IDC06_PIN_RESET, 24);
  CHECK_EQ((int)IDC06_PIN_MOSI, 25);
  CHECK_EQ((int)IDC06_PIN_MISO, 26);
  CHECK_EQ((int)IDC06_PIN_SCK, 27);
  CHECK_EQ((int)XPROG_PIN_VCC, 19);
  CHECK_EQ((int)XPROG_PIN_CLK, 21);
  CHECK_EQ((int)XPROG_PIN_DATA, 22);
  CHECK_EQ((int)XPROG_PIN_RESET, 23);
  CHECK_EQ((int)XPROG_PIN_GND, 20);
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

TEST_CASE(frontend_bare_extended_protocol_pins_map_to_ports) {
  struct Entry {
    uint8_t lp;
    uint8_t port;
    uint8_t bit;
  };
  const Entry table[] = {
      {21, HAL_PORTG, 0},  // D41 XPROG_CLK (PG0)
      {22, HAL_PORTL, 7},  // D42 XPROG_DATA (PL7)
      {23, HAL_PORTL, 6},  // D43 XPROG_RESET (PL6)
      {24, HAL_PORTB, 0},  // D53 ISP_RESET (PB0)
      {25, HAL_PORTB, 2},  // D51 ISP_MOSI (PB2)
      {26, HAL_PORTB, 3},  // D50 ISP_MISO (PB3)
      {27, HAL_PORTB, 1},  // D52 ISP_SCK (PB1)
      {31, HAL_PORTL, 5},  // D44 HVSP_SCI (PL5)
      {32, HAL_PORTL, 4},  // D45 HVSP_SDI (PL4)
      {33, HAL_PORTL, 3},  // D46 HVSP_SII (PL3)
      {34, HAL_PORTL, 2},  // D47 HVSP_SDO (PL2)
      {35, HAL_PORTL, 1},  // D48 HVSP_PEN0 (PL1)
      {36, HAL_PORTL, 0},  // D49 HVSP_PEN1 (PL0)
      {37, HAL_PORTK, 0},  // A8  HVSP_PEN2 (PK0)
      {38, HAL_PORTK, 1},  // A9  HVSP_PEN3 (PK1)
      {39, HAL_PORTE, 4},  // D2  DEBUGWIRE dW/RESET (PE4)
      {47, HAL_PORTB, 7},  // D13 CLOCKOUT (PB7/OC1C)
  };
  for (const Entry& e : table) {
    const uint8_t mask = (uint8_t)(1u << e.bit);
    uint8_t mapPort = 0xFF;
    uint8_t mapMask = 0;
    CHECK(frontendLogicalPin(e.lp, mapPort, mapMask));
    CHECK_EQ((int)mapPort, (int)e.port);
    CHECK_EQ((int)mapMask, (int)mask);
    CHECK_EQ((int)frontendPinPort(e.lp), (int)e.port);
    CHECK_EQ((int)frontendPinMask(e.lp), (int)mask);

    hosthal::reset();
    zifMode(e.lp, HAL_OUTPUT);
    expectAllPortsZeroExcept(e.port, mask, 0x00);
    zifWrite(e.lp, true);
    CHECK_EQ((int)hosthal::portReg(e.port), (int)mask);
    zifWrite(e.lp, false);
    CHECK_EQ((int)hosthal::portReg(e.port), 0);
    zifMode(e.lp, HAL_INPUT_PULLUP);
    CHECK_EQ((int)hosthal::ddrReg(e.port), 0);
    CHECK_EQ((int)hosthal::portReg(e.port), (int)mask);
    zifMode(e.lp, HAL_INPUT);
    CHECK_EQ((int)hosthal::ddrReg(e.port), 0);
    CHECK_EQ((int)hosthal::portReg(e.port), 0);
  }

  // Placeholders (VCC=19, GND=20, RESET=18) and unmapped IDs have no mapping.
  // Logical 47 is now the mapped D13/PB7 clock output.
  for (uint8_t lp : {0, 18, 19, 20, 28, 29, 30, 40}) {
    uint8_t port = 0;
    uint8_t mask = 0;
    CHECK(!frontendLogicalPin(lp, port, mask));
    CHECK_EQ((int)frontendPinMask(lp), 0);
  }
}

TEST_CASE(frontend_bare_extended_pins_read_from_pin_registers) {
  hosthal::reset();
  hosthal::driveExternal(HAL_PORTG, kPg0Mask, 0);              // D41 low
  hosthal::driveExternal(HAL_PORTL, 0xFF, 0xA5);               // D42..D49
  hosthal::driveExternal(HAL_PORTK, 0x03, 0x02);               // A8 low, A9 high
  hosthal::driveExternal(HAL_PORTB, 0x0F, 0x06);               // PB2/PB1 high
  CHECK_EQ(zifRead(21), false);   // PG0
  CHECK_EQ(zifRead(22), true);    // PL7 = A5 bit7 (1)
  CHECK_EQ(zifRead(23), false);   // PL6 = A5 bit6 (0)
  CHECK_EQ(zifRead(24), false);   // PB0 = 0
  CHECK_EQ(zifRead(25), true);    // PB2 = 1
  CHECK_EQ(zifRead(26), false);   // PB3 = 0
  CHECK_EQ(zifRead(27), true);    // PB1 = 1
  CHECK_EQ(zifRead(31), true);    // PL5 = A5 bit5 (1)
  CHECK_EQ(zifRead(32), false);   // PL4 = A5 bit4 (0)
  CHECK_EQ(zifRead(33), false);   // PL3 = A5 bit3 (0)
  CHECK_EQ(zifRead(34), true);    // PL2 = A5 bit2 (1)
  CHECK_EQ(zifRead(35), false);   // PL1 = A5 bit1 (0)
  CHECK_EQ(zifRead(36), true);    // PL0 = A5 bit0 (1)
  CHECK_EQ(zifRead(37), false);   // PK0
  CHECK_EQ(zifRead(38), true);    // PK1
  // Placeholders are never readable.
  for (uint8_t lp : {19, 20}) CHECK_EQ(zifRead(lp), false);
}

TEST_CASE(frontend_bare_reserved_and_out_of_range_pins_are_noops) {
  const uint8_t ignored[] = {0, BARE_LP_RESET, BARE_LP_VCC, BARE_LP_GND,
                             28, 29, 30, 40};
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

TEST_CASE(frontend_bare_init_and_disconnect_release_extended_pins) {
  hosthal::reset();
  // Dirty all extended protocol pins plus the reset driver bits. PORTB bits
  // 4..7 and PORTK bits 2..7 are unrelated and must be preserved.
  hosthal::setDdrReg(HAL_PORTB, 0xFF);
  hosthal::setPortReg(HAL_PORTB, 0xFF);
  hosthal::setDdrReg(HAL_PORTK, 0xFF);
  hosthal::setPortReg(HAL_PORTK, 0xFF);
  hosthal::setDdrReg(HAL_PORTL, 0xFF);
  hosthal::setPortReg(HAL_PORTL, 0xFF);
  hosthal::setDdrReg(HAL_PORTG, kPg0Mask | kPg1Mask | kPg2Mask);
  hosthal::setPortReg(HAL_PORTG, kPg0Mask | kPg2Mask);  // PG0 high, 12V on

  frontendInit();
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), (int)(kPg1Mask | kPg2Mask));
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0xF0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0xF0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0xFC);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0xFC);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0);

  // Dirty again, then verify disconnect keeps 12 V off, sink on, releases
  // every extended pin and preserves unrelated bits.
  hosthal::setDdrReg(HAL_PORTB, 0xFF);
  hosthal::setPortReg(HAL_PORTB, 0xFF);
  hosthal::setDdrReg(HAL_PORTK, 0xFF);
  hosthal::setPortReg(HAL_PORTK, 0xFF);
  hosthal::setDdrReg(HAL_PORTL, 0xFF);
  hosthal::setPortReg(HAL_PORTL, 0xFF);
  hosthal::setDdrReg(HAL_PORTG, kPg0Mask | kPg1Mask | kPg2Mask);
  hosthal::setPortReg(HAL_PORTG, kPg0Mask | kPg2Mask);

  frontendDisconnect();
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), (int)(kPg1Mask | kPg2Mask));
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), (int)kPg1Mask);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0xF0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0xF0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTK), 0xFC);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTK), 0xFC);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTL), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTL), 0);
}

TEST_CASE(frontend_bare_clockout_maps_to_pb7_and_controls_hal) {
  resetBareClockState();
  CHECK_EQ(hosthal::clockOutActive(), false);

  frontendClockOutSet(3, 200);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPort(), (int)HAL_PORTB);
  CHECK_EQ((int)hosthal::clockOutMask(), 0x80);
  CHECK_EQ((int)hosthal::clockOutPscale(), 3);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 200);
  CHECK_EQ(hosthal::clockOutStartCount(), 1);
  CHECK_EQ(hosthal::clockOutStopCount(), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);
  // Pin is written low, set as output, then the timer is started.
  const std::vector<hosthal::Event>& ev = hosthal::events();
  int writeIdx = -1, ddrIdx = -1, startIdx = -1;
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::PortWrite &&
        ev[i].a == HAL_PORTB && writeIdx < 0) writeIdx = (int)i;
    if (ev[i].type == hosthal::EventType::DdrWrite &&
        ev[i].a == HAL_PORTB && ddrIdx < 0) ddrIdx = (int)i;
    if (ev[i].type == hosthal::EventType::ClockOutStart && startIdx < 0)
      startIdx = (int)i;
  }
  CHECK(writeIdx >= 0 && ddrIdx > writeIdx && startIdx > ddrIdx);
  if (startIdx >= 0) {
    CHECK_EQ((int)ev[startIdx].a, (int)HAL_PORTB);
    CHECK_EQ((int)ev[startIdx].b, 0x80);
    CHECK_EQ((int)ev[startIdx].c, (int)((3 << 8) | 200));
  }

  // Live update keeps the pin driven and updates pscale/cmatch.
  frontendClockOutSet(5, 77);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 5);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 77);
  CHECK_EQ(hosthal::clockOutStartCount(), 2);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0x80);

  // Raw pscale masks &7: 0x0A -> 2, 0x0B -> 3.
  frontendClockOutSet(0x0A, 60);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 2);
  CHECK_EQ((int)hosthal::clockOutCmatch(), 60);
  frontendClockOutSet(0x0B, 20);
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::clockOutPscale(), 3);

  // Effective pscale 0 stops and releases PB7 to input low.
  frontendClockOutSet(0, 20);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);

  // Raw pscale 8 also masks to 0 stops/releases.
  frontendClockOutSet(1, 10);
  CHECK_EQ(hosthal::clockOutActive(), true);
  frontendClockOutSet(8, 10);
  CHECK_EQ(hosthal::clockOutActive(), false);
  CHECK_EQ(hosthal::clockOutStopCount(), 2);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0);
}

TEST_CASE(frontend_bare_init_and_disconnect_preserve_clock_output) {
  resetBareClockState();
  frontendClockOutSet(3, 100);
  CHECK_EQ(hosthal::clockOutActive(), true);

  hosthal::clearEvents();
  frontendInit();
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);
  frontendDisconnect();
  CHECK_EQ(hosthal::clockOutActive(), true);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x80, 0x80);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x80, 0);
  for (const hosthal::Event& e : hosthal::events()) {
    CHECK(e.type != hosthal::EventType::ClockOutStop);
  }
  frontendClockOutSet(0, 80);
  CHECK_EQ(hosthal::clockOutActive(), false);
}

TEST_CASE(frontend_bare_hv_fault_is_always_false) {
  hosthal::reset();
  CHECK_EQ(frontendHvFault(), false);
  hosthal::setPinInput(2, true);  // shield VPP_CSENSE pin number, unused on bare
  CHECK_EQ(frontendHvFault(), false);
}

TEST_CASE(frontend_bare_vcc_switch_disabled_is_noop) {
  hosthal::reset();
  frontendInit();
  hosthal::clearEvents();
  // Default build has no VCC switch: frontendVccSwitch() must not drive D3/PE5
  // or any other pin.
  frontendVccSwitch(true);
  frontendVccSwitch(false);
  CHECK(!cmdtest::hasHardwareActivity());
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTE), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTE), 0);
  // D3/PE5 is reserved for the optional circuit even in default builds: free
  // of all protocol pin mappings.
  CHECK_EQ((int)BARE_PIN_VCC_SWITCH, 3);
  for (uint8_t lp = 0; lp <= 63; lp++) {
    uint8_t port = 0, mask = 0;
    if (frontendLogicalPin(lp, port, mask)) {
      CHECK(!(port == HAL_PORTE && mask == (uint8_t)(1u << BARE_BIT_PE5)));
    }
  }
}

TEST_CASE(frontend_bare_discharge_sink_pin_and_safe_idle) {
  hosthal::reset();
  frontendInit();
  // D17/PH0 discharge sink control starts input/low (safe off).
  CHECK_EQ((int)DISCHARGE_PIN, (int)BARE_PIN_DISCHARGE);
  CHECK_EQ((int)(hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
  CHECK_EQ((int)(hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
  // D17/PH0 is free of every logical protocol pin mapping.
  for (uint8_t lp = 0; lp <= 63; lp++) {
    uint8_t port = 0, mask = 0;
    if (frontendLogicalPin(lp, port, mask)) {
      CHECK(!(port == DISCHARGE_PORT && mask == DISCHARGE_MASK));
    }
  }
  hosthal::clearEvents();
  frontendDischarge(true);
  CHECK_EQ((int)(hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK),
           (int)DISCHARGE_MASK);
  CHECK_EQ((int)(hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK),
           (int)DISCHARGE_MASK);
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
  frontendDischarge(false);
  CHECK_EQ((int)(hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
  CHECK_EQ((int)(hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
  // frontendDisconnect() also releases the sink.
  frontendDischarge(true);
  frontendDisconnect();
  CHECK_EQ((int)(hosthal::ddrReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
  CHECK_EQ((int)(hosthal::portReg(DISCHARGE_PORT) & DISCHARGE_MASK), 0);
}

TEST_CASE(frontend_bare_vtarget_read_is_configured_emulation) {
  hosthal::reset();
  CHECK_EQ((int)frontendReadVTarget(50), 50);
  CHECK_EQ((int)frontendReadVTarget(15), 15);
  hosthal::setAnalogValue(54, 0);  // A0/VTG_PIN shield pin: no ADC on bare

  CHECK_EQ((int)frontendReadVTarget(33), 33);
}

#endif /* ATMEGAPROG_FRONTEND_BARE_MEGA2560 */
