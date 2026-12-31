//**** ATMEL AVR - A P P L I C A T I O N   N O T E  ************************
//*
//* Title:		AVR068 - STK500 Communication Protocol
//* Filename:		command.h
//* Version:		1.0
//* Last updated:	31.01.2005
//*
//* Support E-mail:	avr@atmel.com
//*
//**************************************************************************

// *****************[ STK message constants ]***************************

#define MESSAGE_START                       0x1B        //= ESC = 27 decimal
#define TOKEN                               0x0E

// *****************[ STK general command constants ]**************************

#define CMD_SIGN_ON                         0x01
#define CMD_SET_PARAMETER                   0x02
#define CMD_GET_PARAMETER                   0x03
#define CMD_SET_DEVICE_PARAMETERS           0x04
#define CMD_OSCCAL                          0x05
#define CMD_LOAD_ADDRESS                    0x06
#define CMD_FIRMWARE_UPGRADE                0x07
#define CMD_CHECK_TARGET_CONNECTION         0x0D
#define CMD_LOAD_RC_ID_TABLE                0x0E
#define CMD_LOAD_EC_ID_TABLE                0x0F


// *****************[ STK ISP command constants ]******************************

#define CMD_ENTER_PROGMODE_ISP              0x10
#define CMD_LEAVE_PROGMODE_ISP              0x11
#define CMD_CHIP_ERASE_ISP                  0x12
#define CMD_PROGRAM_FLASH_ISP               0x13
#define CMD_READ_FLASH_ISP                  0x14
#define CMD_PROGRAM_EEPROM_ISP              0x15
#define CMD_READ_EEPROM_ISP                 0x16
#define CMD_PROGRAM_FUSE_ISP                0x17
#define CMD_READ_FUSE_ISP                   0x18
#define CMD_PROGRAM_LOCK_ISP                0x19
#define CMD_READ_LOCK_ISP                   0x1A
#define CMD_READ_SIGNATURE_ISP              0x1B
#define CMD_READ_OSCCAL_ISP                 0x1C
#define CMD_SPI_MULTI                       0x1D

// *****************[ STK PP command constants ]*******************************

#define CMD_ENTER_PROGMODE_PP               0x20
#define CMD_LEAVE_PROGMODE_PP               0x21
#define CMD_CHIP_ERASE_PP                   0x22
#define CMD_PROGRAM_FLASH_PP                0x23
#define CMD_READ_FLASH_PP                   0x24
#define CMD_PROGRAM_EEPROM_PP               0x25
#define CMD_READ_EEPROM_PP                  0x26
#define CMD_PROGRAM_FUSE_PP                 0x27
#define CMD_READ_FUSE_PP                    0x28
#define CMD_PROGRAM_LOCK_PP                 0x29
#define CMD_READ_LOCK_PP                    0x2A
#define CMD_READ_SIGNATURE_PP               0x2B
#define CMD_READ_OSCCAL_PP                  0x2C
#define CMD_SET_CONTROL_STACK               0x2D

// *****************[ STK HVSP command constants ]*****************************

#define CMD_ENTER_PROGMODE_HVSP             0x30
#define CMD_LEAVE_PROGMODE_HVSP             0x31
#define CMD_CHIP_ERASE_HVSP                 0x32
#define CMD_PROGRAM_FLASH_HVSP              0x33
#define CMD_READ_FLASH_HVSP                 0x34
#define CMD_PROGRAM_EEPROM_HVSP             0x35
#define CMD_READ_EEPROM_HVSP                0x36
#define CMD_PROGRAM_FUSE_HVSP               0x37
#define CMD_READ_FUSE_HVSP                  0x38
#define CMD_PROGRAM_LOCK_HVSP               0x39
#define CMD_READ_LOCK_HVSP                  0x3A
#define CMD_READ_SIGNATURE_HVSP             0x3B
#define CMD_READ_OSCCAL_HVSP                0x3C
// STK600 aliases: enter/leave map to the same HVSP handlers as 0x30/0x31.
#define CMD_ENTER_PROGMODE_HVSP_STK600      0x3D
#define CMD_LEAVE_PROGMODE_HVSP_STK600      0x3E

