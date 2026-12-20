/*
  test_tpi_erase.cpp
  TPI ERASE command tests via the bit-level FakeTpiTarget: pointer register
  setup (low 16 address bits, LSB then MSB via SSTPR+0/+1), NVMCMD erase
  command (0x10 chip / 0x14 CONFIG section), dummy SST 0xFF trigger,
  NVMCSR busy-bit polling, NVMCMD no-op cleanup, busy retry/timeout bounds,
  and malformed body rejection without pin activity.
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
#include "xprog_test_utils.h"

using namespace xprogtest;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

namespace {

std::vector<uint8_t> suffixFrom(const FakeTpiTarget& target, size_t from) {
  const std::vector<uint8_t>& all = target.receivedBytes();
  return std::vector<uint8_t>(all.begin() + from, all.end());
}

std::vector<uint8_t> pointerBytes(uint16_t address) {
  return {0x68, (uint8_t)(address & 0xFF),
          0x69, (uint8_t)((address >> 8) & 0xFF)};
}

}  // namespace

TEST_CASE(tpi_erase_chip_sequence_and_memory) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x10);
  target.setMem(0x0100, 0x12);
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  // Erase type CHIP, big-endian address 0x12345678 -> pointer low16 0x5678.
  std::vector<uint8_t> out = testutil::send(
      s, 0x12,
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP,
       0x12, 0x34, 0x56, 0x78});
  expectXprog(out, 0x12, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_EQ(target.pointer(), 0x5678);
  CHECK_EQ(target.lastEraseCmd(), 0x10);
  CHECK_EQ(target.lastEraseAddr(), 0x5678);
  CHECK_EQ(target.eraseCount(), 1);
  CHECK_EQ(target.chipEraseCount(), 1);
  CHECK_EQ(target.sectionEraseCount(), 0);
  CHECK_EQ(target.nvmCmd(), 0x00);
  CHECK_EQ(target.nvmCmdWrites(), 2);
  CHECK_EQ(target.nvmcsrReads(), 2);
  CHECK_EQ((int)target.mem(0x0100), 0xFF);

  std::vector<uint8_t> expected = pointerBytes(0x5678);
  const std::vector<uint8_t> tail = {
      0xF3, 0x10,        // SOUT NVMCMD <- chip erase
      0x60, 0xFF,        // SST dummy triggers erase
      0x72,              // SIN NVMCSR (ready)
      0xF3, 0x00,        // SOUT NVMCMD <- no-op
      0x72};             // SIN NVMCSR (ready)
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);
}

TEST_CASE(tpi_erase_config_section_and_other_types_use_chip) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x14);
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  // XPRG_ERASE_CONFIG (9) selects section erase 0x14; address 0x00000123.
  std::vector<uint8_t> out = testutil::send(
      s, 0x16,
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CONFIG,
       0x00, 0x00, 0x01, 0x23});
  expectXprog(out, 0x16, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.pointer(), 0x0123);
  CHECK_EQ(target.lastEraseCmd(), 0x14);
  CHECK_EQ(target.lastEraseAddr(), 0x0123);
  CHECK_EQ(target.sectionEraseCount(), 1);
  CHECK_EQ(target.chipEraseCount(), 0);
  CHECK_EQ(target.nvmcsrReads(), 2);
  std::vector<uint8_t> expected = pointerBytes(0x0123);
  const std::vector<uint8_t> tail = {0xF3, 0x14, 0x60, 0xFF, 0x72,
                                     0xF3, 0x00, 0x72};
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);

  // Other erase types (e.g. APP=2) use the chip-erase command 0x10 on TPI.
  Session s2 = fresh();
  FakeTpiTarget target2;
  enterTpi(s2, target2, 0x17);
  out = testutil::send(
      s2, 0x19,
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_APP, 0, 0, 0, 0x40});
  expectXprog(out, 0x19, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target2.lastEraseCmd(), 0x10);
  CHECK_EQ(target2.pointer(), 0x0040);
  CHECK_EQ(target2.chipEraseCount(), 1);
}

TEST_CASE(tpi_erase_busy_polling_waits_for_ready) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x20);
  target.setBusyPolls(2);  // two NVMCSR reads return busy (bit7) then ready
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x22,
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0, 0x10});
  expectXprog(out, 0x22, XPRG_CMD_ERASE, XPRG_ERR_OK);
  CHECK_EQ(target.nvmcsrReads(), 4);  // 3 polls first wait + 1 after no-op
  std::vector<uint8_t> expected = pointerBytes(0x0010);
  const std::vector<uint8_t> tail = {
      0xF3, 0x10, 0x60, 0xFF,
      0x72, 0x72, 0x72,  // busy, busy, ready
      0xF3, 0x00,
      0x72};
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);
}

TEST_CASE(tpi_erase_busy_timeout_is_bounded) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x30);
  target.setBusyForever(true);
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x32,
      {CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0, 0, 0, 0x20});
  expectXprog(out, 0x32, XPRG_CMD_ERASE, XPRG_ERR_TIMEOUT);
  CHECK_EQ(target.nvmcsrReads(), 200);  // bounded poll limit
  CHECK_EQ(target.nvmCmd(), 0x10);      // timed out before no-op cleanup
  // 4 pointer bytes + SOUT+cmd + SST+0xFF + 200 * SIN(NVMCSR).
  CHECK_EQ(target.receivedBytes().size() - base, (size_t)(4 + 2 + 2 + 200));
  const std::vector<uint8_t>& all = target.receivedBytes();
  CHECK_EQ((int)all.back(), 0x72);
}

TEST_CASE(tpi_erase_malformed_bodies_rejected_without_activity) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x40);
  const size_t framesBefore = target.receivedBytes().size();
  const int readsBefore = target.nvmcsrReads();

  const std::vector<uint8_t> valid = {
      CMD_XPROG, XPRG_CMD_ERASE, XPRG_ERASE_CHIP, 0x12, 0x34, 0x56, 0x78};
  uint8_t seq = 0x42;
  for (size_t len = 2; len < 7; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_ERASE, XPRG_ERR_FAILED);
  }
  CHECK_EQ(target.receivedBytes().size(), framesBefore);
  CHECK_EQ(target.nvmcsrReads(), readsBefore);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
}

#endif  // SHIELD
