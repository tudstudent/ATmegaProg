/*
  prog_device_db.h
  part of ATmegaProg-fixture

  Built-in per-device programming database (PROGMEM) for the four XPROG
  engines that were historically family-level:
    - XMEGA PDI and XMEGA JTAG (shared table, selected by 3-byte signature
      or JTAG IDCODE part number)
    - UPDI (selected by 3-byte signature at data-space 0x1100)
    - classic AVR debugWIRE (selected by the 0xF3 signature, byte0=0x1E)

  Values are generated from avrdude primary sources by
  tools/gen_device_tables.py (see the header of prog_device_db.cpp for the
  source list and docs/supported-ics.md for the per-device citations).
*/

#pragma once

#include <stdint.h>

/* ProgXmegaDevice::flags */
#define PROG_XMEGA_FLAG_PDI   0x01u
#define PROG_XMEGA_FLAG_JTAG  0x02u

/* ProgUpdiDevice::family */
#define PROG_UPDI_FAMILY_TINYAVR  0u
#define PROG_UPDI_FAMILY_MEGAAVR  1u
#define PROG_UPDI_FAMILY_AVR      2u

/* ProgDebugWireDevice::flags */
#define PROG_DW_FLAG_DWDR_PROBE   0x01u  /* probe dwdrAddr then dwdrAltAddr */

/* ProgJtagDevice::flags */
#define PROG_JTAG_FLAG_BSDL       0x01u  /* built-in BSR length/opcodes */
#define PROG_JTAG_FLAG_OCD        0x02u  /* OCD register map populated */
#define PROG_JTAG_FLAG_FLASH_GT_64K_WORDS 0x04u  /* >128KiB: top page word PC beyond 16-bit OCD PC range */

struct ProgXmegaDevice {
  char name[20];
  uint8_t sig[3];          /* 0x1E, DEVID1, DEVID2 */
  uint8_t flags;           /* PROG_XMEGA_FLAG_* */
  uint16_t jtagPart;       /* JTAG IDCODE bits 27:12 (DEVID2:DEVID1) */
  uint32_t nvmBase;        /* absolute NVMCTRL base (0x010001C0) */
  uint16_t eepPageSize;    /* XPROG EEPPAGESIZE */
  uint16_t flashPageSize;  /* avrdude.conf flash page_size */
  uint32_t flashBase;
  uint32_t flashSize;
  uint32_t appBase;
  uint32_t appSize;
  uint16_t appPage;
  uint32_t bootBase;
  uint32_t bootSize;
  uint16_t bootPage;
  uint32_t eepBase;
  uint32_t eepSize;
  uint16_t eepPage;
  uint32_t userBase;
  uint32_t userSize;
  uint16_t userPage;
  uint32_t fuseBase;
  uint32_t fuseSize;
  uint32_t lockBase;
  uint32_t lockSize;
  uint32_t prodsigBase;
  uint32_t prodsigSize;
  uint16_t prodsigPage;
  uint32_t calibBase;
  uint32_t calibSize;
  uint32_t sigBase;
  uint16_t sigSize;
};

struct ProgUpdiDevice {
  char name[20];
  uint8_t sig[3];
  uint8_t family;          /* PROG_UPDI_FAMILY_* */
  uint8_t nvmVer;          /* expected SIB NVM version ASCII char */
  uint8_t hvupdi;          /* avrdude.conf hvupdi_variant */
  uint16_t nvmBase;        /* NVMCTRL base (0x1000) */
  uint32_t flashBase;
  uint32_t flashSize;
  uint16_t flashPage;
  uint32_t appBase;
  uint32_t appSize;
  uint32_t bootBase;
  uint32_t bootSize;
  uint32_t eepBase;
  uint32_t eepSize;
  uint16_t eepPage;
  uint32_t userBase;
  uint32_t userSize;
  uint16_t userPage;
  uint32_t fuseBase;
  uint32_t fuseSize;
  uint32_t lockBase;
  uint32_t lockSize;
  uint32_t sigBase;
  uint16_t sigSize;
};