// *****************[ XPROG command constants ]*******************************
// CMD_XPROG (0x50) request: [0x50, subcmd, ...]; response: [0x50, subcmd, status, data...].
// CMD_XPROG_SETMODE (0x51) request: [0x51, mode]; response: [0x51, stk_status].
#define CMD_XPROG                           0x50
#define CMD_XPROG_SETMODE                   0x51

// XPROG modes (CMD_XPROG_SETMODE payload byte)
#define XPRG_MODE_PDI                       0
#define XPRG_MODE_JTAG                      1
#define XPRG_MODE_TPI                       2
#define XPRG_MODE_UPDI                      3
#define XPRG_MODE_DEBUGWIRE                 4

// XPROG subcommands (CMD_XPROG byte 1)
#define XPRG_CMD_ENTER_PROGMODE             0x01
#define XPRG_CMD_LEAVE_PROGMODE             0x02
#define XPRG_CMD_ERASE                      0x03
#define XPRG_CMD_WRITE_MEM                  0x04
#define XPRG_CMD_READ_MEM                   0x05
#define XPRG_CMD_CRC                        0x06
#define XPRG_CMD_SET_PARAM                  0x07
// Vendor extension (JTAG mode only): read the last TAP IDCODE captured at
// ENTER. Response [0x50, 0x10, status, idcode_be32].
#define XPRG_CMD_JTAG_GET_IDCODE            0x10
#define XPRG_CMD_GET_DEVICE                 0x11  // selected table device: kind, idx_be16, name[20]
// debugWIRE debugger/OCD vendor extension (XPRG_MODE_DEBUGWIRE, extension v1;
// documented in docs/protocol-reference.md). All commands require an active
// debugWIRE session and exact request lengths; control commands return the
// 4-byte status record [state, cause, word_pc_hi, word_pc_lo] unless noted.
#define XPRG_CMD_DW_GET_STATUS              0x20  // len 2 -> state/cause/pc_be16
#define XPRG_CMD_DW_HALT                    0x21  // len 2 (send BREAK, sync stop)
#define XPRG_CMD_DW_CONTINUE                0x22  // len 5: flags, wait_ms_be16
#define XPRG_CMD_DW_STEP                    0x23  // len 3: flags (single-step)
#define XPRG_CMD_DW_RESET                   0x24  // len 2 (0x07 reset, stop at 0)
#define XPRG_CMD_DW_READ_PC                 0x25  // len 2 -> word_pc_be16
#define XPRG_CMD_DW_WRITE_PC                0x26  // len 4: word_pc_be16
#define XPRG_CMD_DW_RUN_TO                  0x27  // len 7: flags, word_be16, wait_ms_be16
#define XPRG_CMD_DW_SET_HWBP                0x28  // len 4: word_be16 (D1)
#define XPRG_CMD_DW_GET_HWBP                0x29  // len 2 -> word_be16 (F1)
#define XPRG_CMD_DW_EXEC_INSTR              0x2A  // len 4: opcode_be16 (D2+0x23 offline)
#define XPRG_CMD_DW_WAIT_STOP               0x2B  // len 4: wait_ms_be16
// debugWIRE debug command flags (bit field; unknown bits rejected).
#define XPRG_DW_FLAG_TIMERS                 0x01  // 0x40/0x41 config (timers run)
#define XPRG_DW_FLAG_HWBP                   0x02  // continue uses D1 comparator
// debugWIRE status record state and stop-cause bytes.
#define XPRG_DW_STATE_STOPPED               0
#define XPRG_DW_STATE_RUNNING               1
#define XPRG_DW_CAUSE_STOP                  0   // HALT / external or software BREAK stop
#define XPRG_DW_CAUSE_HWBP                  2   // hardware comparator run-to match
#define XPRG_DW_CAUSE_RESET                 3   // 0x07 target reset
// Software BREAK (flash opcode 0x9598 at the stopped word PC) is identified
// by the host reading flash; the debugWIRE stopped status has no cause field.

