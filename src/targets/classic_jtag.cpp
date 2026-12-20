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

uint16_t progCmd(const uint16_t cmd) {
  uint32_t r = 0;
  jtagDrScan(cmd & 0x7FFFu, 15, &r);
  return (uint16_t)(r & 0x7FFFu);
}

void loadFlashWordAddress(uint32_t wordAddr) {
  progCmd((uint16_t)(0x0B00u | ((wordAddr >> 16) & 0xFFu)));
  progCmd((uint16_t)(0x0700u | ((wordAddr >> 8) & 0xFFu)));
  progCmd((uint16_t)(0x0300u | (wordAddr & 0xFFu)));
}

uint8_t pollReady(uint16_t pollCmd) {
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kPollAttempts; i++) {
    if ((uint32_t)(halMillis() - start) >= kPollTimeoutMs) {
      return XPRG_ERR_TIMEOUT;
    }
    if ((progCmd(pollCmd) & kProgReadyBit) != 0) return XPRG_ERR_OK;
  }
  return XPRG_ERR_TIMEOUT;
}

void writeSequence(uint16_t c1, uint16_t c2) {
  // The AVR JTAG write trigger is a four-command sequence c1,c2,c1,c1.
  progCmd(c1);
  progCmd(c2);
  progCmd(c1);
  progCmd(c1);
}

uint8_t readFuseByte(uint8_t index, uint8_t& value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdFuseRead));
  if (index == 0) {
    progCmd(0x3200);
    value = (uint8_t)(progCmd(0x3300) & 0xFFu);
  } else if (index == 1) {
    progCmd(0x3E00);
    value = (uint8_t)(progCmd(0x3F00) & 0xFFu);
  } else {
    progCmd(0x3A00);
    value = (uint8_t)(progCmd(0x3B00) & 0xFFu);
  }
  return XPRG_ERR_OK;
}

uint8_t writeFuseByte(uint8_t index, uint8_t value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdFuseWrite));
  progCmd((uint16_t)(0x1300u | value));
  if (index == 0) {
    writeSequence(0x3300, 0x3100);
    return pollReady(0x3300);
  }
  if (index == 1) {
    writeSequence(0x3700, 0x3500);
    return pollReady(0x3700);
  }
  writeSequence(0x3B00, 0x3900);
  return pollReady(0x3B00);
}

uint8_t readFactoryByte(uint8_t address, bool calibration, uint8_t& value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdSigCalRead));
  progCmd((uint16_t)(0x0300u | (address & 0xFFu)));
  if (calibration) {
    progCmd(0x3600);
    value = (uint8_t)(progCmd(0x3700) & 0xFFu);
  } else {
    progCmd(0x3200);
    value = (uint8_t)(progCmd(0x3300) & 0xFFu);
  }
  return XPRG_ERR_OK;
}

uint8_t readEepromByte(uint32_t address, uint8_t& value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdEepromRead));
  progCmd((uint16_t)(0x0700u | ((address >> 8) & 0xFFu)));
  progCmd((uint16_t)(0x0300u | (address & 0xFFu)));
  progCmd((uint16_t)(0x3300u | (address & 0xFFu)));
  progCmd(0x3200);
  value = (uint8_t)(progCmd(0x3300) & 0xFFu);
  return XPRG_ERR_OK;
}

uint8_t readLockByte(uint8_t& value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdFuseRead));
  progCmd(0x3600);
  value = (uint8_t)(progCmd(0x3700) & 0xFFu);
  return XPRG_ERR_OK;
}

uint8_t writeLockByte(uint8_t value) {
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdLockWrite));
  progCmd((uint16_t)(0x1300u | 0xC0u | value));
  writeSequence(0x3300, 0x3100);
  return pollReady(0x3300);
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
  // Classic AVR pages are erased by chip erase; load the whole page padded
  // with 0xFF to keep unwritten bytes unprogrammed (same as avrdude).
  uint8_t page[256];
  for (uint16_t i = 0; i < pageSize; i++) {
    page[i] = (i < len) ? data[i] : 0xFF;
  }
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdFlashWrite));
  loadFlashWordAddress(address >> 1);

  jtagIrScan(kIrProgPageLoad);
  jtagDrStream(page, (uint32_t)pageSize * 8u, 0, 0);

  jtagIrScan(kIrProgCommands);
  writeSequence(0x3700, 0x3500);
  return pollReady(0x3700);
}

