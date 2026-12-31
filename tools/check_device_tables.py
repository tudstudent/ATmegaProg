#!/usr/bin/env python3
"""Integrity and source-consistency checks for the built-in device tables.

Inputs:
  src/targets/prog_device_db.cpp (parsed directly from the checked-in table)
  tools/gen_device_tables.py     (source extraction from avrdude)
  tools/avrdude_snapshot/        (vendored gzipped avrdude.conf.in, avrintel.c,
                                  pickit5_lut_dw.c + manifest; offline default)
  AVRDUDE_SRC / --avrdude-src    (optional full avrdude checkout override)

Checks:
  - checked-in tables equal the generator output from the avrdude sources
  - unique signatures (and unique JTAG IDCODE part numbers)
  - every avrdude.conf part for each engine is covered by a table entry or an
    alias comment, and no table entry is orphaned
  - page sizes are powers of two in range
  - offsets/ranges are consistent (APP+BOOT=FLASH, signature address, I/O
    register addresses <= 0x3F, SPM word PC inside the top flash page)
  - parsed values match the source-derived generator entries
"""
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gen_device_tables as gen  # noqa: E402

ROOT = HERE.parent
CPP_PATH = ROOT / 'src' / 'targets' / 'prog_device_db.cpp'

XMEGA_FIELDS = [
    'sig0', 'sig1', 'sig2', 'flags', 'jtagPart', 'nvmBase', 'eepPageSize',
    'flashPageSize', 'flashBase', 'flashSize', 'appBase', 'appSize', 'appPage',
    'bootBase', 'bootSize', 'bootPage', 'eepBase', 'eepSize', 'eepPage',
    'userBase', 'userSize', 'userPage', 'fuseBase', 'fuseSize', 'lockBase',
    'lockSize', 'prodsigBase', 'prodsigSize', 'prodsigPage', 'calibBase',
    'calibSize', 'sigBase', 'sigSize',
]
UPDI_FIELDS = [
    'sig0', 'sig1', 'sig2', 'family', 'nvmVer', 'hvupdi', 'nvmBase',
    'flashBase', 'flashSize', 'flashPage', 'appBase', 'appSize',
    'bootBase', 'bootSize', 'eepBase', 'eepSize', 'eepPage',
    'userBase', 'userSize', 'userPage', 'fuseBase', 'fuseSize',
    'lockBase', 'lockSize', 'sigBase', 'sigSize',
]
DW_FIELDS = [
    'sig0', 'sig1', 'sig2', 'flags', 'flashPage', 'flashSize', 'eepSize',
    'eepPage', 'dwdr', 'dwdrAlt', 'spmcsr', 'eearh', 'eearl', 'eecr',
    'eedr', 'rampz', 'spmPc', 'eepMode',
]
JTAG_FIELDS = [
    'sig0', 'sig1', 'sig2', 'flags', 'jtagPart', 'pageMode', 'ocdRev',
    'flashPage', 'flashSize', 'eepPage', 'eepSize', 'ocdr', 'sreg', 'spl',
    'sph',
    'spmcsr', 'spmcsrData', 'rampz', 'eearh', 'eearl', 'eecr', 'eedr',
    'spmPc', 'eepMode', 'bsIrBits', 'bsOpValid', 'bsOp0', 'bsOp1', 'bsOp2',
    'bsOp3', 'bsOp4', 'bsOp5', 'bsBsrBits',
]

FAMILY_MAP = {
    'TINYAVR': 0, 'MEGAAVR': 1, 'AVR': 2,
}

