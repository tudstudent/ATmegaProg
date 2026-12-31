/*
  test_prog_device_db.cpp
  Built-in programming device table integrity / self-test:
  counts, unique signatures/JTAG part numbers, page-size power-of-two and
  range invariants, geometry consistency, known source-checked entries,
  apply precedence (host overrides vs table values) and query helpers.
*/

#include <cstring>
#include <string>

#include "V2commands.h"
#include "programmer/session.h"
#include "targets/prog_device_db.h"
#include "targets/prog_device_apply.h"
#include "test_runner.h"

namespace {

bool isPow2(uint32_t v) { return v != 0 && (v & (v - 1)) == 0; }

bool nameOk(const char* name) {
  for (int i = 0; i < 20; i++) {
    if (name[i] == '\0') return i > 0;
  }
  return false;
}

bool findXmegaSig(uint8_t a, uint8_t b, uint8_t c, ProgXmegaDevice* out) {
  uint16_t idx = 0;
  if (!progDbFindXmegaBySignature(a, b, c, &idx)) return false;
  return progDbGetXmega(idx, out);
}

bool findUpdiSig(uint8_t a, uint8_t b, uint8_t c, ProgUpdiDevice* out) {
  uint16_t idx = 0;
  if (!progDbFindUpdiBySignature(a, b, c, &idx)) return false;
  return progDbGetUpdi(idx, out);
}

bool findDwSig(uint8_t a, uint8_t b, uint8_t c, ProgDebugWireDevice* out) {
  uint16_t idx = 0;
  if (!progDbFindDebugWireBySignature(a, b, c, &idx)) return false;
  return progDbGetDebugWire(idx, out);
}

bool findJtagSig(uint8_t a, uint8_t b, uint8_t c, ProgJtagDevice* out) {
  uint16_t idx = 0;
  if (!progDbFindJtagBySignature(a, b, c, &idx)) return false;
  return progDbGetJtag(idx, out);
}

bool findJtagPart(uint16_t part, ProgJtagDevice* out) {
  uint16_t idx = 0;
  if (!progDbFindJtagByPart(part, &idx)) return false;
  return progDbGetJtag(idx, out);
}

}  // namespace

TEST_CASE(prog_db_counts_and_names) {
  CHECK_EQ((int)progDbXmegaCount(), 38);
  CHECK_EQ((int)progDbUpdiCount(), 131);
  CHECK_EQ((int)progDbDebugWireCount(), 54);
  CHECK_EQ((int)progDbJtagCount(), 55);
  for (uint16_t i = 0; i < progDbXmegaCount(); i++) {
    ProgXmegaDevice d;
    CHECK(progDbGetXmega(i, &d));
    CHECK(nameOk(d.name));
    CHECK_EQ((int)d.sig[0], 0x1E);
  }
  for (uint16_t i = 0; i < progDbUpdiCount(); i++) {
    ProgUpdiDevice d;
    CHECK(progDbGetUpdi(i, &d));
    CHECK(nameOk(d.name));
    CHECK_EQ((int)d.sig[0], 0x1E);
  }
  for (uint16_t i = 0; i < progDbDebugWireCount(); i++) {
    ProgDebugWireDevice d;
    CHECK(progDbGetDebugWire(i, &d));
    CHECK(nameOk(d.name));
    CHECK_EQ((int)d.sig[0], 0x1E);
  }
  for (uint16_t i = 0; i < progDbJtagCount(); i++) {
    ProgJtagDevice d;
    CHECK(progDbGetJtag(i, &d));
    CHECK(nameOk(d.name));
    CHECK_EQ((int)d.sig[0], 0x1E);
  }
  ProgXmegaDevice xd;
  ProgUpdiDevice ud;
  ProgDebugWireDevice dd;
  ProgJtagDevice jd;
  CHECK(!progDbGetXmega(progDbXmegaCount(), &xd));
  CHECK(!progDbGetUpdi(progDbUpdiCount(), &ud));
  CHECK(!progDbGetDebugWire(progDbDebugWireCount(), &dd));
  CHECK(!progDbGetJtag(progDbJtagCount(), &jd));
}