// XPROG memory types (ERASE/WRITE_MEM/READ_MEM byte 2)
#define XPRG_MEM_TYPE_DATA                  0   // UPDI direct data-space access
#define XPRG_MEM_TYPE_APPL                  1
#define XPRG_MEM_TYPE_BOOT                  2
#define XPRG_MEM_TYPE_EEPROM                3
#define XPRG_MEM_TYPE_FUSE                  4
#define XPRG_MEM_TYPE_LOCKBITS              5
#define XPRG_MEM_TYPE_USERSIG               6
#define XPRG_MEM_TYPE_FACTORY_CALIBRATION   7
#define XPRG_MEM_TYPE_SIB                   8   // UPDI System Information Block
// debugWIRE vendor extension (XPRG_MODE_DEBUGWIRE) read-only/register access.
#define XPRG_MEM_TYPE_DEBUGWIRE_ID          0x09  // 3-byte signature (0x1E, s1, s2)
#define XPRG_MEM_TYPE_DEBUGWIRE_REGS        0x0A  // CPU r0..r31 (addr 0..31)
// Classic AVR JTAG OCD debug extension (XPRG_MODE_JTAG + variant 1) register
// access. XPRG_MEM_TYPE_DATA (0) addresses the AVR data space (register file
// 0x00..0x1F, I/O 0x20..0x5F, SRAM/extended I/O), APPL/BOOT byte-address
// flash (LPM/ELPM + SPM page programming) and EEPROM the EEPROM array.
#define XPRG_MEM_TYPE_JTAG_REGS             0x0B  // CPU r0..r31 (addr 0..31)

// Classic AVR JTAG boundary-scan vendor extension (XPRG_MODE_JTAG, extension
// v1).  All requests are [0x50, subcmd, ...]; responses are
// [0x50, subcmd, status, data...].  See docs/protocol-reference.md.
#define XPRG_CMD_JTAG_BS_ENTER              0x30  // len 0; validate config + IDCODE, enter pins
#define XPRG_CMD_JTAG_BS_LOAD_IR            0x31  // len 1: instruction class 0..5
#define XPRG_CMD_JTAG_BS_SCAN_DR            0x32  // len 2+ceil(bits/8): bits_be16, tdi bytes
// (response data: ceil(bits/8) tdo bytes, LSB-first, 1..1024 bits)
#define XPRG_CMD_JTAG_BS_SCAN_IR            0x33  // len 1+ceil(irbits/8): raw IR tdi bytes
// (IR length from XPRG_PARAM_JTAG_BSDL_IR_LEN, response same TDO byte count)
#define XPRG_CMD_JTAG_BS_LEAVE              0x34  // len 0; TAP idle + release pins
// BSDL instruction classes for XPRG_CMD_JTAG_BS_LOAD_IR and
// XPRG_PARAM_JTAG_BSDL_OPCODE.
#define XPRG_JTAG_BS_INSTR_EXTEST           0
#define XPRG_JTAG_BS_INSTR_IDCODE           1
#define XPRG_JTAG_BS_INSTR_SAMPLE           2
#define XPRG_JTAG_BS_INSTR_BYPASS           3
#define XPRG_JTAG_BS_INSTR_USERCODE         4
#define XPRG_JTAG_BS_INSTR_AVR_RESET        5

