/* test_isp_program_read.cpp — ISP program/read: extended address, flash pairs,
   page commits/mode bits, EEPROM bytes, value/RDY polls, read memory bounds. */

#include "isp_test_utils.h"

using namespace isptest;
using cmdtest::expectSimpleResponse;


TEST_CASE(isp_extended_address_and_program_read_order) {
  // READ_FLASH at word address 0x00010000 -> extended address 0x4D,
  // normalized high bytes 0x8181 (STKP_address 0x81810000 low16 = 0).
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0x5A);
  loadAddr(s, 0x00010000u);
  CHECK_EQ(s.STKP_address, (uint32_t)0x00010000);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20});
  expectBody(out, 0x60, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x5A, 0x5A,
                         0x5A, 0x5A, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x4D, 0x00, 0x01, 0x00,
      0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00,
      0x20, 0x00, 0x01, 0x00, 0x28, 0x00, 0x01, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // Crossing 0xFFFF -> 0x10000 during the loop: no mid-loop 0x4D
  // (ScratchMonkey loads extended address once at start).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x33);
  loadAddr(s, 0x0000FFFFu);
  hosthal::clearEvents();
  out = testutil::send(s, 0x61, {CMD_READ_FLASH_ISP, 0x00, 0x04, 0x20});
  expectBody(out, 0x61, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x33, 0x33,
                         0x33, 0x33, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x20, 0xFF, 0xFF, 0x00, 0x28, 0xFF, 0xFF, 0x00,
      0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x00010001);

  // READ_EEPROM at 0x00010000: extended address + one transfer per byte.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x44);
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(s, 0x62, {CMD_READ_EEPROM_ISP, 0x00, 0x02, 0xA0});
  expectBody(out, 0x62, {CMD_READ_EEPROM_ISP, STATUS_CMD_OK, 0x44, 0x44,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x4D, 0x00, 0x01, 0x00,
      0xA0, 0x00, 0x00, 0x00,
      0xA0, 0x00, 0x01, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // PROGRAM_FLASH page mode at 0x00010000: extended address, word pairs at
  // same address, commit cmd2 at captured start address.
  s = preparedIsp();
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x63,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x81, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x63, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m4 = {
      0x4D, 0x00, 0x01, 0x00,
      0x40, 0x00, 0x00, 0x11, 0x48, 0x00, 0x00, 0x22,
      0x40, 0x00, 0x01, 0x33, 0x48, 0x00, 0x01, 0x44,
      0x4C, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // PROGRAM_EEPROM page mode at 0x00010000: 0x4D, byte transfers, commit.
  s = preparedIsp();
  loadAddr(s, 0x00010000u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x64,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x81, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x64, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m5 = {
      0x4D, 0x00, 0x01, 0x00,
      0xC1, 0x00, 0x00, 0x5A, 0xC1, 0x00, 0x01, 0xA5,
      0xC2, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m5);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81810002);

  // Mirrored high bits already matching (0x0101): no 0x4D, address kept.
  s = preparedIsp();
  loadAddr(s, 0x01010000u);
  hosthal::clearEvents();
  out = testutil::send(s, 0x65, {CMD_READ_EEPROM_ISP, 0x00, 0x01, 0xA0});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{
                                0xA0, 0x00, 0x00, 0x00}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x01010001);
}

TEST_CASE(isp_program_flash_sequences_modes_and_commit_address) {
  // Page mode commit uses captured start address (0x00FF), not the advanced
  // address (0x0101); words at 0x00FF and 0x0100 cross the low-byte boundary.
  Session s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x70,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x81, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x70, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x40, 0x00, 0xFF, 0x11, 0x48, 0x00, 0xFF, 0x22,
      0x40, 0x01, 0x00, 0x33, 0x48, 0x01, 0x00, 0x44,
      0x4C, 0x00, 0xFF, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);
  CHECK_EQ(countDelayMs(), 0);

  // Page load only (mode bit0=1, bit7=0): no commit and no termination even
  // if page-mode termination bits are set (mode 0x11 has bit4 timed delay).
  s = preparedIsp();
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x71,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x11, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x71, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x40, 0x00, 0x20, 0x11, 0x48, 0x00, 0x20, 0x22,
      0x40, 0x00, 0x21, 0x33, 0x48, 0x00, 0x21, 0x44};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);
  CHECK_EQ(countDelayMs(), 0);

  // Page write + timed delay (mode 0x91 -> commit, mode>>3=0x12 -> bit1).
  s = preparedIsp();
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x72,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x91, 6, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x72, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x40, 0x00, 0x30, 0x11, 0x48, 0x00, 0x30, 0x22,
      0x40, 0x00, 0x31, 0x33, 0x48, 0x00, 0x31, 0x44,
      0x4C, 0x00, 0x30, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x32);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(6) > lastSpiEventIndex());

  // Word mode + timed delay (mode 0x02): no commit, delay once after the
  // data loop, address advances size/2 (2 words).
  s = preparedIsp();
  loadAddr(s, 0x00000040u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x73,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x02, 3, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x73, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m4 = {
      0x40, 0x00, 0x40, 0x11, 0x48, 0x00, 0x40, 0x22,
      0x40, 0x00, 0x41, 0x33, 0x48, 0x00, 0x41, 0x44};
  CHECK_BYTES_EQ(spiMosi(), m4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x42);  // size/2 words in both modes
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(3) > lastSpiEventIndex());

  // Word mode without termination (mode 0x00): no commit/delay/poll.
  s = preparedIsp();
  loadAddr(s, 0x00000050u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x74,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x04, 0x00, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0x74, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 16);
  CHECK_EQ(s.STKP_address, (uint32_t)0x52);
  CHECK_EQ(countDelayMs(), 0);

  // Word mode RDY/BSY poll ready on first poll: 0xF0 returns nonzero.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  loadAddr(s, 0x00000060u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x75,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x08, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  expectBody(out, 0x75, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m5 = {
      0x40, 0x00, 0x60, 0xAA, 0x48, 0x00, 0x60, 0xBB,
      0xF0, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m5);
  CHECK_EQ(s.STKP_address, (uint32_t)0x61);
  CHECK_EQ(countDelayUs(10), 0);

  // Page write + RDY/BSY poll (mode 0xC1 -> commit, mode>>3=0x18 -> bit3).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  loadAddr(s, 0x00000070u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x76,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0xC1, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  expectBody(out, 0x76, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m6 = {
      0x40, 0x00, 0x70, 0xAA, 0x48, 0x00, 0x70, 0xBB,
      0x4C, 0x00, 0x70, 0x00, 0xF0, 0x00, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m6);
  CHECK_EQ(s.STKP_address, (uint32_t)0x71);

  // Word mode RDY/BSY timeout: STKP_timeout=1 ms -> 1000 us, RDY_BSY_TOUT.
  s = preparedIsp(1);
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000080u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x77,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x08, 5, 0x40, 0x4C, 0x20,
       0xFF, 0xFF, 0xAA, 0xBB});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x77, CMD_PROGRAM_FLASH_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_ISP);
  expectTimeoutWindow(elapsed, 1);
  CHECK_EQ(countTxWithCommand(0xF0), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (2 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x81);
}

