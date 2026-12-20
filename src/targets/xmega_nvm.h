/*
  xmega_nvm.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  XMEGA PDI command layer and NVM controller engine on top of targets/pdi.*.
  Protocol/command sequence facts from LUFA XMEGANVM.c/XPROGProtocol.c (MIT,
  (c) Dean Camera) and AVR079/XPROG; compiled for the shield frontend only.
  Functions return XPRG_ERR_* status codes from V2commands.h.
*/

#pragma once

#include <stdint.h>

struct Session;

// Physical PDI enable + STCS RESET 0x59 / CTRL 0x02 / KEY + key + bounded
// LDCS STATUS.NVMEN poll. Sets progMode = STK_PROGMODE_PDI on success; on
// failure releases reset, tristates pins and leaves progMode NONE.
uint8_t xmegaEnter(Session& s);

// LEAVE: bounded reset-register clear loop (STCS RESET 0x00 + LDCS RESET
// until 0; some silicon needs multiple writes), then tristate pins and clear
// progMode. Best-effort; returns OK.
uint8_t xmegaLeave(Session& s);

// ERASE: map XPRG_ERASE_* to XMEGA NVM commands (CONFIG/unknown -> FAILED)
// and call XMEGANVM_EraseMemory equivalent (chip, EEPROM special sequence,
// or section/page command + memory trigger).
uint8_t xmegaErase(Session& s, uint8_t eraseType, uint32_t address);

// WRITE_MEM: map XPRG_MEM_TYPE_* to page/byte write commands. Paged memory
// (APPL/BOOT/EEPROM/USERSIG) runs page-buffer load/erase/commit per writeMode;
// FUSE/LOCKBITS do a single-byte NVM write (len must be > 0). Unsupported or
// read-only types return FAILED without pin activity.
uint8_t xmegaWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                         uint32_t address, const uint8_t* data, uint16_t len);

// READ_MEM: len 0 returns OK with no frames; len 1 uses LDS(4,1); len > 1
// uses READNVM + ST pointer direct + REPEAT + LD indirect PI stream.
uint8_t xmegaReadMemory(Session& s, uint32_t address, uint8_t* out,
                        uint16_t len);

// CRC: APP(1)->APPCRC, BOOT(2)->BOOTCRC, FLASH/other->FLASHCRC. Reads DAT0..2
// via pointer direct + REPEAT(2) + LD PI and returns the 3 response bytes in
// LUFA order: DAT2 (crc >> 16), then low16 little-endian (DAT0, DAT1).
uint8_t xmegaCrc(Session& s, uint8_t crcType, uint8_t out[3]);
