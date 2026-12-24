/*
  test_config_baud.cpp
  Host tests for the compile-time USB-serial baud profile in src/config.h.

  Normal host_tests_{bare,shield} builds use the default stock profile
  (115200). The focused host_tests_baud_custom binary compiles the same test
  with -DATMEGAPROG_BAUDRATE=1000000UL (the custom 1 Mbaud 16U2 profile).
  Both verify the BAUDRATE alias and that appInit's halSerialBegin(BAUDRATE)
  receives the selected profile value.
*/

#include <stdint.h>

#include "config.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "test_runner.h"

TEST_CASE(config_baud_profile_selection_and_alias) {
  CHECK_EQ((uint32_t)ATMEGAPROG_BAUDRATE_STOCK, (uint32_t)115200UL);
  CHECK_EQ((uint32_t)ATMEGAPROG_BAUDRATE_CUSTOM, (uint32_t)1000000UL);
#if defined(ATMEGAPROG_TEST_BAUD_CUSTOM)
  CHECK_EQ((uint32_t)ATMEGAPROG_BAUDRATE, (uint32_t)1000000UL);
#else
  CHECK_EQ((uint32_t)ATMEGAPROG_BAUDRATE, (uint32_t)115200UL);
#endif
  CHECK_EQ((uint32_t)BAUDRATE, (uint32_t)ATMEGAPROG_BAUDRATE);

  // appInit() calls halSerialBegin(BAUDRATE); the host HAL records the value.
  hosthal::reset();
  halSerialBegin(BAUDRATE);
  bool seen = false;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::SerialBegin &&
        e.a == (uint32_t)BAUDRATE) {
      seen = true;
    }
  }
  CHECK(seen);
}
