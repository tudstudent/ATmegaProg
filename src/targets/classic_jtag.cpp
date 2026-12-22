/*
  classic_jtag.cpp
  part of ATmegaProg

  Classic AVR JTAG programming engine. Independent HAL implementation based
  on the AVR JTAG programming instruction set in the ATmega128 datasheet
  (Table 130, doc2467) and the avrdude avrftdi_jtag command encodings.
  All polling is bounded by a halMillis() deadline plus an attempt cap.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "jtag_tap.h"
#include "classic_jtag.h"

namespace {

// Classic AVR JTAG instruction register opcodes.
const uint8_t kIrIdcode = 0x1;
const uint8_t kIrProgEnable = 0x4;
const uint8_t kIrProgCommands = 0x5;
const uint8_t kIrProgPageLoad = 0x6;
const uint8_t kIrProgPageRead = 0x7;
const uint8_t kIrAvrReset = 0xC;

// 15-bit PROG_COMMANDS enter/command codes (low byte of the 0x2300 form).
const uint8_t kCmdFlashRead = 0x02;
const uint8_t kCmdEepromRead = 0x03;
const uint8_t kCmdFuseRead = 0x04;
const uint8_t kCmdSigCalRead = 0x08;
const uint8_t kCmdFlashWrite = 0x10;
const uint8_t kCmdEepromWrite = 0x11;
const uint8_t kCmdLockWrite = 0x20;
const uint8_t kCmdFuseWrite = 0x40;
const uint8_t kCmdChipErase = 0x80;

const uint32_t kPollTimeoutMs = 50;
const uint16_t kPollAttempts = 1000;
const uint16_t kProgReadyBit = 0x0200;  // result bit 9 = ready (Table 130)

uint16_t progCmd(Session& s, const uint16_t cmd) {
  uint32_t r = 0;
  jtagDrScan(s, cmd & 0x7FFFu, 15, &r);
  return (uint16_t)(r & 0x7FFFu);
}

void loadFlashWordAddress(Session& s, uint32_t wordAddr) {
  progCmd(s, (uint16_t)(0x0B00u | ((wordAddr >> 16) & 0xFFu)));
  progCmd(s, (uint16_t)(0x0700u | ((wordAddr >> 8) & 0xFFu)));
  progCmd(s, (uint16_t)(0x0300u | (wordAddr & 0xFFu)));
}

uint8_t pollReady(Session& s, uint16_t pollCmd) {
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kPollAttempts; i++) {
    if ((uint32_t)(halMillis() - start) >= kPollTimeoutMs) {
      return XPRG_ERR_TIMEOUT;
    }
    if ((progCmd(s, pollCmd) & kProgReadyBit) != 0) return XPRG_ERR_OK;
  }
  return XPRG_ERR_TIMEOUT;
}

void writeSequence(Session& s, uint16_t c1, uint16_t c2) {
  // The AVR JTAG write trigger is a four-command sequence c1,c2,c1,c1.
  progCmd(s, c1);
  progCmd(s, c2);
  progCmd(s, c1);
  progCmd(s, c1);
}

uint8_t readFuseByte(Session& s, uint8_t index, uint8_t& value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdFuseRead));
  if (index == 0) {
    progCmd(s, 0x3200);
    value = (uint8_t)(progCmd(s, 0x3300) & 0xFFu);
  } else if (index == 1) {
    progCmd(s, 0x3E00);
    value = (uint8_t)(progCmd(s, 0x3F00) & 0xFFu);
  } else {
    progCmd(s, 0x3A00);
    value = (uint8_t)(progCmd(s, 0x3B00) & 0xFFu);
  }
  return XPRG_ERR_OK;
}

uint8_t writeFuseByte(Session& s, uint8_t index, uint8_t value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdFuseWrite));
  progCmd(s, (uint16_t)(0x1300u | value));
  if (index == 0) {
    writeSequence(s, 0x3300, 0x3100);
    return pollReady(s, 0x3300);
  }
  if (index == 1) {
    writeSequence(s, 0x3700, 0x3500);
    return pollReady(s, 0x3700);
  }
  writeSequence(s, 0x3B00, 0x3900);
  return pollReady(s, 0x3B00);
}

uint8_t readFactoryByte(Session& s, uint8_t address, bool calibration,
                        uint8_t& value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdSigCalRead));
  progCmd(s, (uint16_t)(0x0300u | (address & 0xFFu)));
  if (calibration) {
    progCmd(s, 0x3600);
    value = (uint8_t)(progCmd(s, 0x3700) & 0xFFu);
  } else {
    progCmd(s, 0x3200);
    value = (uint8_t)(progCmd(s, 0x3300) & 0xFFu);
  }
  return XPRG_ERR_OK;
}

uint8_t readEepromByte(Session& s, uint32_t address, uint8_t& value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdEepromRead));
  progCmd(s, (uint16_t)(0x0700u | ((address >> 8) & 0xFFu)));
  progCmd(s, (uint16_t)(0x0300u | (address & 0xFFu)));
  progCmd(s, (uint16_t)(0x3300u | (address & 0xFFu)));
  progCmd(s, 0x3200);
  value = (uint8_t)(progCmd(s, 0x3300) & 0xFFu);
  return XPRG_ERR_OK;
}

uint8_t readLockByte(Session& s, uint8_t& value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdFuseRead));
  progCmd(s, 0x3600);
  value = (uint8_t)(progCmd(s, 0x3700) & 0xFFu);
  return XPRG_ERR_OK;
}

uint8_t writeLockByte(Session& s, uint8_t value) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdLockWrite));
  progCmd(s, (uint16_t)(0x1300u | 0xC0u | value));
  writeSequence(s, 0x3300, 0x3100);
  return pollReady(s, 0x3300);
}

uint8_t writeFlashPage(Session& s, uint32_t address, const uint8_t* data,
                       uint16_t len) {
  const uint16_t pageSize = s.xprogJtagPageSize;
  if (pageSize == 0 || pageSize > 256 ||
      (pageSize & (pageSize - 1u)) != 0) {
    return XPRG_ERR_FAILED;
  }
  if (len > pageSize) return XPRG_ERR_FAILED;
  if ((address & (pageSize - 1u)) != 0) return XPRG_ERR_FAILED;
  // ATmega128 datasheet doc2467 p.306-307: PROG_PAGELOAD/PROG_PAGEREAD
  // virtual page registers only work when the AVR is the first device in
  // the JTAG scan chain (closest to TDI); reject mode 1 otherwise before
  // any pin activity.
  if (s.xprogJtagPageMode != XPRG_JTAG_PAGE_MODE_FDBR &&
      !jtagChainTargetIsFirst(s)) {
    return XPRG_ERR_FAILED;
  }
  // Classic AVR pages are erased by chip erase; load the whole page padded
  // with 0xFF to keep unwritten bytes unprogrammed (same as avrdude).
  uint8_t page[256];
  for (uint16_t i = 0; i < pageSize; i++) {
    page[i] = (i < len) ? data[i] : 0xFF;
  }
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdFlashWrite));
  loadFlashWordAddress(s, address >> 1);

  jtagIrScan(s, kIrProgPageLoad);
  if (s.xprogJtagPageMode == XPRG_JTAG_PAGE_MODE_FDBR) {
    // 8-bit Flash Data Byte Register: one 8-bit DR scan per byte through
    // Update-DR (low/high byte alternation is done by the target). A normal
    // jtagDrScan takes 13 TCK cycles between Update-DR states (>= 11 needed
    // for the page-buffer load); chain bypass bits only add clocks.
    for (uint16_t i = 0; i < pageSize; i++) {
      jtagDrScan(s, page[i], 8, 0);
    }
  } else {
    // ATmega128-style virtual page register: continuous byte stream. The
    // AVR is first in the chain (closest to TDI), so page bits are emitted
    // from stream index 0 and target TDO is captured at TDO offset pos.
    jtagDrStreamFirst(s, page, (uint32_t)pageSize * 8u, 0, 0);
  }

  jtagIrScan(s, kIrProgCommands);
  writeSequence(s, 0x3700, 0x3500);
  return pollReady(s, 0x3700);
}

uint8_t writeEeprom(Session& s, uint32_t address, const uint8_t* data,
                    uint16_t len) {
  const uint16_t pageSize = s.xprogEepPageSize;
  if (pageSize == 0 || pageSize > 256) return XPRG_ERR_FAILED;
  if (len == 0 || len > 256) return XPRG_ERR_FAILED;

  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdEepromWrite));
  uint16_t pos = 0;
  while (pos < len) {
    const uint32_t a = address + pos;
    const uint16_t room = (uint16_t)(pageSize - (a & (pageSize - 1u)));
    uint16_t chunk = (uint16_t)(len - pos);
    if (chunk > room) chunk = room;
    for (uint16_t i = 0; i < chunk; i++) {
      const uint32_t ea = a + i;
      progCmd(s, (uint16_t)(0x0700u | ((ea >> 8) & 0xFFu)));
      progCmd(s, (uint16_t)(0x0300u | (ea & 0xFFu)));
      progCmd(s, (uint16_t)(0x1300u | data[pos + i]));
      progCmd(s, 0x3700);
      progCmd(s, 0x7700);
      progCmd(s, 0x3700);
    }
    writeSequence(s, 0x3300, 0x3100);
    const uint8_t err = pollReady(s, 0x3300);
    if (err != XPRG_ERR_OK) return err;
    pos = (uint16_t)(pos + chunk);
  }
  return XPRG_ERR_OK;
}

uint8_t readFlashRange(Session& s, uint32_t address, uint8_t* out,
                       uint16_t len) {
  const uint16_t pageSize = s.xprogJtagPageSize;
  if (pageSize == 0 || pageSize > 256 ||
      (pageSize & (pageSize - 1u)) != 0) {
    return XPRG_ERR_FAILED;
  }
  if (len == 0) return XPRG_ERR_OK;
  if (len > pageSize) return XPRG_ERR_FAILED;
  const uint32_t pageBase = address & ~(uint32_t)(pageSize - 1u);
  const uint16_t offset = (uint16_t)(address - pageBase);
  if ((uint32_t)offset + len > pageSize) return XPRG_ERR_FAILED;
  if (s.xprogJtagPageMode != XPRG_JTAG_PAGE_MODE_FDBR &&
      !jtagChainTargetIsFirst(s)) {
    return XPRG_ERR_FAILED;
  }

  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdFlashRead));
  loadFlashWordAddress(s, pageBase >> 1);

  jtagIrScan(s, kIrProgPageRead);
  if (s.xprogJtagPageMode == XPRG_JTAG_PAGE_MODE_FDBR) {
    // 8-bit Flash Data Byte Register: Capture-DR captures the byte
    // immediately (no 8-bit latency) and low/high bytes alternate starting
    // with the low byte at the word address loaded above (page base). Scan
    // from the page base through offset+len so odd offsets and unaligned
    // lengths extract the requested slice; PC post-increments per word.
    const uint16_t scanBytes = (uint16_t)(offset + len);
    for (uint16_t i = 0; i < scanBytes; i++) {
      uint32_t r = 0;
      jtagDrScan(s, 0, 8, &r);
      if (i >= offset) out[i - offset] = (uint8_t)(r & 0xFFu);
    }
    return XPRG_ERR_OK;
  }
  // Virtual page-read register has an 8-bit latency: the first 8 bits
  // shifted out are ignored, then one byte per 8 clocks (LSB first). The
  // AVR must again be first in the chain (closest to TDI).
  uint8_t page[256];
  jtagDrStreamFirst(s, 0, (uint32_t)pageSize * 8u + 8u, page, 8);
  for (uint16_t i = 0; i < len; i++) out[i] = page[offset + i];
  return XPRG_ERR_OK;
}

}  // namespace

uint8_t classicJtagEnter(Session& s) {
  (void)s;
  // Entering programming mode (ATmega128 datasheet): AVR_RESET<-1 then
  // PROG_ENABLE<-0xA370.
  jtagIrScan(s, kIrAvrReset);
  jtagDrScan(s, 1, 1, 0);
  jtagIrScan(s, kIrProgEnable);
  jtagDrScan(s, 0xA370, 16, 0);
  return XPRG_ERR_OK;
}

void classicJtagLeave(Session& s) {
  // Leaving programming mode: NOP command, clear PROG_ENABLE, release
  // AVR_RESET, then return the TAP to reset.
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, 0x2300);
  progCmd(s, 0x3300);
  jtagIrScan(s, kIrProgEnable);
  jtagDrScan(s, 0x0000, 16, 0);
  jtagIrScan(s, kIrAvrReset);
  jtagDrScan(s, 0, 1, 0);
  jtagTapReset(s);
}

uint8_t classicJtagChipErase(Session& s) {
  jtagIrScan(s, kIrProgCommands);
  progCmd(s, (uint16_t)(0x2300u | kCmdChipErase));  // 0x2380
  progCmd(s, (uint16_t)(0x3100u | kCmdChipErase));  // 0x3180
  progCmd(s, (uint16_t)(0x3300u | kCmdChipErase));  // 0x3380
  progCmd(s, (uint16_t)(0x3300u | kCmdChipErase));  // 0x3380
  return pollReady(s, (uint16_t)(0x3300u | kCmdChipErase));
}

uint8_t classicJtagWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                               uint32_t address, const uint8_t* data,
                               uint16_t len) {
  switch (memType) {
    case XPRG_MEM_TYPE_APPL:
      if ((writeMode & XPRG_WRITE_MODE_WRITE) == 0) return XPRG_ERR_FAILED;
      if (len == 0) return XPRG_ERR_FAILED;
      return writeFlashPage(s, address, data, len);
    case XPRG_MEM_TYPE_EEPROM:
      if ((writeMode & XPRG_WRITE_MODE_WRITE) == 0) return XPRG_ERR_FAILED;
      return writeEeprom(s, address, data, len);
    case XPRG_MEM_TYPE_FUSE:
      if (len == 0 || len > 256 || address > 2 || address + len > 3) {
        return XPRG_ERR_FAILED;
      }
      for (uint16_t i = 0; i < len; i++) {
        const uint8_t err =
            writeFuseByte(s, (uint8_t)(address + i), data[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_LOCKBITS:
      if (len != 1 || address != 0) return XPRG_ERR_FAILED;
      return writeLockByte(s, data[0]);
    default:
      return XPRG_ERR_FAILED;  // signature/OSCCAL are read-only
  }
}

uint8_t classicJtagReadMemory(Session& s, uint8_t memType, uint32_t address,
                              uint8_t* out, uint16_t len) {
  switch (memType) {
    case XPRG_MEM_TYPE_APPL:
      return readFlashRange(s, address, out, len);
    case XPRG_MEM_TYPE_EEPROM:
      if (len > 256) return XPRG_ERR_FAILED;
      for (uint16_t i = 0; i < len; i++) {
        const uint8_t err = readEepromByte(s, address + i, out[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_FUSE:
      if (len > 256 || address > 2 || address + len > 3) {
        return XPRG_ERR_FAILED;
      }
      for (uint16_t i = 0; i < len; i++) {
        readFuseByte(s, (uint8_t)(address + i), out[i]);
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_LOCKBITS:
      if (len != 1 || address != 0) return XPRG_ERR_FAILED;
      return readLockByte(s, out[0]);
    case XPRG_MEM_TYPE_FACTORY_CALIBRATION:
      if (len == 0) return XPRG_ERR_OK;
      // Classic JTAG extension: addresses 0..2 are the signature bytes,
      // address 0x100 is the calibration/OSCCAL byte; both read-only.
      if (address <= 2 && address + len <= 3) {
        for (uint16_t i = 0; i < len; i++) {
          readFactoryByte(s, (uint8_t)(address + i), false, out[i]);
        }
        return XPRG_ERR_OK;
      }
      if (address == 0x100 && len == 1) {
        return readFactoryByte(s, 0, true, out[0]);
      }
      return XPRG_ERR_FAILED;
    default:
      return XPRG_ERR_FAILED;
  }
}