// Classic AVR JTAG OCD debugger vendor extension (XPRG_MODE_JTAG, classic
// variant).  Uses IR 0x08 Force Break, 0x09 Run, 0x0A Execute AVR Instruction,
// 0x0B Access OCD Registers, 0x0C AVR_RESET and OCDR via the CPU.  All control
// commands return a 4-byte status record [state, cause, word_pc_hi,
// word_pc_lo] unless noted; requests are exact-length and gated on an active
// OCD session and stopped/running state as documented.
#define XPRG_CMD_JTAG_OCD_ENTER             0x4E  // len 0 -> 4-byte status (force break + attach)
#define XPRG_CMD_JTAG_OCD_LEAVE             0x4F  // len 0; clear breakpoints, resume, release pins
#define XPRG_CMD_JTAG_OCD_GET_STATUS        0x40  // len 0 -> status
#define XPRG_CMD_JTAG_OCD_HALT              0x41  // len 0 -> status
#define XPRG_CMD_JTAG_OCD_CONTINUE          0x42  // len 3: flags, wait_ms_be16 -> status
#define XPRG_CMD_JTAG_OCD_STEP              0x43  // len 1: flags -> status
#define XPRG_CMD_JTAG_OCD_RESET             0x44  // len 0 -> status (stopped at reset vector)
#define XPRG_CMD_JTAG_OCD_READ_PC           0x45  // len 0 -> word_pc_be16
#define XPRG_CMD_JTAG_OCD_WRITE_PC          0x46  // len 2: word_pc_be16
#define XPRG_CMD_JTAG_OCD_RUN_TO            0x47  // len 5: flags, word_be16, wait_ms_be16 -> status
#define XPRG_CMD_JTAG_OCD_SET_HWBP          0x48  // len 6: slot, mode, addr_be16, mask_be16
#define XPRG_CMD_JTAG_OCD_GET_HWBP          0x49  // len 1: slot -> 5 bytes: mode, addr_be16, mask_be16
#define XPRG_CMD_JTAG_OCD_READ_OCD_REG      0x4A  // len 1: reg 0..0xF -> reg16_be16
#define XPRG_CMD_JTAG_OCD_WRITE_OCD_REG     0x4B  // len 3: reg 0..0xF, value_be16
#define XPRG_CMD_JTAG_OCD_EXEC_INSTR        0x4C  // len 2: opcode_be16 -> status
#define XPRG_CMD_JTAG_OCD_WAIT_STOP         0x4D  // len 2: wait_ms_be16 -> status
// JTAG OCD debug flags (bit field; unknown bits rejected).
#define XPRG_JTAG_FLAG_TIMERS               0x01  // BCR.RUNTIMER: timers run in debug state
#define XPRG_JTAG_FLAG_FLOW                 0x02  // BCR.EN_FLOW: break on change of program flow
// JTAG OCD status record state and stop-cause bytes.
#define XPRG_JTAG_STATE_STOPPED             0
#define XPRG_JTAG_STATE_RUNNING             1
#define XPRG_JTAG_CAUSE_STOP                0   // unknown/forced halt
#define XPRG_JTAG_CAUSE_SW_BREAK            1   // AVR BREAK opcode (BSR bit0)
#define XPRG_JTAG_CAUSE_HWBP                2   // hardware comparator match (BSR bits2..5)
#define XPRG_JTAG_CAUSE_RESET               3   // AVR_RESET reset
#define XPRG_JTAG_CAUSE_STEP                4   // single-step break (BSR bit7)
#define XPRG_JTAG_CAUSE_FLOW                5   // change-of-flow break (BSR bit6)
#define XPRG_JTAG_CAUSE_FORCE               6   // Force Break instruction 0x08 (BSR bit1)
// JTAG hardware breakpoint slot/mode encodings (SET_HWBP/GET_HWBP).
// Slots: 0=PSB0 (program only), 1=PSB1 (program only), 2=PDMSB (X
// comparator, single), 3=PDSB (Y comparator; modes 5..8 add a range mask
// written to PDMSB with BCR.BMASK set per AVR060/JTAG ICE docs).
#define XPRG_JTAG_BP_SLOT_PSB0              0
#define XPRG_JTAG_BP_SLOT_PSB1              1
#define XPRG_JTAG_BP_SLOT_PDMSB             2
#define XPRG_JTAG_BP_SLOT_PDSB              3
#define XPRG_JTAG_BP_MODE_OFF               0
#define XPRG_JTAG_BP_MODE_PROGRAM           1
#define XPRG_JTAG_BP_MODE_DATA_READ         2
#define XPRG_JTAG_BP_MODE_DATA_WRITE        3
#define XPRG_JTAG_BP_MODE_DATA_ACCESS       4
#define XPRG_JTAG_BP_MODE_PROGRAM_RANGE     5  // slot 3 only; mask in SET_HWBP
#define XPRG_JTAG_BP_MODE_DATA_READ_RANGE   6
#define XPRG_JTAG_BP_MODE_DATA_WRITE_RANGE  7
#define XPRG_JTAG_BP_MODE_DATA_ACCESS_RANGE 8