TEST_CASE(prog_db_xmega_integrity_and_uniqueness) {
  const uint16_t n = progDbXmegaCount();
  for (uint16_t i = 0; i < n; i++) {
    ProgXmegaDevice d;
    CHECK(progDbGetXmega(i, &d));
    CHECK((d.flags & (uint8_t)~(PROG_XMEGA_FLAG_PDI | PROG_XMEGA_FLAG_JTAG)) == 0);
    CHECK((d.flags & PROG_XMEGA_FLAG_PDI) != 0);
    CHECK_EQ(d.nvmBase, (uint32_t)0x010001C0);
    CHECK(isPow2(d.eepPageSize) && d.eepPageSize <= 256);
    CHECK(isPow2(d.flashPageSize) && d.flashPageSize <= 512);
    CHECK(isPow2(d.appPage) && d.appPage <= 512);
    CHECK(isPow2(d.bootPage) && d.bootPage <= 512);
    CHECK(isPow2(d.eepPage) && d.eepPage <= 256);
    CHECK(isPow2(d.userPage) && d.userPage <= 512);
    CHECK(d.prodsigPage == 0 || isPow2(d.prodsigPage));
    CHECK_EQ(d.appBase, d.flashBase);
    CHECK_EQ(d.bootBase, d.appBase + d.appSize);
    CHECK_EQ(d.flashSize, d.appSize + d.bootSize);
    CHECK(d.appSize > 0 && d.bootSize > 0 && d.eepSize > 0);
    CHECK(d.userSize > 0 && d.fuseSize > 0 && d.lockSize > 0);
    CHECK_EQ(d.sigBase, (uint32_t)0x01000090);
    CHECK_EQ((int)d.sigSize, 3);
    CHECK_EQ((int)d.jtagPart, ((int)d.sig[1] << 8) | (int)d.sig[2]);
    // Final signature page-calibration/prodsig ranges stay in the signature
    // memory area and fuse/lock inside the fuse page.
    CHECK_EQ(d.prodsigBase, (uint32_t)0x008E0200);
    CHECK_EQ(d.calibBase, (uint32_t)0x008E0200);
    CHECK_EQ(d.fuseBase, (uint32_t)0x008F0020);
    CHECK_EQ(d.lockBase, (uint32_t)0x008F0027);
    for (uint16_t j = i + 1; j < n; j++) {
      ProgXmegaDevice e;
      CHECK(progDbGetXmega(j, &e));
      CHECK(!(d.sig[1] == e.sig[1] && d.sig[2] == e.sig[2]));
      if ((d.flags & PROG_XMEGA_FLAG_JTAG) &&
          (e.flags & PROG_XMEGA_FLAG_JTAG)) {
        CHECK(d.jtagPart != e.jtagPart);
      }
    }
  }
}

TEST_CASE(prog_db_updi_integrity_and_uniqueness) {
  const uint16_t n = progDbUpdiCount();
  for (uint16_t i = 0; i < n; i++) {
    ProgUpdiDevice d;
    CHECK(progDbGetUpdi(i, &d));
    CHECK(d.family <= PROG_UPDI_FAMILY_AVR);
    CHECK(d.nvmVer == '0' || d.nvmVer == '2' || d.nvmVer == '3' ||
          d.nvmVer == '4' || d.nvmVer == '5' || d.nvmVer == '6');
    CHECK_EQ((int)d.nvmBase, 0x1000);
    CHECK(isPow2(d.flashPage) && d.flashPage >= 2 && d.flashPage <= 512);
    CHECK(isPow2(d.eepPage) && d.eepPage <= 256);
    CHECK(isPow2(d.userPage) && d.userPage <= 512);
    CHECK_EQ(d.appBase, d.flashBase);
    CHECK_EQ(d.bootBase, d.appBase + d.appSize);
    CHECK_EQ(d.flashSize, d.appSize + d.bootSize);
    CHECK(d.flashSize > 0 && d.appSize > 0 && d.bootSize > 0);
    CHECK(d.userSize > 0);
    CHECK_EQ(d.sigBase, (uint32_t)((d.nvmVer == '0' || d.nvmVer == '2' ||
                                    d.nvmVer == '3')
                                       ? 0x1100
                                       : 0x1080));
    CHECK_EQ((int)d.sigSize, 3);
    CHECK(d.sigBase + (uint32_t)d.sigSize <= 0xFFFFu ||
          d.nvmVer != '0');
    if (d.family == PROG_UPDI_FAMILY_TINYAVR ||
        d.family == PROG_UPDI_FAMILY_MEGAAVR) {
      CHECK_EQ((int)d.nvmVer, '0');
    }
    if (d.hvupdi == 0) CHECK(d.family == PROG_UPDI_FAMILY_TINYAVR);
    for (uint16_t j = i + 1; j < n; j++) {
      ProgUpdiDevice e;
      CHECK(progDbGetUpdi(j, &e));
      CHECK(!(d.sig[1] == e.sig[1] && d.sig[2] == e.sig[2]));
    }
  }
}

