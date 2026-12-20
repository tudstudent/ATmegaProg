/*
  test_hvpp_data_bus.cpp
  HVPP 8-bit data-bus tests: the bare fixture maps DATA0..7 to PA0..PA7 and
  uses an atomic port fast path (one DDR/port operation per dataMode/dataWrite,
  single read); the shield keeps the per-pin zif fallback because its data pins
  are spread/permuted. Also checks the generic fallback whenever the session's
  HVPP_Pins.DATA list is not the bare fixture's fixed 1..8 mapping.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/hvpp.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "hvpp_test_utils.h"

using namespace hvpptest;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

TEST_CASE(hvpp_data_bus_bare_atomic_port_operations) {
  Session s = preparedPp(true);
  CHECK_EQ((int)s.HVPP.DATA[0], 1);
  CHECK_EQ((int)s.HVPP.DATA[7], 8);

  // Output mode: one atomic DDR write, no port write.
  hosthal::clearEvents();
  dataMode(s, HAL_OUTPUT);
  CHECK_EQ((size_t)hosthal::events().size(), (size_t)1);
  if (!hosthal::events().empty()) {
    const hosthal::Event& e = hosthal::events()[0];
    CHECK(e.type == hosthal::EventType::DdrWrite);
    CHECK_EQ((int)e.a, (int)HAL_PORTA);
    CHECK_EQ((int)e.b, 0xFF);
  }
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0xFF);

  // Data write: one atomic PORTA write (no intermediate per-bit values).
  hosthal::clearEvents();
  dataWrite(s, 0xA5);
  CHECK_EQ((size_t)hosthal::events().size(), (size_t)1);
  if (!hosthal::events().empty()) {
    const hosthal::Event& e = hosthal::events()[0];
    CHECK(e.type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)e.a, (int)HAL_PORTA);
    CHECK_EQ((int)e.b, 0xA5);
  }
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0xA5);

  // Input mode: one DDR clear + one port clear (pull-ups off).
  hosthal::clearEvents();
  dataMode(s, HAL_INPUT);
  CHECK_EQ((size_t)hosthal::events().size(), (size_t)2);
  if (hosthal::events().size() == 2) {
    const hosthal::Event& d = hosthal::events()[0];
    CHECK(d.type == hosthal::EventType::DdrWrite);
    CHECK_EQ((int)d.a, (int)HAL_PORTA);
    CHECK_EQ((int)d.b, 0x00);
    const hosthal::Event& p = hosthal::events()[1];
    CHECK(p.type == hosthal::EventType::PortWrite);
    CHECK_EQ((int)p.a, (int)HAL_PORTA);
    CHECK_EQ((int)p.b, 0x00);
  }
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x00);

  // Fast read samples all 8 bits from PINA in one read.
  driveDataBus(0x3C);
  CHECK_EQ((int)dataRead(s), 0x3C);

  // Unsupported mode (INPUT_PULLUP) falls back to the per-pin loop.
  hosthal::clearEvents();
  dataMode(s, HAL_INPUT_PULLUP);
  int ddrWrites = 0, portWrites = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DdrWrite) ddrWrites++;
    if (e.type == hosthal::EventType::PortWrite) portWrites++;
  }
  CHECK_EQ(ddrWrites, 8);
  CHECK_EQ(portWrites, 8);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0xFF);  // pull-ups on
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x00);
}

TEST_CASE(hvpp_data_bus_bare_falls_back_for_nonstandard_pins) {
  Session s = fresh();
  // Logical pin 9 is PAGEL (PC1) on the bare fixture, so the list no longer
  // matches the fixed PA0..PA7 data bus: all helpers must use the per-pin
  // fallback instead of the atomic fast path.
  const uint8_t pins[8] = {1, 2, 3, 4, 5, 6, 7, 9};
  for (int i = 0; i < 8; i++) s.HVPP.DATA[i] = pins[i];

  hosthal::clearEvents();
  dataMode(s, HAL_OUTPUT);
  CHECK_EQ((size_t)hosthal::events().size(), (size_t)8);  // 7 PA + 1 PC(9)
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x7F);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTC) & 0x02), 0x02);

  hosthal::clearEvents();
  dataWrite(s, 0xDA);  // bits 0..6 = 0x5A, bit7 = 1 -> PAGEL (PC1)
  CHECK_EQ((size_t)hosthal::events().size(), (size_t)8);
  int paWrites = 0, pcWrites = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTA) paWrites++;
    if (e.type == hosthal::EventType::PortWrite && e.a == HAL_PORTC) pcWrites++;
  }
  CHECK_EQ(paWrites, 7);
  CHECK_EQ(pcWrites, 1);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x5A);
  CHECK_EQ((int)(hosthal::portReg(HAL_PORTC) & 0x02), 0x02);

  // Fallback read: PA0..6 drive 0x5A, logical pin 9 reads false -> 0x5A even
  // though PA7 (external) is high; the atomic path would have returned 0xDA.
  hosthal::clearEvents();
  dataMode(s, HAL_INPUT);
  hosthal::driveExternal(HAL_PORTA, 0xFF, 0xDA);
  CHECK_EQ((int)dataRead(s), 0x5A);
}

#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

namespace {

bool ddrBit(uint8_t lp) {
  PinRef p = logicalPin(lp);
  return (hosthal::ddrReg(p.port) & p.mask) != 0;
}

}  // namespace

TEST_CASE(hvpp_data_bus_shield_uses_per_pin_fallback) {
  Session s = preparedPp(true);
  // Package 10 data pins are logical 1..8; on the shield lp1..7 map to PORTF
  // bits 1..7 and lp8 to PORTK bit0 (not a fixed atomic bus).
  hosthal::clearEvents();
  dataMode(s, HAL_OUTPUT);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  CHECK_EQ(ev.size(), (size_t)8);
  int ddrF = 0, ddrK = 0;
  for (const hosthal::Event& e : ev) {
    CHECK(e.type == hosthal::EventType::DdrWrite);
    if (e.a == HAL_PORTF) ddrF++;
    if (e.a == HAL_PORTK) ddrK++;
  }
  CHECK_EQ(ddrF, 7);
  CHECK_EQ(ddrK, 1);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTF) & 0xFE), 0xFE);
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTK) & 0x01), 0x01);

  hosthal::clearEvents();
  dataWrite(s, 0xA5);
  CHECK_EQ(hosthal::events().size(), (size_t)8);
  int pf = 0, pk = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    CHECK(e.type == hosthal::EventType::PortWrite);
    if (e.a == HAL_PORTF) pf++;
    if (e.a == HAL_PORTK) pk++;
  }
  CHECK_EQ(pf, 7);
  CHECK_EQ(pk, 1);
  const int end = (int)hosthal::events().size();
  for (int i = 0; i < 8; i++) {
    CHECK_EQ((int)levelAt(end, (uint8_t)(kLpData0 + i)),
             (int)((0xA5 >> i) & 1));
  }

  hosthal::clearEvents();
  dataMode(s, HAL_INPUT);
  int ddrWrites = 0, portWrites = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DdrWrite) ddrWrites++;
    if (e.type == hosthal::EventType::PortWrite) portWrites++;
  }
  CHECK_EQ(ddrWrites, 8);
  CHECK_EQ(portWrites, 8);
  for (int i = 0; i < 8; i++) {
    CHECK(!ddrBit((uint8_t)(kLpData0 + i)));
  }

  // Functional read still works through the per-pin fallback.
  driveDataBus(0x3C);
  CHECK_EQ((int)dataRead(s), 0x3C);
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
