/*
  test_updi_enter.cpp
  UPDI physical/link/ENTER/LEAVE tests with the bit-level FakeUpdiTarget:
  open-drain UDATA framing, BREAK/SYNCH/initial init, double-BREAK fallback,
  SIB read/version detection, key + reset NVMPROG entry, pin safety/no VCC
  drive, locked -> XPRG_ERR_LOCKED, chip-erase-key unlock, timeout/error
  paths, LEAVE cleanup and repeated sessions.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"
#include "updi_test_utils.h"

using namespace xprogtest;
using namespace upditest;
using cmdtest::fresh;

namespace {

bool everPinOutput(uint8_t logicalPin) {
  if (!pinMapped(logicalPin)) return false;
  const uint8_t port = adapterPort(logicalPin);
  const uint8_t mask = adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == port &&
        (ev[i].b & mask) != 0) {
      return true;
    }
  }
  return false;
}

void checkSafeIdlePins() {
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_RESET));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
  CHECK(!everPinOutput(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
  CHECK(!pinLevelAt(-1, XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
  CHECK(!pinMapped(XPROG_PIN_VCC));
#endif
}

void setChipEraseToEnter(Session& s, uint8_t seq, bool enable) {
  std::vector<uint8_t> out = testutil::send(
      s, seq, param8Body(XPRG_PARAM_CHIP_ERASE_TO_ENTER, enable ? 1 : 0));
  expectXprog(out, seq, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
}

}  // namespace

TEST_CASE(updi_enter_sequence_pins_sib_key_and_leave) {
  Session s = fresh();
  FakeUpdiTarget target;
  hosthal::clearEvents();
  enterUpdi(s, target, '0', 0x10);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK_EQ((int)s.xprogUpdiNvmVer, (int)'0');
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_ADDR24) == 0);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_EQ(target.breakCount(), 1);  // one initial BREAK resets UPDI
  CHECK_EQ(target.sibReadCount(), 1);
  CHECK(target.keyMatched());
  CHECK_EQ(target.lastKeyKind(), 1);  // NVMProg
  CHECK_EQ(target.nvmKeyAcceptedCount(), 1);
  CHECK(target.nvmp());
  CHECK_EQ((int)target.ctrlA(), 0x80);  // IBDLY session parameter
  CHECK_EQ((int)target.ctrlB(), 0x08);  // CCDETDIS
  CHECK_EQ((int)target.resetReq(), 0);
  CHECK_EQ((int)target.keyStatus(), 0);
  CHECK(!target.vccEverDriven());
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!everPinOutput(XPROG_PIN_CLK));
  CHECK(!everPinOutput(XPROG_PIN_RESET));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
  CHECK(!pinLevelAt(-1, XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
  // Key bytes are shifted in LSB-first (reversed ASCII "NVMProg ").
  const std::vector<uint8_t> key = {0x20, 0x67, 0x6F, 0x72,
                                    0x50, 0x4D, 0x56, 0x4E};
  CHECK_BYTES_EQ(target.keyBytes(), key);
  CHECK(target.receivedBytes().size() > 16);

  // SIB READ_MEM returns the 32-byte SIB and does not disturb the session.
  std::vector<uint8_t> expected(32);
  for (uint8_t i = 0; i < 32; i++) expected[i] = target.sibByte(i);
  expectRead(s, 0x20, XPRG_MEM_TYPE_SIB, 0, 32, expected);
  CHECK_EQ(target.sibReadCount(), 2);
  CHECK_EQ(target.txFramingErrors(), 0);

  // LEAVE: reset apply/release, CTRLB UPDIDIS|CCDETDIS, safe pins.
  std::vector<uint8_t> out =
      testutil::send(s, 0x21, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x21, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)target.resetReq(), 0);
  CHECK_EQ((int)target.ctrlB(), 0x0C);
  CHECK(!target.nvmp());
  CHECK_EQ(target.txFramingErrors(), 0);
  checkSafeIdlePins();

  // A second session re-enters cleanly after the BREAK reset.
  enterUpdi(s, target, '0', 0x30);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK(target.nvmp());
  CHECK_EQ(target.txFramingErrors(), 0);
}

TEST_CASE(updi_double_break_fallback_recovers_initialization) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setRequireDoubleBreak(true);
  hosthal::clearEvents();
  enterUpdi(s, target, '0', 0x10);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK(target.breakCount() >= 3);
  CHECK(findDelayMs(100) >= 0);  // 100 ms gap between double-BREAK pulses
  CHECK(countMs(40) >= 2);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK(target.nvmp());
  checkSafeIdlePins();

  // A framing error on the first STATUSA read also triggers the double-BREAK
  // fallback on both parity and stop-bit corruption.
  for (int mode = 0; mode < 2; mode++) {
    Session s2 = fresh();
    FakeUpdiTarget t2;
    if (mode == 0) t2.corruptNextParity();
    else t2.corruptNextStop();
    enterUpdiExpectStatus(s2, t2, (uint8_t)(0x30 + mode * 0x10),
                          XPRG_ERR_OK);
    CHECK(t2.breakCount() >= 3);
    CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(t2.nvmp());
  }
}

TEST_CASE(updi_enter_timeout_and_key_reset_failures) {
  // No link response at all: link init fails after bounded retries.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setNeverRespond(true);
    hosthal::clearEvents();
    enterUpdiExpectStatus(s, target, 0x10, XPRG_ERR_TIMEOUT);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(target.breakCount() >= 3);
    CHECK(target.statusReads() == 0);
    checkSafeIdlePins();
  }
  // NVMPROG key rejected -> FAILED and safe pins.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setNvmKeyAllowed(false);
    enterUpdiExpectStatus(s, target, 0x30, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(!target.nvmp());
    CHECK_EQ(target.nvmKeyAcceptedCount(), 0);
    checkSafeIdlePins();
  }
  // Key accepted but device never sets NVMPROG -> bounded TIMEOUT.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setNvmProgBlocked(true);
    hosthal::clearEvents();
    enterUpdiExpectStatus(s, target, 0x40, XPRG_ERR_TIMEOUT);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(!target.nvmp());
    CHECK(target.sysStatusReads() > 0 && target.sysStatusReads() < 2000);
    checkSafeIdlePins();
  }
}

TEST_CASE(updi_locked_returns_locked_and_does_not_leave_session_active) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setLocked(true);
  target.setMem(0x8000, 0x12);
  hosthal::clearEvents();
  enterUpdiExpectStatus(s, target, 0x10, XPRG_ERR_LOCKED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.locked());
  CHECK(!target.nvmp());
  CHECK_EQ(target.nvmKeyAcceptedCount(), 0);
  CHECK(target.sibReadCount() >= 1);
  CHECK_EQ(target.txFramingErrors(), 0);
  checkSafeIdlePins();
  // The active-data commands remain gated after the failed ENTER.
  expectXprogNoActivity(s, 0x12, readBody(XPRG_MEM_TYPE_DATA, 0x1100, 1),
                        XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
}

TEST_CASE(updi_locked_chip_erase_to_enter_unlocks_and_enters) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setLocked(true);
  target.setMem(0x8000, 0x12);
  target.setMem(0x8001, 0x34);
  target.setMem(0x1400, 0x56);
  target.setMem(0x1300, 0x78);
  target.setMem(0x1280, 0x99);  // fuse preserved (not erased by unlock)
  hosthal::clearEvents();
  setModeUpdi(s, 0x20);
  setChipEraseToEnter(s, 0x21, true);
  target.attach();
  std::vector<uint8_t> out =
      testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
  CHECK(!target.locked());
  CHECK(target.unlockedViaKey());
  CHECK_EQ(target.chipEraseViaKeyCount(), 1);
  CHECK_EQ(target.nvmKeyAcceptedCount(), 1);
  CHECK(target.nvmp());
  CHECK_EQ((int)target.mem(0x8000), 0xFF);
  CHECK_EQ((int)target.mem(0x8001), 0xFF);
  CHECK_EQ((int)target.mem(0x1400), 0xFF);
  CHECK_EQ((int)target.mem(0x1300), 0xFF);
  CHECK_EQ((int)target.mem(0x1280), 0x99);
  // One-shot flag is consumed by ENTER.
  CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) == 0);
  CHECK_EQ(target.txFramingErrors(), 0);
  checkSafeIdlePins();
}

TEST_CASE(updi_locked_unlock_failure_paths) {
  // Chip-erase key not accepted -> FAILED, still locked, safe pins.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setLocked(true);
    target.setChipEraseKeyAllowed(false);
    setModeUpdi(s, 0x10);
    setChipEraseToEnter(s, 0x11, true);
    target.attach();
    std::vector<uint8_t> out =
        testutil::send(s, 0x12, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x12, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(target.locked());
    CHECK(!target.unlockedViaKey());
    checkSafeIdlePins();
  }
  // Key accepted and reset pulsed but LOCKSTATUS never clears -> LOCKED
  // after bounded polling, no active session, flag consumed.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setLocked(true);
    target.setUnlockBlocked(true);
    setModeUpdi(s, 0x20);
    setChipEraseToEnter(s, 0x21, true);
    target.attach();
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_LOCKED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(target.locked());
    CHECK(!target.unlockedViaKey());
    CHECK(target.sysStatusReads() > 0 && target.sysStatusReads() < 2000);
    CHECK((s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) == 0);
    checkSafeIdlePins();
  }
}