TEST_CASE(isp_program_flash_value_poll) {
  // Word mode value poll (mode 0x04): busy once, then ready.
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0x77);  // ready value
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0, 0, 0, 0, 0,   // data tx (2 transactions)
      0, 0, 0, 0x55});          // poll1 response == pollVal1 (busy)
  loadAddr(s, 0x00000010u);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x80,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 7, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x80, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0x40, 0x00, 0x10, 0xAA, 0x48, 0x00, 0x10, 0xBB,
      0x20, 0x00, 0x10, 0x00, 0x20, 0x00, 0x10, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(countDelayUs(10), 1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x11);

  // pollVal1 == first data byte: ScratchMonkey delays cmdDelay ms instead
  // of polling (no cmd3 transaction).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000010u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x81,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 7, 0x40, 0x4C, 0x20,
       0xAA, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x81, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0x40, 0x00, 0x10, 0xAA, 0x48, 0x00, 0x10, 0xBB};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(7) > lastSpiEventIndex());
  CHECK_EQ(countDelayUs(10), 0);

  // Page write + value poll (mode 0xA1 -> commit, mode>>3=0x14 -> bit2):
  // commit at start address then poll cmd3 at start address until ready.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x77);  // ready (pollVal1 is 0x55)
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x83,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0xA1, 0, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  expectBody(out, 0x83, {CMD_PROGRAM_FLASH_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {
      0x40, 0x00, 0x20, 0xAA, 0x48, 0x00, 0x20, 0xBB,
      0x4C, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(s.STKP_address, (uint32_t)0x21);

  // Value poll timeout: STKP_timeout=2 ms, fixed response == pollVal1.
  s = preparedIsp(2);
  hosthal::setSpiFixedResponse(0x55);
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x82,
      {CMD_PROGRAM_FLASH_ISP, 0x00, 0x02, 0x04, 0, 0x40, 0x4C, 0x20,
       0x55, 0x66, 0xAA, 0xBB});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x82, CMD_PROGRAM_FLASH_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_FLASH_ISP);
  expectTimeoutWindow(elapsed, 2);
  CHECK_EQ(countTxWithCommand(0x20), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (2 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x21);
}

TEST_CASE(isp_program_eeprom_traces_and_poll_modes) {
  // Page mode commit at start address; byte addresses cross 0x00FF->0x0100.
  Session s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x90,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x81, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x90, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0xC1, 0x00, 0xFF, 0x5A, 0xC1, 0x01, 0x00, 0xA5,
      0xC2, 0x00, 0xFF, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);  // += size bytes
  CHECK_EQ(countDelayMs(), 0);

  // Word mode without termination: one cmd1 transfer per byte, address += N.
  s = preparedIsp();
  loadAddr(s, 0x00000020u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x91,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x00, 5, 0xC1, 0xC2, 0xA0,
       0xFF, 0xFF, 0x5A, 0xA5});
  expectBody(out, 0x91, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0xC1, 0x00, 0x20, 0x5A, 0xC1, 0x00, 0x21, 0xA5};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);
  CHECK_EQ(countDelayMs(), 0);

  // EEPROM value poll uses pollVal2 (body[9]): fixed response == pollVal2
  // must stay busy until timeout (pollVal1 differs).
  s = preparedIsp(1);
  hosthal::setSpiFixedResponse(0x22);
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x92,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x01, 0x04, 0, 0xC1, 0xC2, 0xA0,
       0x11, 0x22, 0x33});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x92, CMD_PROGRAM_EEPROM_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_EEPROM_ISP);
  expectTimeoutWindow(elapsed, 1);
  CHECK_EQ(countTxWithCommand(0xA0), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (1 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x31);

  // EEPROM special case: pollVal2 == first data byte delays cmdDelay (4 ms)
  // without polling.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  loadAddr(s, 0x00000030u);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x93,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x01, 0x04, 4, 0xC1, 0xC2, 0xA0,
       0x11, 0xAA, 0xAA});
  expectBody(out, 0x93, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xC1, 0x00, 0x30, 0xAA}));
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(4) > lastSpiEventIndex());
  CHECK_EQ(s.STKP_address, (uint32_t)0x31);
}

