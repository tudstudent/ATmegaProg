/*
  test_prog_device_auto.cpp
  Per-device table auto-configuration host tests for all XPROG engines:
    - XMEGA PDI (signature at 0x01000090)
    - XMEGA JTAG (IDCODE part number)
    - UPDI (signature at 0x1100 + SIB NVM version)
    - debugWIRE (0xF3 signature; including the ATtiny2313/2313A DWDR probe)
    - classic AVR JTAG programming/OCD/boundary-scan (IDCODE part number)
  Verifies zero per-device SET_PARAM operation, host override precedence,
  unknown/ambiguous identity fallback, the GET_DEVICE query extension, and
  representative memory/erase/CRC/debug operations.
*/

#include <string>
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
#include "pdi_test_utils.h"
#include "updi_test_utils.h"
#include "debugwire_test_utils.h"
#include "jtag_test_utils.h"
#include "fake_xmega_jtag_target.h"
#include "fake_jtag_tap.h"
#include "fake_jtag_ocd_target.h"
#include "targets/prog_device_db.h"
#include "targets/prog_device_apply.h"

using namespace xprogtest;
using namespace cmdtest;

namespace {

std::vector<uint8_t> pattern(uint16_t n, uint8_t seed = 0x11) {
  std::vector<uint8_t> v(n);
  for (uint16_t i = 0; i < n; i++) v[i] = (uint8_t)(seed + i);
  return v;
}

uint16_t crc16ccitt(const std::vector<uint8_t>& data) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < data.size(); i++) {
    crc ^= (uint16_t)((uint16_t)data[i] << 8);
    for (uint8_t b = 0; b < 8; b++) {
      crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                            : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

struct QueryResult {
  uint8_t status;
  uint8_t kind;
  uint16_t index;
  std::string name;
};

QueryResult queryDevice(Session& s, uint8_t seq) {
  QueryResult r;
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG, XPRG_CMD_GET_DEVICE});
  CHECK(testutil::frameIsValid(out));
  std::vector<uint8_t> body = testutil::frameBody(out);
  CHECK(body.size() >= 3);
  r.status = body[2];
  r.kind = 0;
  r.index = 0xFFFF;
  if (r.status == XPRG_ERR_OK) {
    CHECK_EQ(body.size(), (size_t)26);
    CHECK_EQ((int)body[0], (int)CMD_XPROG);
    CHECK_EQ((int)body[1], (int)XPRG_CMD_GET_DEVICE);
    r.kind = body[3];
    r.index = (uint16_t)(((uint16_t)body[4] << 8) | body[5]);
    char name[21];
    for (int i = 0; i < 20; i++) name[i] = (char)body[6 + i];
    name[20] = 0;
    r.name = name;
  }
  return r;
}

bool findXmegaName(const char* name, uint16_t* idx) {
  for (uint16_t i = 0; i < progDbXmegaCount(); i++) {
    ProgXmegaDevice d;
    if (progDbGetXmega(i, &d) && std::string(d.name) == name) {
      *idx = i;
      return true;
    }
  }
  return false;
}

bool findUpdiName(const char* name, uint16_t* idx) {
  for (uint16_t i = 0; i < progDbUpdiCount(); i++) {
    ProgUpdiDevice d;
    if (progDbGetUpdi(i, &d) && std::string(d.name) == name) {
      *idx = i;
      return true;
    }
  }
  return false;
}

bool findDwName(const char* name, uint16_t* idx) {
  for (uint16_t i = 0; i < progDbDebugWireCount(); i++) {
    ProgDebugWireDevice d;
    if (progDbGetDebugWire(i, &d) && std::string(d.name) == name) {
      *idx = i;
      return true;
    }
  }
  return false;
}