// XPROG erase types (ERASE byte 2)
#define XPRG_ERASE_CHIP                     1
#define XPRG_ERASE_APP                      2
#define XPRG_ERASE_BOOT                     3
#define XPRG_ERASE_EEPROM                   4
#define XPRG_ERASE_APP_PAGE                 5
#define XPRG_ERASE_BOOT_PAGE                6
#define XPRG_ERASE_EEPROM_PAGE              7
#define XPRG_ERASE_USERSIG                  8
#define XPRG_ERASE_CONFIG                   9   // TPI only, prepare fuse write

// XPROG WRITE_MEM writeMode bit flags
#define XPRG_WRITE_MODE_ERASE               (1 << 0)  // erase page buffer
#define XPRG_WRITE_MODE_WRITE               (1 << 1)  // write/commit page

// XPROG CRC types (CRC byte 2)
#define XPRG_CRC_APP                        1
#define XPRG_CRC_BOOT                       2
#define XPRG_CRC_FLASH                      3

// XPROG status codes (CMD_XPROG response byte 2)
#define XPRG_ERR_OK                         0
#define XPRG_ERR_FAILED                     1
#define XPRG_ERR_COLLISION                  2
#define XPRG_ERR_TIMEOUT                    3
#define XPRG_ERR_ILLEGAL_PARAM              4
#define XPRG_ERR_LOCKED                     5
#define XPRG_ERR_CRC                        6