TEST_CASE(prog_db_debugwire_integrity_and_uniqueness) {
  const uint16_t n = progDbDebugWireCount();
  for (uint16_t i = 0; i < n; i++) {
    ProgDebugWireDevice d;
    CHECK(progDbGetDebugWire(i, &d));
    CHECK_EQ((int)d.sig[0], 0x1E);
    CHECK((d.flags & (uint8_t)~PROG_DW_FLAG_DWDR_PROBE) == 0);
    CHECK(isPow2(d.flashPage) && d.flashPage >= 2 && d.flashPage <= 256);
    CHECK(isPow2(d.flashSize) && d.flashSize >= 512);
    CHECK(d.flashPage <= d.flashSize);
    CHECK(isPow2(d.eepPage) && d.eepPage <= 256);
    CHECK(d.eepMode <= 2);
    CHECK(d.dwdrAddr != 0 && d.dwdrAddr <= 0x3F);
    CHECK(d.dwdrAltAddr == 0 || (d.dwdrAltAddr <= 0x3F &&
                                 d.dwdrAltAddr != d.dwdrAddr));
    CHECK((d.dwdrAltAddr != 0) ==
          ((d.flags & PROG_DW_FLAG_DWDR_PROBE) != 0));
    CHECK(d.spmcsrAddr != 0 && d.spmcsrAddr <= 0x3F);
    CHECK(d.eearlAddr != 0 && d.eearlAddr <= 0x3F);
    CHECK(d.eearhAddr <= 0x3F);
    CHECK(d.eecrAddr != 0 && d.eecrAddr <= 0x3F);
    CHECK(d.eedrAddr != 0 && d.eedrAddr <= 0x3F);
    CHECK(d.rampzAddr <= 0x3F);
    CHECK_EQ((int)d.spmPc,
             (int)((d.flashSize / 2u) - (d.flashPage / 2u)) & 0xFFFF);
    CHECK((uint32_t)d.spmPc + (uint32_t)(d.flashPage / 2u) <=
          d.flashSize / 2u);
    for (uint16_t j = i + 1; j < n; j++) {
      ProgDebugWireDevice e;
      CHECK(progDbGetDebugWire(j, &e));
      CHECK(!(d.sig[1] == e.sig[1] && d.sig[2] == e.sig[2]));
    }
  }
}