void expectWrite(Session& s, uint8_t seq, uint8_t memType, uint8_t mode,
                 uint32_t addr, const std::vector<uint8_t>& data) {
  std::vector<uint8_t> b = {
      CMD_XPROG, XPRG_CMD_WRITE_MEM, memType, mode,
      (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
      (uint8_t)(addr >> 8), (uint8_t)addr,
      (uint8_t)(data.size() >> 8), (uint8_t)data.size()};
  b.insert(b.end(), data.begin(), data.end());
  std::vector<uint8_t> out = testutil::send(s, seq, b);
  expectXprog(out, seq, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
}

void expectRead(Session& s, uint8_t seq, uint8_t memType, uint32_t addr,
                uint16_t len, const std::vector<uint8_t>& data) {
  std::vector<uint8_t> b = {
      CMD_XPROG, XPRG_CMD_READ_MEM, memType,
      (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
      (uint8_t)(addr >> 8), (uint8_t)addr,
      (uint8_t)(len >> 8), (uint8_t)len};
  std::vector<uint8_t> out = testutil::send(s, seq, b);
  expectXprog(out, seq, XPRG_CMD_READ_MEM, XPRG_ERR_OK, data);
}

void expectErase(Session& s, uint8_t seq, uint8_t type, uint32_t addr) {
  std::vector<uint8_t> b = {CMD_XPROG, XPRG_CMD_ERASE, type,
                            (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
                            (uint8_t)(addr >> 8), (uint8_t)addr};
  std::vector<uint8_t> out = testutil::send(s, seq, b);
  expectXprog(out, seq, XPRG_CMD_ERASE, XPRG_ERR_OK);
}

void expectRawCrc(Session& s, uint8_t seq, uint8_t type,
                  const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG, XPRG_CMD_CRC, type});
  expectXprog(out, seq, XPRG_CMD_CRC, XPRG_ERR_OK, data);
}

void expectUpdiCrc(Session& s, uint8_t seq, uint8_t type, uint16_t crc) {
  expectRawCrc(s, seq, type, {0x00, (uint8_t)crc, (uint8_t)(crc >> 8)});
}

void enterPdiAuto(Session& s, FakeXmegaTarget& t, const ProgXmegaDevice& d,
                  uint8_t seq) {
  t.applyDevice(d);
  pditest::enterPdi(s, t, seq);
}

void enterJtagAuto(Session& s, FakeXmegaJtagTarget& t,
                   const ProgXmegaDevice& d, uint8_t seq) {
  t.applyDevice(d);
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  t.attach();
  out = testutil::send(s, (uint8_t)(seq + 1),
                       {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

void enterUpdiAuto(Session& s, FakeUpdiTarget& t, const ProgUpdiDevice& d,
                   uint8_t seq) {
  t.applyDevice(d);
  upditest::setModeUpdi(s, seq);
  t.attach();
  std::vector<uint8_t> out =
      testutil::send(s, (uint8_t)(seq + 1),
                     {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

void enterDwAuto(Session& s, FakeDebugWireTarget& t,
                 const ProgDebugWireDevice& d, uint8_t seq) {
  t.applyDevice(d);
  dwtest::setModeDebugWire(s, seq);
  t.attach();
  std::vector<uint8_t> out =
      testutil::send(s, (uint8_t)(seq + 1),
                     {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
}

bool findJtagName(const char* name, uint16_t* idx) {
  for (uint16_t i = 0; i < progDbJtagCount(); i++) {
    ProgJtagDevice d;
    if (progDbGetJtag(i, &d) && std::string(d.name) == name) {
      *idx = i;
      return true;
    }
  }
  return false;
}

void setModeClassicJtag(Session& s, uint8_t seq) {
  jtagtest::setModeJtag(s, seq);
  jtagtest::setVariant(s, (uint8_t)(seq + 1), XPRG_JTAG_VARIANT_CLASSIC);
}

}  // namespace

// ---------------------------------------------------------------------------
// XMEGA PDI
// ---------------------------------------------------------------------------

TEST_CASE(prog_auto_pdi_default_identity_and_query) {
  Session s = fresh();
  FakeXmegaTarget t;
  pditest::enterPdi(s, t, 0x10);
  CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_XMEGA);
  ProgXmegaDevice d;
  CHECK(progDbGetXmega(s.xprogDevIndex, &d));
  CHECK_EQ(std::string(d.name), std::string("ATxmega128A1"));
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogFlashPageSize, 512);
  QueryResult q = queryDevice(s, 0x12);
  CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
  CHECK_EQ((int)q.kind, (int)PROG_DEV_KIND_XMEGA);
  CHECK_EQ((int)q.index, (int)s.xprogDevIndex);
  CHECK_EQ(q.name, std::string("ATxmega128A1"));
  CHECK_EQ(t.readNvmCmdCount(), 1);  // signature read used READNVM
}

TEST_CASE(prog_auto_pdi_variant_operations_without_set_param) {
  uint16_t idx = 0;
  CHECK(findXmegaName("ATxmega16E5", &idx));
  ProgXmegaDevice d;
  CHECK(progDbGetXmega(idx, &d));
  Session s = fresh();
  FakeXmegaTarget t;
  enterPdiAuto(s, t, d, 0x10);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ((int)s.xprogFlashPageSize, 128);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  QueryResult q = queryDevice(s, 0x12);
  CHECK_EQ(q.name, std::string("ATxmega16E5"));

  // Full page (128 bytes) at an aligned app address.
  std::vector<uint8_t> page = pattern(128, 0x40);
  expectWrite(s, 0x14, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
              d.appBase + 0x100, page);
  expectRead(s, 0x16, XPRG_MEM_TYPE_APPL, d.appBase + 0x100, 128, page);
  CHECK_EQ((int)t.mem(d.appBase + 0x100), 0x40);
  expectErase(s, 0x18, XPRG_ERASE_APP_PAGE, d.appBase + 0x100);
  CHECK_EQ((int)t.mem(d.appBase + 0x100), 0xFF);

  // EEPROM page write/read and section CRC (PDI native commands).
  std::vector<uint8_t> ee = pattern(32, 0x80);
  expectWrite(s, 0x1A, XPRG_MEM_TYPE_EEPROM,
              XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
              d.eepBase, ee);
  expectRead(s, 0x1C, XPRG_MEM_TYPE_EEPROM, d.eepBase, 32, ee);
  t.setCrcResult(0x34, 0x12, 0x56);
  // PDI LUFA order: DAT2, DAT0, DAT1.
  expectRawCrc(s, 0x1E, XPRG_CRC_APP, {0x56, 0x34, 0x12});
}

TEST_CASE(prog_auto_pdi_host_overrides_win) {
  uint16_t idx = 0;
  CHECK(findXmegaName("ATxmega16E5", &idx));
  ProgXmegaDevice d;
  CHECK(progDbGetXmega(idx, &d));
  Session s = fresh();
  FakeXmegaTarget t;
  t.applyDevice(d);
  const uint32_t customNvm = 0x01000180;
  t.setNvmBase(customNvm);
  t.setEepPageSize(16);
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
                0x01, 0x00, 0x01, 0x80});
  expectXprog(out, 0x10, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x11,
                       upditest::param16Body(XPRG_PARAM_EEPPAGESIZE, 16));
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x12,
                       upditest::param16Body(XPRG_PARAM_FLPAGESIZE, 64));
  expectXprog(out, 0x12, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  pditest::enterPdi(s, t, 0x20);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ(s.xprogNvmBase, customNvm);
  CHECK_EQ((int)s.xprogEepPageSize, 16);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  std::vector<uint8_t> ee = pattern(16, 0x20);
  expectWrite(s, 0x30, XPRG_MEM_TYPE_EEPROM,
              XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
              d.eepBase, ee);
  expectRead(s, 0x32, XPRG_MEM_TYPE_EEPROM, d.eepBase, 16, ee);
}

TEST_CASE(prog_auto_pdi_unknown_signature_falls_back) {
  Session s = fresh();
  FakeXmegaTarget t;
  t.setSignature(0x1E, 0x00, 0x00);
  pditest::enterPdi(s, t, 0x10);
  CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  QueryResult q = queryDevice(s, 0x12);
  CHECK_EQ((int)q.status, (int)XPRG_ERR_FAILED);
  // Host family-level flow still works.
  const uint32_t app = FakeXmegaTarget::kAppBase;
  std::vector<uint8_t> page = pattern(256, 0x55);
  expectWrite(s, 0x14, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, app, page);
  expectRead(s, 0x16, XPRG_MEM_TYPE_APPL, app, 256, page);
}

// ---------------------------------------------------------------------------
// XMEGA JTAG
// ---------------------------------------------------------------------------

TEST_CASE(prog_auto_jtag_all_entries_identity) {
  for (uint16_t i = 0; i < progDbXmegaCount(); i++) {
    ProgXmegaDevice d;
    CHECK(progDbGetXmega(i, &d));
    if ((d.flags & PROG_XMEGA_FLAG_JTAG) == 0) continue;
    Session s = fresh();
    FakeXmegaJtagTarget t;
    enterJtagAuto(s, t, d, 0x10);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_XMEGA);
    CHECK_EQ((int)s.xprogDevIndex, (int)i);
    CHECK_EQ((int)s.xprogFlashPageSize, (int)d.flashPageSize);
    CHECK_EQ((int)s.xprogEepPageSize, (int)d.eepPageSize);
    QueryResult q = queryDevice(s, 0x13);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
    CHECK_EQ(q.name, std::string(d.name));
    std::vector<uint8_t> out =
        testutil::send(s, 0x14, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    expectXprog(out, 0x14, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  }
}

TEST_CASE(prog_auto_jtag_operations_and_idcode_version) {
  uint16_t idx = 0;
  CHECK(findXmegaName("ATxmega128A3", &idx));
  ProgXmegaDevice d;
  CHECK(progDbGetXmega(idx, &d));
  Session s = fresh();
  FakeXmegaJtagTarget t;
  t.applyDevice(d);
  // Revision field is ignored for the table map; ATxmega128A3 BSDL IDCODE
  // part number is the literal 0x9742 (ATXMEGA128A3 = 0xX974203F).
  CHECK_EQ((int)d.jtagPart, 0x9742);
  t.setIdcode((0x5u << 28) | (0x9742u << 12) |
              (0x01Fu << 1) | 1u);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  t.attach();
  out = testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  QueryResult q = queryDevice(s, 0x12);
  CHECK_EQ(q.name, std::string("ATxmega128A3"));

  std::vector<uint8_t> page = pattern(256, 0x90);
  expectWrite(s, 0x14, XPRG_MEM_TYPE_APPL,
              XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
              d.appBase + 0x200, page);
  expectRead(s, 0x16, XPRG_MEM_TYPE_APPL, d.appBase + 0x200, 256, page);
  expectErase(s, 0x18, XPRG_ERASE_APP_PAGE, d.appBase + 0x200);
  CHECK_EQ((int)t.mem(d.appBase + 0x200), 0xFF);
  std::vector<uint8_t> ee = pattern(32, 0x60);
  expectWrite(s, 0x1A, XPRG_MEM_TYPE_EEPROM,
              XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE,
              d.eepBase, ee);
  expectRead(s, 0x1C, XPRG_MEM_TYPE_EEPROM, d.eepBase, 32, ee);
  t.setCrcResult(0x78, 0x56, 0x34);
  expectRawCrc(s, 0x1E, XPRG_CRC_APP, {0x34, 0x78, 0x56});
}

TEST_CASE(prog_auto_jtag_override_and_unknown_atmel_idcode) {
  uint16_t idx = 0;
  CHECK(findXmegaName("ATxmega64A1", &idx));
  ProgXmegaDevice d;
  CHECK(progDbGetXmega(idx, &d));
  Session s = fresh();
  FakeXmegaJtagTarget t;
  t.applyDevice(d);
  const uint32_t customNvm = 0x01000200;
  t.setNvmBase(customNvm);
  t.setEepPageSize(16);
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_NVMBASE,
                0x01, 0x00, 0x02, 0x00});
  expectXprog(out, 0x10, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x11,
                       upditest::param16Body(XPRG_PARAM_EEPPAGESIZE, 16));
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  t.attach();
  out = testutil::send(s, 0x21, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x21, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ(s.xprogNvmBase, customNvm);
  CHECK_EQ((int)s.xprogEepPageSize, 16);

  // Unknown Atmel IDCODE: keep the legacy host-parameter fallback.
  Session s2 = fresh();
  FakeXmegaJtagTarget t2;
  t2.setIdcode((0x1234u << 12) | (0x01Fu << 1) | 1u);
  std::vector<uint8_t> out2 =
      testutil::send(s2, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_JTAG});
  expectSimpleResponse(out2, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  t2.attach();
  out2 = testutil::send(s2, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out2, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s2.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  QueryResult q = queryDevice(s2, 0x12);
  CHECK_EQ((int)q.status, (int)XPRG_ERR_FAILED);
  std::vector<uint8_t> page = pattern(256, 0x22);
  expectWrite(s2, 0x14, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
              FakeXmegaJtagTarget::kAppBase, page);
  expectRead(s2, 0x16, XPRG_MEM_TYPE_APPL,
             FakeXmegaJtagTarget::kAppBase, 256, page);
}

// ---------------------------------------------------------------------------
// UPDI
// ---------------------------------------------------------------------------

TEST_CASE(prog_auto_updi_family_representatives_and_fake_apply_all) {
  const char* names[] = {
      "ATtiny1624", "ATmega4809", "AVR128DA48", "AVR64DD32",
      "AVR64DU32", "AVR64EA48", "AVR16EB14", "AVR32LA32", "AVR32SD28"};
  for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); n++) {
    uint16_t idx = 0;
    CHECK(findUpdiName(names[n], &idx));
    ProgUpdiDevice d;
    CHECK(progDbGetUpdi(idx, &d));
    Session s = fresh();
    FakeUpdiTarget t;
    enterUpdiAuto(s, t, d, 0x10);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_UPDI);
    CHECK_EQ((int)s.xprogDevIndex, (int)idx);
    CHECK_EQ((int)s.xprogUpdiNvmBase, (int)d.nvmBase);
    CHECK_EQ((int)s.xprogFlashPageSize, (int)d.flashPage);
    CHECK_EQ((int)s.xprogEepPageSize, (int)d.eepPage);
    CHECK_EQ(s.xprogUpdiAppBase, d.appBase);
    CHECK_EQ(s.xprogUpdiAppSize, d.appSize);
    CHECK_EQ(s.xprogUpdiBootBase, d.bootBase);
    CHECK_EQ(s.xprogUpdiBootSize, d.bootSize);
    CHECK_EQ(s.xprogUpdiFlashBase, d.flashBase);
    CHECK_EQ(s.xprogUpdiFlashSize, d.flashSize);
    QueryResult q = queryDevice(s, 0x13);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
    CHECK_EQ(q.name, std::string(d.name));
  }
  // Fake-side all-entry resolution: signature + SIB NVM version.
  for (uint16_t i = 0; i < progDbUpdiCount(); i++) {
    ProgUpdiDevice d;
    CHECK(progDbGetUpdi(i, &d));
    FakeUpdiTarget t;
    t.applyDevice(d);
    CHECK_EQ((int)t.mem(d.sigBase), (int)d.sig[0]);
    CHECK_EQ((int)t.mem(d.sigBase + 1), (int)d.sig[1]);
    CHECK_EQ((int)t.mem(d.sigBase + 2), (int)d.sig[2]);
    CHECK_EQ((int)t.sibByte(10), (int)d.nvmVer);
  }
}

TEST_CASE(prog_auto_updi_small_part_ops_crc_and_section_erase) {
  uint16_t idx = 0;
  CHECK(findUpdiName("ATtiny202", &idx));
  ProgUpdiDevice d;
  CHECK(progDbGetUpdi(idx, &d));
  Session s = fresh();
  FakeUpdiTarget t;
  enterUpdiAuto(s, t, d, 0x10);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0x8000);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0x700);
  CHECK_EQ(s.xprogUpdiBootBase, (uint32_t)0x8700);
  CHECK_EQ(s.xprogUpdiBootSize, (uint32_t)0x100);
  CHECK_EQ(s.xprogUpdiFlashBase, (uint32_t)0x8000);
  CHECK_EQ(s.xprogUpdiFlashSize, (uint32_t)0x800);

  // Flash page write/read with no SET_PARAM.
  std::vector<uint8_t> page = pattern(64, 0x10);
  expectWrite(s, 0x20, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
              0x8000, page);
  expectRead(s, 0x22, XPRG_MEM_TYPE_DATA, 0x8000, 64, page);
  // EEPROM write/read and page erase with auto EEPPAGESIZE.
  std::vector<uint8_t> ee = pattern(32, 0xA0);
  expectWrite(s, 0x24, XPRG_MEM_TYPE_EEPROM,
              XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE, 0x1400, ee);
  expectRead(s, 0x26, XPRG_MEM_TYPE_EEPROM, 0x1400, 32, ee);
  expectErase(s, 0x28, XPRG_ERASE_EEPROM_PAGE, 0x1400);
  expectRead(s, 0x2A, XPRG_MEM_TYPE_EEPROM, 0x1400, 32,
             std::vector<uint8_t>(32, 0xFF));

  // CRC over the auto-configured APP/BOOT/FLASH geometry.
  std::vector<uint8_t> appdata;
  for (uint32_t a = d.appBase; a < d.appBase + d.appSize; a++) {
    appdata.push_back(t.mem(a));
  }
  std::vector<uint8_t> bootdata;
  for (uint32_t a = d.bootBase; a < d.bootBase + d.bootSize; a++) {
    bootdata.push_back(t.mem(a));
  }
  std::vector<uint8_t> flashdata;
  for (uint32_t a = d.flashBase; a < d.flashBase + d.flashSize; a++) {
    flashdata.push_back(t.mem(a));
  }
  expectUpdiCrc(s, 0x2C, XPRG_CRC_APP, crc16ccitt(appdata));
  expectUpdiCrc(s, 0x2E, XPRG_CRC_BOOT, crc16ccitt(bootdata));
  expectUpdiCrc(s, 0x30, XPRG_CRC_FLASH, crc16ccitt(flashdata));

  // Section erase APP and BOOT using the auto geometry (no SET_PARAM).
  t.setMem(0x8000 + 0x40, 0x5A);
  t.setMem(0x8700 + 0x20, 0x6B);
  expectErase(s, 0x32, XPRG_ERASE_APP, 0x8000);
  CHECK_EQ((int)t.mem(0x8000 + 0x40), 0xFF);
  CHECK_EQ((int)t.flashPageEraseAddrs().size(), (size_t)(d.appSize / 64));
  CHECK_EQ((int)t.flashPageEraseAddrs().back(),
           (int)(d.appBase + d.appSize - 64));
  expectErase(s, 0x34, XPRG_ERASE_BOOT, 0x8700);
  CHECK_EQ((int)t.mem(0x8700 + 0x20), 0xFF);
}

TEST_CASE(prog_auto_updi_overrides_and_mismatch_fallback) {
  uint16_t idx = 0;
  CHECK(findUpdiName("ATtiny202", &idx));
  ProgUpdiDevice d;
  CHECK(progDbGetUpdi(idx, &d));
  Session s = fresh();
  FakeUpdiTarget t;
  t.applyDevice(d);
  t.setNvmBase(0x2000);
  t.setFlashPageSize(128);
  t.setEepromPageSize(16);
  std::vector<uint8_t> out = testutil::send(
      s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_UPDI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x11,
                       upditest::param16Body(XPRG_PARAM_NVMCMD_ADDRX, 0x2000));
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x12,
                       upditest::param16Body(XPRG_PARAM_FLPAGESIZE, 128));
  expectXprog(out, 0x12, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x13,
                       upditest::param16Body(XPRG_PARAM_EEPPAGESIZE, 16));
  expectXprog(out, 0x13, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x14,
                       upditest::param32Body(XPRG_PARAM_UPDI_APP_BASE, 0x8100));
  expectXprog(out, 0x14, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x15,
                       upditest::param32Body(XPRG_PARAM_UPDI_APP_SIZE, 64));
  expectXprog(out, 0x15, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  t.attach();
  out = testutil::send(s, 0x16, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x16, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x2000);
  CHECK_EQ((int)s.xprogFlashPageSize, 128);
  CHECK_EQ((int)s.xprogEepPageSize, 16);
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0x8100);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)64);
  CHECK_EQ(s.xprogUpdiBootBase, d.bootBase);  // not overridden -> table
  // EEPROM page erase uses the 16-byte override.
  expectErase(s, 0x20, XPRG_ERASE_EEPROM_PAGE, 0x1400);
  CHECK_EQ((int)t.lastEepromPageEraseAddr(), 0x1400);

  // Signature matches ATtiny1624 but the SIB reports a different NVM
  // generation: do not apply the table row; host family-level flow remains.
  uint16_t idx2 = 0;
  CHECK(findUpdiName("ATtiny1624", &idx2));
  ProgUpdiDevice d2;
  CHECK(progDbGetUpdi(idx2, &d2));
  Session s2 = fresh();
  FakeUpdiTarget t2;
  t2.applyDevice(d2);
  t2.setSibVersion('3');
  upditest::setModeUpdi(s2, 0x10);
  t2.attach();
  out = testutil::send(s2, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s2.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  CHECK_EQ((int)s2.xprogUpdiNvmVer, (int)'3');
  QueryResult q2 = queryDevice(s2, 0x12);
  CHECK_EQ((int)q2.status, (int)XPRG_ERR_FAILED);
}