// XPROG SET_PARAM parameter ids (byte 2)
#define XPRG_PARAM_NVMBASE                  0x01  // 4 bytes big-endian (PDI)
#define XPRG_PARAM_EEPPAGESIZE              0x02  // 2 bytes big-endian
#define XPRG_PARAM_NVMCMD_ADDR              0x03  // 1 byte (TPI I/O register)
#define XPRG_PARAM_NVMCSR_ADDR              0x04  // 1 byte (TPI I/O register)
#define XPRG_PARAM_FLPAGESIZE               0x05  // 2 bytes big-endian (UPDI)
#define XPRG_PARAM_NVMCMD_ADDRX             0x06  // 2 bytes big-endian UPDI NVM base
#define XPRG_PARAM_12V_UPDI_ACTIVATION      0x07  // 1 byte UPDI 12 V HV activation one-shot flag (0/1)
#define XPRG_PARAM_CHIP_ERASE_TO_ENTER      0x08  // 1 byte UPDI unlock-on-enter flag
// JTAG vendor parameters (XPRG_MODE_JTAG). VARIANT default 2 = XMEGA (the
// standard STK600 XPROG JTAG target); classic AVR JTAG hosts send 1.
#define XPRG_PARAM_JTAG_VARIANT             0x09  // 1 byte: 1=classic AVR, 2=XMEGA
#define XPRG_PARAM_JTAG_PAGESIZE            0x0A  // 2 bytes big-endian classic flash page size
#define XPRG_PARAM_JTAG_CHAIN_LEN           0x0B  // 1 byte: devices in scan chain 1..16 (default 1)
#define XPRG_PARAM_JTAG_CHAIN_POS           0x0C  // 1 byte: target position from TDO 0..len-1 (default 0)
#define XPRG_PARAM_JTAG_PAGE_MODE           0x0D  // 1 byte: 1=virtual page regs, 2=8-bit FDBR
#define XPRG_PARAM_JTAG_HALF_US             0x0E  // 1 byte: TCK half-period us 1..50 (default 2)
#define XPRG_JTAG_VARIANT_CLASSIC           1
#define XPRG_JTAG_VARIANT_XMEGA             2
#define XPRG_JTAG_PAGE_MODE_VIRTUAL         1  // ATmega128/64/32/16/162-class PROG_PAGE*
#define XPRG_JTAG_PAGE_MODE_FDBR            2  // ATmega16U4/32U4/AT90USB 8-bit Flash Data Byte Reg
// debugWIRE vendor configuration parameters. At ENTER the built-in
// 54-signature/87-part PROGMEM table auto-detects the part from the 0xF3
// signature and fills FLPAGESIZE plus the register addresses/SPM PC/RAMPZ/
// EEPROM page+mode below. Explicit host SET_PARAM values override the table;
// unknown parts keep host-supplied values (see docs/protocol-reference.md).
#define XPRG_PARAM_DW_DWDR_ADDR             0x10  // 1 byte I/O address of DWDR
#define XPRG_PARAM_DW_SPMCSR_ADDR           0x11  // 1 byte I/O address of SPMCSR
#define XPRG_PARAM_DW_EEPROM_REGS           0x12  // 4 bytes I/O: EEARH,EEARL,EECR,EEDR
#define XPRG_PARAM_DW_SPM_PC                0x13  // 2 bytes big-endian word PC for SPM (0..0xFFFF)
#define XPRG_PARAM_DW_RAMPZ_ADDR            0x14  // 1 byte I/O address of RAMPZ (1..0x3F; 0=disabled, default)
#define XPRG_PARAM_DW_SPM_DELAY_MS          0x15  // 1 byte: post-SPM delay in ms (0..50, default 5)
#define XPRG_PARAM_DW_EEPROM_DELAY_MS       0x16  // 1 byte: debugWIRE EEPROM settle/poll interval ms (0..50, default 5)
#define XPRG_PARAM_DW_EEPROM_PAGE_SIZE      0x17  // 2 bytes BE: EEPROM page size 0..256 power-of-two (0/1=byte fallback, default 1)
// UPDI section geometry (vendor). At ENTER the built-in 131-signature/140-part
// PROGMEM table auto-populates NVM/page geometry and these six values from the
// SIB NVM version + 3-byte signature. All six are 4-byte big-endian
// data-space values (body length 7) and default to 0 (= unset); explicit host
// SET_PARAM overrides win and unknown/SIB-mismatched parts keep host values.
// Used by firmware-emulated section erase (APP/BOOT) and CRC (APP/BOOT/FLASH);
// validated at use before pin activity.
#define XPRG_PARAM_UPDI_APP_BASE            0x18  // 4-byte BE APP section base address
#define XPRG_PARAM_UPDI_APP_SIZE            0x19  // 4-byte BE APP section byte size
#define XPRG_PARAM_UPDI_BOOT_BASE           0x1A  // 4-byte BE BOOT section base address
#define XPRG_PARAM_UPDI_BOOT_SIZE           0x1B  // 4-byte BE BOOT section byte size
#define XPRG_PARAM_UPDI_FLASH_BASE          0x1C  // 4-byte BE full-flash base address
#define XPRG_PARAM_UPDI_FLASH_SIZE          0x1D  // 4-byte BE full-flash byte size
#define XPRG_PARAM_UPDI_HV_PULSE_US         0x1E  // 2-byte BE 12 V HV-UPDI pulse width us (100..1000, default 500)
// Vendor runtime transport-timing parameters.
#define XPRG_PARAM_PDI_USART                0xE0  // vendor 1-byte: 0=bit-bang PDI, 1=USART3 fast path
#define XPRG_PARAM_PDI_BIT_US               0xE1  // vendor 1-byte: PDI bit-bang half-bit delay us (1..50, default 1)
#define XPRG_PARAM_PDI_USART_BAUD_KHZ       0xE2  // vendor 2-byte BE: USART3 PDI baud in kHz (50..8000, default 2000)
#define XPRG_PARAM_UPDI_BIT_US              0xE3  // vendor 1-byte: UPDI 8E2 bit time us (4..100, default 10)
#define XPRG_PARAM_TPI_DELAY_US             0xE4  // vendor 1-byte: TPI bit-bang phase delay us (1..20, default 1)
#define XPRG_PARAM_TPI_USART                0xE5  // vendor 1-byte: 0=bit-bang TPI, 1=USART3 fast path
#define XPRG_PARAM_TPI_USART_BAUD_KHZ       0xE6  // vendor 2-byte BE: USART3 TPI baud kHz (50..2000, default 1000)
#define XPRG_PARAM_DW_EEPROM_MODE           0x1F  // vendor 1-byte: EEPM 0=atomic(00),1=erase-only(01),2=write-only(10)
#define XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS 0xE7 // vendor 2-byte BE: EEPE ready poll timeout ms (0=delay only, 0..60000, default 20)
// Classic AVR JTAG OCD vendor configuration parameters. At ENTER the built-in
// 55-signature/81-part PROGMEM table auto-applies the IDCODE-matched row
// (flash page size/mode, EEPROM page size, OCDR/SREG/SP/SPMCSR/RAMPZ/EEPROM
// I/O addresses, OCD revision, SPM PC, BSDL BSR/IR/opcodes). Explicit host
// SET_PARAM values override the table; unknown/custom parts keep
// host-supplied values (see docs/protocol-reference.md). I/O addresses are
// 0..0x3F.
#define XPRG_PARAM_JTAG_OCDR_ADDR           0x20  // 1 byte I/O address of OCDR (0=unset; e.g. 0x22 ATmega128, 0x31 ATmega16)
#define XPRG_PARAM_JTAG_SREG_ADDR           0x21  // 1 byte I/O address of SREG (default 0x3F)
#define XPRG_PARAM_JTAG_SPL_ADDR            0x22  // 1 byte I/O address of SPL (default 0x3D)
#define XPRG_PARAM_JTAG_SPH_ADDR            0x23  // 1 byte I/O address of SPH (default 0x3E; 0=no SPH)
#define XPRG_PARAM_JTAG_SPMCSR_ADDR         0x24  // 1 byte I/O address of SPMCSR (0=unset, required for flash writes)
#define XPRG_PARAM_JTAG_RAMPZ_ADDR          0x25  // 1 byte I/O address of RAMPZ (0=disabled/no RAMPZ)
#define XPRG_PARAM_JTAG_EEPROM_REGS         0x26  // 4 bytes I/O: EEARH,EEARL,EECR,EEDR (0=unset)
#define XPRG_PARAM_JTAG_SPM_PC              0x27  // 2 bytes BE word PC for SPM execution (boot/NRWW section)
#define XPRG_PARAM_JTAG_SPM_DELAY_MS        0x28  // 1 byte: post-SPM delay ms 0..50 (default 5)
#define XPRG_PARAM_JTAG_EEPROM_DELAY_MS     0x29  // 1 byte: EEPROM settle/poll interval ms 0..50 (default 5)
#define XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE    0x2A  // 2 bytes BE: EEPROM page size 0..256 power-of-two (0/1=byte, default 1)
#define XPRG_PARAM_JTAG_EEPROM_MODE         0x2B  // 1 byte: EEPM 0=atomic,1=erase-only,2=write-only (default 0)
#define XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS 0x2C // 2 bytes BE: EEPE ready poll timeout ms 0..60000 (0=delay only, default 20)
#define XPRG_PARAM_JTAG_OCD_REVISION        0x2D  // 1 byte: 0=auto/table, 1..4=explicit classic JTAG OCD revision
// Classic AVR JTAG boundary-scan BSDL/chain metadata. The built-in
// 55-signature/81-part classic JTAG table is selected by ENTER IDCODE and
// fills BSR/IR lengths and opcodes when these are left at their defaults;
// explicit host SET_PARAM values override the table (custom/unknown parts
// and ATmega406, which has no published BSR, still need host BSR length).
#define XPRG_PARAM_JTAG_BSDL_IR_LEN         0x30  // 1 byte: target IR length 1..32 (default 4)
#define XPRG_PARAM_JTAG_BSDL_BSR_LEN        0x31  // 2 bytes BE: boundary register bits 1..1024 (0=auto built-in)
#define XPRG_PARAM_JTAG_BSDL_OPCODE         0x32  // 1 byte class (0..5) + 4 bytes BE opcode (default 0)
#define XPRG_PARAM_JTAG_BSDL_PART           0x33  // 1 byte: 0=auto IDCODE, 1=expect ATmega128 (0x9702), 2=expect ATmega16 (0x9403)
// EEPM[1:0] programming mode values (classic AVR EECR bits 5:4; 0b11 reserved).
#define XPRG_DW_EEP_MODE_ATOMIC             0  // EEPM=00 erase+write atomic
#define XPRG_DW_EEP_MODE_ERASE_ONLY         1  // EEPM=01 erase only
#define XPRG_DW_EEP_MODE_WRITE_ONLY         2  // EEPM=10 write only (cell must be erased)
// Legacy name for parameter 0x05 (AVR Studio sent 2 bytes; now FLPAGESIZE).
#define XPRG_PARAM_UNKNOWN_1                XPRG_PARAM_FLPAGESIZE