uint8_t writeEeprom(Session& s, uint32_t address, const uint8_t* data,
                    uint16_t len) {
  const uint16_t pageSize = s.xprogEepPageSize;
  if (pageSize == 0 || pageSize > 256) return XPRG_ERR_FAILED;
  if (len == 0 || len > 256) return XPRG_ERR_FAILED;

  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdEepromWrite));
  uint16_t pos = 0;
  while (pos < len) {
    const uint32_t a = address + pos;
    const uint16_t room = (uint16_t)(pageSize - (a & (pageSize - 1u)));
    uint16_t chunk = (uint16_t)(len - pos);
    if (chunk > room) chunk = room;
    for (uint16_t i = 0; i < chunk; i++) {
      const uint32_t ea = a + i;
      progCmd((uint16_t)(0x0700u | ((ea >> 8) & 0xFFu)));
      progCmd((uint16_t)(0x0300u | (ea & 0xFFu)));
      progCmd((uint16_t)(0x1300u | data[pos + i]));
      progCmd(0x3700);
      progCmd(0x7700);
      progCmd(0x3700);
    }
    writeSequence(0x3300, 0x3100);
    const uint8_t err = pollReady(0x3300);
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

  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdFlashRead));
  loadFlashWordAddress(pageBase >> 1);

  jtagIrScan(kIrProgPageRead);
  // Virtual page-read register has an 8-bit latency: the first 8 bits
  // shifted out are ignored, then one byte per 8 clocks (LSB first).
  uint8_t page[256];
  jtagDrStream(0, (uint32_t)pageSize * 8u + 8u, page, 8);
  for (uint16_t i = 0; i < len; i++) out[i] = page[offset + i];
  return XPRG_ERR_OK;
}

}  // namespace

uint8_t classicJtagEnter(Session& s) {
  (void)s;
  // Entering programming mode (ATmega128 datasheet): AVR_RESET<-1 then
  // PROG_ENABLE<-0xA370.
  jtagIrScan(kIrAvrReset);
  jtagDrScan(1, 1, 0);
  jtagIrScan(kIrProgEnable);
  jtagDrScan(0xA370, 16, 0);
  return XPRG_ERR_OK;
}

void classicJtagLeave(Session& s) {
  (void)s;
  // Leaving programming mode: NOP command, clear PROG_ENABLE, release
  // AVR_RESET, then return the TAP to reset.
  jtagIrScan(kIrProgCommands);
  progCmd(0x2300);
  progCmd(0x3300);
  jtagIrScan(kIrProgEnable);
  jtagDrScan(0x0000, 16, 0);
  jtagIrScan(kIrAvrReset);
  jtagDrScan(0, 1, 0);
  jtagTapReset();
}

uint8_t classicJtagChipErase(Session& s) {
  (void)s;
  jtagIrScan(kIrProgCommands);
  progCmd((uint16_t)(0x2300u | kCmdChipErase));  // 0x2380
  progCmd((uint16_t)(0x3100u | kCmdChipErase));  // 0x3180
  progCmd((uint16_t)(0x3300u | kCmdChipErase));  // 0x3380
  progCmd((uint16_t)(0x3300u | kCmdChipErase));  // 0x3380
  return pollReady((uint16_t)(0x3300u | kCmdChipErase));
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
            writeFuseByte((uint8_t)(address + i), data[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_LOCKBITS:
      if (len != 1 || address != 0) return XPRG_ERR_FAILED;
      return writeLockByte(data[0]);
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
        const uint8_t err = readEepromByte(address + i, out[i]);
        if (err != XPRG_ERR_OK) return err;
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_FUSE:
      if (len > 256 || address > 2 || address + len > 3) {
        return XPRG_ERR_FAILED;
      }
      for (uint16_t i = 0; i < len; i++) {
        readFuseByte((uint8_t)(address + i), out[i]);
      }
      return XPRG_ERR_OK;
    case XPRG_MEM_TYPE_LOCKBITS:
      if (len != 1 || address != 0) return XPRG_ERR_FAILED;
      return readLockByte(out[0]);
    case XPRG_MEM_TYPE_FACTORY_CALIBRATION:
      if (len == 0) return XPRG_ERR_OK;
      // Classic JTAG extension: addresses 0..2 are the signature bytes,
      // address 0x100 is the calibration/OSCCAL byte; both read-only.
      if (address <= 2 && address + len <= 3) {
        for (uint16_t i = 0; i < len; i++) {
          readFactoryByte((uint8_t)(address + i), false, out[i]);
        }
        return XPRG_ERR_OK;
      }
      if (address == 0x100 && len == 1) {
        return readFactoryByte(0, true, out[0]);
      }
      return XPRG_ERR_FAILED;
    default:
      return XPRG_ERR_FAILED;
  }
}