# XMEGA JTAG IDCODE part numbers (bits 27:12 = DEVID1:DEVID2, i.e.
# (sig1<<8)|sig2, never byte-swapped).  Verified from public Atmel/Microchip
# BSDL models (bsdl.info parsed IDCODE_REGISTER: ATXMEGA128A1 =
# 0xX974C03F -> part 0x974C, ATXMEGA64A1 = 0xX964E03F -> 0x964E,
# ATXMEGA128A3 -> 0x9742, ATXMEGA64A3 -> 0x9642, ATXMEGA192A3 -> 0x9744,
# ATXMEGA256A3 -> 0x9842, ATXMEGA256A3B -> 0x9843), and for the remaining
# rows from the XMEGA A manual DEVID1/DEVID2 structure plus the
# avrdude.conf signature.  ATxmega128A1revD is the engineering-sample row
# from avrdude.conf commit 5d0bfcaf (signature 1E 97 41) with no published
# BSDL; its part number follows DEVID1:DEVID2 -> 0x9741.
XMEGA_BSDL_IDCODE = {
    'ATxmega64A1': 0x964E,
    'ATxmega128A1': 0x974C,
    'ATxmega128A1revD': 0x9741,
    'ATxmega128A3': 0x9742,
    'ATxmega128A4': 0x9746,
    'ATxmega128B1': 0x974D,
    'ATxmega128B3': 0x974B,
    'ATxmega192A1': 0x974E,
    'ATxmega192A3': 0x9744,
    'ATxmega256A3': 0x9842,
    'ATxmega256A3B': 0x9843,
    'ATxmega256C3': 0x9846,
    'ATxmega64A3': 0x9642,
    'ATxmega64A4U': 0x9646,
    'ATxmega64B1': 0x9652,
    'ATxmega64B3': 0x9651,
}

# Classic AVR JTAG IDCODE part numbers independently confirmed by BSDL
# IDCODE_REGISTER constants (also present in tools/classic_jtag_bsdl.json).
CLASSIC_BSDL_IDCODE = {
    'ATmega128': 0x9702,
    'ATmega64': 0x9602,
    'ATmega16': 0x9403,
    'ATmega32': 0x9502,
    'ATmega16U4': 0x9488,
    'ATmega32U4': 0x9587,
    'ATmega2560': 0x9801,
}

def parse_cpp_tables(path=CPP_PATH):
    text = Path(path).read_text(encoding='utf-8')

    def parse_array(array_name, fields):
        ctype = ('ProgXmegaDevice' if array_name == 'kXmegaDevices' else
                 'ProgUpdiDevice' if array_name == 'kUpdiDevices' else
                 'ProgDebugWireDevice' if array_name == 'kDebugWireDevices' else
                 'ProgJtagDevice')
        start = text.index('const ' + ctype + ' ' + array_name)
        fin = text.index('\n};', start) + 1
        blk = text[start:fin]
        entries = []
        for m in re.finditer(r'  \{\n(.*?)\n  \},  // ([^\n]*)\n', blk, re.S):
            body = m.group(1)
            aliases = [a.strip() for a in m.group(2).split(',') if a.strip()]
            name = re.search(r'"([^"]+)"', body).group(1)
            hexes = [int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]+)u', body)]
            if fields is DW_FIELDS or fields is JTAG_FIELDS or fields is XMEGA_FIELDS:
                nums = hexes
                fam = None
            elif fields is UPDI_FIELDS:
                fm = re.search(r'PROG_UPDI_FAMILY_(TINYAVR|MEGAAVR|AVR)', body)
                if not fm:
                    raise RuntimeError('missing family for %s' % name)
                fam = FAMILY_MAP[fm.group(1)]
                # hexes has sig*3 + nvmVer.. ; insert family after sig3
                nums = hexes[:3] + [fam] + hexes[3:]
            else:
                nums = hexes
                fam = None
            if len(nums) != len(fields):
                raise RuntimeError('%s %s: %d fields, expected %d: %s' %
                                   (array_name, name, len(nums), len(fields), hexes))
            rec = dict(zip(fields, nums))
            rec['name'] = name
            rec['aliases'] = aliases
            if fam is not None:
                rec['family'] = fam
            entries.append(rec)
        return entries

    return {
        'xmega': parse_array('kXmegaDevices', XMEGA_FIELDS),
        'updi': parse_array('kUpdiDevices', UPDI_FIELDS),
        'debugwire': parse_array('kDebugWireDevices', DW_FIELDS),
        'jtag': parse_array('kClassicJtagDevices', JTAG_FIELDS),
    }