TEST_CASE(prog_auto_updi_unknown_signature_falls_back) {
  Session s = fresh();
  FakeUpdiTarget t;  // default signature bytes are 0xFF
  upditest::setModeUpdi(s, 0x10);
  t.attach();
  std::vector<uint8_t> out =
      testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  QueryResult q = queryDevice(s, 0x12);
  CHECK_EQ((int)q.status, (int)XPRG_ERR_FAILED);
  // Legacy family-level host parameters still configure the session.
  uint8_t seq = 0x20;
  upditest::setUpdiParams(s, seq);
  std::vector<uint8_t> page = pattern(64, 0x33);
  expectWrite(s, seq++, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
              0x8000, page);
  expectRead(s, seq++, XPRG_MEM_TYPE_DATA, 0x8000, 64, page);
}

// ---------------------------------------------------------------------------
// debugWIRE
// ---------------------------------------------------------------------------

TEST_CASE(prog_auto_debugwire_all_entries_identity) {
  for (uint16_t i = 0; i < progDbDebugWireCount(); i++) {
    ProgDebugWireDevice d;
    CHECK(progDbGetDebugWire(i, &d));
    Session s = fresh();
    FakeDebugWireTarget t;
    enterDwAuto(s, t, d, 0x10);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_DEBUGWIRE);
    CHECK_EQ((int)s.xprogDevIndex, (int)i);
    CHECK_EQ((int)s.xprogFlashPageSize, (int)d.flashPage);
    CHECK_EQ((int)s.dwDwdrAddr, (int)d.dwdrAddr);
    CHECK_EQ((int)s.dwSpmcsrAddr, (int)d.spmcsrAddr);
    CHECK_EQ((int)s.dwEepRegs[0], (int)d.eearhAddr);
    CHECK_EQ((int)s.dwEepRegs[1], (int)d.eearlAddr);
    CHECK_EQ((int)s.dwEepRegs[2], (int)d.eecrAddr);
    CHECK_EQ((int)s.dwEepRegs[3], (int)d.eedrAddr);
    CHECK_EQ((int)s.dwSpmPc, (int)d.spmPc);
    CHECK_EQ((int)s.dwRampzAddr, (int)d.rampzAddr);
    CHECK_EQ((int)s.dwEepPageSize, (int)d.eepPage);
    QueryResult q = queryDevice(s, 0x13);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
    CHECK_EQ(q.name, std::string(d.name));
    std::vector<uint8_t> out =
        testutil::send(s, 0x14, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    expectXprog(out, 0x14, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  }
}

TEST_CASE(prog_auto_debugwire_328p_flash_eeprom_without_set_param) {
  uint16_t idx = 0;
  CHECK(findDwName("ATmega328P", &idx));
  ProgDebugWireDevice d;
  CHECK(progDbGetDebugWire(idx, &d));
  Session s = fresh();
  FakeDebugWireTarget t;
  enterDwAuto(s, t, d, 0x10);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ((int)s.xprogFlashPageSize, 128);
  CHECK_EQ((int)s.dwSpmPc, 0x3FC0);
  CHECK_EQ((int)s.dwEepPageSize, 4);
  std::vector<uint8_t> page = pattern(128, 0x40);
  expectWrite(s, 0x20, XPRG_MEM_TYPE_APPL, 0, 0x0000, page);
  expectRead(s, 0x22, XPRG_MEM_TYPE_APPL, 0x0000, 128, page);
  CHECK_EQ((int)t.flash(0x0000), 0x40);
  std::vector<uint8_t> ee = {0x11, 0x22, 0x33, 0x44};
  expectWrite(s, 0x24, XPRG_MEM_TYPE_EEPROM, 0, 0x0010, ee);
  expectRead(s, 0x26, XPRG_MEM_TYPE_EEPROM, 0x0010, 4, ee);
  CHECK_EQ(t.eepromMissingEempeCount(), 0);
}

TEST_CASE(prog_auto_debugwire_tiny13_eeprom_without_eearh) {
  uint16_t idx = 0;
  CHECK(findDwName("ATtiny13", &idx));
  ProgDebugWireDevice d;
  CHECK(progDbGetDebugWire(idx, &d));
  Session s = fresh();
  FakeDebugWireTarget t;
  enterDwAuto(s, t, d, 0x10);
  CHECK_EQ((int)s.dwDwdrAddr, 0x2E);
  CHECK_EQ((int)s.dwEepRegs[0], 0);  // no EEARH
  CHECK_EQ((int)s.dwEepRegs[1], 0x1E);
  std::vector<uint8_t> page = pattern(32, 0x70);
  expectWrite(s, 0x20, XPRG_MEM_TYPE_APPL, 0, 0x0040, page);
  expectRead(s, 0x22, XPRG_MEM_TYPE_APPL, 0x0040, 32, page);
  expectWrite(s, 0x24, XPRG_MEM_TYPE_EEPROM, 0, 0x0005, {0xA5});
  expectRead(s, 0x26, XPRG_MEM_TYPE_EEPROM, 0x0005, 1, {0xA5});
}

TEST_CASE(prog_auto_debugwire_ambig_2313_dwdr_probe) {
  uint16_t idx = 0;
  CHECK(findDwName("ATtiny2313", &idx));
  ProgDebugWireDevice d;
  CHECK(progDbGetDebugWire(idx, &d));
  CHECK_EQ((int)d.dwdrAddr, 0x1F);
  CHECK_EQ((int)d.dwdrAltAddr, 0x27);
  // Variant 1: ATtiny2313 non-A (DWDR 0x1F).
  {
    Session s = fresh();
    FakeDebugWireTarget t;
    enterDwAuto(s, t, d, 0x10);
    CHECK_EQ((int)s.dwDwdrAddr, 0x1F);
    CHECK_EQ((int)s.dwDwdrAltAddr, 0);
    std::vector<uint8_t> page = pattern(32, 0x10);
    expectWrite(s, 0x20, XPRG_MEM_TYPE_APPL, 0, 0x0000, page);
    expectRead(s, 0x22, XPRG_MEM_TYPE_APPL, 0x0000, 32, page);
  }
  // Variant 2: ATtiny2313A (DWDR 0x27) -> probe primary 0x1F, then 0x27.
  {
    Session s = fresh();
    FakeDebugWireTarget t;
    t.applyDevice(d);
    t.setIoAddrs(0x27, d.spmcsrAddr, d.eearhAddr, d.eearlAddr,
                 d.eecrAddr, d.eedrAddr);
    dwtest::setModeDebugWire(s, 0x10);
    t.attach();
    std::vector<uint8_t> out =
        testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.dwDwdrAddr, 0x27);
    CHECK_EQ((int)s.dwDwdrAltAddr, 0);
    std::vector<uint8_t> page = pattern(32, 0x20);
    expectWrite(s, 0x20, XPRG_MEM_TYPE_APPL, 0, 0x0000, page);
    expectRead(s, 0x22, XPRG_MEM_TYPE_APPL, 0x0000, 32, page);
  }
}