// *****************[ STK status constants ]***************************

// Success
#define STATUS_CMD_OK                       0x00

// Warnings
#define STATUS_CMD_TOUT                     0x80
#define STATUS_RDY_BSY_TOUT                 0x81
#define STATUS_SET_PARAM_MISSING            0x82

// Errors
#define STATUS_CMD_FAILED                   0xC0
#define STATUS_CKSUM_ERROR                  0xC1
#define STATUS_CMD_UNKNOWN                  0xC9

// *****************[ STK parameter constants ]***************************
#define PARAM_BUILD_NUMBER_LOW              0x80	// R
#define PARAM_BUILD_NUMBER_HIGH             0x81	// R
#define PARAM_HW_VER                        0x90	// R
#define PARAM_SW_MAJOR                      0x91	// R
#define PARAM_SW_MINOR                      0x92	// R
#define PARAM_VTARGET                       0x94	// RW
#define PARAM_VADJUST                       0x95	// RW
#define PARAM_OSC_PSCALE                    0x96	// RW
#define PARAM_OSC_CMATCH                    0x97	// RW
#define PARAM_SCK_DURATION                  0x98	// RW
#define PARAM_TOPCARD_DETECT                0x9A	// R
#define PARAM_STATUS                        0x9C	// R
#define PARAM_DATA                          0x9D	// R
#define PARAM_RESET_POLARITY                0x9E	// RW  active-low/high reset polarity
#define PARAM_CONTROLLER_INIT               0x9F	// RW

