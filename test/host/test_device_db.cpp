/*
  test_device_db.cpp
  Signature lookup tests (src/targets/device_db.cpp).
*/

#include <cstring>
#include <string>

#include "targets/device_db.h"
#include "test_runner.h"

namespace {

std::string lookup(uint8_t s2, uint8_t s3, bool* found) {
  char buf[16];
  std::memset(buf, 0, sizeof(buf));
  *found = findDevice(s2, s3, buf);
  return std::string(buf);
}

}  // namespace

TEST_CASE(device_db_atmega64a_signature) {
  bool found = false;
  std::string name = lookup(0x96, 0x02, &found);
  CHECK(found);
  CHECK_EQ(name, std::string("ATmega64/64A"));
}

TEST_CASE(device_db_common_avr_signatures) {
  bool found = false;
  CHECK_EQ(lookup(0x95, 0x0F, &found), std::string("ATmega328P"));
  CHECK(found);
  CHECK_EQ(lookup(0x98, 0x01, &found), std::string("ATmega2560"));
  CHECK(found);
  CHECK_EQ(lookup(0x97, 0x06, &found), std::string("ATmega1284"));
  CHECK(found);
  CHECK_EQ(lookup(0x93, 0x07, &found), std::string("ATmega8/L/A"));
  CHECK(found);
  CHECK_EQ(lookup(0x92, 0x0D, &found), std::string("ATtiny4313"));
  CHECK(found);
  CHECK_EQ(lookup(0x93, 0x0C, &found), std::string("ATtiny84/A/V"));
  CHECK(found);
}

TEST_CASE(device_db_tpi_tiny_signatures) {
  bool found = false;
  CHECK_EQ(lookup(0x90, 0x0C, &found), std::string("ATtiny102"));
  CHECK(found);
  CHECK_EQ(lookup(0x90, 0x0B, &found), std::string("ATtiny104"));
  CHECK(found);
  CHECK_EQ(lookup(0x8F, 0x0A, &found), std::string("ATtiny4"));
  CHECK(found);
  CHECK_EQ(lookup(0x8F, 0x09, &found), std::string("ATtiny5"));
  CHECK(found);
  CHECK_EQ(lookup(0x90, 0x08, &found), std::string("ATtiny9"));
  CHECK(found);
  CHECK_EQ(lookup(0x90, 0x03, &found), std::string("ATtiny10"));
  CHECK(found);
  CHECK_EQ(lookup(0x91, 0x0F, &found), std::string("ATtiny20"));
  CHECK(found);
  CHECK_EQ(lookup(0x92, 0x0E, &found), std::string("ATtiny40"));
  CHECK(found);
}

TEST_CASE(device_db_legacy_mcs51_entries_removed) {
  // Legacy non-AVR AT89/MCS-51 names must not appear in the AVR signature
  // table (they were inherited upstream but are not supported devices).
  bool found = true;
  CHECK_EQ(findDevice(0x51, 0x06, nullptr), false);
  CHECK_EQ(findDevice(0x52, 0x06, nullptr), false);
  char buf[16];
  std::strcpy(buf, "UNCHANGED");
  CHECK_EQ(findDevice(0x51, 0x06, buf), false);
  CHECK_EQ(std::string(buf), std::string("UNCHANGED"));
  (void)found;
}

TEST_CASE(device_db_clone_entries_first_match_wins) {
  bool found = false;
  // Logic Green clones reuse Atmel signatures later in the table; the
  // linear search returns the first (Atmel) entry.
  CHECK_EQ(lookup(0x93, 0x0F, &found), std::string("ATmega88P"));
  CHECK(found);
  CHECK_EQ(lookup(0x94, 0x0B, &found), std::string("ATmega168P"));
  CHECK(found);
  CHECK_EQ(lookup(0x95, 0x0F, &found), std::string("ATmega328P"));
  CHECK(found);
}

TEST_CASE(device_db_first_table_entry) {
  bool found = false;
  CHECK_EQ(lookup(0x90, 0x01, &found), std::string("AT90S1200/A"));
  CHECK(found);
}

TEST_CASE(device_db_unknown_signature_returns_false_and_keeps_buffer) {
  char buf[16];
  std::strcpy(buf, "UNCHANGED");
  CHECK_EQ(findDevice(0x00, 0x00, buf), false);
  CHECK_EQ(std::string(buf), std::string("UNCHANGED"));
  CHECK_EQ(findDevice(0x1E, 0x00, buf), false);
  CHECK_EQ(findDevice(0xFF, 0xFF, buf), false);
  CHECK_EQ(std::string(buf), std::string("UNCHANGED"));
}