TEST_CASE(prog_auto_debugwire_host_overrides_and_unknown) {
  uint16_t idx = 0;
  CHECK(findDwName("ATmega328P", &idx));
  ProgDebugWireDevice d;
  CHECK(progDbGetDebugWire(idx, &d));
  Session s = fresh();
  FakeDebugWireTarget t;
  t.applyDevice(d);
  t.setFlashPageSize(64);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_DEBUGWIRE});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x11,
                       dwtest::param16Body(XPRG_PARAM_FLPAGESIZE, 64));
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(
      s, 0x12, dwtest::param4Body(XPRG_PARAM_DW_EEPROM_REGS, 0, 0, 0, 0));
  expectXprog(out, 0x12, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  t.attach();
  out = testutil::send(s, 0x13, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x13, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.xprogDevIndex, (int)idx);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);   // host override
  CHECK_EQ((int)s.dwDwdrAddr, 0x31);         // table fill
  CHECK_EQ((int)s.dwEepRegs[1], 0);          // host zeros kept
  CHECK_EQ((int)s.dwSpmPc, 0x3FC0);
  // EEPROM access now fails cleanly because the host cleared the registers.
  hosthal::clearEvents();
  out = testutil::send(s, 0x14,
                       dwtest::readBody(XPRG_MEM_TYPE_EEPROM, 0x0010, 1));
  expectXprog(out, 0x14, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK(!hasHardwareActivity());

  // Unknown signature: ENTER succeeds, table selection stays empty.
  Session s2 = fresh();
  FakeDebugWireTarget t2;
  t2.setSignature(0x1E, 0x00, 0x00);
  dwtest::setModeDebugWire(s2, 0x10);
  t2.attach();
  std::vector<uint8_t> out2 =
      testutil::send(s2, 0x11, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out2, 0x11, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s2.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  QueryResult q2 = queryDevice(s2, 0x12);
  CHECK_EQ((int)q2.status, (int)XPRG_ERR_FAILED);
}

// ---------------------------------------------------------------------------
// Classic AVR JTAG (programming + boundary scan + OCD)
// ---------------------------------------------------------------------------

namespace {

void expectXprogCall(Session& s, uint8_t& seq, uint8_t subcmd,
                     uint8_t status, const std::vector<uint8_t>& req = {},
                     const std::vector<uint8_t>& resp = {}) {
  std::vector<uint8_t> body = {CMD_XPROG, subcmd};
  body.insert(body.end(), req.begin(), req.end());
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  expectXprog(out, seq, subcmd, status, resp);
  seq++;
}

void expectSetParam(Session& s, uint8_t& seq, uint8_t param,
                    const std::vector<uint8_t>& value,
                    uint8_t status = XPRG_ERR_OK) {
  std::vector<uint8_t> body = {CMD_XPROG, XPRG_CMD_SET_PARAM, param};
  body.insert(body.end(), value.begin(), value.end());
  std::vector<uint8_t> out = testutil::send(s, seq, body);
  expectXprog(out, seq, XPRG_CMD_SET_PARAM, status);
  seq++;
}

}  // namespace

TEST_CASE(prog_auto_jtag_all_entries_ocd_and_boundary_scan) {
  CHECK_EQ((int)progDbJtagCount(), 55);
  for (uint16_t i = 0; i < progDbJtagCount(); i++) {
    ProgJtagDevice d;
    CHECK(progDbGetJtag(i, &d));

    // OCD: zero per-device SET_PARAM beyond the protocol variant selector.
    {
      Session s = fresh();
      FakeJtagOcdTarget t;
      t.applyDevice(d);
      t.setPc(0x0120);
      uint8_t seq = 0x10;
      setModeClassicJtag(s, seq);
      seq = (uint8_t)(seq + 2);
      t.attach();
      expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                      {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                       0x01, 0x20});
      CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_JTAG);
      CHECK_EQ((int)s.xprogDevIndex, (int)i);
      CHECK_EQ((int)s.xprogJtagPageSize, (int)d.flashPage);
      CHECK_EQ((int)s.xprogJtagPageMode, (int)d.pageMode);
      CHECK_EQ((int)s.xprogEepPageSize, (int)d.eepPage);
      CHECK_EQ((int)s.jtagOcdOcdrAddr, (int)d.ocdrAddr);
      CHECK_EQ((int)s.jtagOcdSregAddr, (int)d.sregAddr);
      CHECK_EQ((int)s.jtagOcdSplAddr, (int)d.splAddr);
      CHECK_EQ((int)s.jtagOcdSphAddr, (int)d.sphAddr);
      CHECK_EQ((int)s.jtagOcdSpmcsrAddr, (int)d.spmcsrAddr);
      CHECK_EQ((int)s.jtagOcdSpmcsrData, (int)d.spmcsrData);
      CHECK_EQ((int)s.jtagOcdRampzAddr, (int)d.rampzAddr);
      CHECK_EQ((int)s.jtagOcdEepRegs[0], (int)d.eearhAddr);
      CHECK_EQ((int)s.jtagOcdEepRegs[1], (int)d.eearlAddr);
      CHECK_EQ((int)s.jtagOcdEepRegs[2], (int)d.eecrAddr);
      CHECK_EQ((int)s.jtagOcdEepRegs[3], (int)d.eedrAddr);
      CHECK_EQ((int)s.jtagOcdSpmPc, (int)d.spmPc);
      CHECK_EQ((int)s.jtagOcdEepPageSize, (int)d.eepPage);
      CHECK_EQ((int)s.jtagOcdRevision, (int)d.ocdRev);
      QueryResult q = queryDevice(s, seq++);
      CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
      CHECK_EQ((int)q.kind, (int)PROG_DEV_KIND_JTAG);
      CHECK_EQ((int)q.index, (int)i);
      CHECK_EQ(q.name, std::string(d.name));
      expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
      CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    }

    // Boundary scan: built-in BSR/IR/opcodes selected by IDCODE.
    {
      Session s = fresh();
      FakeJtagOcdTarget t;
      t.applyDevice(d);
      t.attach();
      uint8_t seq = 0x40;
      jtagtest::setModeJtag(s, seq++);
      if (d.flags & PROG_JTAG_FLAG_BSDL) {
        expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
        CHECK_EQ((int)s.jtagBsActive, 1);
        CHECK_EQ((int)s.jtagBsBsrBits, (int)d.bsBsrBits);
        CHECK_EQ((int)s.jtagBsIrBits, (int)d.bsIrBits);
        CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_JTAG);
        CHECK_EQ((int)s.xprogDevIndex, (int)i);
        QueryResult q = queryDevice(s, seq++);
        CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
        CHECK_EQ((int)q.kind, (int)PROG_DEV_KIND_JTAG);
        CHECK_EQ(q.name, std::string(d.name));
        for (uint8_t cls = 0; cls < 6; cls++) {
          const uint8_t expectStatus = (d.bsOpcodeValid & (1u << cls))
                                           ? XPRG_ERR_OK
                                           : XPRG_ERR_ILLEGAL_PARAM;
          expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_LOAD_IR, expectStatus,
                          {cls});
          if (expectStatus == XPRG_ERR_OK) {
            CHECK_EQ((int)t.ir(), (int)d.bsOpcode[cls]);
          }
        }
        expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
      } else {
        // ATmega406 has no published boundary-scan chain/BSDL.
        expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_ENTER,
                        XPRG_ERR_ILLEGAL_PARAM);
      }
      CHECK_EQ((int)s.jtagBsActive, 0);
      CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    }
  }
}