def is_pow2(v):
    return v > 0 and (v & (v - 1)) == 0

def check_tables(avrdude_src=None):
    errors = []
    stats = {}

    def err(msg):
        errors.append(msg)

    src = gen.resolve_avrdude_source(avrdude_src)
    data = gen.build(src)
    expected_text = gen.emit_cpp(data)
    actual_text = CPP_PATH.read_text(encoding='utf-8')
    if actual_text != expected_text:
        err('prog_device_db.cpp is out of date with tools/gen_device_tables.py')
    tables = parse_cpp_tables()

    # --- source coverage via alias comments ---
    parts = gen.parse_conf(src / 'avrdude.conf.in')
    src_sets = {
        'xmega': sorted({p['desc'] for p in parts.values()
                         if 'PM_PDI' in gen.modes(p) and gen.sigval(p) and
                         not p['_id'].startswith('.') and
                         p.get('desc', '').startswith('ATxmega')}),
        'updi': sorted({p['desc'] for p in parts.values()
                        if 'PM_UPDI' in gen.modes(p) and gen.sigval(p) and
                        not p['_id'].startswith('.')}),
        'debugwire': sorted({p['desc'] for p in parts.values()
                             if 'PM_debugWIRE' in gen.modes(p) and gen.sigval(p)
                             and not p['_id'].startswith('.')}),
        'jtag': sorted({p['desc'] for p in parts.values()
                        if 'PM_JTAG' in gen.modes(p) and gen.sigval(p)
                        and not p['_id'].startswith('.') and
                        not p.get('desc', '').startswith('ATxmega')}),
    }
    for kind in ('xmega', 'updi', 'debugwire', 'jtag'):
        covered = []
        for e in tables[kind]:
            covered.extend(e['aliases'])
        if sorted(covered) != src_sets[kind]:
            missing = sorted(set(src_sets[kind]) - set(covered))
            extra = sorted(set(covered) - set(src_sets[kind]))
            err('%s coverage mismatch missing=%s extra=%s' %
                (kind, missing[:10], extra[:10]))
        stats[kind + '_entries'] = len(tables[kind])
        stats[kind + '_parts'] = len(src_sets[kind])

    # --- uniqueness ---
    for kind in ('xmega', 'updi', 'debugwire', 'jtag'):
        seen = {}
        for e in tables[kind]:
            key = (e['sig0'], e['sig1'], e['sig2'])
            if key in seen:
                err('%s duplicate signature %s: %s and %s' %
                    (kind, key, seen[key], e['name']))
            seen[key] = e['name']
    seen_part = {}
    for e in tables['xmega']:
        if e['flags'] & 2:
            p = e['jtagPart']
            if p in seen_part:
                err('xmega duplicate JTAG part 0x%04X: %s and %s' %
                    (p, seen_part[p], e['name']))
            seen_part[p] = e['name']
    seen_part = {}
    for e in tables['jtag']:
        p = e['jtagPart']
        if p in seen_part:
            err('jtag duplicate JTAG part 0x%04X: %s and %s' %
                (p, seen_part[p], e['name']))
        seen_part[p] = e['name']

    # --- invariants ---
    for e in tables['xmega']:
        n = e['name']
        if e['sig0'] != 0x1E:
            err('%s bad signature byte 0' % n)
        if (e['flags'] & ~3) != 0 or not (e['flags'] & 1):
            err('%s bad flags' % n)
        if e['nvmBase'] != 0x010001C0:
            err('%s bad nvmBase' % n)
        for f, lim in [('eepPageSize', 256), ('flashPageSize', 512),
                       ('appPage', 512), ('bootPage', 512), ('eepPage', 256),
                       ('userPage', 512), ('prodsigPage', 512)]:
            v = e[f]
            if f == 'prodsigPage' and v == 0:
                continue
            if not is_pow2(v) or v > lim:
                err('%s bad %s=%d' % (n, f, v))
        if e['appBase'] != e['flashBase']:
            err('%s appBase != flashBase' % n)
        if e['bootBase'] != e['appBase'] + e['appSize']:
            err('%s bootBase != appBase + appSize' % n)
        if e['flashSize'] != e['appSize'] + e['bootSize']:
            err('%s flashSize != appSize + bootSize' % n)
        if e['jtagPart'] != ((e['sig1'] << 8) | e['sig2']):
            err('%s jtagPart mismatch' % n)
        if e['flags'] & 2:
            if n not in XMEGA_BSDL_IDCODE:
                err('%s not covered by BSDL/signature IDCODE cross-check' % n)
            elif e['jtagPart'] != XMEGA_BSDL_IDCODE[n]:
                err('%s jtagPart 0x%04X disagrees with BSDL IDCODE part 0x%04X' %
                    (n, e['jtagPart'], XMEGA_BSDL_IDCODE[n]))
        if (e['sigBase'], e['sigSize']) != (0x01000090, 3):
            err('%s signature geometry mismatch' % n)
        if e['prodsigBase'] != 0x008E0200 or e['calibBase'] != 0x008E0200:
            err('%s prodsig/calib base mismatch' % n)
        if e['fuseBase'] != 0x008F0020 or e['lockBase'] != 0x008F0027:
            err('%s fuse/lock base mismatch' % n)

    for e in tables['updi']:
        n = e['name']
        if e['sig0'] != 0x1E:
            err('%s bad signature byte 0' % n)
        if e['family'] not in (0, 1, 2):
            err('%s bad family' % n)
        if e['nvmVer'] not in [ord(c) for c in '023456']:
            err('%s bad nvmVer' % n)
        if e['nvmBase'] != 0x1000:
            err('%s bad nvmBase' % n)
        if not is_pow2(e['flashPage']) or e['flashPage'] > 512:
            err('%s bad flashPage' % n)
        if not is_pow2(e['eepPage']) or e['eepPage'] > 256:
            err('%s bad eepPage' % n)
        if not is_pow2(e['userPage']) or e['userPage'] > 512:
            err('%s bad userPage' % n)
        if e['appBase'] != e['flashBase']:
            err('%s appBase != flashBase' % n)
        if e['bootBase'] != e['appBase'] + e['appSize']:
            err('%s bootBase != appBase + appSize' % n)
        if e['flashSize'] != e['appSize'] + e['bootSize']:
            err('%s flashSize != appSize + bootSize' % n)
        if e['bootSize'] == 0 or e['appSize'] == 0 or e['flashSize'] == 0:
            err('%s zero flash section' % n)
        exp_sig = 0x1100 if chr(e['nvmVer']) in '023' else 0x1080
        if (e['sigBase'], e['sigSize']) != (exp_sig, 3):
            err('%s signature base mismatch' % n)
        if e['family'] in (0, 1) and e['nvmVer'] != ord('0'):
            err('%s family/NVM version mismatch' % n)

    for e in tables['debugwire']:
        n = e['name']
        if e['sig0'] != 0x1E:
            err('%s bad signature byte 0' % n)
        if (e['flags'] & ~1) != 0:
            err('%s bad flags' % n)
        if not is_pow2(e['flashPage']) or not (2 <= e['flashPage'] <= 256):
            err('%s bad flashPage' % n)
        if not is_pow2(e['flashSize']) or e['flashSize'] < 512:
            err('%s bad flashSize' % n)
        if not is_pow2(e['eepPage']) or e['eepPage'] > 256:
            err('%s bad eepPage' % n)
        if e['eepMode'] > 2:
            err('%s bad eepMode' % n)
        for f in ('dwdr', 'spmcsr', 'eearl', 'eecr', 'eedr'):
            if not (1 <= e[f] <= 0x3F):
                err('%s bad %s' % (n, f))
        for f in ('eearh', 'rampz', 'dwdrAlt'):
            if e[f] > 0x3F:
                err('%s bad %s' % (n, f))
        if (e['dwdrAlt'] != 0) != bool(e['flags'] & 1):
            err('%s probe flag/alt mismatch' % n)
        if e['dwdrAlt'] and e['dwdrAlt'] == e['dwdr']:
            err('%s alt DWDR equals primary' % n)
        if e['spmPc'] != ((e['flashSize'] // 2) - (e['flashPage'] // 2)) & 0xFFFF:
            err('%s spmPc mismatch' % n)
        if e['spmPc'] + e['flashPage'] // 2 > e['flashSize'] // 2:
            err('%s spmPc outside top page' % n)

    for e in tables['jtag']:
        n = e['name']
        if e['sig0'] != 0x1E:
            err('%s bad signature byte 0' % n)
        if e['jtagPart'] != ((e['sig1'] << 8) | e['sig2']):
            err('%s jtagPart mismatch' % n)
        if n in CLASSIC_BSDL_IDCODE and e['jtagPart'] != CLASSIC_BSDL_IDCODE[n]:
            err('%s jtagPart 0x%04X disagrees with BSDL IDCODE part 0x%04X' %
                (n, e['jtagPart'], CLASSIC_BSDL_IDCODE[n]))
        if (e['flags'] & ~0x07) != 0 or (e['flags'] & 0x02) == 0:
            err('%s bad flags' % n)
        if e['pageMode'] not in (1, 2):
            err('%s bad pageMode' % n)
        if e['ocdRev'] not in (1, 2, 3, 4):
            err('%s bad ocdRev=%d (expected 1..4)' % (n, e['ocdRev']))
        if not is_pow2(e['flashPage']) or e['flashPage'] > 256:
            err('%s bad flashPage' % n)
        if e['flashSize'] < 512 or (e['flashSize'] % e['flashPage']) != 0:
            err('%s bad flashSize' % n)
        if not is_pow2(e['eepPage']) or e['eepPage'] > 256:
            err('%s bad eepPage' % n)
        if e['eepSize'] == 0:
            err('%s bad eepSize' % n)
        if not (1 <= e['ocdr'] <= 0x3F and 1 <= e['sreg'] <= 0x3F and
                1 <= e['spl'] <= 0x3F and e['sph'] <= 0x3F):
            err('%s bad SREG/SP/OCDR' % n)
        if (e['spmcsr'] == 0) == (e['spmcsrData'] == 0):
            err('%s SPMCSR I/O vs extended mismatch' % n)
        if e['spmcsr'] > 0x3F:
            err('%s bad spmcsr' % n)
        if e['spmcsrData'] != 0 and not (0x60 <= e['spmcsrData'] <= 0xFF):
            err('%s bad spmcsrData' % n)
        if e['rampz'] > 0x3F:
            err('%s bad rampz' % n)
        if e['flashSize'] > 0x10000 and e['rampz'] == 0:
            err('%s missing rampz for >64KiB flash' % n)
        for f in ('eearh', 'eearl', 'eecr', 'eedr'):
            if not (1 <= e[f] <= 0x3F):
                err('%s bad %s' % (n, f))
        if e['flags'] & 0x04:
            if e['flashSize'] <= 0x20000 or e['spmPc'] != 0:
                err('%s GT64K flag/spmPc mismatch' % n)
        else:
            if e['flashSize'] > 0x20000:
                err('%s missing GT64K flag' % n)
            exp_spm = ((e['flashSize'] // 2) - (e['flashPage'] // 2)) & 0xFFFF
            if e['spmPc'] != exp_spm:
                err('%s spmPc mismatch' % n)
        if not (1 <= e['bsIrBits'] <= 32):
            err('%s bad bsIrBits' % n)
        if (e['bsOpValid'] & ~0x3F) != 0:
            err('%s bad bsOpValid' % n)
        ops = [e['bsOp%d' % i] for i in range(6)]
        for i, op in enumerate(ops):
            if e['bsOpValid'] & (1 << i):
                if op >= (1 << e['bsIrBits']):
                    err('%s BSDL opcode %d out of IR range' % (n, i))
        if e['bsBsrBits'] > 1024:
            err('%s bad bsBsrBits' % n)
        if (e['flags'] & 0x01) and e['bsBsrBits'] == 0:
            err('%s BSDL flag without BSR length' % n)
        if not (e['flags'] & 0x01) and e['bsBsrBits'] != 0:
            err('%s BSR length without BSDL flag' % n)
        if e['eepMode'] > 2:
            err('%s bad eepMode' % n)
        manifest = gen.parse_classic_jtag_bsdl().get(e['jtagPart'])
        if manifest is None:
            err('%s missing from classic JTAG manifest' % n)
        else:
            if (e['bsBsrBits'] != manifest['bsr_bits'] or
                    e['bsIrBits'] != manifest['ir_bits'] or
                    e['pageMode'] != manifest['page_mode'] or
                    e['bsOpValid'] != manifest['opcode_valid'] or
                    ops != manifest['opcodes']):
                err('%s disagrees with classic JTAG manifest' % n)

    # --- compare parsed checked-in tables with source-derived generator data ---
    field_maps = {
        'xmega': {
            'sig0': 'sig' , 'name': 'name',
        },
        'updi': {},
        'debugwire': {},
        'jtag': {},
    }
    def cmp_entries(kind, parsed, built):
        if len(parsed) != len(built):
            err('%s entry count mismatch table=%d built=%d' %
                (kind, len(parsed), len(built)))
            return
        for p, b in zip(parsed, built):
            if p['name'] != b['name']:
                err('%s name mismatch %s vs %s' % (kind, p['name'], b['name']))
            if p['aliases'] != b.get('aliases', [b['name']]):
                err('%s aliases mismatch for %s' % (kind, p['name']))
            sig = b['sig']
            if (p['sig0'], p['sig1'], p['sig2']) != sig:
                err('%s signature mismatch for %s' % (kind, p['name']))
            if kind == 'xmega':
                checks = {
                    'flags': b['flags'], 'jtagPart': b['jtag_part'],
                    'nvmBase': b['nvm_base'], 'eepPageSize': b['eep_page'],
                    'flashPageSize': b['flash_page'],
                    'flashBase': b['flash_base'], 'flashSize': b['flash_size'],
                    'appBase': b['app_base'], 'appSize': b['app_size'],
                    'appPage': b['app_page'], 'bootBase': b['boot_base'],
                    'bootSize': b['boot_size'], 'bootPage': b['boot_page'],
                    'eepBase': b['eep_base'], 'eepSize': b['eep_size'],
                    'eepPage': b['eep_page'], 'userBase': b['user_base'],
                    'userSize': b['user_size'], 'userPage': b['user_page'],
                    'fuseBase': b['fuse_base'], 'fuseSize': b['fuse_size'],
                    'lockBase': b['lock_base'], 'lockSize': b['lock_size'],
                    'prodsigBase': b['prodsig_base'],
                    'prodsigSize': b['prodsig_size'],
                    'prodsigPage': b['prodsig_page'],
                    'calibBase': b['calib_base'], 'calibSize': b['calib_size'],
                    'sigBase': b['sigmem_base'], 'sigSize': b['sigmem_size'],
                }
            elif kind == 'updi':
                checks = {
                    'nvmVer': ord(b['nvm_ver']), 'hvupdi': b['hvupdi'],
                    'nvmBase': b['nvm_base'],
                    'flashBase': b['flash_base'], 'flashSize': b['flash_size'],
                    'flashPage': b['flash_page'], 'appBase': b['app_base'],
                    'appSize': b['app_size'], 'bootBase': b['boot_base'],
                    'bootSize': b['boot_size'], 'eepBase': b['eep_base'],
                    'eepSize': b['eep_size'], 'eepPage': b['eep_page'],
                    'userBase': b['user_base'], 'userSize': b['user_size'],
                    'userPage': b['user_page'], 'fuseBase': b['fuse_base'],
                    'fuseSize': b['fuse_size'], 'lockBase': b['lock_base'],
                    'lockSize': b['lock_size'], 'sigBase': b['sig_base'],
                    'sigSize': b['sig_size'],
                }
                checks['family'] = {'tinyAVR': 0, 'megaAVR': 1, 'AVR': 2}[b['family']]
            elif kind == 'debugwire':
                checks = {
                    'flags': b.get('flags', 0), 'flashPage': b['flash_page'],
                    'flashSize': b['flash_size'], 'eepSize': b['eep_size'],
                    'eepPage': b['eep_page'], 'dwdr': b['dwdr'],
                    'dwdrAlt': b.get('dwdr_alt', 0), 'spmcsr': b['spmcsr'],
                    'eearh': b['eearh'], 'eearl': b['eearl'],
                    'eecr': b['eecr'], 'eedr': b['eedr'],
                    'rampz': b['rampz'], 'spmPc': b['spm_pc'],
                    'eepMode': b.get('eep_mode', 0),
                }
            else:
                checks = {
                    'flags': b['flags'], 'jtagPart': b['jtag_part'],
                    'pageMode': b['page_mode'], 'ocdRev': b['ocd_rev'],
                    'flashPage': b['flash_page'], 'flashSize': b['flash_size'],
                    'eepPage': b['eep_page'], 'eepSize': b['eep_size'],
                    'ocdr': b['ocdr'], 'sreg': b['sreg'],
                    'spl': b['spl'], 'sph': b['sph'],
                    'spmcsr': b['spmcsr'], 'spmcsrData': b['spmcsr_data'],
                    'rampz': b['rampz'], 'eearh': b['eearh'],
                    'eearl': b['eearl'], 'eecr': b['eecr'],
                    'eedr': b['eedr'], 'spmPc': b['spm_pc'],
                    'eepMode': b.get('eep_mode', 0),
                    'bsIrBits': b['bs_ir_bits'],
                    'bsOpValid': b['bs_op_valid'],
                    'bsOp0': b['bs_opcode'][0], 'bsOp1': b['bs_opcode'][1],
                    'bsOp2': b['bs_opcode'][2], 'bsOp3': b['bs_opcode'][3],
                    'bsOp4': b['bs_opcode'][4], 'bsOp5': b['bs_opcode'][5],
                    'bsBsrBits': b['bs_bsr_bits'],
                }
            for k, v in checks.items():
                if p.get(k) != v:
                    err('%s %s field %s table=%s source=%s' %
                        (kind, p['name'], k, p.get(k), v))

    cmp_entries('xmega', tables['xmega'], data['xmega'])
    cmp_entries('updi', tables['updi'], data['updi'])
    cmp_entries('debugwire', tables['debugwire'], data['debugwire'])
    cmp_entries('jtag', tables['jtag'], data['jtag'])

    return errors, stats

def main():
    import argparse
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--avrdude-src',
                    default=os.environ.get('AVRDUDE_SRC') or gen.DEFAULT_AVRDUDE_SRC,
                    help='optional avrdude src directory; default is the '
                         'vendored tools/avrdude_snapshot (offline)')
    args = ap.parse_args()
    src = gen.resolve_avrdude_source(args.avrdude_src)
    print('avrdude source:', src)
    errors, stats = check_tables(src)
    for k in sorted(stats):
        print('%s: %s' % (k, stats[k]))
    if errors:
        print('FAILED: %d error(s)' % len(errors))
        for e in errors[:80]:
            print('  ' + e)
        return 1
    print('OK: device tables are internally consistent and source-matched')
    return 0

if __name__ == '__main__':
    sys.exit(main())