TEST_CASE(isp_program_eeprom_nonpaged_terminates_each_byte) {
  // Non-paged EEPROM (mode bit0=0): each cmd1 byte write is a complete
  // programming cycle, so value polling must happen after every byte at that
  // byte's address, not once after the whole block (ATmega64A avrdude 0x84).
  Session s = preparedIsp();
  loadAddr(s, 0x00000020u);
  hosthal::setSpiFixedResponse(0x00);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x94,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x04, 7, 0xC0, 0xC2, 0xA0,
       0xFF, 0xFF, 0x11, 0x22});
  expectBody(out, 0x94, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {
      0xC0, 0x00, 0x20, 0x11, 0xA0, 0x00, 0x20, 0x00,
      0xC0, 0x00, 0x21, 0x22, 0xA0, 0x00, 0x21, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x22);
  CHECK_EQ(countDelayMs(), 0);

  // Byte equal to poll value falls back to cmdDelay per byte, without
  // polling that byte; remaining bytes still poll at their own addresses.
  s = preparedIsp();
  loadAddr(s, 0x00000030u);
  hosthal::setSpiFixedResponse(0x00);
  hosthal::clearEvents();
  out = testutil::send(
      s, 0x95,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x04, 6, 0xC0, 0xC2, 0xA0,
       0xFF, 0xFF, 0xFF, 0x44});
  expectBody(out, 0x95, {CMD_PROGRAM_EEPROM_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {
      0xC0, 0x00, 0x30, 0xFF, 0xC0, 0x00, 0x31, 0x44,
      0xA0, 0x00, 0x31, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(countDelayMs(), 1);
  const int delayIdx = findDelayMs(6);
  int write0Last = -1, write1First = -1, spiSeen = 0;
  for (size_t i = 0; i < hosthal::events().size(); i++) {
    if (hosthal::events()[i].type == hosthal::EventType::SpiTransfer) {
      if (spiSeen == 3) write0Last = (int)i;
      if (spiSeen == 4) write1First = (int)i;
      spiSeen++;
    }
  }
  CHECK(delayIdx > write0Last);
  CHECK(delayIdx < write1First);
  CHECK_EQ(s.STKP_address, (uint32_t)0x32);

  // Timeout on the first byte's poll aborts before writing the second byte.
  s = preparedIsp(1);
  loadAddr(s, 0x00000040u);
  hosthal::setSpiFixedResponse(0xFF);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(
      s, 0x96,
      {CMD_PROGRAM_EEPROM_ISP, 0x00, 0x02, 0x04, 0, 0xC0, 0xC2, 0xA0,
       0xFF, 0xFF, 0x11, 0x22});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x96, CMD_PROGRAM_EEPROM_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_PROGRAM_EEPROM_ISP);
  expectTimeoutWindow(elapsed, 1);
  CHECK_EQ(countTxWithCommand(0xA0), (int)(elapsed / 10) + 1);
  CHECK_EQ(countSpiTransfers(), (1 + (int)(elapsed / 10) + 1) * 4);
  CHECK_EQ(s.STKP_address, (uint32_t)0x41);
}

TEST_CASE(isp_read_memory_bounds_and_order) {
  // Flash read: low/high byte transfers at same address, captured at the
  // 4th transfer of each transaction, address increments per word.
  Session s = preparedIsp();
  loadAddr(s, 0x00000010u);
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0x11, 0, 0, 0, 0x22});
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x95, {CMD_READ_FLASH_ISP, 0x00, 0x02, 0x20});
  expectBody(out, 0x95, {CMD_READ_FLASH_ISP, STATUS_CMD_OK, 0x11, 0x22,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {0x20, 0x00, 0x10, 0x00,
                                   0x28, 0x00, 0x10, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(s.STKP_address, (uint32_t)0x11);

  // Max read size 272 accepted -> body 275 bytes.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x5A);
  hosthal::clearEvents();
  out = testutil::send(s, 0x96, {CMD_READ_FLASH_ISP, 0x01, 0x10, 0x20});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ((size_t)body.size(), (size_t)275);
    CHECK_EQ((int)body[0], (int)CMD_READ_FLASH_ISP);
    CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
    CHECK_EQ((int)body[2], 0x5A);
    CHECK_EQ((int)body[273], 0x5A);
    CHECK_EQ((int)body[274], (int)STATUS_CMD_OK);
  }
  CHECK_EQ(s.STKP_address, (uint32_t)136);

  // EEPROM read crosses 0x00FF -> 0x0100; one transfer per byte.
  s = preparedIsp();
  loadAddr(s, 0x000000FFu);
  hosthal::queueSpiResponse(std::vector<uint8_t>{
      0, 0, 0, 0x5A, 0, 0, 0, 0xA5});
  hosthal::clearEvents();
  out = testutil::send(s, 0x97, {CMD_READ_EEPROM_ISP, 0x00, 0x02, 0xA0});
  expectBody(out, 0x97, {CMD_READ_EEPROM_ISP, STATUS_CMD_OK, 0x5A, 0xA5,
                          STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {0xA0, 0x00, 0xFF, 0x00,
                                   0xA0, 0x01, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(s.STKP_address, (uint32_t)0x101);

  // Max EEPROM read 272 accepted.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x44);
  hosthal::clearEvents();
  out = testutil::send(s, 0x98, {CMD_READ_EEPROM_ISP, 0x01, 0x10, 0xA0});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ((size_t)body.size(), (size_t)275);
    CHECK_EQ((int)body[1], (int)STATUS_CMD_OK);
    CHECK_EQ((int)body[2], 0x44);
    CHECK_EQ((int)body[273], 0x44);
    CHECK_EQ((int)body[274], (int)STATUS_CMD_OK);
  }
  CHECK_EQ(s.STKP_address, (uint32_t)272);
}
