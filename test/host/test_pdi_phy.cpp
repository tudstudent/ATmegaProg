/*
  test_pdi_phy.cpp
  PDI physical/enable/leave tests with the bit-level FakeXmegaTarget:
  enable timing (DATA low 100 us with CLK high, DATA high delay 20 us, two
  idle frames), VCC pin never driven, STCS RESET/CTRL, KEY + key bytes,
  NVMEN poll success/timeout, PHY parity/stop/drop errors, reset-clear
  retries on LEAVE, pin tristating, repeated enter/leave, and active gating.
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
#include "pdi_test_utils.h"

using namespace xprogtest;
using namespace pditest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

TEST_CASE(pdi_enter_enable_sequence_pins_and_key) {
  Session s = fresh();
  FakeXmegaTarget target;
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  hosthal::clearEvents();

  out = testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_PDI);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK(target.enableLowOk());
  CHECK(target.enableHighOk());
  CHECK(target.enabled());
  CHECK_EQ(target.entrySetupIdleClocks(), 24);
  CHECK(target.enableLowUs() >= 100);
  CHECK(target.enableHighUs() >= 20);
  CHECK(target.enableHighUs() <= 100);
  CHECK(!target.vccEverOutput());
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
  CHECK(!pinLevelAt(-1, XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
  CHECK(target.keyMatched());
  CHECK(target.nvmen());
  const std::vector<uint8_t> key = {0xFF, 0x88, 0xD8, 0xCD,
                                    0x45, 0xAB, 0x89, 0x12};
  CHECK_BYTES_EQ(target.keyBytes(), key);
  CHECK_EQ(target.statusReads(), 1);
  CHECK_EQ(target.ctrlReg(), 0x02);
  CHECK_EQ(target.resetReg(), 0x59);

  std::vector<uint8_t> expected = {0xC1, 0x59, 0xC2, 0x02, 0xE0};
  expected.insert(expected.end(), key.begin(), key.end());
  expected.push_back(0x80);  // LDCS STATUS
  // Auto-identity read after NVMEN: STS NVM CMD <- READNVM (0x43) at
  // 0x010001CA, then three LDS(4,1) reads of the signature row at
  // 0x01000090..0x01000092 (ATxmega128A1 default fake identity).
  expected.insert(expected.end(),
                  {0x4C, 0xCA, 0x01, 0x00, 0x01, 0x43,
                   0x0C, 0x90, 0x00, 0x00, 0x01,
                   0x0C, 0x91, 0x00, 0x00, 0x01,
                   0x0C, 0x92, 0x00, 0x00, 0x01});
  CHECK_BYTES_EQ(target.receivedBytes(), expected);

  // Timing events: 100 us DATA-low phase and 20 us DATA-high phase.
  CHECK(countUs(100) >= 1);
  CHECK(countUs(20) >= 1);
  // Final session pins: DATA input pull-up, CLK output low, VCC input,
  // GND output low.
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinLevelAt(-1, XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
}

TEST_CASE(pdi_enter_nvmen_timeout_and_cleanup) {
  Session s = fresh();
  FakeXmegaTarget target;
  target.setNvmenAllowed(false);
  enterPdiExpectStatus(s, target, 0x20, XPRG_ERR_TIMEOUT);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.keyMatched());
  CHECK(!target.nvmen());
  CHECK(target.statusReads() >= 2);
  CHECK(target.statusReads() < 1000);
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
  CHECK_EQ(target.resetReg(), 0x00);  // failure cleanup releases reset key
}

TEST_CASE(pdi_enter_phy_errors_parity_stop_and_drop) {
  const struct {
    int mode;  // 0 parity, 1 stop, 2 drop
    uint8_t expected;
  } cases[] = {{0, XPRG_ERR_FAILED}, {1, XPRG_ERR_FAILED},
               {2, XPRG_ERR_TIMEOUT}};
  uint8_t seq = 0x30;
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    Session s = fresh();
    FakeXmegaTarget target;
    if (cases[i].mode == 0) target.corruptNextParity();
    if (cases[i].mode == 1) target.corruptNextStop();
    if (cases[i].mode == 2) target.dropNextResponse();
    enterPdiExpectStatus(s, target, seq, cases[i].expected);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK(!pinDdrBit(XPROG_PIN_DATA));
    CHECK(!pinDdrBit(XPROG_PIN_CLK));
    CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
    CHECK(pinDdrBit(XPROG_PIN_GND));
#else
    CHECK(!pinMapped(XPROG_PIN_GND));
    CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
    CHECK(!everPinOutput(XPROG_PIN_VCC));
    seq += 0x10;
  }
}

TEST_CASE(pdi_leave_reset_retries_tristate_and_repeat) {
  Session s = fresh();
  FakeXmegaTarget target;
  target.setResetClearWrites(3);
  enterPdi(s, target, 0x40);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_PDI);

  std::vector<uint8_t> out =
      testutil::send(s, 0x42, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x42, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  CHECK(target.resetZeroWrites() >= 3);
  CHECK(target.resetCleared());
  CHECK_EQ(target.resetReg(), 0x00);
  CHECK(target.enabled());
  CHECK_EQ(target.txFramingErrors(), 0);
  // Safe idle: CLK/DATA/VCC inputs, GND output low.
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  CHECK(pinDdrBit(XPROG_PIN_GND));
#else
  CHECK(!pinMapped(XPROG_PIN_GND));
  CHECK(!pinDdrBit(XPROG_PIN_GND));
#endif
  CHECK(!everPinOutput(XPROG_PIN_VCC));

  // Repeated enter/leave starts a fresh PDI session (runtime reset) and the
  // configured reset-clear retry count still applies.
  enterPdi(s, target, 0x50);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_PDI);
  CHECK(target.enabled());
  CHECK(target.keyMatched());
  CHECK_EQ(target.statusReads(), 1);
  CHECK_EQ(target.entrySetupIdleClocks(), 24);
  out = testutil::send(s, 0x52, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x52, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.resetZeroWrites() >= 3);
}

TEST_CASE(pdi_leave_never_clears_reset_is_bounded) {
  Session s = fresh();
  FakeXmegaTarget target;
  target.setResetNeverClears(true);
  enterPdi(s, target, 0x60);
  std::vector<uint8_t> out =
      testutil::send(s, 0x62, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x62, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(target.resetZeroWrites() > 0);
  CHECK(target.resetZeroWrites() <= 16);
  CHECK(!target.resetCleared());
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
}

TEST_CASE(pdi_inactive_gating_and_unknown_subcmd_no_activity) {
  Session s = fresh();  // default xprogMode = PDI, progMode = NONE
  const std::vector<std::vector<uint8_t> > cmds = {
      {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE},
      eraseBody(XPRG_ERASE_CHIP, 0),
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, 0x00800000, {1, 2}),
      readBody(XPRG_MEM_TYPE_APPL, 0x00800000, 1),
      crcBody(XPRG_CRC_APP),
      {CMD_XPROG, 0x7F},
      {CMD_XPROG, 0xFF, 0x12},
  };
  uint8_t seq = 0x70;
  for (size_t i = 0; i < cmds.size(); i++) {
    uint8_t sub = cmds[i].size() >= 2 ? cmds[i][1] : 0;
    expectXprogNoActivity(s, seq++, cmds[i], sub, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ((int)s.xprogMode, (int)XPRG_MODE_PDI);
  }
}
