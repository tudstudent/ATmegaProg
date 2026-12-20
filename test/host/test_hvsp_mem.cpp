/*
  test_hvsp_mem.cpp
  HVSP command integration tests with the bit-level FakeHvspTarget:
  chip erase, flash page/word programming (enter/load/commit/leave command
  sequences, address increments), flash/EEPROM reads (high-address page
  cache, 272-byte response bound), EEPROM page/byte programming and read,
  fuse/lock/signature/OSCCAL reads and single-byte writes, signature storage.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "hvsp_test_utils.h"

using namespace hvsptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(hvsp_chip_erase_sequence_and_memory) {
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  target.setFlashWord(0x0000, 0x12, 0x34);
  target.setEeprom(0x0000, 0x9A);
  target.setFuse(0, 0x62);
  target.setLock(0xFC);
  target.clearLog();

  std::vector<uint8_t> out =
      testutil::send(s, 0x12, {CMD_CHIP_ERASE_HVSP, 0, 5});
  expectSimpleResponse(out, 0x12, CMD_CHIP_ERASE_HVSP, STATUS_CMD_OK);
  expectTransfers(target,
                  {x(0x80, 0x4C), x(0x00, 0x64), x(0x00, 0x6C)});
  CHECK_EQ(target.chipEraseCount(), 1);
  CHECK_EQ((int)target.flashByte(0), 0xFF);
  CHECK_EQ((int)target.flashByte(1), 0xFF);
  CHECK_EQ((int)target.eeprom(0), 0xFF);
  CHECK_EQ((int)target.lock(), 0xFF);
  CHECK_EQ((int)target.fuse(0), 0x62);  // fuses are not changed by chip erase
  CHECK_EQ(target.busyTriggers(), 1);
  CHECK_EQ(target.pollReads(), 0);  // pollTimeout == 0 -> delay eraseTime only
  CHECK(findDelayMs(5) >= 0);
}

TEST_CASE(hvsp_flash_program_page_and_word_modes) {
  // Page mode (mode bit0=1, commit bit7=1), start word address 0x0110.
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  s.STKP_address = 0x0110;
  target.clearLog();
  std::vector<uint8_t> out = testutil::send(
      s, 0x14,
      {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x04, 0x81, 0x00,
       0x11, 0x22, 0x33, 0x44});
  expectSimpleResponse(out, 0x14, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x0112);
  CHECK_EQ((int)target.flashByte(0x0110 * 2), 0x11);
  CHECK_EQ((int)target.flashByte(0x0110 * 2 + 1), 0x22);
  CHECK_EQ((int)target.flashByte(0x0111 * 2), 0x33);
  CHECK_EQ((int)target.flashByte(0x0111 * 2 + 1), 0x44);
  CHECK_EQ(target.flashPageWrites(), 1);
  CHECK_EQ(target.pollReads(), 0);
  expectTransfers(
      target,
      {x(0x10, 0x4C),
       x(0x10, 0x0C), x(0x11, 0x2C), x(0x00, 0x6D), x(0x00, 0x6C),
       x(0x22, 0x3C), x(0x00, 0x7D), x(0x00, 0x7C),
       x(0x11, 0x0C), x(0x33, 0x2C), x(0x00, 0x6D), x(0x00, 0x6C),
       x(0x44, 0x3C), x(0x00, 0x7D), x(0x00, 0x7C),
       x(0x01, 0x1C), x(0x00, 0x64), x(0x00, 0x6C),
       x(0x00, 0x4C)});

  // Page mode without commit bit: loads buffer, no commit/poll, leave mode.
  Session s0 = fresh();
  FakeHvspTarget t0;
  enterHvsp(s0, &t0);
  s0.STKP_address = 0x0020;
  t0.clearLog();
  out = testutil::send(
      s0, 0x15,
      {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x02, 0x01, 0x00, 0xAA, 0xBB});
  expectSimpleResponse(out, 0x15, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
  CHECK_EQ(s0.STKP_address, (uint32_t)0x0021);
  CHECK_EQ(t0.flashPageWrites(), 0);
  CHECK_EQ((int)t0.flashByte(0x0020 * 2), 0xFF);
  CHECK_EQ((int)t0.transfers().back().first, 0x00);
  CHECK_EQ((int)t0.transfers().back().second, 0x4C);

  // Word mode (mode bit0=0): high address once, low address per word,
  // per-word low/high writes with 0x64/0x6C and 0x74/0x7C, poll per word.
  Session sw = fresh();
  FakeHvspTarget tw;
  enterHvsp(sw, &tw);
  sw.STKP_address = 0x0020;
  tw.clearLog();
  out = testutil::send(
      sw, 0x16,
      {CMD_PROGRAM_FLASH_HVSP, 0x00, 0x04, 0x00, 0x00,
       0xAA, 0x55, 0x66, 0x77});
  expectSimpleResponse(out, 0x16, CMD_PROGRAM_FLASH_HVSP, STATUS_CMD_OK);
  CHECK_EQ(sw.STKP_address, (uint32_t)0x0022);
  CHECK_EQ((int)tw.flashByte(0x0020 * 2), 0xAA);
  CHECK_EQ((int)tw.flashByte(0x0020 * 2 + 1), 0x55);
  CHECK_EQ((int)tw.flashByte(0x0021 * 2), 0x66);
  CHECK_EQ((int)tw.flashByte(0x0021 * 2 + 1), 0x77);
  CHECK_EQ(tw.flashWordWrites(), 2);
  expectTransfers(
      tw,
      {x(0x10, 0x4C), x(0x00, 0x1C),
       x(0x20, 0x0C), x(0xAA, 0x2C), x(0x00, 0x64), x(0x00, 0x6C),
       x(0x55, 0x3C), x(0x00, 0x74), x(0x00, 0x7C),
       x(0x21, 0x0C), x(0x66, 0x2C), x(0x00, 0x64), x(0x00, 0x6C),
       x(0x77, 0x3C), x(0x00, 0x74), x(0x00, 0x7C),
       x(0x00, 0x4C)});
}

TEST_CASE(hvsp_flash_read_page_cache_and_272_limit) {
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  target.setFlashWord(0x0040, 0xAA, 0x55);
  target.setFlashWord(0x0041, 0x66, 0x77);
  s.STKP_address = 0x0040;
  target.clearLog();

  std::vector<uint8_t> out =
      testutil::send(s, 0x18, {CMD_READ_FLASH_HVSP, 0x00, 0x04});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(
      testutil::frameBody(out),
      (std::vector<uint8_t>{CMD_READ_FLASH_HVSP, STATUS_CMD_OK,
                            0xAA, 0x55, 0x66, 0x77, STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x0042);
  expectTransfers(
      target,
      {x(0x02, 0x4C),
       x(0x40, 0x0C), x(0x00, 0x1C), x(0x00, 0x68), x(0x00, 0x6C),
       x(0x00, 0x78), x(0x00, 0x7C),
       x(0x41, 0x0C), x(0x00, 0x68), x(0x00, 0x6C),
       x(0x00, 0x78), x(0x00, 0x7C)});

  // Crossing a 256-word page reloads the high address (0x00 -> 0x01).
  target.setFlashWord(0x00FF, 0x12, 0x34);
  target.setFlashWord(0x0100, 0x56, 0x78);
  s.STKP_address = 0x00FF;
  target.clearLog();
  out = testutil::send(s, 0x1A, {CMD_READ_FLASH_HVSP, 0x00, 0x04});
  CHECK_BYTES_EQ(
      testutil::frameBody(out),
      (std::vector<uint8_t>{CMD_READ_FLASH_HVSP, STATUS_CMD_OK,
                            0x12, 0x34, 0x56, 0x78, STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x0101);
  int pageLoads = 0;
  for (size_t i = 0; i < target.transfers().size(); i++) {
    if (target.transfers()[i].second == 0x1C) pageLoads++;
  }
  CHECK_EQ(pageLoads, 2);

  // Maximum 272-byte read -> response body 3 + 272 = 275 bytes.
  target.setFlashWord(0x0000, 0x9C, 0x3E);
  s.STKP_address = 0x0000;
  target.clearLog();
  out = testutil::send(s, 0x1C, {CMD_READ_FLASH_HVSP, 0x01, 0x10});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ(body.size(), (size_t)275);
    CHECK_EQ((int)body[0], CMD_READ_FLASH_HVSP);
    CHECK_EQ((int)body[1], STATUS_CMD_OK);
    CHECK_EQ((int)body[2], 0x9C);
    CHECK_EQ((int)body[3], 0x3E);
    CHECK_EQ((int)body[274], STATUS_CMD_OK);
  }
  CHECK_EQ(s.STKP_address, (uint32_t)136);  // 272 bytes = 136 words
}

TEST_CASE(hvsp_eeprom_program_page_byte_and_read) {
  // Page mode (mode 0x83 = page + commit).
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  s.STKP_address = 0x0010;
  target.clearLog();
  std::vector<uint8_t> out = testutil::send(
      s, 0x20,
      {CMD_PROGRAM_EEPROM_HVSP, 0x00, 0x02, 0x83, 0x00, 0xA1, 0xB2});
  expectSimpleResponse(out, 0x20, CMD_PROGRAM_EEPROM_HVSP, STATUS_CMD_OK);
  CHECK_EQ(s.STKP_address, (uint32_t)0x0012);
  CHECK_EQ((int)target.eeprom(0x0010), 0xA1);
  CHECK_EQ((int)target.eeprom(0x0011), 0xB2);
  CHECK_EQ(target.eepromPageWrites(), 1);
  expectTransfers(
      target,
      {x(0x11, 0x4C),
       x(0x10, 0x0C), x(0x00, 0x1C), x(0xA1, 0x2C),
       x(0x00, 0x6D), x(0x00, 0x6C),
       x(0x11, 0x0C), x(0x00, 0x1C), x(0xB2, 0x2C),
       x(0x00, 0x6D), x(0x00, 0x6C),
       x(0x00, 0x64), x(0x00, 0x6C),
       x(0x00, 0x4C)});

  // Byte mode (mode bit0=0): per-byte write+poll, no high address transfer.
  Session sb = fresh();
  FakeHvspTarget tb;
  enterHvsp(sb, &tb);
  sb.STKP_address = 0x0020;
  tb.clearLog();
  out = testutil::send(
      sb, 0x22,
      {CMD_PROGRAM_EEPROM_HVSP, 0x00, 0x02, 0x00, 0x00, 0xC3, 0xD4});
  expectSimpleResponse(out, 0x22, CMD_PROGRAM_EEPROM_HVSP, STATUS_CMD_OK);
  CHECK_EQ(sb.STKP_address, (uint32_t)0x0022);
  CHECK_EQ((int)tb.eeprom(0x0020), 0xC3);
  CHECK_EQ((int)tb.eeprom(0x0021), 0xD4);
  CHECK_EQ(tb.eepromByteWrites(), 2);
  expectTransfers(
      tb,
      {x(0x11, 0x4C),
       x(0x20, 0x0C), x(0xC3, 0x2C), x(0x00, 0x64), x(0x00, 0x6C),
       x(0x21, 0x0C), x(0xD4, 0x2C), x(0x00, 0x64), x(0x00, 0x6C),
       x(0x00, 0x4C)});

  // EEPROM read: every byte reloads low + high addresses. Re-attach the
  // first fake target (the byte-mode target tb replaced the global observer).
  target.attach();
  target.setEeprom(0x0030, 0x5A);
  target.setEeprom(0x0031, 0xA5);
  s.STKP_address = 0x0030;
  target.clearLog();
  out = testutil::send(s, 0x24, {CMD_READ_EEPROM_HVSP, 0x00, 0x02});
  CHECK_BYTES_EQ(
      testutil::frameBody(out),
      (std::vector<uint8_t>{CMD_READ_EEPROM_HVSP, STATUS_CMD_OK,
                            0x5A, 0xA5, STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x0032);
  expectTransfers(
      target,
      {x(0x03, 0x4C),
       x(0x30, 0x0C), x(0x00, 0x1C), x(0x00, 0x68), x(0x00, 0x6C),
       x(0x31, 0x0C), x(0x00, 0x1C), x(0x00, 0x68), x(0x00, 0x6C)});
}

TEST_CASE(hvsp_fuse_lock_signature_and_osccal) {
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  target.setFuse(0, 0x62);
  target.setFuse(1, 0xDF);
  target.setFuse(2, 0xFE);
  target.setLock(0xFC);
  target.setSignature(0, 0x1E);
  target.setSignature(1, 0x93);
  target.setSignature(2, 0x0C);
  target.setOsccal(0x9A);

  // Read fuse low/high/extended.
  const uint8_t fuseVal[3] = {0x62, 0xDF, 0xFE};
  const uint8_t i1[3] = {0x68, 0x7A, 0x6A};
  const uint8_t i2[3] = {0x6C, 0x7C, 0x6E};
  uint8_t seq = 0x30;
  for (uint8_t a = 0; a < 3; a++) {
    target.clearLog();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, {CMD_READ_FUSE_HVSP, a});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_FUSE_HVSP, STATUS_CMD_OK,
                                         fuseVal[a]}));
    expectTransfers(target, {x(0x04, 0x4C), x(0x00, i1[a]),
                             x(0x00, i2[a])});
  }

  // Program fuse low/high/extended (pollTimeout 0 = no poll).
  const uint8_t i2Prog[3] = {0x64, 0x74, 0x66};
  const uint8_t i3Prog[3] = {0x6C, 0x7C, 0x6E};
  const uint8_t newFuse[3] = {0x5A, 0xA5, 0xF0};
  for (uint8_t a = 0; a < 3; a++) {
    target.clearLog();
    target.setBusyPolls(0);
    std::vector<uint8_t> out =
        testutil::send(s, seq++,
                       {CMD_PROGRAM_FUSE_HVSP, a, newFuse[a], 0});
    expectSimpleResponse(out, (uint8_t)(seq - 1), CMD_PROGRAM_FUSE_HVSP,
                         STATUS_CMD_OK);
    CHECK_EQ((int)target.fuse(a), (int)newFuse[a]);
    CHECK_EQ(target.pollReads(), 0);
    expectTransfers(target,
                    {x(0x40, 0x4C), x(newFuse[a], 0x2C),
                     x(0x00, i2Prog[a]), x(0x00, i3Prog[a])});
  }

  // Read/program lock bits.
  target.clearLog();
  std::vector<uint8_t> out =
      testutil::send(s, seq++, {CMD_READ_LOCK_HVSP});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_LOCK_HVSP, STATUS_CMD_OK,
                                       0xFC}));
  expectTransfers(target,
                  {x(0x04, 0x4C), x(0x00, 0x78), x(0x00, 0x6C)});
  target.clearLog();
  out = testutil::send(s, seq++,
                       {CMD_PROGRAM_LOCK_HVSP, 0x00, 0xAA, 0x00});
  expectSimpleResponse(out, (uint8_t)(seq - 1), CMD_PROGRAM_LOCK_HVSP,
                       STATUS_CMD_OK);
  CHECK_EQ((int)target.lock(), 0xAA);
  expectTransfers(target,
                  {x(0x20, 0x4C), x(0xAA, 0x2C), x(0x00, 0x64),
                   x(0x00, 0x6C)});

  // Signature bytes 0..2 are stored in Session::signature; addr > 2 is read
  // but not stored.
  const uint8_t sig[3] = {0x1E, 0x93, 0x0C};
  for (uint8_t a = 0; a < 3; a++) {
    target.clearLog();
    out = testutil::send(s, seq++, {CMD_READ_SIGNATURE_HVSP, a});
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP,
                                         STATUS_CMD_OK, sig[a]}));
    CHECK_EQ((int)s.signature[a], (int)sig[a]);
    expectTransfers(target,
                    {x(0x08, 0x4C), x(a, 0x0C), x(0x00, 0x68),
                     x(0x00, 0x6C)});
  }
  target.clearLog();
  out = testutil::send(s, seq++, {CMD_READ_SIGNATURE_HVSP, 5});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_SIGNATURE_HVSP,
                                       STATUS_CMD_OK, 0xFF}));
  CHECK_EQ((int)s.signature[0], 0x1E);
  CHECK_EQ((int)s.signature[1], 0x93);
  CHECK_EQ((int)s.signature[2], 0x0C);
  expectTransfers(target,
                  {x(0x08, 0x4C), x(0x05, 0x0C), x(0x00, 0x68),
                   x(0x00, 0x6C)});

  // OSCCAL read uses 0x0C address 0, 0x78 preload, 0x7C output.
  target.clearLog();
  out = testutil::send(s, seq++, {CMD_READ_OSCCAL_HVSP});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_OSCCAL_HVSP, STATUS_CMD_OK,
                                       0x9A}));
  expectTransfers(target,
                  {x(0x08, 0x4C), x(0x00, 0x0C), x(0x00, 0x78),
                   x(0x00, 0x7C)});
}

TEST_CASE(hvsp_zero_length_reads_are_valid_empty_responses) {
  Session s = fresh();
  FakeHvspTarget target;
  enterHvsp(s, &target);
  target.clearLog();
  std::vector<uint8_t> out =
      testutil::send(s, 0x40, {CMD_READ_FLASH_HVSP, 0x00, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_FLASH_HVSP, STATUS_CMD_OK,
                                       STATUS_CMD_OK}));
  expectTransfers(target, {x(0x02, 0x4C)});
  target.clearLog();
  out = testutil::send(s, 0x42, {CMD_READ_EEPROM_HVSP, 0x00, 0x00});
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_READ_EEPROM_HVSP, STATUS_CMD_OK,
                                       STATUS_CMD_OK}));
  expectTransfers(target, {x(0x03, 0x4C)});
}

#endif  // SHIELD
