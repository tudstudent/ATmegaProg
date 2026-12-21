/*
  updi_nvm.h
  part of ATmegaProg-fixture

  UPDI session + NVMCTRL engine on top of targets/updi.*. Supports SIB NVM
  versions 0, 2, 3, 4, 5 and 6 (tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related
  UPDI families). Functions return XPRG_ERR_* status codes from V2commands.h;
  protocol/cmd_xprog.cpp serializes the responses.
*/

#pragma once

#include <stdint.h>

struct Session;

// Physical entry + BREAK + link init + SIB/NVM version detection + lock check
// + NVMProg key/reset entry. Returns XPRG_ERR_LOCKED when the target is locked
// and XPRG_PARAM_CHIP_ERASE_TO_ENTER was not requested (or unlocking fails).
uint8_t updiEnter(Session& s);

// LEAVE: UPDI reset pulse, CTRLB UPDIDIS|CCDETDIS, safe pins, progMode NONE.
// Idempotent and pin-silent when no UPDI session is active.
void updiLeave(Session& s);

// CRC: firmware emulation of the XPROG CRC command over real UPDI
// data-space reads (CRC-16/CCITT-FALSE). CRC type selects the host-supplied
// APP/BOOT/FLASH section geometry; reads are chunked <=256 bytes and return
// 3 XPROG bytes {0x00, crc_lo, crc_hi}. Read-only; validates the active UPDI
// session, crc type and geometry before any pin activity.
uint8_t updiCrc(Session& s, uint8_t crcType, uint8_t out[3]);

// ERASE: chip, flash APP/BOOT pages, EEPROM, EEPROM page, user row. APP/BOOT
// section erases are emulated as a sequence of normal UPDI flash page erases
// over the host-supplied section geometry (address ignored); CONFIG remains
// unsupported because UPDI NVMCTRL has no CONFIG section.
uint8_t updiErase(Session& s, uint8_t eraseType, uint32_t address);

// WRITE_MEM: APPL/BOOT flash, EEPROM, FUSE, LOCKBITS, USERSIG (user row) and
// DATA direct data-space writes.
uint8_t updiWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                        uint32_t address, const uint8_t* data, uint16_t len);

// READ_MEM: SIB (32 bytes, sliced by address/len) or direct data-space reads
// for DATA and standard memory types.
uint8_t updiReadMemory(Session& s, uint8_t memType, uint32_t address,
                       uint8_t* out, uint16_t len);