struct ProgDebugWireDevice {
  char name[20];
  uint8_t sig[3];          /* 0x1E, sig2, sig3 (0xF3 order) */
  uint8_t flags;           /* PROG_DW_FLAG_* */
  uint16_t flashPage;      /* FLPAGESIZE */
  uint32_t flashSize;
  uint16_t eepSize;
  uint16_t eepPage;        /* avrdude.conf eeprom page_size */
  uint8_t dwdrAddr;        /* I/O address (0..0x3F) */
  uint8_t dwdrAltAddr;     /* alternate DWDR for ambiguous signature, else 0 */
  uint8_t spmcsrAddr;      /* I/O address */
  uint8_t eearhAddr;       /* I/O address, 0 = register absent */
  uint8_t eearlAddr;       /* I/O address */
  uint8_t eecrAddr;        /* I/O address */
  uint8_t eedrAddr;        /* I/O address */
  uint8_t rampzAddr;       /* I/O address, 0 = absent/not needed */
  uint16_t spmPc;          /* word PC in top flash page / NWWW section */
  uint8_t eepMode;         /* default EEPM mode (0 atomic) */
};

/* Classic AVR JTAG programming + boundary-scan + OCD device profile. */
struct ProgJtagDevice {
  char name[20];
  uint8_t sig[3];          /* 0x1E, sig1, sig2 (avrdude.conf order) */
  uint8_t flags;           /* PROG_JTAG_FLAG_* */
  uint16_t jtagPart;       /* IDCODE bits 27:12 = sig[1]:sig[2] */
  uint8_t pageMode;        /* XPRG_JTAG_PAGE_MODE_VIRTUAL/FDBR */
  uint8_t ocdRev;          /* classic AVR JTAG OCD revision (avrdude ocdrev 1..4) */
  uint16_t flashPage;      /* XPRG_PARAM_JTAG_PAGESIZE */
  uint32_t flashSize;
  uint16_t eepPage;        /* avrdude.conf eeprom page_size */
  uint16_t eepSize;
  uint8_t ocdrAddr;        /* OCDR/IDR I/O address (avrdude idr) */
  uint8_t sregAddr;        /* SREG I/O address (0x3F) */
  uint8_t splAddr;         /* SPL I/O address (0x3D) */
  uint8_t sphAddr;         /* SPH I/O address (0x3E, 0 = 8-bit SP) */
  uint8_t spmcsrAddr;      /* SPMCSR I/O address (0 if extended data) */
  uint8_t spmcsrData;      /* extended SPMCSR data address (e.g. 0x68) */
  uint8_t rampzAddr;       /* RAMPZ I/O address, 0 if not needed */
  uint8_t eearhAddr;       /* I/O address */
  uint8_t eearlAddr;       /* I/O address */
  uint8_t eecrAddr;        /* I/O address */
  uint8_t eedrAddr;        /* I/O address */
  uint16_t spmPc;          /* word PC in top flash page (0 if >128KiB) */
  uint8_t eepMode;         /* default EEPM mode (0 atomic) */
  uint8_t bsIrBits;        /* boundary-scan IR length */
  uint8_t bsOpcodeValid;   /* bitmask over XPRG_JTAG_BS_INSTR_* overrides */
  uint8_t bsOpcode[6];     /* EXTEST,IDCODE,SAMPLE,BYPASS,USERCODE,AVR_RESET */
  uint16_t bsBsrBits;      /* boundary register length (0 = unavailable) */
};

uint16_t progDbXmegaCount(void);
uint16_t progDbUpdiCount(void);
uint16_t progDbDebugWireCount(void);
uint16_t progDbJtagCount(void);

bool progDbGetXmega(uint16_t idx, ProgXmegaDevice* out);
bool progDbGetUpdi(uint16_t idx, ProgUpdiDevice* out);
bool progDbGetDebugWire(uint16_t idx, ProgDebugWireDevice* out);
bool progDbGetJtag(uint16_t idx, ProgJtagDevice* out);

bool progDbFindXmegaBySignature(uint8_t s0, uint8_t s1, uint8_t s2,
                                uint16_t* idx);
bool progDbFindXmegaByJtagPart(uint16_t part, uint16_t* idx);
bool progDbFindUpdiBySignature(uint8_t s0, uint8_t s1, uint8_t s2,
                               uint16_t* idx);
bool progDbFindDebugWireBySignature(uint8_t s0, uint8_t s1, uint8_t s2,
                                    uint16_t* idx);
bool progDbFindJtagBySignature(uint8_t s0, uint8_t s1, uint8_t s2,
                               uint16_t* idx);
bool progDbFindJtagByPart(uint16_t part, uint16_t* idx);
