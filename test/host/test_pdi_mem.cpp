/*
  test_pdi_mem.cpp
  PDI READ_MEM / WRITE_MEM end-to-end tests via the bit-level FakeXmegaTarget:
  LDS single-byte reads, READNVM pointer/repeat streams, 256-byte limit,
  zero-length read, page writes for APPL/BOOT/EEPROM/USERSIG, nonpaged
  FUSE/LOCK byte writes, NVM command sequences, page boundary/contents,
  malformed/truncated/oversize/unsupported validation without pin activity.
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
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(pdi_read_memory_single_stream_zero_and_limits) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  target.setMem(app + 0x10, 0xAB);
  target.setMem(app + 0x11, 0xCD);
  target.setMem(app + 0x12, 0xEF);
  target.setMem(app + 0x200, 0x12);
  target.setMem(app + 0x2FF, 0x34);
  enterPdi(s, target, 0x10);

  // len == 1: STS CMD <- READNVM, then LDS(4,1) + 4-byte address.
  size_t base = target.receivedBytes().size();
  std::vector<uint8_t> out =
      testutil::send(s, 0x12, readBody(XPRG_MEM_TYPE_APPL, app + 0x10, 1));
  expectXprog(out, 0x12, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0xAB});
  std::vector<uint8_t> expTail = {0x0C};
  std::vector<uint8_t> a = addrLe32(app + 0x10);
  expTail.insert(expTail.end(), a.begin(), a.end());
  CHECK(endsWith(target.receivedBytes(), expTail));
  CHECK_EQ(target.txFramingErrors(), 0);
  (void)base;

  // len == 3: ST pointer direct + REPEAT(2) + LD indirect PI, streamed data.
  base = target.receivedBytes().size();
  out = testutil::send(s, 0x14,
                       readBody(XPRG_MEM_TYPE_APPL, app + 0x10, 3));
  expectXprog(out, 0x14, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0xAB, 0xCD, 0xEF});
  std::vector<uint8_t> exp = {0x6B};
  a = addrLe32(app + 0x10);
  exp.insert(exp.end(), a.begin(), a.end());
  exp.insert(exp.end(), {0xA0, 0x02, 0x24});
  CHECK(endsWith(target.receivedBytes(), exp));
  CHECK_EQ(target.pointer(), app + 0x13);

  // Zero-length read: accepted, OK, no new PDI frames, response has no data.
  size_t before = target.receivedBytes().size();
  out = testutil::send(s, 0x16,
                       readBody(XPRG_MEM_TYPE_APPL, app + 0x10, 0));
  expectXprog(out, 0x16, XPRG_CMD_READ_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.receivedBytes().size(), before);

  // Maximum 256-byte read: response body 3 + 256 = 259 bytes.
  out = testutil::send(s, 0x18,
                       readBody(XPRG_MEM_TYPE_APPL, app + 0x200, 256));
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ(body.size(), (size_t)259);
    CHECK_EQ((int)body[0], CMD_XPROG);
    CHECK_EQ((int)body[1], XPRG_CMD_READ_MEM);
    CHECK_EQ((int)body[2], XPRG_ERR_OK);
    CHECK_EQ((int)body[3], 0x12);
    CHECK_EQ((int)body[258], 0x34);
  }
}

TEST_CASE(pdi_read_memory_malformed_limits_and_phy_errors) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  target.setMem(app, 0x5A);
  enterPdi(s, target, 0x20);
  const size_t framesBefore = target.receivedBytes().size();

  const std::vector<uint8_t> valid = readBody(XPRG_MEM_TYPE_APPL, app, 1);
  uint8_t seq = 0x22;
  for (size_t len = 2; len < 9; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_READ_MEM,
                          XPRG_ERR_FAILED);
  }
  expectXprogNoActivity(s, seq++,
                        readBody(XPRG_MEM_TYPE_APPL, app, 257),
                        XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, seq++,
                        readBody(XPRG_MEM_TYPE_APPL, app, 272),
                        XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);

  // Parity/stop error: FAILED, no data bytes.
  FakeXmegaTarget tParity;
  Session sP = fresh();
  tParity.setMem(app, 0x55);
  enterPdi(sP, tParity, 0x30);
  tParity.corruptNextParity();
  std::vector<uint8_t> out = testutil::send(sP, 0x32,
                                            readBody(XPRG_MEM_TYPE_APPL, app, 1));
  expectXprog(out, 0x32, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);

  FakeXmegaTarget tStop;
  Session sS = fresh();
  tStop.setMem(app, 0x55);
  enterPdi(sS, tStop, 0x34);
  tStop.corruptNextStop();
  out = testutil::send(sS, 0x36, readBody(XPRG_MEM_TYPE_APPL, app, 1));
  expectXprog(out, 0x36, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);

  // Missing response: bounded start-bit scan -> TIMEOUT, no data bytes.
  FakeXmegaTarget tDrop;
  Session sD = fresh();
  enterPdi(sD, tDrop, 0x38);
  tDrop.dropNextResponse();
  out = testutil::send(sD, 0x3A, readBody(XPRG_MEM_TYPE_APPL, app, 1));
  expectXprog(out, 0x3A, XPRG_CMD_READ_MEM, XPRG_ERR_TIMEOUT);
}

TEST_CASE(pdi_write_flash_app_and_boot_pages) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  const uint32_t boot = FakeXmegaTarget::kBootBase;
  enterPdi(s, target, 0x40);

  std::vector<uint8_t> out = testutil::send(
      s, 0x42,
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, app + 0x100,
                {0x11, 0x22, 0x33, 0x44}));
  expectXprog(out, 0x42, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(app + 0x100), 0x11);
  CHECK_EQ((int)target.mem(app + 0x101), 0x22);
  CHECK_EQ((int)target.mem(app + 0x102), 0x33);
  CHECK_EQ((int)target.mem(app + 0x103), 0x44);
  CHECK_EQ((int)target.mem(app + 0x104), 0xFF);
  CHECK_EQ(target.pageWriteCount(), 1);
  CHECK_EQ(target.nvmCmdLog().size(), (size_t)2);
  CHECK_EQ((int)target.nvmCmdLog()[0], 0x23);  // LOADFLASHPAGEBUFF
  CHECK_EQ((int)target.nvmCmdLog()[1], 0x24);  // WRITEAPPSECPAGE

  size_t before = target.nvmCmdLog().size();
  out = testutil::send(
      s, 0x44,
      writeBody(XPRG_MEM_TYPE_BOOT, XPRG_WRITE_MODE_WRITE, boot + 0x20,
                {0xAA, 0xBB, 0xCC}));
  expectXprog(out, 0x44, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(boot + 0x20), 0xAA);
  CHECK_EQ((int)target.mem(boot + 0x21), 0xBB);
  CHECK_EQ((int)target.mem(boot + 0x22), 0xCC);
  CHECK_EQ((int)target.nvmCmdLog()[before + 0], 0x23);
  CHECK_EQ((int)target.nvmCmdLog()[before + 1], 0x2C);  // WRITEBOOTSECPAGE
}

TEST_CASE(pdi_write_eeprom_usersig_and_fuse_lock) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t eep = FakeXmegaTarget::kEepromBase;
  const uint32_t usr = FakeXmegaTarget::kUsersigBase;
  const uint32_t fuse = FakeXmegaTarget::kFuseBase;
  const uint32_t lock = FakeXmegaTarget::kLockBase;
  enterPdi(s, target, 0x50);

  // EEPROM write with ERASE|WRITE: erase buffer, load buffer, erase+write page.
  std::vector<uint8_t> out = testutil::send(
      s, 0x52,
      writeBody(XPRG_MEM_TYPE_EEPROM,
                (uint8_t)(XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE),
                eep + 0x20, {0x01, 0x02, 0x03, 0x04}));
  expectXprog(out, 0x52, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(eep + 0x20), 0x01);
  CHECK_EQ((int)target.mem(eep + 0x21), 0x02);
  CHECK_EQ((int)target.mem(eep + 0x22), 0x03);
  CHECK_EQ((int)target.mem(eep + 0x23), 0x04);
  CHECK_EQ(target.bufferEraseCount(), 1);
  CHECK_EQ(target.pageWriteCount(), 1);
  CHECK_EQ(target.nvmCmdLog().size(), (size_t)3);
  CHECK_EQ((int)target.nvmCmdLog()[0], 0x36);  // ERASEEEPROMPAGEBUFF
  CHECK_EQ((int)target.nvmCmdLog()[1], 0x33);  // LOADEEPROMPAGEBUFF
  CHECK_EQ((int)target.nvmCmdLog()[2], 0x35);  // ERASEWRITEEEPROMPAGE

  // USERSIG page write.
  size_t before = target.nvmCmdLog().size();
  out = testutil::send(
      s, 0x54,
      writeBody(XPRG_MEM_TYPE_USERSIG, XPRG_WRITE_MODE_WRITE, usr + 0x00,
                {0xDE, 0xAD}));
  expectXprog(out, 0x54, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(usr), 0xDE);
  CHECK_EQ((int)target.mem(usr + 1), 0xAD);
  CHECK_EQ((int)target.nvmCmdLog()[before + 0], 0x23);
  CHECK_EQ((int)target.nvmCmdLog()[before + 1], 0x1A);  // WRITEUSERSIG

  // FUSE / LOCKBITS nonpaged single-byte writes.
  before = target.nvmCmdLog().size();
  out = testutil::send(
      s, 0x56,
      writeBody(XPRG_MEM_TYPE_FUSE, XPRG_WRITE_MODE_WRITE, fuse + 1, {0x55}));
  expectXprog(out, 0x56, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(fuse + 1), 0x55);
  CHECK_EQ((int)target.nvmCmdLog()[before], 0x4C);  // WRITEFUSE

  before = target.nvmCmdLog().size();
  out = testutil::send(
      s, 0x58,
      writeBody(XPRG_MEM_TYPE_LOCKBITS, XPRG_WRITE_MODE_WRITE, lock,
                {0xAA}));
  expectXprog(out, 0x58, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(lock), 0xAA);
  CHECK_EQ((int)target.nvmCmdLog()[before], 0x08);  // WRITELOCK
  CHECK_EQ(target.byteWriteCount(), 2);
}

TEST_CASE(pdi_write_malformed_unsupported_and_256_limit) {
  Session s = fresh();
  FakeXmegaTarget target;
  const uint32_t app = FakeXmegaTarget::kAppBase;
  enterPdi(s, target, 0x60);
  const size_t framesBefore = target.receivedBytes().size();
  uint8_t seq = 0x62;

  const std::vector<uint8_t> valid =
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, app, {0x11, 0x22});
  for (size_t len = 2; len < 10; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  }
  // Truncated data (declared 2 bytes, only one present).
  expectXprogNoActivity(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE, 0, 0, 0, 0, 0x00, 0x02, 0x11},
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Oversized declared length (> 256, request body still <= 275).
  std::vector<uint8_t> big =
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, app,
                std::vector<uint8_t>(257, 0));
  CHECK_EQ(big.size(), (size_t)267);
  expectXprogNoActivity(s, seq++, big, XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Unsupported/read-only memory types.
  expectXprogNoActivity(
      s, seq++,
      writeBody(XPRG_MEM_TYPE_FACTORY_CALIBRATION, XPRG_WRITE_MODE_WRITE,
                app, {0x01}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, seq++,
                        writeBody(0x00, XPRG_WRITE_MODE_WRITE, app, {0x01}),
                        XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(s, seq++,
                        writeBody(0x08, XPRG_WRITE_MODE_WRITE, app, {0x01}),
                        XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Nonpaged fuse/lock require at least one data byte.
  expectXprogNoActivity(
      s, seq++,
      writeBody(XPRG_MEM_TYPE_FUSE, XPRG_WRITE_MODE_WRITE,
                FakeXmegaTarget::kFuseBase, {}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  expectXprogNoActivity(
      s, seq++,
      writeBody(XPRG_MEM_TYPE_LOCKBITS, XPRG_WRITE_MODE_WRITE,
                FakeXmegaTarget::kLockBase, {}),
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);

  // Maximum 256-byte page write accepted; contents verified.
  std::vector<uint8_t> data(256);
  for (int i = 0; i < 256; i++) data[i] = (uint8_t)(i ^ 0x5A);
  std::vector<uint8_t> body =
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, app, data);
  CHECK_EQ(body.size(), (size_t)266);
  std::vector<uint8_t> out = testutil::send(s, seq++, body);
  expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(app), (int)(0 ^ 0x5A));
  CHECK_EQ((int)target.mem(app + 0x80), (int)(0x80 ^ 0x5A));
  CHECK_EQ((int)target.mem(app + 0xFF), (int)(0xFF ^ 0x5A));
}

#endif  // SHIELD