TEST_CASE(prog_db_known_xmega_entries) {
  ProgXmegaDevice d;
  CHECK(findXmegaSig(0x1E, 0x97, 0x4C, &d));
  CHECK_EQ(std::string(d.name), std::string("ATxmega128A1"));
  CHECK_EQ((int)d.flags, (int)(PROG_XMEGA_FLAG_PDI | PROG_XMEGA_FLAG_JTAG));
  // Real BSDL IDCODE_REGISTER part number (bits 27:12 = DEVID1:DEVID2):
  // ATXMEGA128A1 IDCODE 0xX974C03F -> 0x974C (not byte-swapped).
  CHECK_EQ((int)d.jtagPart, 0x974C);
  CHECK_EQ(d.nvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)d.eepPageSize, 32);
  CHECK_EQ((int)d.flashPageSize, 512);
  CHECK_EQ(d.appBase, (uint32_t)0x00800000);
  CHECK_EQ(d.appSize, (uint32_t)0x00020000);
  CHECK_EQ(d.bootBase, (uint32_t)0x00820000);
  CHECK_EQ(d.bootSize, (uint32_t)0x00002000);
  CHECK_EQ(d.eepBase, (uint32_t)0x008C0000);
  CHECK_EQ(d.eepSize, (uint32_t)0x00000800);
  CHECK_EQ(d.userBase, (uint32_t)0x008E0400);
  CHECK_EQ(d.userSize, (uint32_t)0x00000200);
  CHECK_EQ(d.fuseBase, (uint32_t)0x008F0020);
  CHECK_EQ(d.lockBase, (uint32_t)0x008F0027);
  CHECK_EQ(d.calibBase, (uint32_t)0x008E0200);
  uint16_t idx = 0;
  CHECK(progDbFindXmegaByJtagPart(0x974C, &idx));
  ProgXmegaDevice jd;
  CHECK(progDbGetXmega(idx, &jd));
  CHECK_EQ(std::string(jd.name), std::string("ATxmega128A1"));
  CHECK(!progDbFindXmegaByJtagPart(0x4C97, &idx));
  // Additional literal BSDL IDCODE part numbers.
  CHECK(findXmegaSig(0x1E, 0x96, 0x4E, &d));
  CHECK_EQ(std::string(d.name), std::string("ATxmega64A1"));
  CHECK_EQ((int)d.jtagPart, 0x964E);
  CHECK(findXmegaSig(0x1E, 0x97, 0x42, &d));
  CHECK_EQ((int)d.jtagPart, 0x9742);
  CHECK(findXmegaSig(0x1E, 0x97, 0x41, &d));
  CHECK_EQ(std::string(d.name), std::string("ATxmega128A1revD"));
  CHECK_EQ((int)d.jtagPart, 0x9741);
  CHECK(findXmegaSig(0x1E, 0x98, 0x42, &d));
  CHECK_EQ((int)d.jtagPart, 0x9842);
  CHECK(findXmegaSig(0x1E, 0x94, 0x45, &d));
  CHECK_EQ(std::string(d.name), std::string("ATxmega16E5"));
  CHECK_EQ((int)d.flashPageSize, 128);
  CHECK_EQ(d.bootBase, (uint32_t)0x00804000);
  CHECK_EQ((int)(d.flags & PROG_XMEGA_FLAG_JTAG), 0);
}