TEST_CASE(prog_auto_jtag_classic_ocd_operations_without_set_param) {
  const char* names[] = {"ATmega128", "ATmega16", "ATmega64", "ATmega16U4",
                         "ATmega324PB", "ATmega1280"};
  for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); n++) {
    uint16_t idx = 0;
    CHECK(findJtagName(names[n], &idx));
    ProgJtagDevice d;
    CHECK(progDbGetJtag(idx, &d));
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    t.setPc(0x0100);
    t.attach();
    uint8_t seq = 0x10;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                    {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                     0x01, 0x00});

    // CPU registers via JTAG_REGS.
    t.setReg(5, 0x5A);
    std::vector<uint8_t> regs =
        jtagtest::readMem(s, seq++, XPRG_MEM_TYPE_JTAG_REGS, 0, 32);
    CHECK_EQ((int)regs[5], 0x5A);

    // Flash page write/read one page above word 0: rev3 parts with >=128 KiB
    // flash cannot read word 0 through the 16-bit field (OpenMUPP #105), so
    // use an aligned non-zero page. ATmega128/ATmega64 use extended-data
    // SPMCSR (0x68), others low-I/O SPMCSR.
    const uint32_t flashAddr = d.flashPage;
    std::vector<uint8_t> page = pattern((uint16_t)d.flashPage, 0x40);
    expectWrite(s, seq++, XPRG_MEM_TYPE_APPL, 0, flashAddr, page);
    expectRead(s, seq++, XPRG_MEM_TYPE_APPL, flashAddr,
               (uint16_t)d.flashPage, page);
    CHECK_EQ((int)t.flashByte(flashAddr), (int)page[0]);
    if (d.ocdRev == 3 && (d.flashSize / 2u) > 0xFFFFu) {
      // Word 0 alias does not fit the 16-bit rev3 field: reject cleanly
      // instead of truncating/executing (issue #105).
      hosthal::clearEvents();
      std::vector<uint8_t> out = testutil::send(
          s, seq++, jtagtest::readBody(XPRG_MEM_TYPE_APPL, 0x0000, 2));
      expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_READ_MEM,
                  XPRG_ERR_FAILED);
      CHECK(!hasHardwareActivity());
    }

    // EEPROM write/read using table-populated EEARH/L/EECR/EEDR + page size.
    const uint16_t eplen = d.eepPage;
    std::vector<uint8_t> ee = pattern(eplen, 0x80);
    expectWrite(s, seq++, XPRG_MEM_TYPE_EEPROM, 0, 0x0010, ee);
    expectRead(s, seq++, XPRG_MEM_TYPE_EEPROM, 0x0010, eplen, ee);
    CHECK_EQ((int)t.protocolErrors(), 0);

    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  }

  // >64K-word parts (ATmega2560, rev4): 16-bit PC cannot reach a top boot
  // page, so no SPM_PC is tabulated and flash writes fail cleanly. The
  // rev4 38-bit/22-bit-field wire protocol still reads full 22-bit flash
  // word addresses without truncating to 16 bits (no silent aliasing).
  {
    uint16_t idx = 0;
    CHECK(findJtagName("ATmega2560", &idx));
    ProgJtagDevice d;
    CHECK(progDbGetJtag(idx, &d));
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    t.setPc(0x1234);
    t.setFlashByte(0x00200u, 0xA5);
    t.setFlashByte(0x00201u, 0x5A);
    t.setFlashByte(0x20200u, 0x11);
    t.setFlashByte(0x20201u, 0x22);
    t.attach();
    uint8_t seq = 0x20;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                    {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                     0x12, 0x34});
    CHECK_EQ((int)s.jtagOcdSpmPc, 0);
    CHECK_EQ((int)s.jtagOcdRevision, 4);
    // Low word 0x100 and high word 0x10100 (byte 0x20200) read differently;
    // a 16-bit truncation bug would alias 0x10100 to 0x0100.
    expectRead(s, seq++, XPRG_MEM_TYPE_APPL, 0x00200, 2,
               (std::vector<uint8_t>{0xA5, 0x5A}));
    expectRead(s, seq++, XPRG_MEM_TYPE_APPL, 0x20200, 2,
               (std::vector<uint8_t>{0x11, 0x22}));
    // Word 0 uses the flash-size-in-words alias (0x20000) for rev4.
    t.setFlashByte(0x00000u, 0x77);
    t.setFlashByte(0x00001u, 0x88);
    expectRead(s, seq++, XPRG_MEM_TYPE_APPL, 0x00000, 2,
               (std::vector<uint8_t>{0x77, 0x88}));
    CHECK_EQ((int)t.protocolErrors(), 0);
    hosthal::clearEvents();
    std::vector<uint8_t> bad = jtagtest::writeBody(
        XPRG_MEM_TYPE_APPL, 0, 0, std::vector<uint8_t>(2, 0xAA));
    std::vector<uint8_t> out = testutil::send(s, seq++, bad);
    expectXprog(out, (uint8_t)(seq - 1), XPRG_CMD_WRITE_MEM,
                XPRG_ERR_FAILED);
    CHECK(!hasHardwareActivity());
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  }
}

