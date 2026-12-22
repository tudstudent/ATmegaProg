/*
  test_jtag_chain.cpp
  Multi-device JTAG scan-chain host tests using FakeJtagChain (devices in
  series from TDO to TDI): IDCODE extraction at 32*pos offsets, IR BYPASS
  slices, DR width W with bits+(N-1) total clocks and target data at TDO
  offset pos, classic AVR streaming/FDBR page access and XMEGA 9-bit PDICOM
  frames through chains of 2 and 3 devices at different positions.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/jtag_tap.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"
#include "jtag_test_utils.h"
#include "fake_jtag_tap.h"
#include "fake_xmega_jtag_target.h"

using namespace jtagtest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;

namespace {

const uint32_t kClassicId = (0x9702u << 12) | (0x01Fu << 1) | 1u;

uint32_t nonAtmelId(int i) {
  return ((0x2000u + (uint32_t)i) << 12) | (0x123u << 1) | 1u;
}

void setChainParams(Session& s, uint8_t& seq, uint8_t len, uint8_t pos) {
  std::vector<uint8_t> out =
      testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_LEN, len));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
  out = testutil::send(s, seq++, param8Body(XPRG_PARAM_JTAG_CHAIN_POS, pos));
  xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                         XPRG_ERR_OK);
}

void expectNoPinsDriven() {
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
  CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));
}

}  // namespace

TEST_CASE(jtag_chain_tap_idcode_ir_bypass_dr_offsets) {
  for (int n = 2; n <= 3; n++) {
    for (int pos = 0; pos < n; pos++) {
      Session s = fresh();
      std::vector<FakeClassicJtagTarget> dev((size_t)n);
      for (int i = 0; i < n; i++) {
        dev[(size_t)i].setIdcode(i == pos ? kClassicId : nonAtmelId(i));
      }
      FakeJtagChain chain;
      for (int i = 0; i < n; i++) chain.addDevice(&dev[(size_t)i]);
      uint8_t seq = 0x10;
      setChainParams(s, seq, (uint8_t)n, (uint8_t)pos);
      chain.attach();
      jtagPinsEnter();

      jtagTapReset(s);
      for (int i = 0; i < n; i++) {
        CHECK_EQ((int)dev[(size_t)i].tapState(), (int)FakeJtagTap::RTI);
        CHECK_EQ((int)dev[(size_t)i].ir(),
                 (int)FakeClassicJtagTarget::kIrIdcode);
      }
      // After TAP reset total scan is 32*N; target IDCODE extracted at
      // offset 32*pos and other devices' (non-Atmel) IDCODEs are ignored.
      const uint32_t id = jtagReadIdcode(s);
      CHECK_EQ(id, kClassicId);
      CHECK(jtagIdcodeIsAtmel(id));
      for (int i = 0; i < n; i++) {
        if (i != pos) CHECK(!jtagIdcodeIsAtmel(nonAtmelId(i)));
      }

      // IR scan clocks 4*N bits: target slice gets the instruction, every
      // other device's 4-bit IR slice gets BYPASS (0xF).
      jtagIrScan(s, FakeClassicJtagTarget::kIrProgEnable);
      for (int i = 0; i < n; i++) {
        const uint8_t expected =
            (i == pos) ? FakeClassicJtagTarget::kIrProgEnable : 0xF;
        CHECK_EQ((int)dev[(size_t)i].ir(), (int)expected);
      }
      // 16-bit PROG_ENABLE DR scan through chain: input data at offset pos
      // must reach only the target intact.
      jtagDrScan(s, 0xA370, 16, 0);
      for (int i = 0; i < n; i++) {
        CHECK_EQ(dev[(size_t)i].progEnabled(), i == pos);
      }

      // 1-bit AVR_RESET DR scan through chain.
      jtagIrScan(s, FakeClassicJtagTarget::kIrAvrReset);
      jtagDrScan(s, 1, 1, 0);
      for (int i = 0; i < n; i++) {
        CHECK_EQ(dev[(size_t)i].avrReset(), i == pos);
      }

      // 15-bit PROG_COMMANDS command input and result extraction through
      // the chain (fuse low read returns 0xAA + ready bit 0x200).
      dev[(size_t)pos].setFuse(0, 0xAA);
      jtagIrScan(s, FakeClassicJtagTarget::kIrProgCommands);
      uint32_t r = 0;
      jtagDrScan(s, 0x2304, 15, &r);
      jtagDrScan(s, 0x3200, 15, &r);
      jtagDrScan(s, 0x3300, 15, &r);
      CHECK_EQ(r, (uint32_t)0x2AAu);
      // IR scan back to IDCODE on target; non-targets remain BYPASS.
      jtagIrScan(s, FakeClassicJtagTarget::kIrIdcode);
      for (int i = 0; i < n; i++) {
        CHECK_EQ((int)dev[(size_t)i].ir(),
                 i == pos ? (int)FakeClassicJtagTarget::kIrIdcode : 0xF);
      }

      jtagPinsLeave();
      expectNoPinsDriven();
      CHECK(!chain.vccEverOutput());
    }
  }
}

TEST_CASE(jtag_chain_enter_selects_target_idcode_not_filler) {
  // N=3, target at pos1 with Atmel IDCODE; fillers non-Atmel: ENTER accepts.
  Session s = fresh();
  FakeClassicJtagTarget d0, d1, d2;
  d0.setIdcode(nonAtmelId(0));
  d1.setIdcode(kClassicId);
  d2.setIdcode(nonAtmelId(2));
  FakeJtagChain chain;
  chain.addDevice(&d0);
  chain.addDevice(&d1);
  chain.addDevice(&d2);
  setModeJtag(s, 0x10);
  setVariant(s, 0x11, XPRG_JTAG_VARIANT_CLASSIC);
  uint8_t seq = 0x12;
  setChainParams(s, seq, 3, 1);
  chain.attach();
  std::vector<uint8_t> out =
      testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                         XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ(s.jtagIdcode, kClassicId);
  CHECK(d1.progEnabled());
  CHECK(!d0.progEnabled());
  CHECK(!d2.progEnabled());
  out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                         XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK(!d1.progEnabled());
  CHECK(!chain.vccEverOutput());
  expectNoPinsDriven();

  // N=2, target at pos1 has a non-Atmel IDCODE while the filler at pos0 is
  // Atmel: ENTER must reject because the selected target IDCODE is invalid.
  Session s2 = fresh();
  FakeClassicJtagTarget atmelFiller, badTarget;
  atmelFiller.setIdcode(kClassicId);
  badTarget.setIdcode(nonAtmelId(7));
  FakeJtagChain chain2;
  chain2.addDevice(&atmelFiller);
  chain2.addDevice(&badTarget);
  setModeJtag(s2, 0x20);
  setVariant(s2, 0x21, XPRG_JTAG_VARIANT_CLASSIC);
  uint8_t seq2 = 0x22;
  setChainParams(s2, seq2, 2, 1);
  chain2.attach();
  out = testutil::send(s2, seq2++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq2 - 1),
                         XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!atmelFiller.progEnabled());
  CHECK(!badTarget.progEnabled());
  CHECK(!chain2.vccEverOutput());
  expectNoPinsDriven();
}

TEST_CASE(jtag_chain_classic_mode1_flash_fuse_streaming_first_device) {
  // ATmega128 doc2467 p.306-307: PROG_PAGELOAD/PROG_PAGEREAD virtual page
  // registers require the AVR to be the FIRST device in the scan chain
  // (closest to TDI, pos == N-1 counted from TDO). pos=0/N-1 and N>1 are
  // exercised with the local-clock-faithful fake chain.
  const int configs[][2] = {{1, 0}, {2, 1}, {3, 2}};
  for (int c = 0; c < 3; c++) {
    const int n = configs[c][0];
    const int pos = configs[c][1];
    Session s = fresh();
    std::vector<FakeClassicJtagTarget> dev((size_t)n);
    for (int i = 0; i < n; i++) {
      if (i != pos) dev[(size_t)i].setIdcode(nonAtmelId(i));
    }
    FakeClassicJtagTarget& target = dev[(size_t)pos];
    FakeJtagChain chain;
    for (int i = 0; i < n; i++) chain.addDevice(&dev[(size_t)i]);
    setModeJtag(s, 0x30);
    setVariant(s, 0x31, XPRG_JTAG_VARIANT_CLASSIC);
    uint8_t seq = 0x32;
    setChainParams(s, seq, (uint8_t)n, (uint8_t)pos);
    chain.attach();

    std::vector<uint8_t> out =
        testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(s.jtagIdcode, kClassicId);
    out = testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE,
                           XPRG_ERR_OK);
    CHECK_EQ(target.chipEraseCount(), 1);
    for (int i = 0; i < n; i++) {
      if (i != pos) CHECK_EQ(dev[(size_t)i].chipEraseCount(), 0);
    }

    // Streaming mode-1 virtual page write/read through the chain.
    std::vector<uint8_t> page(256);
    for (int i = 0; i < 256; i++) page[i] = (uint8_t)(i ^ 0x3C);
    out = testutil::send(s, seq++,
                         writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                   0x0000, page));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                           XPRG_ERR_OK);
    CHECK_EQ(target.flashPageWriteCount(), 1);
    CHECK_EQ(target.pageLoadBytes(), 256);
    // The local-clock-faithful target received pageBits + (N-1) Shift-DR
    // clocks (trailing bypass clocks for devices closer to TDO) but loaded
    // exactly the fixed virtual page register length from stream index 0.
    CHECK_EQ(target.pageLoadBits(), 256 * 8 + (n - 1));
    CHECK_EQ(target.fdbrLoadUpdates(), 0);  // mode 1 uses virtual stream
    for (int i = 0; i < 256; i++) {
      CHECK_EQ((int)target.flash((uint32_t)i), (int)page[i]);
    }
    for (int i = 0; i < n; i++) {
      if (i == pos) continue;
      CHECK_EQ(dev[(size_t)i].flashPageWriteCount(), 0);
      CHECK_EQ((int)dev[(size_t)i].flash(0), 0xFF);
    }
    std::vector<uint8_t> got =
        readMem(s, seq++, XPRG_MEM_TYPE_APPL, 0x0000, 256);
    CHECK_BYTES_EQ(got, page);
    got = readMem(s, seq++, XPRG_MEM_TYPE_APPL, 0x0030, 7);
    CHECK_BYTES_EQ(got, std::vector<uint8_t>(page.begin() + 0x30,
                                            page.begin() + 0x37));
    CHECK(target.pageReadBits() >= 256 * 8);

    // Fuse access through the chain.
    for (int i = 0; i < n; i++) {
      dev[(size_t)i].setFuse(0, 0xFF);
      dev[(size_t)i].setFuse(1, 0xFF);
      dev[(size_t)i].setFuse(2, 0xFF);
    }
    out = testutil::send(
        s, seq++,
        writeBody(XPRG_MEM_TYPE_FUSE, 0, 0,
                  std::vector<uint8_t>{0xAA, 0xBB, 0xCC}));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                           XPRG_ERR_OK);
    CHECK_EQ(target.fuse(0), 0xAA);
    CHECK_EQ(target.fuse(1), 0xBB);
    CHECK_EQ(target.fuse(2), 0xCC);
    for (int i = 0; i < n; i++) {
      if (i == pos) continue;
      CHECK_EQ((int)dev[(size_t)i].fuse(0), 0xFF);
      CHECK_EQ(dev[(size_t)i].fuseWriteCount(), 0);
    }
    got = readMem(s, seq++, XPRG_MEM_TYPE_FUSE, 0, 3);
    CHECK_BYTES_EQ(got, std::vector<uint8_t>({0xAA, 0xBB, 0xCC}));

    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK(!target.progEnabled());
    CHECK(!target.avrReset());
    for (int i = 0; i < n; i++) {
      if (i != pos) {
        CHECK(!dev[(size_t)i].progEnabled());
        CHECK(!dev[(size_t)i].avrReset());
      }
    }
    CHECK(!chain.vccEverOutput());
    expectNoPinsDriven();
  }
}

TEST_CASE(jtag_chain_classic_mode1_rejected_when_target_not_first) {
  // Any chain N>1 with the target not closest to TDI (chainPos != N-1)
  // must reject mode-1 streaming before touching the target's page state.
  const int configs[][2] = {{2, 0}, {3, 0}, {3, 1}};
  for (int c = 0; c < 3; c++) {
    const int n = configs[c][0];
    const int pos = configs[c][1];
    Session s = fresh();
    std::vector<FakeClassicJtagTarget> dev((size_t)n);
    for (int i = 0; i < n; i++) {
      if (i != pos) dev[(size_t)i].setIdcode(nonAtmelId(i));
    }
    FakeClassicJtagTarget& target = dev[(size_t)pos];
    FakeJtagChain chain;
    for (int i = 0; i < n; i++) chain.addDevice(&dev[(size_t)i]);
    setModeJtag(s, 0x70);
    setVariant(s, 0x71, XPRG_JTAG_VARIANT_CLASSIC);
    uint8_t seq = 0x72;
    setChainParams(s, seq, (uint8_t)n, (uint8_t)pos);
    chain.attach();

    std::vector<uint8_t> out =
        testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    out = testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE,
                           XPRG_ERR_OK);
    CHECK_EQ(target.chipEraseCount(), 1);
    CHECK_EQ(target.pageLoadBytes(), 0);
    CHECK_EQ(target.pageReadBits(), 0);
    std::vector<uint8_t> page(256, 0x5A);
    out = testutil::send(s, seq++,
                         writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                   0x0000, page));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                           XPRG_ERR_FAILED);
    CHECK_EQ(target.pageLoadBytes(), 0);
    CHECK_EQ(target.flashPageWriteCount(), 0);
    out = testutil::send(
        s, seq++,
        readBody(XPRG_MEM_TYPE_APPL, 0x0000, 16));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM,
                           XPRG_ERR_FAILED);
    CHECK_EQ(target.pageReadBits(), 0);
    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK(!chain.vccEverOutput());
    expectNoPinsDriven();
  }
}

TEST_CASE(jtag_chain_classic_mode2_fdbr_flash) {
  const int configs[][2] = {{2, 0}, {2, 1}, {3, 1}, {3, 2}};
  for (int c = 0; c < 4; c++) {
    const int n = configs[c][0];
    const int pos = configs[c][1];
    Session s = fresh();
    std::vector<FakeClassicJtagTarget> dev((size_t)n);
    for (int i = 0; i < n; i++) {
      if (i != pos) dev[(size_t)i].setIdcode(nonAtmelId(i));
    }
    FakeClassicJtagTarget& target = dev[(size_t)pos];
    target.setFdbrMode(true);
    target.setPageSize(64);
    FakeJtagChain chain;
    for (int i = 0; i < n; i++) chain.addDevice(&dev[(size_t)i]);
    setModeJtag(s, 0x50);
    setVariant(s, 0x51, XPRG_JTAG_VARIANT_CLASSIC);
    uint8_t seq = 0x52;
    setPageSizeParam(s, seq++, 64);
    setChainParams(s, seq, (uint8_t)n, (uint8_t)pos);
    std::vector<uint8_t> out = testutil::send(
        s, seq++, param8Body(XPRG_PARAM_JTAG_PAGE_MODE,
                             XPRG_JTAG_PAGE_MODE_FDBR));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM,
                           XPRG_ERR_OK);
    chain.attach();

    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    out = testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE,
                           XPRG_ERR_OK);
    std::vector<uint8_t> page(64);
    for (int i = 0; i < 64; i++) page[i] = (uint8_t)(0x60 + i);
    out = testutil::send(s, seq++,
                         writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                                   0x0040, page));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                           XPRG_ERR_OK);
    CHECK_EQ(target.pageLoadBytes(), 64);
    CHECK_EQ(target.fdbrLoadUpdates(), 64);
    CHECK_EQ(target.fdbrLowUpdates(), 32);
    CHECK_EQ(target.fdbrHighUpdates(), 32);
    CHECK_EQ(target.fdbrBadWidthCount(), 0);
    // Chain bypass adds (chainLen-1) shift clocks to the 13-clock 8-bit
    // scan, so the Update-DR spacing only grows (>= 11 requirement).
    CHECK(target.fdbrMinUpdateGap() >= 13 + (n - 1));
    for (int i = 0; i < 64; i++) {
      CHECK_EQ((int)target.flash(0x40 + (uint32_t)i), (int)page[i]);
    }
    for (int i = 0; i < n; i++) {
      if (i != pos) CHECK_EQ(dev[(size_t)i].flashPageWriteCount(), 0);
    }
    std::vector<uint8_t> got =
        readMem(s, seq++, XPRG_MEM_TYPE_APPL, 0x0040, 64);
    CHECK_BYTES_EQ(got, page);
    // Odd start offset and unaligned len across chain: scan offset+len
    // bytes from the page base (offset 5 + len 5 = 10 bytes).
    const int capturesBefore = target.fdbrCaptures();
    got = readMem(s, seq++, XPRG_MEM_TYPE_APPL, 0x0045, 5);
    CHECK_BYTES_EQ(got, std::vector<uint8_t>(page.begin() + 5,
                                             page.begin() + 10));
    CHECK_EQ(target.fdbrCaptures() - capturesBefore, 10);
    CHECK_EQ(target.fdbrBadWidthCount(), 0);
    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK(!chain.vccEverOutput());
    expectNoPinsDriven();
  }
}

TEST_CASE(jtag_chain_xmega_pdicom_frames_and_bypass_offsets) {
  struct Cfg {
    int n;
    int pos;
    bool fullFlash;
  };
  const Cfg configs[] = {{2, 0, false}, {2, 1, false},
                         {3, 1, true}, {3, 2, false}};
  for (size_t c = 0; c < sizeof(configs) / sizeof(configs[0]); c++) {
    const int n = configs[c].n;
    const int pos = configs[c].pos;
    Session s = fresh();
    std::vector<FakeXmegaJtagTarget> dev((size_t)n);
    for (int i = 0; i < n; i++) {
      if (i != pos) dev[(size_t)i].setIdcode(nonAtmelId(i));
    }
    FakeXmegaJtagTarget& target = dev[(size_t)pos];
    target.setEepPageSize(16);
    FakeJtagChain chain;
    for (int i = 0; i < n; i++) chain.addDevice(&dev[(size_t)i]);
    setModeJtag(s, 0x60);
    uint8_t seq = 0x61;
    setChainParams(s, seq, (uint8_t)n, (uint8_t)pos);
    chain.attach();

    std::vector<uint8_t> out =
        testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(s.jtagIdcode, target.idcode());
    CHECK(target.nvmen());
    CHECK_EQ((int)target.lastIrSeen(),
             (int)FakeXmegaJtagTarget::kIrPdicomm);
    CHECK_EQ(target.breakFrames(), 2);
    CHECK_EQ(target.parityErrors(), 0);
    for (int i = 0; i < n; i++) {
      if (i == pos) continue;
      CHECK_EQ((int)dev[(size_t)i].lastIrSeen(), 0x0F);
      CHECK_EQ(dev[(size_t)i].pdicomFrames(), 0);
      CHECK_EQ(dev[(size_t)i].parityErrors(), 0);
    }

    if (configs[c].fullFlash) {
      out = testutil::send(s, seq++, eraseBody(XPRG_ERASE_CHIP, 0));
      xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_ERASE,
                             XPRG_ERR_OK);
      CHECK_EQ(target.chipEraseCount(), 1);
      std::vector<uint8_t> page(256);
      for (int i = 0; i < 256; i++) page[i] = (uint8_t)(0xA0 ^ i);
      out = testutil::send(
          s, seq++,
          writeBody(XPRG_MEM_TYPE_APPL,
                    XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
                    FakeXmegaJtagTarget::kAppBase, page));
      xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                             XPRG_ERR_OK);
      CHECK_EQ(target.pageWriteCount(), 1);
      std::vector<uint8_t> got = readMem(
          s, seq++, XPRG_MEM_TYPE_APPL, FakeXmegaJtagTarget::kAppBase, 256);
      CHECK_BYTES_EQ(got, page);
    }

    // 9-bit PDICOM data frames through the chain (user signature row).
    out = testutil::send(
        s, seq++,
        writeBody(XPRG_MEM_TYPE_USERSIG, XPRG_WRITE_MODE_WRITE,
                  FakeXmegaJtagTarget::kUsersigBase, {1, 2, 3, 4}));
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                           XPRG_ERR_OK);
    std::vector<uint8_t> got = readMem(
        s, seq++, XPRG_MEM_TYPE_USERSIG, FakeXmegaJtagTarget::kUsersigBase, 4);
    CHECK_BYTES_EQ(got, std::vector<uint8_t>({1, 2, 3, 4}));
    target.setCrcResult(0x34, 0x12, 0x56);
    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_CRC, XPRG_CRC_APP});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_CRC,
                           XPRG_ERR_OK, {0x56, 0x34, 0x12});
    CHECK_EQ(target.parityErrors(), 0);
    for (int i = 0; i < n; i++) {
      if (i == pos) continue;
      CHECK_EQ(dev[(size_t)i].pdicomFrames(), 0);
    }

    out = testutil::send(s, seq++, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    xprogtest::expectXprog(out, (uint8_t)(seq - 1),
                           XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK(target.resetCleared());
    CHECK(!chain.vccEverOutput());
    expectNoPinsDriven();
  }
}