TEST_CASE(prog_db_known_updi_entries) {
  ProgUpdiDevice d;
  CHECK(findUpdiSig(0x1E, 0x94, 0x2A, &d));
  CHECK_EQ(std::string(d.name), std::string("ATtiny1624"));
  CHECK_EQ((int)d.family, (int)PROG_UPDI_FAMILY_TINYAVR);
  CHECK_EQ((int)d.nvmVer, (int)'0');
  CHECK_EQ(d.flashBase, (uint32_t)0x8000);
  CHECK_EQ(d.flashSize, (uint32_t)0x4000);
  CHECK_EQ((int)d.flashPage, 64);
  CHECK_EQ(d.appBase, (uint32_t)0x8000);
  CHECK_EQ(d.appSize, (uint32_t)0x3F00);
  CHECK_EQ(d.bootBase, (uint32_t)0xBF00);
  CHECK_EQ(d.bootSize, (uint32_t)0x0100);
  CHECK_EQ(d.eepBase, (uint32_t)0x1400);
  CHECK_EQ(d.eepSize, (uint32_t)0x0100);
  CHECK_EQ((int)d.eepPage, 32);
  CHECK_EQ(d.userBase, (uint32_t)0x1300);
  CHECK_EQ(d.userSize, (uint32_t)0x0020);
  CHECK_EQ((int)d.userPage, 32);
  CHECK_EQ(d.sigBase, (uint32_t)0x1100);

  CHECK(findUpdiSig(0x1E, 0x96, 0x51, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega4809"));
  CHECK_EQ((int)d.family, (int)PROG_UPDI_FAMILY_MEGAAVR);
  CHECK_EQ((int)d.nvmVer, (int)'0');
  CHECK_EQ((int)d.flashPage, 128);
  CHECK_EQ((int)d.eepPage, 64);

  CHECK(findUpdiSig(0x1E, 0x97, 0x08, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR128DA48"));
  CHECK_EQ((int)d.family, (int)PROG_UPDI_FAMILY_AVR);
  CHECK_EQ((int)d.nvmVer, (int)'2');
  CHECK_EQ(d.flashBase, (uint32_t)0x00800000);
  CHECK_EQ(d.flashSize, (uint32_t)0x00020000);
  CHECK_EQ((int)d.flashPage, 512);
  CHECK_EQ(d.bootBase, (uint32_t)0x0081FE00);
  CHECK_EQ(d.bootSize, (uint32_t)0x00000200);
  CHECK_EQ((int)d.eepPage, 1);  // byte-granular EEPROM (avrdude page_size unset)
  CHECK_EQ(d.userBase, (uint32_t)0x1080);
  CHECK_EQ(d.userSize, (uint32_t)0x0020);

  CHECK(findUpdiSig(0x1E, 0x96, 0x1A, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR64DD32"));
  CHECK_EQ((int)d.nvmVer, (int)'2');
  CHECK(findUpdiSig(0x1E, 0x96, 0x21, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR64DU32"));
  CHECK_EQ((int)d.nvmVer, (int)'4');
  CHECK(findUpdiSig(0x1E, 0x96, 0x1E, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR64EA48"));
  CHECK_EQ((int)d.nvmVer, (int)'3');
  CHECK(findUpdiSig(0x1E, 0x94, 0x49, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR16EB14"));
  CHECK_EQ((int)d.nvmVer, (int)'5');
  CHECK(findUpdiSig(0x1E, 0x95, 0x58, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR32LA32"));
  CHECK_EQ((int)d.nvmVer, (int)'5');
  CHECK(findUpdiSig(0x1E, 0x95, 0x53, &d));
  CHECK_EQ(std::string(d.name), std::string("AVR32SD28"));
  CHECK_EQ((int)d.nvmVer, (int)'6');
}

TEST_CASE(prog_db_known_debugwire_entries) {
  ProgDebugWireDevice d;
  CHECK(findDwSig(0x1E, 0x95, 0x0F, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega328P"));
  CHECK_EQ((int)d.flashPage, 128);
  CHECK_EQ(d.flashSize, (uint32_t)0x8000);
  CHECK_EQ((int)d.eepSize, 1024);
  CHECK_EQ((int)d.eepPage, 4);
  CHECK_EQ((int)d.dwdrAddr, 0x31);
  CHECK_EQ((int)d.dwdrAltAddr, 0);
  CHECK_EQ((int)d.spmcsrAddr, 0x37);
  CHECK_EQ((int)d.eearhAddr, 0x22);
  CHECK_EQ((int)d.eearlAddr, 0x21);
  CHECK_EQ((int)d.eecrAddr, 0x1F);
  CHECK_EQ((int)d.eedrAddr, 0x20);
  CHECK_EQ((int)d.rampzAddr, 0);
  CHECK_EQ((int)d.spmPc, 0x3FC0);

  CHECK(findDwSig(0x1E, 0x90, 0x07, &d));
  CHECK_EQ(std::string(d.name), std::string("ATtiny13"));
  CHECK_EQ((int)d.flashPage, 32);
  CHECK_EQ((int)d.dwdrAddr, 0x2E);
  CHECK_EQ((int)d.eearhAddr, 0);
  CHECK_EQ((int)d.eearlAddr, 0x1E);
  CHECK_EQ((int)d.eecrAddr, 0x1C);
  CHECK_EQ((int)d.eedrAddr, 0x1D);
  CHECK_EQ((int)d.spmPc, 0x1F0);

  CHECK(findDwSig(0x1E, 0x91, 0x08, &d));
  CHECK_EQ((int)d.dwdrAddr, 0x22);
  CHECK(findDwSig(0x1E, 0x91, 0x0C, &d));
  CHECK_EQ((int)d.dwdrAddr, 0x20);
  CHECK(findDwSig(0x1E, 0x91, 0x0B, &d));
  CHECK_EQ((int)d.dwdrAddr, 0x27);
  CHECK(findDwSig(0x1E, 0x94, 0x87, &d));
  CHECK_EQ((int)d.dwdrAddr, 0x31);

  // ATtiny2313 and ATtiny2313A share 1E 91 0A but use DWDR 0x1F vs 0x27:
  // the entry carries both and the PROBE flag.
  CHECK(findDwSig(0x1E, 0x91, 0x0A, &d));
  CHECK_EQ(std::string(d.name), std::string("ATtiny2313"));
  CHECK_EQ((int)d.dwdrAddr, 0x1F);
  CHECK_EQ((int)d.dwdrAltAddr, 0x27);
  CHECK((d.flags & PROG_DW_FLAG_DWDR_PROBE) != 0);
}

TEST_CASE(prog_db_jtag_integrity_and_uniqueness) {
  const uint16_t n = progDbJtagCount();
  CHECK_EQ((int)n, 55);
  int revCounts[5] = {0, 0, 0, 0, 0};
  for (uint16_t i = 0; i < n; i++) {
    ProgJtagDevice d;
    CHECK(progDbGetJtag(i, &d));
    CHECK((d.flags & (uint8_t)~0x07u) == 0);
    CHECK((d.flags & PROG_JTAG_FLAG_OCD) != 0);
    CHECK_EQ((int)d.jtagPart, ((int)d.sig[1] << 8) | (int)d.sig[2]);
    CHECK(d.pageMode == 1 || d.pageMode == 2);
    CHECK(d.ocdRev >= 1 && d.ocdRev <= 4);
    revCounts[d.ocdRev]++;
    CHECK(isPow2(d.flashPage) && d.flashPage <= 256);
    CHECK(d.flashSize >= 512 && (d.flashSize % d.flashPage) == 0);
    CHECK(isPow2(d.eepPage) && d.eepPage <= 256);
    CHECK(d.eepSize > 0);
    CHECK(d.ocdrAddr >= 1 && d.ocdrAddr <= 0x3F);
    CHECK_EQ((int)d.sregAddr, 0x3F);
    CHECK_EQ((int)d.splAddr, 0x3D);
    CHECK_EQ((int)d.sphAddr, 0x3E);
    CHECK((d.spmcsrAddr == 0) != (d.spmcsrData == 0));
    CHECK(d.spmcsrAddr <= 0x3F);
    CHECK(d.spmcsrData == 0 || (d.spmcsrData >= 0x60 && d.spmcsrData <= 0xFF));
    CHECK(d.rampzAddr <= 0x3F);
    if (d.flashSize > 0x10000) CHECK(d.rampzAddr != 0);
    CHECK(d.eearhAddr >= 1 && d.eearhAddr <= 0x3F);
    CHECK(d.eearlAddr >= 1 && d.eearlAddr <= 0x3F);
    CHECK(d.eecrAddr >= 1 && d.eecrAddr <= 0x3F);
    CHECK(d.eedrAddr >= 1 && d.eedrAddr <= 0x3F);
    if (d.flags & PROG_JTAG_FLAG_FLASH_GT_64K_WORDS) {
      CHECK(d.flashSize > 0x20000);
      CHECK_EQ((int)d.spmPc, 0);
    } else {
      CHECK(d.flashSize <= 0x20000);
      const uint16_t exp = (uint16_t)((d.flashSize / 2) - (d.flashPage / 2));
      CHECK_EQ((int)d.spmPc, (int)exp);
    }
    CHECK(d.bsIrBits >= 1 && d.bsIrBits <= 32);
    CHECK((d.bsOpcodeValid & (uint8_t)~0x3Fu) == 0);
    for (uint8_t c = 0; c < 6; c++) {
      if (d.bsOpcodeValid & (1u << c)) {
        CHECK(d.bsOpcode[c] < (1u << d.bsIrBits));
      }
    }
    CHECK(d.bsBsrBits <= 1024);
    if (d.flags & PROG_JTAG_FLAG_BSDL) {
      CHECK(d.bsBsrBits > 0);
    } else {
      CHECK_EQ((int)d.bsBsrBits, 0);
    }
    for (uint16_t j = i + 1; j < n; j++) {
      ProgJtagDevice e;
      CHECK(progDbGetJtag(j, &e));
      CHECK(!(d.sig[1] == e.sig[1] && d.sig[2] == e.sig[2]));
      CHECK(d.jtagPart != e.jtagPart);
    }
  }
  CHECK_EQ(revCounts[1], 1);
  CHECK_EQ(revCounts[2], 6);
  CHECK_EQ(revCounts[3], 44);
  CHECK_EQ(revCounts[4], 4);
}

TEST_CASE(prog_db_known_jtag_entries) {
  ProgJtagDevice d;
  // ATmega128: virtual page mode, 205-bit BSDL chain, extended SPMCSR.
  CHECK(findJtagSig(0x1E, 0x97, 0x02, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega128"));
  CHECK_EQ((int)d.jtagPart, 0x9702);
  CHECK_EQ((int)d.ocdRev, 1);
  CHECK_EQ((int)d.flashPage, 256);
  CHECK_EQ((int)d.pageMode, 1);
  CHECK_EQ((int)d.eepPage, 8);
  CHECK_EQ((int)d.ocdrAddr, 0x22);
  CHECK_EQ((int)d.spmcsrAddr, 0);
  CHECK_EQ((int)d.spmcsrData, 0x68);
  CHECK_EQ((int)d.rampzAddr, 0x3B);
  CHECK_EQ((int)d.spmPc, 0xFF80);
  CHECK_EQ((int)d.eearhAddr, 0x1F);
  CHECK_EQ((int)d.eearlAddr, 0x1E);
  CHECK_EQ((int)d.eecrAddr, 0x1C);
  CHECK_EQ((int)d.eedrAddr, 0x1D);
  CHECK_EQ((int)d.bsBsrBits, 205);
  CHECK_EQ((int)d.bsIrBits, 4);
  CHECK_EQ((int)d.bsOpcodeValid, 0x2F);
  CHECK_EQ((int)d.bsOpcode[0], 0x0);
  CHECK_EQ((int)d.bsOpcode[1], 0x1);
  CHECK_EQ((int)d.bsOpcode[2], 0x2);
  CHECK_EQ((int)d.bsOpcode[3], 0xF);
  CHECK_EQ((int)d.bsOpcode[5], 0xC);

  // ATmega64/64A: rev2 OCD, shared signature.
  CHECK(findJtagSig(0x1E, 0x96, 0x02, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega64"));
  CHECK_EQ((int)d.ocdRev, 2);

  // ATmega16U4/32U4: FDBR page mode, rev3 OCD, 89-bit chain (no BSDL file).
  CHECK(findJtagPart(0x9488, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega16U4"));
  CHECK_EQ((int)d.ocdRev, 3);
  CHECK_EQ((int)d.flashPage, 128);
  CHECK_EQ((int)d.pageMode, 2);
  CHECK_EQ((int)d.bsBsrBits, 89);
  CHECK_EQ((int)d.spmcsrAddr, 0x37);
  CHECK_EQ((int)d.spmcsrData, 0);
  CHECK_EQ((int)d.rampzAddr, 0);

  // ATmega324PB: virtual page mode, 59-bit chain.
  CHECK(findJtagPart(0x9517, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega324PB"));
  CHECK_EQ((int)d.pageMode, 1);
  CHECK_EQ((int)d.bsBsrBits, 59);
  CHECK_EQ((int)d.eepPage, 4);

  // ATmega406: JTAG programming/OCD tabulated, but no published BSDL/BSR.
  CHECK(findJtagPart(0x9507, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega406"));
  CHECK_EQ((int)d.bsBsrBits, 0);
  CHECK((d.flags & PROG_JTAG_FLAG_BSDL) == 0);
  CHECK_EQ((int)d.pageMode, 2);
  CHECK_EQ((int)d.flashPage, 128);
  CHECK_EQ((int)d.spmPc, 0x4FC0);

  // ATmega2560/256RFR2: >64K words; 16-bit PC cannot reach top page.
  CHECK(findJtagPart(0x9801, &d));
  CHECK_EQ(std::string(d.name), std::string("ATmega2560"));
  CHECK_EQ((int)d.ocdRev, 4);
  CHECK((d.flags & PROG_JTAG_FLAG_FLASH_GT_64K_WORDS) != 0);
  CHECK_EQ((int)d.spmPc, 0);
  CHECK_EQ((int)d.bsBsrBits, 165);
  CHECK_EQ((int)d.rampzAddr, 0x3B);
}

TEST_CASE(prog_db_apply_precedence_direct) {
  Session s;
  sessionInitDefaults(s);
  uint16_t idx = 0;
  CHECK(progDbFindDebugWireBySignature(0x1E, 0x95, 0x0F, &idx));
  s.xprogParamOverrides = XPRG_OVR_DW_DWDR_ADDR | XPRG_OVR_FLPAGESIZE;
  s.dwDwdrAddr = 0x2A;
  s.xprogFlashPageSize = 16;
  CHECK(progDbApplyDebugWire(s, idx));
  CHECK_EQ((int)s.dwDwdrAddr, 0x2A);          // host override kept
  CHECK_EQ((int)s.xprogFlashPageSize, 16);    // host override kept
  CHECK_EQ((int)s.dwSpmcsrAddr, 0x37);        // table fills others
  CHECK_EQ((int)s.dwEepRegs[1], 0x21);
  CHECK_EQ((int)s.dwSpmPc, 0x3FC0);
  CHECK_EQ((int)s.xprogDevKind, (int)PROG_DEV_KIND_DEBUGWIRE);
  CHECK_EQ((int)s.xprogDevIndex, idx);

  Session u;
  sessionInitDefaults(u);
  uint16_t uidx = 0;
  CHECK(progDbFindUpdiBySignature(0x1E, 0x94, 0x2A, &uidx));
  u.xprogParamOverrides = XPRG_OVR_UPDI_APP_SIZE | XPRG_OVR_FLPAGESIZE;
  u.xprogUpdiAppSize = 128;
  u.xprogFlashPageSize = 512;
  CHECK(progDbApplyUpdi(u, uidx));
  CHECK_EQ(u.xprogUpdiAppSize, (uint32_t)128);
  CHECK_EQ((int)u.xprogFlashPageSize, 512);
  CHECK_EQ(u.xprogUpdiAppBase, (uint32_t)0x8000);
  CHECK_EQ(u.xprogUpdiBootBase, (uint32_t)0xBF00);
  CHECK_EQ((int)u.xprogEepPageSize, 32);
  CHECK_EQ((int)u.xprogDevKind, (int)PROG_DEV_KIND_UPDI);

  Session j;
  sessionInitDefaults(j);
  uint16_t jidx = 0;
  CHECK(progDbFindJtagByPart(0x9702, &jidx));
  j.xprogParamOverrides = XPRG_OVR_JTAG_OCDR_ADDR |
                          XPRG_OVR_JTAG_BSDL_BSR_LEN |
                          XPRG_OVR_JTAG_PAGESIZE |
                          XPRG_OVR_JTAG_BSDL_OPCODE(4) |
                          XPRG_OVR_JTAG_OCD_REVISION;
  j.jtagOcdOcdrAddr = 0x31;
  j.jtagBsBsrBits = 64;
  j.xprogJtagPageSize = 64;
  j.jtagBsOpcode[4] = 0x8;
  j.jtagBsOpcodeValid = 0x3F;
  j.jtagOcdRevision = 3;
  CHECK(progDbApplyJtag(j, jidx));
  CHECK_EQ((int)j.jtagOcdOcdrAddr, 0x31);     // host override kept
  CHECK_EQ((int)j.jtagBsBsrBits, 64);         // host override kept
  CHECK_EQ((int)j.xprogJtagPageSize, 64);     // host override kept
  CHECK_EQ((int)j.jtagBsOpcode[4], 0x8);      // host USERCODE kept
  CHECK_EQ((int)j.jtagOcdRevision, 3);        // host revision override kept
  CHECK_EQ((int)j.jtagOcdSregAddr, 0x3F);     // table fills others
  CHECK_EQ((int)j.jtagOcdSpmcsrAddr, 0);      // ATmega128 extended SPMCSR
  CHECK_EQ((int)j.jtagOcdSpmcsrData, 0x68);
  CHECK_EQ((int)j.jtagOcdEepRegs[0], 0x1F);
  CHECK_EQ((int)j.jtagOcdSpmPc, 0xFF80);
  CHECK_EQ((int)j.jtagBsIrBits, 4);
  CHECK_EQ((int)j.jtagBsOpcodeValid, 0x2F | 0x10);
  CHECK_EQ((int)j.xprogJtagPageMode, 1);
  CHECK_EQ((int)j.xprogDevKind, (int)PROG_DEV_KIND_JTAG);
  CHECK_EQ((int)j.xprogDevIndex, (int)jidx);

  // Without a host revision override the table rev4 value is applied.
  Session jr;
  sessionInitDefaults(jr);
  uint16_t jridx = 0;
  CHECK(progDbFindJtagByPart(0x9801, &jridx));
  CHECK(progDbApplyJtag(jr, jridx));
  CHECK_EQ((int)jr.jtagOcdRevision, 4);
}