// STK600 / ScratchMonkey extensions (AVR079 and avrdude stk500v2_private.h)
#define PARAM_STATUS_TGT_CONN               0xA1	// R   STK600 target connection status
#define PARAM_DISCHARGEDELAY                0xA4	// W   STK600 reset line 510 ohm discharge time (ms)
#define PARAM_SOCKETCARD_ID                 0xA5	// R   STK600 socket card ID (virtual)
#define PARAM_ROUTINGCARD_ID                0xA6	// R   STK600 routing card ID (virtual)
#define PARAM_EXPCARD_ID                    0xA7	// R   STK600 expansion card ID (0xFF none)
#define PARAM_SW_MAJOR_PERIPHERY1           0xA8	// R   STK600 slave/periphery 1 FW major
#define PARAM_SW_MINOR_PERIPHERY1           0xA9	// R   STK600 periphery 1 FW minor
#define PARAM_SW_MAJOR_PERIPHERY2           0xAA	// R   STK600 periphery 2 FW major
#define PARAM_SW_MINOR_PERIPHERY2           0xAB	// R   STK600 periphery 2 FW minor
#define PARAM_BOARD_ID_STATUS               0xAD	// R   STK600 board ID status (0 = OK)
#define PARAM_RESET                         0xB4	// W   STK600 reset line level (idle only)
#define PARAM_SCRATCHMONKEY_STATUS_LEDS     0x2A	// W   vendor status LED mask (ScratchMonkey)
#define PARAM_HVPP_ENTRY_ALT                0x2B	// RW  generic HVPP alternate entry (0 normal, 1 alternate VCC+12V entry)
#define SCRATCHMONKEY_RDY_LED               (1 << 0)	// bit mask values for the LED parameter
#define SCRATCHMONKEY_PGM_LED               (1 << 1)
#define SCRATCHMONKEY_VFY_LED               (1 << 2)
#define SCRATCHMONKEY_ERR_LED               (1 << 3)
#define PARAM2_SCK_DURATION                 0xC0	// RW  2-byte parameter (param >= 0xC0 -> hi, lo)
#define PARAM2_CLOCK_CONF                   0xC1	// RW  STK600 OCT/DAC oscillator config
#define PARAM2_AREF0                        0xC2	// RW  STK600 AREF0 volts x100 (max 550)
#define PARAM2_AREF1                        0xC3	// RW  STK600 AREF1 volts x100 (max 550)
#define PARAM2_RC_ID_TABLE_REV              0xC8	// R   virtual routing-card ID table revision
#define PARAM2_EC_ID_TABLE_REV              0xC9	// R   virtual expansion-card ID table revision

// *****************[ STK answer constants ]***************************

#define ANSWER_CKSUM_ERROR                  0xB0
