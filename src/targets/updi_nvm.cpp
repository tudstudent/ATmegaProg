/*
  updi_nvm.cpp
  part of ATmegaProg-fixture

  UPDI NVMCTRL engine (SIB NVM versions 0, 2, 3, 4, 5, 6). Command values,
  register offsets, page/key protocols and erase orderings follow Microchip
  UPDI documentation and avrdude serialupdi/updi_nvm_v*.c behavior; this is
  an independent compact HAL implementation with bounded polling.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "updi.h"
#include "updi_nvm.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

namespace {

// UPDI CS / ASI registers (LDCS/STCS).
const uint8_t kRegKeyStatus = 0x07;
const uint8_t kRegResetReq = 0x08;
const uint8_t kRegSysStatus = 0x0B;
const uint8_t kKeyBitChipErase = (1u << 3);
const uint8_t kKeyBitNvmProg = (1u << 4);
const uint8_t kSysLock = (1u << 0);
const uint8_t kSysNvmProg = (1u << 3);
const uint8_t kSysRstSys = (1u << 5);
const uint8_t kResetReqValue = 0x59;
const uint8_t kUpdiCtrlBDisable = (1u << 2) | (1u << 3);  // UPDIDIS|CCDETDIS

const uint8_t kKeyNvm[8] = {'N', 'V', 'M', 'P', 'r', 'o', 'g', ' '};
const uint8_t kKeyChipEraseBytes[8] = {'N', 'V', 'M', 'E', 'r', 'a', 's', 'e'};

// Bounded polling limits.
const uint16_t kSysPollLimit = 1200;
const uint16_t kNvmPollLimit = 500;
const uint32_t kNvmTimeoutMs = 200;
const uint16_t kUnlockTimeoutMs = 100;
const uint16_t kNvmProgTimeoutMs = 500;
const uint16_t kChipEraseUnlockTimeoutMs = 500;

bool isAddr24(const Session& s) {
  return (s.xprogUpdiFlags & XPROG_UPDI_FLAG_ADDR24) != 0;
}

uint8_t nvmStatusOffset(char v) {
  if (v == '0' || v == '2') return 0x02;
  if (v == '6') return 0x07;
  return 0x06;  // v3/v5
}

uint8_t nvmErrMask(char v) {
  if (v == '0') return 0x04;
  if (v == '2') return 0x30;
  return 0x70;  // v3/v4/v5/v6
}

uint32_t nvmRegAddr(const Session& s, uint8_t off) {
  return (uint32_t)s.xprogUpdiNvmBase + off;
}

bool addrFits(const Session& s, uint32_t addr, uint32_t len) {
  if (!isAddr24(s)) {
    if (addr > 0xFFFFu) return false;
    return len <= 0x10000u - addr;
  }
  if (addr >= 0x1000000u) return false;
  return len <= 0x1000000u - addr;
}

// Host-supplied section geometry must be non-empty and fit the active 16/24-
// bit datalink. Overflow-safe: rejects bases at/above the limit before any
// subtraction, so base+size wrapping cannot pass.
bool geometryFits(const Session& s, uint32_t base, uint32_t size) {
  if (size == 0) return false;
  return addrFits(s, base, size);
}

// Section erase steps over full flash pages; accept the real UPDI-family page
// sizes (tinyAVR 64, megaAVR 0 128, AVR-Dx 512 bytes; power-of-two 2..512).
bool flashPageSizeValid(uint16_t ps) {
  return ps >= 2 && ps <= 512 && (ps & (uint16_t)(ps - 1)) == 0;
}

uint8_t resetApply(Session& s) {
  updiStcs(s, kRegResetReq, kResetReqValue);
  return XPRG_ERR_OK;
}
uint8_t resetRelease(Session& s) {
  updiStcs(s, kRegResetReq, 0x00);
  return XPRG_ERR_OK;
}

uint8_t waitSysBit(Session& s, uint8_t mask, bool wantSet, uint16_t timeoutMs) {
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kSysPollLimit; i++) {
    uint8_t status = 0;
    const uint8_t err = updiLdcs(s, kRegSysStatus, status);
    if (err != XPRG_ERR_OK) return err;
    if (((status & mask) != 0) == wantSet) return XPRG_ERR_OK;
    if ((uint32_t)(halMillis() - start) >= timeoutMs) return XPRG_ERR_TIMEOUT;
  }
  return XPRG_ERR_TIMEOUT;
}

uint8_t nvmWaitReady(Session& s) {
  const char v = (char)s.xprogUpdiNvmVer;
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kNvmPollLimit; i++) {
    uint8_t status = 0;
    const uint8_t err =
        updiLd(s, nvmRegAddr(s, nvmStatusOffset(v)), status);
    if (err != XPRG_ERR_OK) return err;
    if ((status & nvmErrMask(v)) != 0) return XPRG_ERR_FAILED;
    if ((status & 0x03) == 0) return XPRG_ERR_OK;
    if ((uint32_t)(halMillis() - start) >= kNvmTimeoutMs) {
      return XPRG_ERR_TIMEOUT;
    }
  }
  return XPRG_ERR_TIMEOUT;
}

uint8_t nvmCmd(Session& s, uint8_t cmd) {
  return updiSt(s, nvmRegAddr(s, 0x00), cmd);
}

uint8_t nvmClearCmd(Session& s) {
  if (s.xprogUpdiNvmVer == '0') return XPRG_ERR_OK;
  return nvmCmd(s, 0x00);
}

// Common page-buffer / word-oriented write flow. Page-buffer versions
// (v0/v3/v5) clear the buffer, load it, then execute the commit command;
// word-oriented versions (v2/v4/v6) execute a write command before streaming
// data directly. NOCMD is written afterwards for v2..v6.
uint8_t nvmWriteNvm(Session& s, uint32_t address, const uint8_t* data,
                    uint16_t len, bool useWords, bool pageBuffer,
                    uint8_t writeCmd, uint8_t clearCmd, uint8_t commitCmd,
                    bool doClear, bool doCommit) {
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  if (pageBuffer) {
    if (doClear) {
      err = nvmCmd(s, clearCmd);
      if (err != XPRG_ERR_OK) return err;
      err = nvmWaitReady(s);
      if (err != XPRG_ERR_OK) return err;
    }
    err = useWords ? updiWriteDataWords(s, address, data, len)
                   : updiWriteData(s, address, data, len);
    if (err != XPRG_ERR_OK) return err;
    if (!doCommit) return XPRG_ERR_OK;
    err = nvmCmd(s, commitCmd);
    if (err != XPRG_ERR_OK) return err;
    err = nvmWaitReady(s);
    if (err != XPRG_ERR_OK) return err;
  } else {
    err = nvmCmd(s, writeCmd);
    if (err != XPRG_ERR_OK) return err;
    err = useWords ? updiWriteDataWords(s, address, data, len)
                   : updiWriteData(s, address, data, len);
    if (err != XPRG_ERR_OK) return err;
    err = nvmWaitReady(s);
    if (err != XPRG_ERR_OK) return err;
  }
  return nvmClearCmd(s);
}

uint8_t nvmWriteFlash(Session& s, uint8_t writeMode, uint32_t address,
                      const uint8_t* data, uint16_t len) {
  const char v = (char)s.xprogUpdiNvmVer;
  if (len == 0 || (len & 1) != 0) return XPRG_ERR_FAILED;
  if (v == '0' || v == '3' || v == '5') {
    // AVR-Dx-class flash pages can be larger than the 256-byte XPROG
    // transfer limit; avrdude sends them as consecutive 256-byte WRITE_MEM
    // chunks. Clear the page buffer only on the first chunk and commit only
    // when the chunk reaches the end of the flash page.
    const uint16_t ps = s.xprogFlashPageSize;
    bool first = true;
    bool last = true;
    if (ps > 256 && len == 256) {
      const uint16_t offset = (uint16_t)(address & (uint32_t)(ps - 1));
      first = (offset == 0);
      last = ((uint32_t)offset + len >= ps);
    }
    if (v == '0') {
      const uint8_t commit =
          (writeMode & XPRG_WRITE_MODE_ERASE) ? 0x03 : 0x01;
      return nvmWriteNvm(s, address, data, len, true, true, 0x01, 0x04,
                         commit, first, last);
    }
    const uint8_t commit =
        (writeMode & XPRG_WRITE_MODE_ERASE) ? 0x05 : 0x04;
    return nvmWriteNvm(s, address, data, len, true, true, 0x04, 0x0F,
                       commit, first, last);
  }
  // v2/v4/v6: direct word-oriented FLASH_WRITE 0x02.
  return nvmWriteNvm(s, address, data, len, true, false, 0x02, 0x00, 0x00,
                     true, true);
}

uint8_t nvmWriteEeprom(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len) {
  const char v = (char)s.xprogUpdiNvmVer;
  if (v == '0') {
    return nvmWriteNvm(s, address, data, len, false, true, 0x03, 0x04, 0x03,
                       true, true);
  }
  if (v == '3' || v == '5') {
    return nvmWriteNvm(s, address, data, len, false, true, 0x15, 0x0F, 0x15,
                       true, true);
  }
  // v2/v4/v6: EEPROM_ERASE_WRITE 0x13 direct byte stream.
  return nvmWriteNvm(s, address, data, len, false, false, 0x13, 0x00, 0x00,
                     true, true);
}

uint8_t nvmWriteUserRow(Session& s, uint32_t address, const uint8_t* data,
                        uint16_t len) {
  const char v = (char)s.xprogUpdiNvmVer;
  if (v == '0') return nvmWriteEeprom(s, address, data, len);
  if (v == '3' || v == '5') {
    if ((len & 1) != 0) return XPRG_ERR_FAILED;
    return nvmWriteNvm(s, address, data, len, true, true, 0x04, 0x0F, 0x04,
                       true, true);
  }
  // v2/v4/v6 user row implemented as flash with byte access (FLASH_WRITE).
  return nvmWriteNvm(s, address, data, len, false, false, 0x02, 0x00, 0x00,
                     true, true);
}

uint8_t nvmWriteFuse(Session& s, uint32_t address, uint8_t value) {
  const char v = (char)s.xprogUpdiNvmVer;
  if (v == '0') {
    uint8_t err = nvmWaitReady(s);
    if (err != XPRG_ERR_OK) return err;
    const uint32_t base = s.xprogUpdiNvmBase;
    err = updiSt(s, base + 0x08, (uint8_t)(address & 0xFF));
    if (err != XPRG_ERR_OK) return err;
    err = updiSt(s, base + 0x09, (uint8_t)((address >> 8) & 0xFF));
    if (err != XPRG_ERR_OK) return err;
    err = updiSt(s, base + 0x06, value);
    if (err != XPRG_ERR_OK) return err;
    err = nvmCmd(s, 0x07);  // WRITE_FUSE
    if (err != XPRG_ERR_OK) return err;
    return nvmWaitReady(s);
  }
  uint8_t b = value;
  return nvmWriteEeprom(s, address, &b, 1);
}

uint8_t nvmEraseFlashPage(Session& s, uint32_t address) {
  const char v = (char)s.xprogUpdiNvmVer;
  uint8_t ff = 0xFF;
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  const bool binary = (v == '2' || v == '4' || v == '6');
  if (binary) {
    err = nvmCmd(s, 0x08);
    if (err != XPRG_ERR_OK) return err;
    err = updiWriteData(s, address, &ff, 1);
    if (err != XPRG_ERR_OK) return err;
  } else {
    err = updiWriteData(s, address, &ff, 1);
    if (err != XPRG_ERR_OK) return err;
    err = nvmCmd(s, v == '0' ? 0x02 : 0x08);
    if (err != XPRG_ERR_OK) return err;
  }
  err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  return nvmClearCmd(s);
}

// Emulated APP/BOOT section erase: normal UPDI NVM page erase per flash page
// in ascending address order; stops at the first error.
uint8_t eraseFlashSection(Session& s, uint32_t base, uint32_t size) {
  const uint16_t ps = s.xprogFlashPageSize;
  if (!flashPageSizeValid(ps)) return XPRG_ERR_FAILED;
  if (!geometryFits(s, base, size)) return XPRG_ERR_FAILED;
  if ((base % ps) != 0 || (size % ps) != 0) return XPRG_ERR_FAILED;
  const uint32_t end = base + size;
  for (uint32_t addr = base; addr < end; addr += ps) {
    const uint8_t err = nvmEraseFlashPage(s, addr);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t nvmEraseEeprom(Session& s) {
  const char v = (char)s.xprogUpdiNvmVer;
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  err = nvmCmd(s, v == '0' ? 0x06 : 0x30);
  if (err != XPRG_ERR_OK) return err;
  err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  return nvmClearCmd(s);
}

uint8_t nvmChipErase(Session& s) {
  const char v = (char)s.xprogUpdiNvmVer;
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  err = nvmCmd(s, v == '0' ? 0x05 : 0x20);
  if (err != XPRG_ERR_OK) return err;
  err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  if (v != '0') {
    err = nvmCmd(s, 0x00);
    if (err != XPRG_ERR_OK) return err;
  }
  if (v == '3' || v == '5') {
    err = nvmCmd(s, 0x1F);  // EEPROM_PAGE_BUFFER_CLEAR after chip erase
    if (err != XPRG_ERR_OK) return err;
    err = nvmWaitReady(s);
    if (err != XPRG_ERR_OK) return err;
    err = nvmCmd(s, 0x00);
  }
  return err;
}

uint8_t nvmEraseEepromPage(Session& s, uint32_t address) {
  const uint16_t ps = s.xprogEepPageSize;
  if (ps == 0 || ps > 256) return XPRG_ERR_FAILED;
  const char v = (char)s.xprogUpdiNvmVer;
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  if (v == '3' || v == '5') {
    uint8_t ff = 0xFF;
    err = updiWriteData(s, address, &ff, 1);
    if (err != XPRG_ERR_OK) return err;
    err = nvmCmd(s, 0x17);  // EEPROM_PAGE_ERASE
    if (err != XPRG_ERR_OK) return err;
    err = nvmWaitReady(s);
    if (err != XPRG_ERR_OK) return err;
    return nvmClearCmd(s);
  }
  if (v == '0') {
    for (uint16_t i = 0; i < ps; i++) {
      err = updiSt(s, address + i, 0xFF);
      if (err != XPRG_ERR_OK) return err;
    }
    err = nvmCmd(s, 0x02);  // ERASE_PAGE
    if (err != XPRG_ERR_OK) return err;
    return nvmWaitReady(s);
  }
  // v2/v4/v6: EEPROM_ERASE_WRITE of 0xFF bytes erases the page.
  err = nvmCmd(s, 0x13);
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 0; i < ps; i++) {
    err = updiSt(s, address + i, 0xFF);
    if (err != XPRG_ERR_OK) return err;
  }
  err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  return nvmClearCmd(s);
}

uint8_t nvmEraseUserRow(Session& s, uint32_t address) {
  const char v = (char)s.xprogUpdiNvmVer;
  if (v != '0') return nvmEraseFlashPage(s, address);
  const uint16_t ps = s.xprogEepPageSize;
  if (ps == 0 || ps > 256) return XPRG_ERR_FAILED;
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 0; i < ps; i++) {
    err = updiSt(s, address + i, 0xFF);
    if (err != XPRG_ERR_OK) return err;
  }
  err = nvmCmd(s, 0x02);  // ERASE_PAGE
  if (err != XPRG_ERR_OK) return err;
  return nvmWaitReady(s);
}

// SIB byte 8..10 is the NVM field "<x>:<version>"; version is the byte after
// ':' (avrdude serialupdi_decode_sib / Microchip SIB format Figure 31-19).
uint8_t parseSibNvm(const uint8_t sib[32]) {
  for (uint8_t i = 8; i < 10; i++) {
    if (sib[i] != ':') continue;
    const uint8_t v = sib[i + 1];
    if (v == '0' || v == '2' || v == '3' || v == '4' || v == '5' ||
        v == '6') {
      return v;
    }
    return 0;
  }
  return 0;
}

void enterCleanup(Session& s) {
  s.progMode = STK_PROGMODE_NONE;
  s.xprogUpdiNvmVer = 0xFF;
  progDbClearSelection(s);
  s.xprogUpdiFlags &= ~XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER;
  updiPinsLeave();
  updiReleaseHv(s);
}

uint8_t chipEraseUnlock(Session& s) {
  updiWriteKey(s, kKeyChipEraseBytes);
  uint8_t keyStatus = 0;
  uint8_t err = updiLdcs(s, kRegKeyStatus, keyStatus);
  if (err != XPRG_ERR_OK) return err;
  if ((keyStatus & kKeyBitChipErase) == 0) return XPRG_ERR_FAILED;
  resetApply(s);
  resetRelease(s);
  err = waitSysBit(s, kSysLock, false, kChipEraseUnlockTimeoutMs);
  if (err == XPRG_ERR_TIMEOUT) return XPRG_ERR_LOCKED;
  if (err != XPRG_ERR_OK) return err;
  // UPDI link may need re-initialization after chip erase reset.
  return updiLinkInit(s);
}

uint8_t enterNvmProg(Session& s) {
  uint8_t status = 0;
  uint8_t err = updiLdcs(s, kRegSysStatus, status);
  if (err != XPRG_ERR_OK) return err;
  if ((status & kSysNvmProg) != 0) return XPRG_ERR_OK;

  resetApply(s);
  updiWriteKey(s, kKeyNvm);
  uint8_t keyStatus = 0;
  err = updiLdcs(s, kRegKeyStatus, keyStatus);
  if (err != XPRG_ERR_OK) return err;
  if ((keyStatus & kKeyBitNvmProg) == 0) return XPRG_ERR_FAILED;

  resetApply(s);
  resetRelease(s);
  err = waitSysBit(s, kSysLock, false, kUnlockTimeoutMs);
  if (err == XPRG_ERR_TIMEOUT) return XPRG_ERR_LOCKED;
  if (err != XPRG_ERR_OK) return err;
  err = waitSysBit(s, kSysNvmProg, true, kNvmProgTimeoutMs);
  if (err != XPRG_ERR_OK) return err;
  return XPRG_ERR_OK;
}

}  // namespace

uint8_t updiEnter(Session& s) {
  s.progMode = STK_PROGMODE_NONE;
  s.xprogUpdiNvmVer = 0xFF;
  progDbClearSelection(s);
  const bool chipEraseToEnter =
      (s.xprogUpdiFlags & XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER) != 0;
  const bool hvActivate =
      (s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_ACTIVATION) != 0;
  s.xprogUpdiFlags &= ~(XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER |
                        XPROG_UPDI_FLAG_12V_ACTIVATION);

  updiPinsEnter();
  if (hvActivate) {
    // Microchip UPDI 12 V override: after POR is released, pulse the
    // UPDI/RESET line to 12 V for 100 us..1 ms, then tri-state. UPDI stays
    // in reset until the line is driven low by the debugger (the BREAK /
    // enable sequence below). External HV-UPDI protection adapter required.
    s.xprogUpdiFlags |= XPROG_UPDI_FLAG_12V_USED;
    if (!frontendUpdiHvPulse(s.xprogUpdiHvPulseUs)) {
      enterCleanup(s);
      return XPRG_ERR_FAILED;
    }
    halDelayMs(1);  // line settle after 12 V pulse / tri-state
  }
  updiSendBreak(s);
  uint8_t err = updiLinkInit(s);
  if (err != XPRG_ERR_OK) {
    enterCleanup(s);
    return err;
  }

  uint8_t sys = 0;
  err = updiLdcs(s, kRegSysStatus, sys);
  if (err != XPRG_ERR_OK) {
    enterCleanup(s);
    return err;
  }
  if ((sys & kSysRstSys) != 0) {
    resetRelease(s);
    err = updiLdcs(s, kRegSysStatus, sys);
    if (err != XPRG_ERR_OK) {
      enterCleanup(s);
      return err;
    }
  }

  uint8_t sib[32];
  err = updiReadSib(s, sib);
  if (err != XPRG_ERR_OK) {
    enterCleanup(s);
    return err;
  }
  const uint8_t ver = parseSibNvm(sib);
  if (ver == 0) {
    enterCleanup(s);
    return XPRG_ERR_FAILED;
  }
  s.xprogUpdiNvmVer = ver;
  if (ver == '0') s.xprogUpdiFlags &= ~XPROG_UPDI_FLAG_ADDR24;
  else s.xprogUpdiFlags |= XPROG_UPDI_FLAG_ADDR24;

  err = updiLdcs(s, kRegSysStatus, sys);
  if (err != XPRG_ERR_OK) {
    enterCleanup(s);
    return err;
  }
  if ((sys & kSysLock) != 0) {
    if (!chipEraseToEnter) {
      enterCleanup(s);
      return XPRG_ERR_LOCKED;
    }
    err = chipEraseUnlock(s);
    if (err != XPRG_ERR_OK) {
      enterCleanup(s);
      return err;
    }
  }

  err = enterNvmProg(s);
  if (err != XPRG_ERR_OK) {
    enterCleanup(s);
    return err;
  }
  s.progMode = STK_PROGMODE_UPDI;
  // Read the 3-byte device signature. avrdude.conf places the signature at
  // data-space 0x1100 for tinyAVR/megaAVR/AVR-DA/DB/DD/EA (SIB NVM versions
  // '0', '2' and '3') and at 0x1080 for AVR-EB/DU/Lx/Sx (NVM '4'/'5'/'6';
  // see the family/part memory blocks and Microchip ATDF/memory maps). The
  // SIB NVM generation is already known from ENTER, so the right address is
  // selected before the signature read. A matching table row with the
  // expected NVM version auto-configures all per-device XPROG parameters
  // that the host did not explicitly override.
  const char verC = (char)s.xprogUpdiNvmVer;
  const uint32_t sigAddr =
      (verC == '0' || verC == '2' || verC == '3') ? 0x1100UL : 0x1080UL;
  uint8_t sig[3];
  if (updiReadData(s, sigAddr, sig, 3) == XPRG_ERR_OK) {
    uint16_t idx = 0;
    if (progDbFindUpdiBySignature(sig[0], sig[1], sig[2], &idx)) {
      ProgUpdiDevice dev;
      if (progDbGetUpdi(idx, &dev) &&
          dev.nvmVer == (uint8_t)s.xprogUpdiNvmVer) {
        progDbApplyUpdi(s, idx);
      }
    }
  }
  return XPRG_ERR_OK;
}

void updiLeave(Session& s) {
  const bool active = (s.progMode == STK_PROGMODE_UPDI);
  if (active) {
    resetApply(s);
    resetRelease(s);
    updiStcs(s, 0x03, kUpdiCtrlBDisable);  // CS CTRLB: UPDIDIS|CCDETDIS
    updiPinsLeave();
  }
  updiReleaseHv(s);
  s.progMode = STK_PROGMODE_NONE;
  s.xprogUpdiNvmVer = 0xFF;
  progDbClearSelection(s);
  s.xprogUpdiFlags &= ~(XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER |
                        XPROG_UPDI_FLAG_12V_ACTIVATION |
                        XPROG_UPDI_FLAG_ADDR24);
}

uint8_t updiCrc(Session& s, uint8_t crcType, uint8_t out[3]) {
  if (s.progMode != STK_PROGMODE_UPDI || s.xprogUpdiNvmVer == 0xFF) {
    return XPRG_ERR_FAILED;
  }
  uint32_t base = 0;
  uint32_t size = 0;
  switch (crcType) {
    case XPRG_CRC_APP:
      base = s.xprogUpdiAppBase;
      size = s.xprogUpdiAppSize;
      break;
    case XPRG_CRC_BOOT:
      base = s.xprogUpdiBootBase;
      size = s.xprogUpdiBootSize;
      break;
    case XPRG_CRC_FLASH:
      base = s.xprogUpdiFlashBase;
      size = s.xprogUpdiFlashSize;
      break;
    default:
      return XPRG_ERR_FAILED;  // strict: unknown CRC types are rejected
  }
  if (!geometryFits(s, base, size)) return XPRG_ERR_FAILED;
  // Wait for the controller (bounded, read-only status poll) so a busy/error
  // target propagates TIMEOUT/FAILED before any data-space read.
  uint8_t err = nvmWaitReady(s);
  if (err != XPRG_ERR_OK) return err;

  // CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, xorout 0
  // (check value for ASCII "123456789" is 0x29B1). Emulated in firmware via
  // ascending UPDI data-space reads; no NVM command/page-buffer writes.
  uint16_t crc = 0xFFFF;
  uint8_t buf[64];
  const uint32_t end = base + size;  // safe: geometryFits bounds the range
  uint32_t addr = base;
  while (addr < end) {
    const uint32_t left = end - addr;
    const uint16_t chunk =
        (left > (uint32_t)sizeof(buf)) ? (uint16_t)sizeof(buf)
                                       : (uint16_t)left;
    err = updiReadData(s, addr, buf, chunk);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < chunk; i++) {
      crc ^= (uint16_t)((uint16_t)buf[i] << 8);
      for (uint8_t bit = 0; bit < 8; bit++) {
        if ((crc & 0x8000u) != 0) {
          crc = (uint16_t)((crc << 1) ^ 0x1021u);
        } else {
          crc = (uint16_t)(crc << 1);
        }
      }
    }
    addr += chunk;
  }
  out[0] = 0x00;  // bits 23:16 (CRC is 16-bit)
  out[1] = (uint8_t)(crc & 0xFF);
  out[2] = (uint8_t)(crc >> 8);
  return XPRG_ERR_OK;
}

uint8_t updiErase(Session& s, uint8_t eraseType, uint32_t address) {
  if (s.progMode != STK_PROGMODE_UPDI || s.xprogUpdiNvmVer == 0xFF) {
    return XPRG_ERR_FAILED;
  }
  switch (eraseType) {
    case XPRG_ERASE_CHIP:
      return nvmChipErase(s);
    case XPRG_ERASE_APP:
      // Emulated from host-supplied geometry; request address is ignored.
      return eraseFlashSection(s, s.xprogUpdiAppBase, s.xprogUpdiAppSize);
    case XPRG_ERASE_BOOT:
      return eraseFlashSection(s, s.xprogUpdiBootBase, s.xprogUpdiBootSize);
    case XPRG_ERASE_APP_PAGE:
    case XPRG_ERASE_BOOT_PAGE:
      if (!addrFits(s, address, 1)) return XPRG_ERR_FAILED;
      return nvmEraseFlashPage(s, address);
    case XPRG_ERASE_EEPROM:
      return nvmEraseEeprom(s);
    case XPRG_ERASE_EEPROM_PAGE:
      if (s.xprogEepPageSize == 0 || s.xprogEepPageSize > 256 ||
          !addrFits(s, address, s.xprogEepPageSize)) {
        return XPRG_ERR_FAILED;
      }
      return nvmEraseEepromPage(s, address);
    case XPRG_ERASE_USERSIG:
      if (s.xprogUpdiNvmVer == '0' &&
          (s.xprogEepPageSize == 0 || s.xprogEepPageSize > 256)) {
        return XPRG_ERR_FAILED;
      }
      if (!addrFits(s, address, 1)) return XPRG_ERR_FAILED;
      return nvmEraseUserRow(s, address);
    case XPRG_ERASE_CONFIG:
      // UPDI NVMCTRL has no CONFIG section (CONFIG erase is TPI-only).
      return XPRG_ERR_FAILED;
    default:
      return XPRG_ERR_FAILED;
  }
}

uint8_t updiWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                        uint32_t address, const uint8_t* data,
                        uint16_t len) {
  if (s.progMode != STK_PROGMODE_UPDI || s.xprogUpdiNvmVer == 0xFF) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0 || len > 256) return XPRG_ERR_FAILED;
  const char v = (char)s.xprogUpdiNvmVer;
  switch (memType) {
    case XPRG_MEM_TYPE_DATA:
      if (!addrFits(s, address, len)) return XPRG_ERR_FAILED;
      return updiWriteData(s, address, data, len);
    case XPRG_MEM_TYPE_APPL:
    case XPRG_MEM_TYPE_BOOT:
      if ((len & 1) != 0) return XPRG_ERR_FAILED;
      if (s.xprogFlashPageSize == 0 || len > s.xprogFlashPageSize) {
        return XPRG_ERR_FAILED;
      }
      if (!addrFits(s, address, len)) return XPRG_ERR_FAILED;
      return nvmWriteFlash(s, writeMode, address, data, len);
    case XPRG_MEM_TYPE_EEPROM:
      if (s.xprogEepPageSize == 0 || s.xprogEepPageSize > 256 ||
          len > s.xprogEepPageSize || !addrFits(s, address, len)) {
        return XPRG_ERR_FAILED;
      }
      return nvmWriteEeprom(s, address, data, len);
    case XPRG_MEM_TYPE_FUSE:
    case XPRG_MEM_TYPE_LOCKBITS:
      if (!addrFits(s, address, len)) return XPRG_ERR_FAILED;
      for (uint16_t i = 0; i < len; i++) {
        const uint8_t err = nvmWriteFuse(s, address + i, data[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_USERSIG:
      if ((v == '3' || v == '5') && (len & 1) != 0) {
        return XPRG_ERR_FAILED;
      }
      if (!addrFits(s, address, len)) return XPRG_ERR_FAILED;
      return nvmWriteUserRow(s, address, data, len);
    default:
      return XPRG_ERR_FAILED;  // read-only FACTORY_CALIBRATION / SIB etc.
  }
}

uint8_t updiReadMemory(Session& s, uint8_t memType, uint32_t address,
                       uint8_t* out, uint16_t len) {
  if (s.progMode != STK_PROGMODE_UPDI || s.xprogUpdiNvmVer == 0xFF) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0) return XPRG_ERR_OK;
  if (len > 256) return XPRG_ERR_FAILED;
  if (memType == XPRG_MEM_TYPE_SIB) {
    if (address > 32 || len > 32 - address) return XPRG_ERR_FAILED;
    uint8_t sib[32];
    const uint8_t err = updiReadSib(s, sib);
    if (err != XPRG_ERR_OK) return err;
    for (uint16_t i = 0; i < len; i++) out[i] = sib[address + i];
    return XPRG_ERR_OK;
  }
  if (memType > XPRG_MEM_TYPE_FACTORY_CALIBRATION) return XPRG_ERR_FAILED;
  if (!addrFits(s, address, len)) return XPRG_ERR_FAILED;
  return updiReadData(s, address, out, len);
}
