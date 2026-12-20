/*
  test_updi_mem.cpp
  UPDI XPROG READ_MEM/WRITE_MEM tests with the fake target: direct DATA
  addressing (8/16/24-bit bounds), SIB slicing, flash/EEPROM/userrow/fuse/
  lock page and byte paths, XPROG page-size/mem-type validation without pin
  activity, ACK/data parity/stop/drop errors, NVM busy polling and status
  error handling.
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
using cmdtest::hasHardwareActivity;

namespace {

std::vector<uint8_t> pattern(uint32_t n, uint8_t seed = 0x11) {
  std::vector<uint8_t> v(n);
  for (uint32_t i = 0; i < n; i++) v[i] = (uint8_t)(seed + i);
  return v;
}

void expectWriteOk(Session& s, uint8_t& seq, uint8_t memType,
                   uint8_t mode, uint32_t addr,
                   const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, writeBody(memType, mode, addr, data));
  expectXprog(out, seq, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  seq++;
}

void expectNoActivity(Session& s, uint8_t& seq, const std::vector<uint8_t>& body,
                      uint8_t subcmd, uint8_t status) {
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(s, seq++, body);
  expectXprog(out, (uint8_t)(seq - 1), subcmd, status);
  CHECK(!hasHardwareActivity());
}

}  // namespace

TEST_CASE(updi_direct_data_read_write_and_bounds) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setMemBytes(0x1100, {0xA1, 0xB2, 0xC3, 0xD4});
  target.setMemBytes(0x2000, pattern(8, 0x30));
  enterUpdi(s, target, '0', 0x10);
  uint8_t seq = 0x20;
  setUpdiParams(s, seq);

  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x1100, 1, {0xA1});
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x1100, 4,
             {0xA1, 0xB2, 0xC3, 0xD4});
  // READ_MEM length 0 is OK and performs no pin activity.
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_DATA, 0x1100, 0),
                   XPRG_CMD_READ_MEM, XPRG_ERR_OK);

  expectWriteOk(s, seq, XPRG_MEM_TYPE_DATA, 0, 0x2010, {0x55});
  CHECK_EQ((int)target.mem(0x2010), 0x55);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_DATA, 0, 0x2011, {0x66, 0x77});
  CHECK_EQ((int)target.mem(0x2011), 0x66);
  CHECK_EQ((int)target.mem(0x2012), 0x77);
  std::vector<uint8_t> blk = pattern(8, 0x88);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_DATA, 0, 0x2013, blk);
  for (uint8_t i = 0; i < 8; i++) {
    CHECK_EQ((int)target.mem(0x2013 + i), (int)blk[i]);
  }
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x2010, 11,
             {0x55, 0x66, 0x77, 0x88, 0x89, 0x8A, 0x8B, 0x8C,
              0x8D, 0x8E, 0x8F});

  // SIB reads return target SIB slices; out-of-range offsets fail before any
  // pin activity.
  std::vector<uint8_t> sib8(8);
  for (uint8_t i = 0; i < 8; i++) sib8[i] = target.sibByte(i);
  expectRead(s, seq++, XPRG_MEM_TYPE_SIB, 0, 8, sib8);
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_SIB, 1, 32),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_SIB, 30, 3),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_SIB, 0, 33),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);

  // 16-bit datalink address bounds (SIB version '0').
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_DATA, 0x10000, 1),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq, readBody(XPRG_MEM_TYPE_DATA, 0xFFFF, 2),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_DATA, 0, 0x10000, {0x01}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_DATA, 0, 0xFFFF, {0x01, 0x02}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);

  // 24-bit datalink mode from a version 3 SIB addresses data above 64 KiB.
  Session s24 = fresh();
  FakeUpdiTarget t24;
  enterUpdi(s24, t24, '3', 0x50);
  uint8_t seq24 = 0x60;
  setUpdiParams(s24, seq24, 0x1000, 128, 32);
  CHECK((s24.xprogUpdiFlags & XPROG_UPDI_FLAG_ADDR24) != 0);
  expectWriteOk(s24, seq24, XPRG_MEM_TYPE_DATA, 0, 0x020010,
                {0xDE, 0xAD, 0xBE, 0xEF});
  expectRead(s24, seq24++, XPRG_MEM_TYPE_DATA, 0x020010, 4,
             {0xDE, 0xAD, 0xBE, 0xEF});
  expectNoActivity(s24, seq24, readBody(XPRG_MEM_TYPE_DATA, 0x1000000, 1),
                   XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
}

TEST_CASE(updi_flash_eeprom_userrow_fuse_lock_basic) {
  Session s = fresh();
  FakeUpdiTarget target;
  enterUpdi(s, target, '0', 0x10);
  uint8_t seq = 0x20;
  setUpdiParams(s, seq, 0x1000, 64, 32);

  // Flash page write/read (NVM v0 page-buffer clear + word load + page write).
  std::vector<uint8_t> page = pattern(64, 0x40);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                0x8000, page);
  for (uint8_t i = 0; i < 64; i++) {
    CHECK_EQ((int)target.mem(0x8000 + i), (int)page[i]);
  }
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x8000, 64, page);
  CHECK_EQ(target.pageWriteCount(), 1);
  CHECK(!target.nvmCmdLog().empty());
  CHECK_EQ((int)target.nvmCmdLog()[0], 0x04);  // page buffer clear

  // Erase+write flash command path (v0 ERASE_WRITE_PAGE 0x03).
  std::vector<uint8_t> page2 = pattern(64, 0x70);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_BOOT,
                XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE, 0x8040, page2);
  CHECK_EQ((int)target.mem(0x8040), 0x70);
  CHECK_EQ((int)target.mem(0x807F), (int)page2[63]);
  bool sawEraseWrite = false;
  for (uint8_t c : target.nvmCmdLog()) {
    if (c == 0x03) sawEraseWrite = true;
  }
  CHECK(sawEraseWrite);

  // Flash validation before pin activity.
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                             0x8000, pattern(63)),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                             0x8000, pattern(65)),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  std::vector<uint8_t> zeroParam =
      param16Body(XPRG_PARAM_FLPAGESIZE, 0);
  std::vector<uint8_t> out = testutil::send(s, seq++, zeroParam);
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                             0x8000, {0x00, 0xFF}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  out = testutil::send(s, seq++, param16Body(XPRG_PARAM_FLPAGESIZE, 64));
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  // EEPROM page/byte writes and validation.
  std::vector<uint8_t> ee = pattern(8, 0x10);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_EEPROM,
                XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE, 0x1400, ee);
  for (uint8_t i = 0; i < 8; i++) {
    CHECK_EQ((int)target.mem(0x1400 + i), (int)ee[i]);
  }
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x1400, 8, ee);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_EEPROM, 0, 0x1410, {0x5A});
  CHECK_EQ((int)target.mem(0x1410), 0x5A);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_EEPROM, 2, 0x1400, pattern(33)),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);

  // Fuses, lock bits and user row (v0 fuse registers; v0 userrow=EEPROM).
  expectWriteOk(s, seq, XPRG_MEM_TYPE_FUSE, 0, 0x1280, {0xAA, 0xBB});
  CHECK_EQ((int)target.mem(0x1280), 0xAA);
  CHECK_EQ((int)target.mem(0x1281), 0xBB);
  expectRead(s, seq++, XPRG_MEM_TYPE_FUSE, 0x1280, 2, {0xAA, 0xBB});
  expectWriteOk(s, seq, XPRG_MEM_TYPE_LOCKBITS, 0, 0x128A, {0x55});
  CHECK_EQ((int)target.mem(0x128A), 0x55);
  expectRead(s, seq++, XPRG_MEM_TYPE_LOCKBITS, 0x128A, 1, {0x55});
  std::vector<uint8_t> ur = pattern(32, 0x90);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_USERSIG, XPRG_WRITE_MODE_WRITE,
                0x1300, ur);
  for (uint8_t i = 0; i < 32; i++) {
    CHECK_EQ((int)target.mem(0x1300 + i), (int)ur[i]);
  }
  expectRead(s, seq++, XPRG_MEM_TYPE_USERSIG, 0x1300, 32, ur);

  // Malformed write memory types / zero length rejected before pin activity.
  expectNoActivity(s, seq, writeBody(XPRG_MEM_TYPE_FUSE, 0, 0x1280, {}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq,
                   writeBody(XPRG_MEM_TYPE_FACTORY_CALIBRATION, 0, 0x1100,
                             {0x00}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectNoActivity(s, seq, writeBody(XPRG_MEM_TYPE_SIB, 0, 0, {0x00}),
                   XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
}

TEST_CASE(updi_flash_page_larger_than_256_chunked_writes) {
  Session s = fresh();
  FakeUpdiTarget target;
  target.setFlashPageSize(512);
  target.setEepromPageSize(32);
  enterUpdi(s, target, '3', 0x10);
  uint8_t seq = 0x20;
  setUpdiParams(s, seq, 0x1000, 512, 32);
  const uint32_t base = 0x800000;
  std::vector<uint8_t> lo = pattern(256, 0x10);
  std::vector<uint8_t> hi = pattern(256, 0x20);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                base, lo);
  // First chunk only loads the page buffer; it must not commit or clear
  // again when the second chunk arrives.
  CHECK_EQ((int)target.mem(base), 0xFF);
  CHECK_EQ(target.pageWriteCount(), 0);
  expectWriteOk(s, seq, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                base + 256, hi);
  CHECK_EQ((int)target.mem(base), (int)lo[0]);
  CHECK_EQ((int)target.mem(base + 255), (int)lo[255]);
  CHECK_EQ((int)target.mem(base + 256), (int)hi[0]);
  CHECK_EQ((int)target.mem(base + 511), (int)hi[255]);
  CHECK_EQ(target.pageWriteCount(), 1);
  std::vector<uint8_t> nz;
  for (uint8_t c : target.nvmCmdLog()) {
    if (c != 0x00) nz.push_back(c);
  }
  CHECK_BYTES_EQ(nz, (std::vector<uint8_t>{0x0F, 0x04}));
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, base, 2, {lo[0], lo[1]});
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, base + 510, 2,
             {hi[254], hi[255]});
}

TEST_CASE(updi_busy_polling_status_error_and_timeout) {
  // Busy polling: host waits the requested number of status polls.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setBusyPolls(2);
    enterUpdi(s, target, '0', 0x10);
    uint8_t seq = 0x20;
    setUpdiParams(s, seq);
    expectWriteOk(s, seq, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                  0x8000, pattern(64));
    CHECK(target.statusReads() >= 2);
    CHECK_EQ((int)target.mem(0x8000), 0x11);
  }
  // NVM write-error status bit -> FAILED.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setStatusError(true);
    enterUpdi(s, target, '0', 0x10);
    uint8_t seq = 0x20;
    setUpdiParams(s, seq);
    std::vector<uint8_t> out =
        testutil::send(s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 2, 0x8000,
                                           pattern(64)));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK_EQ((int)target.mem(0x8000), 0xFF);
  }
  // Busy forever -> bounded TIMEOUT, session stays active and pins safe.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setBusyForever(true);
    enterUpdi(s, target, '0', 0x10);
    uint8_t seq = 0x20;
    setUpdiParams(s, seq);
    hosthal::clearEvents();
    std::vector<uint8_t> out =
        testutil::send(s, seq++, writeBody(XPRG_MEM_TYPE_APPL, 2, 0x8000,
                                           pattern(64)));
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_TIMEOUT);
    CHECK(target.statusReads() > 0 && target.statusReads() < 2000);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK(!pinDdrBit(XPROG_PIN_DATA));
  }
}

TEST_CASE(updi_phy_ack_data_parity_stop_and_drop_errors) {
  // READ len 1 (LDS direct) errors on the data response byte.
  const struct {
    int mode;  // 0 parity, 1 stop, 2 drop
    uint8_t expected;
  } dataCases[] = {{0, XPRG_ERR_FAILED}, {1, XPRG_ERR_FAILED},
                   {2, XPRG_ERR_TIMEOUT}};
  uint8_t seq = 0x10;
  for (const auto& tc : dataCases) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setMem(0x1100, 0x5A);
    enterUpdi(s, target, '0', seq);
    uint8_t pseq = (uint8_t)(seq + 0x20);
    setUpdiParams(s, pseq);
    if (tc.mode == 0) target.corruptNextParity();
    if (tc.mode == 1) target.corruptNextStop();
    if (tc.mode == 2) target.dropNextResponse();
    std::vector<uint8_t> out = testutil::send(
        s, pseq++, readBody(XPRG_MEM_TYPE_DATA, 0x1100, 1));
    expectXprog(out, (uint8_t)(pseq - 1), XPRG_CMD_READ_MEM, tc.expected);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    seq = (uint8_t)(seq + 0x10);
  }
  // READ len 2 / WRITE use ST/ST_PTR ACK: wrong ACK, parity/stop on ACK and
  // dropped ACK are all reported with the matching XPROG error.
  const struct {
    int mode;  // 0 bad ack byte, 1 parity, 2 stop, 3 drop
    uint8_t expected;
  } ackCases[] = {{0, XPRG_ERR_FAILED}, {1, XPRG_ERR_FAILED},
                  {2, XPRG_ERR_FAILED}, {3, XPRG_ERR_TIMEOUT}};
  for (const auto& tc : ackCases) {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setMem(0x1100, 0x11);
    target.setMem(0x1101, 0x22);
    enterUpdi(s, target, '0', seq);
    uint8_t pseq = (uint8_t)(seq + 0x20);
    setUpdiParams(s, pseq);
    if (tc.mode == 0) target.corruptNextAck();
    if (tc.mode == 1) target.corruptNextParity();
    if (tc.mode == 2) target.corruptNextStop();
    if (tc.mode == 3) target.dropNextResponse();
    std::vector<uint8_t> out = testutil::send(
        s, pseq++, readBody(XPRG_MEM_TYPE_DATA, 0x1100, 2));
    expectXprog(out, (uint8_t)(pseq - 1), XPRG_CMD_READ_MEM, tc.expected);
    // A bad ACK on a direct WRITE STS header is also reported.
    Session s2 = fresh();
    FakeUpdiTarget t2;
    enterUpdi(s2, t2, '0', (uint8_t)(seq + 0x08));
    uint8_t pseq2 = (uint8_t)(seq + 0x28);
    setUpdiParams(s2, pseq2);
    t2.corruptNextAck();
    out = testutil::send(
        s2, pseq2, writeBody(XPRG_MEM_TYPE_DATA, 0, 0x2100, {0x44}));
    expectXprog(out, pseq2, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
    CHECK_EQ((int)t2.mem(0x2100), 0xFF);
    seq = (uint8_t)(seq + 0x10);
  }
}