TEST_CASE(prog_auto_jtag_classic_host_overrides_and_unknown_fallback) {
  uint16_t idx = 0;
  CHECK(findJtagName("ATmega128", &idx));
  ProgJtagDevice d;
  CHECK(progDbGetJtag(idx, &d));

  // Host SET_PARAM overrides win over table fields at OCD ENTER.
  {
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    // Host override selects the rev3 wire protocol and OCDR/SPMCSR I/O
    // addresses, so the fake target must speak that same revision/map.
    t.setOcdRevision(3);
    const uint8_t eep0[4] = {0, 0, 0, 0};
    t.setIoAddrConfig(0x30, 0x3F, 0x3D, 0x3E, 0x35, 0x3B, eep0);
    t.setPc(0x0040);
    t.attach();
    uint8_t seq = 0x10;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {}, XPRG_ERR_FAILED);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x01, 0x02},
                   XPRG_ERR_FAILED);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x05},
                   XPRG_ERR_ILLEGAL_PARAM);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x03});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_PAGESIZE, {0x00, 0x40});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_PAGE_MODE, {0x01});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCDR_ADDR, {0x30});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_SPMCSR_ADDR, {0x35});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_EEPROM_REGS,
                   {0x00, 0x00, 0x00, 0x00});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_SPM_PC, {0x12, 0x34});
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                    {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                     0x00, 0x40});
    CHECK_EQ((int)t.protocolErrors(), 0);
    CHECK_EQ((int)s.xprogJtagPageSize, 64);
    CHECK_EQ((int)s.xprogJtagPageMode, 1);
    CHECK_EQ((int)s.jtagOcdRevision, 3);
    CHECK_EQ((int)s.jtagOcdOcdrAddr, 0x30);
    CHECK_EQ((int)s.jtagOcdSpmcsrAddr, 0x35);
    CHECK_EQ((int)s.jtagOcdSpmcsrData, 0);
    CHECK_EQ((int)s.jtagOcdEepRegs[0], 0);
    CHECK_EQ((int)s.jtagOcdSpmPc, 0x1234);
    // Non-overridden fields still come from the table.
    CHECK_EQ((int)s.jtagOcdSregAddr, 0x3F);
    CHECK_EQ((int)s.jtagOcdRampzAddr, 0x3B);
    CHECK_EQ((int)s.jtagOcdEepPageSize, 8);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  }

  // Explicit host revision 0 clears the override so the table row applies.
  {
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    t.setPc(0x0040);
    t.attach();
    uint8_t seq = 0x20;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x04});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x00});
    CHECK((s.xprogParamOverrides & XPRG_OVR_JTAG_OCD_REVISION) == 0);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                    {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                     0x00, 0x40});
    CHECK_EQ((int)s.jtagOcdRevision, (int)d.ocdRev);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  }

  // Host BSDL overrides (BSR/IR/opcode) win for a known target.
  {
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    t.setBoundaryBits(64);
    t.setUserCode(0x8, 0xCAFEBABEu);
    t.attach();
    uint8_t seq = 0x30;
    jtagtest::setModeJtag(s, seq++);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_BSDL_BSR_LEN, {0x00, 0x40});
    expectSetParam(s, seq, XPRG_PARAM_JTAG_BSDL_OPCODE,
                   {XPRG_JTAG_BS_INSTR_USERCODE, 0, 0, 0, 8});
    expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
    CHECK_EQ((int)s.jtagBsBsrBits, 64);
    CHECK_EQ((int)s.jtagBsIrBits, 4);
    CHECK((s.jtagBsOpcodeValid & (1u << XPRG_JTAG_BS_INSTR_USERCODE)) != 0);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_LOAD_IR, XPRG_ERR_OK,
                    {XPRG_JTAG_BS_INSTR_USERCODE});
    CHECK_EQ((int)t.ir(), 0x8);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);
  }

  // Unknown Atmel IDCODE: BSDL host fallback still works with no table
  // selection (GET_DEVICE -> FAILED); OCD requires an explicit revision
  // override because no table row can supply the OCD revision.
  {
    const uint32_t unknownId = (0x9601u << 12) | (0x01Fu << 1) | 1u;
    Session s = fresh();
    FakeJtagOcdTarget t;
    t.applyDevice(d);
    t.setIdcode(unknownId);
    t.setBoundaryBits(40);
    t.attach();
    uint8_t seq = 0x50;
    jtagtest::setModeJtag(s, seq++);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_BSDL_BSR_LEN, {0x00, 0x28});
    expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_ENTER, XPRG_ERR_OK);
    CHECK_EQ((int)s.jtagBsBsrBits, 40);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    QueryResult q = queryDevice(s, seq++);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_FAILED);
    expectXprogCall(s, seq, XPRG_CMD_JTAG_BS_LEAVE, XPRG_ERR_OK);

    // Unknown IDCODE and no explicit revision override: ENTER fails cleanly
    // without assuming rev2 and releases the pins.
    Session s2 = fresh();
    FakeJtagOcdTarget t2;
    t2.applyDevice(d);
    t2.setIdcode(unknownId);
    t2.attach();
    seq = 0x60;
    setModeClassicJtag(s2, seq);
    seq = (uint8_t)(seq + 2);
    expectSetParam(s2, seq, XPRG_PARAM_JTAG_OCDR_ADDR, {0x31});
    expectXprogCall(s2, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_FAILED);
    CHECK_EQ((int)s2.jtagOcdActive, 0);
    CHECK_EQ((int)s2.progMode, STK_PROGMODE_NONE);
    CHECK_EQ((int)s2.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TCK));
    CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TMS));
    CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDI));
    CHECK(!xprogtest::pinDdrBit(JTAG_PIN_TDO));

    // Same unknown IDCODE with an explicit valid revision override: host
    // fallback works, fake speaks the overridden rev2 profile, selection
    // remains empty (GET_DEVICE -> FAILED).
    Session s3 = fresh();
    FakeJtagOcdTarget t3;
    t3.applyDevice(d);
    t3.setIdcode(unknownId);
    t3.setOcdRevision(2);
    t3.setPc(0x0042);
    t3.attach();
    seq = 0x70;
    setModeClassicJtag(s3, seq);
    seq = (uint8_t)(seq + 2);
    expectSetParam(s3, seq, XPRG_PARAM_JTAG_OCD_REVISION, {0x02});
    expectSetParam(s3, seq, XPRG_PARAM_JTAG_OCDR_ADDR, {0x31});
    expectXprogCall(s3, seq, XPRG_CMD_JTAG_OCD_ENTER, XPRG_ERR_OK, {},
                    {XPRG_JTAG_STATE_STOPPED, XPRG_JTAG_CAUSE_FORCE,
                     0x00, 0x42});
    CHECK_EQ((int)s3.jtagOcdRevision, 2);
    CHECK_EQ((int)s3.jtagOcdOcdrAddr, 0x31);
    CHECK_EQ((int)s3.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    QueryResult q2 = queryDevice(s3, seq++);
    CHECK_EQ((int)q2.status, (int)XPRG_ERR_FAILED);
    expectXprogCall(s3, seq, XPRG_CMD_JTAG_OCD_LEAVE, XPRG_ERR_OK);
  }

  // Unknown Atmel IDCODE: classic JTAG programming host fallback.
  {
    const uint32_t unknownId = (0x9601u << 12) | (0x01Fu << 1) | 1u;
    Session s = fresh();
    FakeClassicJtagTarget t;
    t.setIdcode(unknownId);
    t.setPageSize(64);
    t.attach();
    uint8_t seq = 0x70;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectSetParam(s, seq, XPRG_PARAM_JTAG_PAGESIZE, {0x00, 0x40});
    expectXprogCall(s, seq, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogJtagPageSize, 64);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
    QueryResult q = queryDevice(s, seq++);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_FAILED);
    expectXprogCall(s, seq, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  }
}

TEST_CASE(prog_auto_jtag_classic_programming_without_set_param) {
  const char* names[] = {"ATmega128", "ATmega16U4", "ATmega324PB",
                         "ATmega1280"};
  for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); n++) {
    uint16_t idx = 0;
    CHECK(findJtagName(names[n], &idx));
    ProgJtagDevice d;
    CHECK(progDbGetJtag(idx, &d));
    Session s = fresh();
    FakeClassicJtagTarget t;
    t.setIdcode(((uint32_t)d.jtagPart << 12) | (0x01Fu << 1) | 1u);
    t.setPageSize((uint16_t)d.flashPage);
    t.setFdbrMode(d.pageMode == 2);
    t.attach();
    uint8_t seq = 0x10;
    setModeClassicJtag(s, seq);
    seq = (uint8_t)(seq + 2);
    expectXprogCall(s, seq, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogJtagPageSize, (int)d.flashPage);
    CHECK_EQ((int)s.xprogJtagPageMode, (int)d.pageMode);
    CHECK_EQ((int)s.xprogEepPageSize, (int)d.eepPage);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_JTAG);
    CHECK_EQ((int)s.xprogDevIndex, (int)idx);
    QueryResult q = queryDevice(s, seq++);
    CHECK_EQ((int)q.status, (int)XPRG_ERR_OK);
    CHECK_EQ((int)q.kind, (int)PROG_DEV_KIND_JTAG);
    CHECK_EQ(q.name, std::string(d.name));
    expectXprogCall(s, seq, XPRG_CMD_ERASE, XPRG_ERR_OK,
                    {XPRG_ERASE_CHIP, 0, 0, 0, 0});
    std::vector<uint8_t> page = pattern((uint16_t)d.flashPage, 0x33);
    expectWrite(s, seq++, XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE,
                0, page);
    std::vector<uint8_t> got =
        jtagtest::readMem(s, seq++, XPRG_MEM_TYPE_APPL, 0,
                          (uint16_t)d.flashPage);
    CHECK_BYTES_EQ(got, page);
    expectXprogCall(s, seq, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_NONE);
  }
}
