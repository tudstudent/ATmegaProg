#!/usr/bin/env python3
"""Generate src/targets/prog_device_db.cpp from avrdude primary sources.

Offline/reproducible by default: the tool reads a vendored, gzipped snapshot
of the three required avrdude files from tools/avrdude_snapshot/
(manifest.json records the exact avrdude commit and SHA-256 hashes), so a
fresh clone needs no external avrdude checkout or network. Override
--avrdude-src or AVRDUDE_SRC to verify/regenerate against a full avrdude
checkout; if an override lacks avrdude.conf.in the tool warns and falls back
to the vendored snapshot.

Sources:
  avrdude.conf.in       part definitions (signature, nvm_base, family_id,
                        prog_modes, ocdrev, memory geometries/offsets/page
                        sizes, boot_section_size)
  avrintel.c            register files per classic AVR part (EEPROM/SPM/
                        RAMPZ/DWDR I/O addresses)
  pickit5_lut_dw.c      Microchip debugWIRE scripts per part; the
                        WriteProgmem script's D2 IN/OUT DWDR operand is
                        the device's DWDR I/O address for parts that do
                        not expose cpu.dwdr in avrintel.c
  tools/classic_jtag_bsdl.json
                        classic AVR JTAG BSDL/datasheet metadata (BSR/IR
                        lengths, public opcodes, page-mode generation)
                        with exact source citation per group; cross-checked
                        against avrdude.conf IDCODE part numbers and the
                        avrintel register maps.
NVM controller (SIB NVM version) mapping for UPDI families is derived from
Microchip device-pack ATDF NVMCTRL register layouts (Microchip.AVR-Dx_DFP
2.8.343, AVR-Ex_DFP 2.13.241, AVR-Lx_DFP 1.4.50, AVR-Sx_DFP 1.2.26,
ATmega_DFP 3.6.299, ATtiny_DFP 3.4.278) and the avrdude serialupdi/updi_nvm
implementation, cross-checked with Microchip pymcuprog serialupdi mapping.
"""
import argparse
import gzip
import json
import os
import re
import sys
from pathlib import Path

SNAPSHOT_AVRDUDE_SRC = Path(__file__).resolve().parent / 'avrdude_snapshot'
DEFAULT_AVRDUDE_SRC = str(SNAPSHOT_AVRDUDE_SRC)
REQUIRED_AVRDUDE_FILES = ('avrdude.conf.in', 'avrintel.c', 'pickit5_lut_dw.c')
CLASSIC_JTAG_BSDL_PATH = Path(__file__).resolve().parent / 'classic_jtag_bsdl.json'


def resolve_avrdude_source(src=None):
    """Return a source dir containing the required files.

    Unset/empty/path-missing -> vendored offline snapshot (with a note when
    an explicit override was ignored). A full external avrdude checkout
    (AVRDUDE_SRC/--avrdude-src) is optional and only used when it contains
    the required files.
    """
    candidate = Path(src) if src else SNAPSHOT_AVRDUDE_SRC
    if all((candidate / name).is_file() or (candidate / (name + '.gz')).is_file()
           for name in REQUIRED_AVRDUDE_FILES):
        return candidate
    if candidate != SNAPSHOT_AVRDUDE_SRC:
        print('NOTE: avrdude source override %s lacks required files; '
              'using vendored snapshot %s' % (candidate, SNAPSHOT_AVRDUDE_SRC),
              file=sys.stderr)
    return SNAPSHOT_AVRDUDE_SRC


def open_text(path):
    """Open a plain file or its .gz sibling (vendored snapshot)."""
    path = Path(path)
    if path.is_file():
        return open(path, encoding='utf-8', errors='replace')
    gz = path.with_name(path.name + '.gz')
    if gz.is_file():
        return gzip.open(gz, mode='rt', encoding='utf-8', errors='replace')
    raise FileNotFoundError(
        'required avrdude source missing: %s (or %s); use the vendored '
        'snapshot or set AVRDUDE_SRC to a full avrdude/src checkout' % (path, gz))

# ---------------------------------------------------------------------------
# avrdude.conf parser (inheritance-resolving)
# ---------------------------------------------------------------------------

def unq(v):
    v = v.strip()
    if len(v) >= 2 and v[0] == '"' and v[-1] == '"':
        return v[1:-1]
    return v

def parse_conf(path):
    parts = {}
    cur = None
    in_mem = None
    with open_text(path) as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith('#'):
                continue
            if line.startswith('part'):
                m = re.match(r'part(?:\s+parent\s+"([^"]*)")?\s*(?:#\s*(.*))?$', line)
                if not m:
                    continue
                cur = {'parent': m.group(1) if m else None, 'mem': {}, '_order': len(parts)}
                in_mem = None
                continue
            if cur is None:
                continue
            if line.startswith('memory "'):
                m = re.match(r'memory "([^"]+)"', line)
                in_mem = m.group(1)
                cur['mem'][in_mem] = {}
                continue
            if line == ';':
                if in_mem is not None:
                    in_mem = None
                else:
                    pid = cur.get('id')
                    if pid:
                        parts[unq(pid)] = cur
                    cur = None
                continue
            if in_mem is not None:
                m = re.match(r'(\w+)\s*=\s*([^;]+);', line)
                if m:
                    cur['mem'][in_mem][m.group(1)] = unq(m.group(2))
                continue
            m = re.match(r'(\w+)\s*=\s*([^;]+);', line)
            if m:
                cur[m.group(1)] = unq(m.group(2))

    def resolve(pid, stack=()):
        if pid in stack:
            raise RuntimeError('parent cycle: %s' % (stack + (pid,)))
        p = parts[pid]
        if p['parent']:
            base = resolve(p['parent'], stack + (pid,))
            out = dict(base)
            out['mem'] = {k: dict(v) for k, v in base.get('mem', {}).items()}
            for k, v in p.items():
                if k == 'mem':
                    for mk, mv in v.items():
                        out['mem'].setdefault(mk, {}).update(mv)
                elif k not in ('parent', '_order'):
                    out[k] = v
            out['_order'] = p.get('_order', 0)
            out['_id'] = pid
            return out
        out = {k: (v if k != 'mem' else {mk: dict(mv) for mk, mv in v.items()})
               for k, v in p.items() if k != 'parent'}
        out['_id'] = pid
        return out

    return {pid: resolve(pid) for pid in parts}

def modes(p):
    return set(re.findall(r'PM_\w+', p.get('prog_modes', '')))

def ival(v, default=None):
    if v is None:
        return default
    try:
        return int(str(v).strip(), 0)
    except Exception:
        return default

def sigval(p):
    s = p.get('signature')
    if not s:
        return None
    vals = [int(x, 0) for x in s.split()]
    if len(vals) != 3:
        return None
    return tuple(vals)

def mem_val(p, name, key):
    return ival(p.get('mem', {}).get(name, {}).get(key))

# ---------------------------------------------------------------------------
# avrintel.c register parser
# ---------------------------------------------------------------------------

def parse_avrintel(path):
    with open_text(path) as f:
        txt = f.read()
    dev_rgf = {}
    lines = txt.splitlines()
    for i, line in enumerate(lines):
        m = re.match(r'\s*\{"([^"]+)",\s*\d+,\s*[^,]+,\s*\{0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+)\}, // ID', line)
        if m:
            blk = '\n'.join(lines[i:i + 6])
            rm = re.search(r'\d+,\s+(rgftab_\w+|\w+),\s+\d+,\s+UART', blk)
            dev_rgf[m.group(1)] = rm.group(1) if rm else None
    rgf = {}
    for m in re.finditer(r'const Register_file (rgftab_\w+)\[\d+\] = \{(.*?)\n\};', txt, re.S):
        regs = {}
        for rm in re.finditer(r'\{"([^"]+)",\s*(0x[0-9a-fA-F]+|\d+),\s*(\d+),\s*([^,]+),', m.group(2)):
            regs[rm.group(1)] = (int(rm.group(2), 0), int(rm.group(3)))
        rgf[m.group(1)] = regs
    return dev_rgf, rgf

# ---------------------------------------------------------------------------
# pickit5_lut_dw.c debugWIRE DWDR address parser
# ---------------------------------------------------------------------------

def parse_dw_lut(path):
    with open_text(path) as f:
        txt = f.read()
    arrays = {}
    for m in re.finditer(r'const unsigned char (\w+)\[(\d+)\] = \{(.*?)\};', txt, re.S):
        arrays[m.group(1)] = [int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]+', m.group(3))]
    wp_dwdr = {}
    for i in range(20):
        v = arrays.get('WriteProgmem_dw_%d' % i)
        if not v:
            continue
        for j in range(len(v) - 5):
            if v[j] == 0xFE and v[j + 1] == 0x0C and v[j + 4] == 0 and v[j + 5] == 0:
                wp_dwdr[i] = v[j + 2]
                break
    script = txt[txt.find('int get_pickit_dw_script'):]
    desc_dwdr = {}
    cur_cases = []
    for line in script.splitlines():
        mc = re.search(r'case\s+(\d+):\s*/\*\s*(.*?)\s*\*/', line)
        if mc:
            cur_cases.append(mc.group(2))
        ma = re.search(r'scr->WriteProgmem = WriteProgmem_dw_(\d+)', line)
        if ma:
            variant = int(ma.group(1))
            for name in cur_cases:
                desc_dwdr[name] = wp_dwdr.get(variant)
            cur_cases = []
    return desc_dwdr, arrays, txt

# ---------------------------------------------------------------------------
# Classic AVR JTAG (OCD + boundary-scan) table
# ---------------------------------------------------------------------------

def parse_classic_jtag_bsdl(path=CLASSIC_JTAG_BSDL_PATH):
    """Load the cited primary-source BSDL/page-mode manifest."""
    doc = json.loads(Path(path).read_text(encoding='utf-8'))
    opcodes = doc['opcodes']
    opcode_valid = int(doc['opcode_valid'])
    if len(opcodes) != 6:
        raise RuntimeError('classic JTAG manifest opcodes must have 6 classes')
    by_part = {}
    for grp in doc['groups']:
        for pn in grp['part_numbers']:
            key = int(pn, 16)
            if key in by_part:
                raise RuntimeError('duplicate classic JTAG part number 0x%04X' % key)
            by_part[key] = {
                'bsr_bits': int(grp['bsr_bits']),
                'ir_bits': int(grp['ir_bits']),
                'page_mode': int(grp['page_mode']),
                'opcodes': opcodes,
                'opcode_valid': opcode_valid,
                'source': grp['source'],
            }
    return by_part

# avrintel register tables absent/null for a base part; borrow the identical
# picoPower sibling listed in avrdude.conf (same signature and die).
JCLASSIC_REG_ALIASES = {
    'ATmega165': 'ATmega165P',
    'ATmega169': 'ATmega169P',
}

def classic_jtag_regs(desc, dev_rgf, rgf):
    for cand in (desc, JCLASSIC_REG_ALIASES.get(desc)):
        if cand and cand in dev_rgf and dev_rgf[cand] in rgf:
            return rgf[dev_rgf[cand]]
    return {}

def classic_jtag_ocd_rev(p, desc):
    """Return the classic JTAG OCD revision from avrdude's ocdrev field."""
    raw = p.get('ocdrev')
    if raw is None or str(raw).strip() == '':
        raise RuntimeError('missing ocdrev for classic JTAG part ' + desc)
    value = ival(raw)
    if value is None or not (1 <= value <= 4):
        raise RuntimeError('invalid ocdrev for classic JTAG part %s: %r '
                           '(expected 1..4)' % (desc, raw))
    return value

def extract_classic_jtag(parts, dev_rgf, rgf, manifest_by_part):
    out = []
    for pid, p in sorted(parts.items(), key=lambda kv: kv[1].get('_order', 0)):
        if pid.startswith('.') or 'PM_JTAG' not in modes(p):
            continue
        sig = sigval(p)
        if not sig:
            continue
        desc = p.get('desc', '')
        if desc.startswith('ATxmega'):
            continue
        ocd_rev = classic_jtag_ocd_rev(p, desc)
        jtag_part = (sig[1] << 8) | sig[2]
        grp = manifest_by_part.get(jtag_part)
        if grp is None:
            raise RuntimeError('classic JTAG part missing from BSDL manifest: %s 0x%04X'
                               % (desc, jtag_part))
        regs = classic_jtag_regs(desc, dev_rgf, rgf)

        def r(*names):
            for n in names:
                if n in regs:
                    return regs[n]
            return None

        idr = ival(p.get('idr'))
        ocd_reg = r('jtag.ocdr')
        if idr is None and ocd_reg:
            idr = ocd_reg[0]
        if idr is None:
            raise RuntimeError('missing OCDR/idr for ' + desc)
        if ocd_reg and ocd_reg[0] != idr:
            raise RuntimeError('OCDR mismatch for %s: idr=0x%02X avrintel=0x%02X'
                               % (desc, idr, ocd_reg[0]))

        spm_data = ival(p.get('spmcr'))
        spm_reg = r('boot_load.spmcsr', 'cpu.spmcsr', 'boot_load.spmcr',
                    'spm.spmcsr')
        if spm_reg and spm_data is not None and spm_reg[0] + 0x20 != spm_data:
            raise RuntimeError('SPMCSR mismatch for %s: conf=0x%02X avrintel=0x%02X'
                               % (desc, spm_data, spm_reg[0] + 0x20))
        if spm_data is None:
            if spm_reg is None:
                raise RuntimeError('missing SPMCSR for ' + desc)
            spm_data = spm_reg[0] + 0x20
        spm_io = spm_data - 0x20
        if 1 <= spm_io <= 0x3F:
            spmcsr, spmcsr_data = spm_io, 0
        elif 0x40 <= spm_io <= 0x5F:
            # Extended I/O register (e.g. ATmega64/128 SPMCSR at data 0x68):
            # not addressable by OUT/IN, table carries the data-space address.
            spmcsr, spmcsr_data = 0, spm_data
        else:
            raise RuntimeError('invalid SPMCSR data address for %s: 0x%02X'
                               % (desc, spm_data))

        eecr_data = ival(p.get('eecr'))
        eecr_reg = r('eeprom.eecr')
        if eecr_reg and eecr_data is not None and eecr_reg[0] + 0x20 != eecr_data:
            raise RuntimeError('EECR mismatch for %s: conf=0x%02X avrintel=0x%02X'
                               % (desc, eecr_data, eecr_reg[0] + 0x20))
        if eecr_data is None:
            if eecr_reg is None:
                raise RuntimeError('missing EECR for ' + desc)
            eecr_data = eecr_reg[0] + 0x20
        eecr = eecr_data - 0x20
        if not (1 <= eecr <= 0x3F):
            raise RuntimeError('invalid EECR I/O address for ' + desc)
        eear = r('eeprom.eear')
        eearl_reg = r('eeprom.eearl')
        eearh_reg = r('eeprom.eearh')
        if eear:
            eearl = eear[0]
            eearh = eear[0] + 1 if eear[1] >= 2 else 0
        else:
            if not (eearl_reg and eearh_reg):
                raise RuntimeError('missing EEAR for ' + desc)
            eearl, eearh = eearl_reg[0], eearh_reg[0]
        eedr_reg = r('eeprom.eedr')
        if not eedr_reg:
            raise RuntimeError('missing EEDR for ' + desc)
        eedr = eedr_reg[0]
        for name, val in [('ocdr', idr), ('eearh', eearh), ('eearl', eearl),
                          ('eecr', eecr), ('eedr', eedr)]:
            if not (1 <= val <= 0x3F):
                raise RuntimeError('bad %s for %s: 0x%02X' % (name, desc, val))

        sreg_reg = r('cpu.sreg')
        sreg = sreg_reg[0] if sreg_reg else 0x3F
        sp = r('cpu.sp')
        spl = sp[0] if sp else 0x3D
        sph = (sp[0] + 1) if (sp and sp[1] >= 2) else 0
        if not (1 <= sreg <= 0x3F and 1 <= spl <= 0x3F and sph <= 0x3F):
            raise RuntimeError('bad SREG/SP for ' + desc)

        fl_b, fl_s, fl_p = geom(p, 'flash')
        ee_b, ee_s, ee_p = geom(p, 'eeprom')
        if not fl_s or not fl_p:
            raise RuntimeError('missing flash geometry for ' + desc)
        if ee_s and not ee_p:
            ee_p = 1
        if not ee_p:
            raise RuntimeError('missing EEPROM geometry for ' + desc)

        rampz = 0
        if fl_s > 0x10000:
            rz_reg = r('cpu.rampz')
            rz_conf = ival(p.get('rampz'))
            if rz_reg:
                rampz = rz_reg[0]
            elif rz_conf is not None:
                rampz = rz_conf
            else:
                raise RuntimeError('missing RAMPZ for >64KiB part ' + desc)
            if rz_conf is not None and rz_conf != rampz:
                raise RuntimeError('RAMPZ mismatch for ' + desc)
            if not (1 <= rampz <= 0x3F):
                raise RuntimeError('bad RAMPZ for ' + desc)

        flags = 0x02  # OCD register/debug data present (all PM_JTAG parts)
        if grp['bsr_bits'] > 0:
            flags |= 0x01
        if fl_s > 0x20000:
            flags |= 0x04
        spm_pc = 0
        if fl_s <= 0x20000:
            spm_pc = ((fl_s // 2) - (fl_p // 2)) & 0xFFFF
        elif grp['bsr_bits'] > 0:
            pass
        opcodes = grp['opcodes']
        op_valid = grp['opcode_valid']
        ir_bits = grp['ir_bits']
        if not (1 <= ir_bits <= 32):
            raise RuntimeError('bad IR length for %s' % desc)
        for cls, op in enumerate(opcodes):
            if op_valid & (1 << cls):
                if op < 0 or (ir_bits < 32 and op >= (1 << ir_bits)):
                    raise RuntimeError('opcode %d out of IR range for %s'
                                       % (cls, desc))
        if grp['page_mode'] not in (1, 2):
            raise RuntimeError('bad page mode for ' + desc)

        entry = {
            'name': desc,
            'aliases': [desc],
            'sig': sig,
            'jtag_part': jtag_part,
            'flags': flags,
            'page_mode': grp['page_mode'],
            'ocd_rev': ocd_rev,
            'flash_page': fl_p,
            'flash_size': fl_s,
            'eep_page': ee_p,
            'eep_size': ee_s,
            'ocdr': idr,
            'sreg': sreg,
            'spl': spl,
            'sph': sph,
            'spmcsr': spmcsr,
            'spmcsr_data': spmcsr_data,
            'rampz': rampz,
            'eearh': eearh,
            'eearl': eearl,
            'eecr': eecr,
            'eedr': eedr,
            'spm_pc': spm_pc,
            'eep_mode': 0,
            'bs_ir_bits': ir_bits,
            'bs_bsr_bits': grp['bsr_bits'],
            'bs_op_valid': op_valid,
            'bs_opcode': list(opcodes),
        }
        out.append(entry)
    return out

# ---------------------------------------------------------------------------
# UPDI family -> SIB NVM version mapping
# ---------------------------------------------------------------------------
# Sources: Microchip ATDF NVMCTRL module/register layouts and avrdude
# serialupdi NVM drivers:
#   '0' tinyAVR 0/1/2 and megaAVR 0 (NVMCTRL v0: STATUS +0x02, 16-bit datalink)
#   '2' AVR-DA/DB/DD (NVMCTRL v2: word-oriented 24-bit, STATUS +0x02)
#   '3' AVR-EA (page-oriented, CTRLB/INTCTRL+4/STATUS+6, no CTRLC)
#   '4' AVR-DU (word-oriented 24-bit, STATUS +0x06)
#   '5' AVR-EB / AVR-LA (page-oriented 24-bit, STATUS +0x06, CTRLC +0x02)
#   '6' AVR-SD (NVMCTRL FS v1 layout: STATUS +0x07, DATA 4 bytes, FLWR 0x02)
UPDI_FAMILY_BLOCKS = {
    '.avr8x': ('0', 'AVR'),
    '.avr8x_tiny': ('0', 'tinyAVR'),
    '.avr8x_mega': ('0', 'megaAVR'),
    '.avr-da-db': ('2', 'AVR'),
    '.avr-dd-du': ('2', 'AVR'),   # DD -> 2; DU overridden below
    '.avr-ex': ('3', 'AVR'),      # EA -> 3; EB overridden below
    '.avr-lx': ('5', 'AVR'),
    '.avr-sx': ('6', 'AVR'),
}

def updi_version_for(part):
    pid = part.get('_id', '')
    desc = part.get('desc', '')
    # Walk parent chain using ids; we store _id only on resolved part, so use
    # desc/id naming which is stable in avrdude.conf.
    if pid.startswith('16du') or pid.startswith('32du') or pid.startswith('64du'):
        return '4', 'AVR'
    if pid.startswith('16ea') or pid.startswith('32ea') or pid.startswith('64ea') or pid.startswith('8ea'):
        return '3', 'AVR'
    if pid.startswith('16eb') or pid.startswith('32eb'):
        return '5', 'AVR'
    if pid.startswith('16la') or pid.startswith('32la'):
        return '5', 'AVR'
    if pid.startswith('32sd'):
        return '6', 'AVR'
    if part.get('family_id', '').strip() == 'tinyAVR':
        return '0', 'tinyAVR'
    if part.get('family_id', '').strip() == 'megaAVR':
        return '0', 'megaAVR'
    # DA/DB/DD and anything else under .avr-da-db / .avr-dd-du
    return '2', 'AVR'

# ---------------------------------------------------------------------------
# Extraction
# ---------------------------------------------------------------------------

XMEGA_FIELDS = [
    'flash', 'application', 'boot', 'eeprom', 'usersig', 'fuses', 'lock',
    'prodsig', 'calibration', 'signature',
]

def geom(p, name):
    return (mem_val(p, name, 'offset') or 0,
            mem_val(p, name, 'size') or 0,
            mem_val(p, name, 'page_size') or 0)

def extract_xmega(parts):
    out = []
    for pid, p in parts.items():
        if 'PM_PDI' not in modes(p):
            continue
        sig = sigval(p)
        if not sig or pid.startswith('.'):
            continue
        desc = p.get('desc', '')
        if not desc.startswith('ATxmega'):
            continue
        nvm_base = ival(p.get('nvm_base'))
        if nvm_base is None:
            raise RuntimeError('missing nvm_base for ' + desc)
        entry = {
            'name': desc,
            'aliases': [desc],
            'sig': sig,
            'flags': 1 | (2 if 'PM_XMEGAJTAG' in modes(p) else 0),
            'jtag_part': ((sig[1] << 8) | sig[2]),
            'nvm_base': 0x01000000 | nvm_base,
        }
        for loc, f in [('flash', 'flash'), ('application', 'app'),
                       ('boot', 'boot'), ('eeprom', 'eep'),
                       ('usersig', 'user'), ('fuses', 'fuse'),
                       ('lock', 'lock'), ('prodsig', 'prodsig'),
                       ('calibration', 'calib'), ('signature', 'sigmem')]:
            base, size, page = geom(p, loc)
            entry[f + '_base'] = base
            entry[f + '_size'] = size
            entry[f + '_page'] = page
        if entry['eep_page'] == 0:
            raise RuntimeError('missing eeprom page for ' + desc)
        out.append(entry)
    return out

def extract_updi(parts):
    out = []
    for pid, p in parts.items():
        if 'PM_UPDI' not in modes(p):
            continue
        sig = sigval(p)
        if not sig or pid.startswith('.'):
            continue
        desc = p.get('desc', '')
        nvm_base = ival(p.get('nvm_base'))
        if nvm_base is None:
            raise RuntimeError('missing nvm_base for ' + desc)
        ver, fam = updi_version_for(p)
        fl_b, fl_s, fl_p = geom(p, 'flash')
        ee_b, ee_s, ee_p = geom(p, 'eeprom')
        ur_b, ur_s, ur_p = geom(p, 'userrow')
        # avrdude.conf omits page_size on byte-granular EEPROM/userrow
        # memories (e.g. AVR-Dx EEPROM); Microchip ATDF/pymcuprog define
        # those as 1-byte pages.
        if ee_s and not ee_p:
            ee_p = 1
        if ur_s and not ur_p:
            ur_p = 1
        fu_b, fu_s, _ = geom(p, 'fuses')
        lo_b, lo_s, _ = geom(p, 'lock')
        sg_b, sg_s, _ = geom(p, 'signature')
        boot_section = ival(p.get('boot_section_size'), 0)
        if boot_section > fl_s:
            boot_section = 0
        app_s = fl_s - boot_section
        entry = {
            'name': desc,
            'aliases': [desc],
            'sig': sig,
            'family': fam,
            'nvm_ver': ver,
            'hvupdi': ival(p.get('hvupdi_variant'), 0),
            'nvm_base': nvm_base,
            'flash_base': fl_b, 'flash_size': fl_s, 'flash_page': fl_p,
            'app_base': fl_b, 'app_size': app_s,
            'boot_base': fl_b + app_s, 'boot_size': boot_section,
            'eep_base': ee_b, 'eep_size': ee_s, 'eep_page': ee_p,
            'user_base': ur_b, 'user_size': ur_s, 'user_page': ur_p,
            'fuse_base': fu_b, 'fuse_size': fu_s,
            'lock_base': lo_b, 'lock_size': lo_s,
            'sig_base': sg_b, 'sig_size': sg_s,
        }
        out.append(entry)
    return out

def debugwire_regs(parts, dev_rgf, rgf, desc_dwdr, aliases):
    desc_to_info = {}
    for pid, p in parts.items():
        if 'PM_debugWIRE' not in modes(p):
            continue
        sig = sigval(p)
        if not sig or pid.startswith('.'):
            continue
        desc = p.get('desc', '')
        # register data: direct or alias target
        regs = {}
        target = aliases.get(desc, desc)
        if target in dev_rgf and dev_rgf[target] in rgf:
            regs = rgf[dev_rgf[target]]
        # if missing reg table, try base alias chain
        if not regs and desc in dev_rgf and dev_rgf[desc] in rgf:
            regs = rgf[dev_rgf[desc]]
        def g(*names):
            for n in names:
                if n in regs:
                    return regs[n]
            return None
        dw = g('cpu.dwdr')
        spm = g('cpu.spmcsr', 'boot_load.spmcsr', 'spm.spmcsr')
        eear = g('eeprom.eear')
        eearl = g('eeprom.eearl')
        eearh = g('eeprom.eearh')
        eecr = g('eeprom.eecr')
        eedr = g('eeprom.eedr')
        rampz = g('cpu.rampz')
        dwdr = dw[0] if dw else desc_dwdr.get(desc)
        if dwdr is None:
            dwdr = desc_dwdr.get(target)
        if dwdr is None:
            raise RuntimeError('no DWDR address for %s (target %s)' % (desc, target))
        eearh_addr = 0
        eearl_addr = None
        if eear:
            eearl_addr = eear[0]
            if eear[1] >= 2:
                eearh_addr = eear[0] + 1
        if eearl:
            eearl_addr = eearl[0]
        if eearh:
            eearh_addr = eearh[0]
        if eearl_addr is None:
            raise RuntimeError('no EEAR for ' + desc)
        if not (spm and eecr and eedr):
            raise RuntimeError('missing reg for %s: spm=%s eecr=%s eedr=%s' % (desc, spm, eecr, eedr))
        fl_s = mem_val(p, 'flash', 'size')
        fl_p = mem_val(p, 'flash', 'page_size')
        ee_s = mem_val(p, 'eeprom', 'size')
        ee_p = mem_val(p, 'eeprom', 'page_size') or 1
        if not fl_s or not fl_p:
            raise RuntimeError('missing flash geometry for ' + desc)
        spm_pc = ((fl_s // 2) - (fl_p // 2)) & 0xFFFF
        # RAMPZ only meaningful/needed for >64 KiB flash (all current debugWIRE
        # parts are <= 64 KiB, but keep the table field general).
        rampz_addr = rampz[0] if (rampz and fl_s > 0x10000) else 0
        entry = {
            'name': desc,
            'aliases': [desc],
            'sig': sig,
            'flash_page': fl_p,
            'flash_size': fl_s,
            'eep_size': ee_s,
            'eep_page': ee_p,
            'dwdr': dwdr,
            'spmcsr': spm[0],
            'eearh': eearh_addr,
            'eearl': eearl_addr,
            'eecr': eecr[0],
            'eedr': eedr[0],
            'rampz': rampz_addr,
            'spm_pc': spm_pc,
            'eep_mode': 0,
        }
        desc_to_info[desc] = entry
    return desc_to_info

# parts not present in pickit5_lut_dw.c / avrintel.c under their own name
# ATA66xx/ATA5505/ATA664251 are automotive AVR + LIN combos with the same
# AVR die/signature as the listed base part; LGT8F clones share the Atmel
# signature and register map; AT90PWM2 shares the AT90PWM3 datasheet/register
# map (same signature); ATmega32HVE2 uses the ATmega64HVE2 HVE2 register map.
DEBUGWIRE_ALIASES = {
    'ATA6612C': 'ATmega88', 'ATA6613C': 'ATmega168',
    'ATA6614Q': 'ATmega328P', 'ATA6616C': 'ATtiny87',
    'ATA6617C': 'ATtiny167', 'ATA5505': 'ATtiny167',
    'ATA664251': 'ATtiny167',
    'LGT8F168P': 'ATmega168P', 'LGT8F328P': 'ATmega328P',
    'LGT8F88P': 'ATmega88P',
    'AT90PWM2': 'AT90PWM3',
    'ATmega32HVE2': 'ATmega64HVE2',
    'ATmega16HVBrevB': 'ATmega16HVB',
    'ATmega32HVBrevB': 'ATmega32HVB',
    'ATtiny13A': 'ATtiny13', 'ATtiny2313A': 'ATtiny2313',
    'ATtiny24A': 'ATtiny24', 'ATtiny44A': 'ATtiny44',
    'ATtiny84A': 'ATtiny84', 'ATtiny261A': 'ATtiny261',
    'ATtiny461A': 'ATtiny461', 'ATtiny861A': 'ATtiny861',
    'ATtiny1634R': 'ATtiny1634', 'ATtiny828R': 'ATtiny828',
    'ATmegaS64M1': 'ATmega64M1',
    # blank 2313A/2313 (non-A) differ only in DWDR address (0x27 vs 0x1F);
    # both signatures are identical (handled as alt DWDR below).
}

def merge_entries(entries, kind, key_fields):
    """Deduplicate by signature; merge identical/compatible profiles.

    Returns (unique_entries, alias_groups). Conflicting offsets/bases raise;
    for sizes/pages take the smaller (conservative) value and record an
    ambiguity note; flags OR together; names collect aliases.
    """
    groups = {}
    for e in entries:
        groups.setdefault(tuple(e['sig']), []).append(e)
    out = []
    ambiguity_notes = []
    for sig, es in sorted(groups.items(), key=lambda kv: kv[1][0]['name']):
        base = dict(es[0])
        base['aliases'] = [x['name'] for x in es]
        for other in es[1:]:
            for k in base:
                if k in ('name', 'aliases'):
                    continue
                a, b = base[k], other[k]
                if a == b:
                    continue
                if k in ('flash_base', 'app_base', 'boot_base', 'eep_base',
                         'user_base', 'fuse_base', 'lock_base', 'prodsig_base',
                         'calib_base', 'sigmem_base', 'nvm_base'):
                    raise RuntimeError('conflicting %s for %s: %s vs %s' %
                                       (k, base['name'], a, b))
                if k in ('flash_size', 'app_size', 'boot_size', 'eep_size',
                         'user_size', 'fuse_size', 'lock_size', 'prodsig_size',
                         'calib_size', 'sigmem_size'):
                    base[k] = min(a, b)
                    ambiguity_notes.append((kind, sig, k, a, b, base[k]))
                elif k in ('flash_page', 'app_page', 'boot_page', 'eep_page',
                           'user_page', 'prodsig_page'):
                    vals = [v for v in (a, b) if v]
                    base[k] = min(vals) if vals else 0
                    ambiguity_notes.append((kind, sig, k, a, b, base[k]))
                elif k == 'flags':
                    base[k] = a | b
                elif k == 'ocd_rev':
                    raise RuntimeError('conflicting ocdrev for %s: %s vs %s' %
                                       (base['name'], a, b))
                elif k == 'eearh' and (a == 0 or b == 0) and base.get('eep_size', 0) <= 256:
                    # One source omits EEARH for <=256-byte EEPROM parts;
                    # skipping the high-byte write is safe for both.
                    base[k] = 0
                    ambiguity_notes.append((kind, sig, k, a, b, base[k]))
                elif k == 'dwdr':
                    # handled specially by caller for ATtiny2313 pair
                    ambiguity_notes.append((kind, sig, k, a, b, a))
                else:
                    raise RuntimeError('conflicting %s for %s: %s vs %s' %
                                       (k, base['name'], a, b))
        out.append(base)
    return out, ambiguity_notes

def build(avrdude_src=None):
    src = resolve_avrdude_source(avrdude_src)
    parts = parse_conf(src / 'avrdude.conf.in')
    dev_rgf, rgf = parse_avrintel(src / 'avrintel.c')
    desc_dwdr, dw_arrays, dw_txt = parse_dw_lut(src / 'pickit5_lut_dw.c')

    # DebugWIRE entries
    dw_map = debugwire_regs(parts, dev_rgf, rgf, desc_dwdr, DEBUGWIRE_ALIASES)
    # apply aliases for missing descriptions
    for desc, tgt in DEBUGWIRE_ALIASES.items():
        if desc in dw_map:
            continue
        # find parts entry by desc, construct from target then override name/sig/geometry
        p = next((p for p in parts.values() if p.get('desc') == desc and 'PM_debugWIRE' in modes(p)), None)
        if not p:
            continue
        if tgt not in dw_map:
            raise RuntimeError('alias target %s missing for %s' % (tgt, desc))
        e = dict(dw_map[tgt])
        e['name'] = desc
        e['aliases'] = [desc]
        sig = sigval(p)
        if sig:
            e['sig'] = sig
        # per-part flash/eeprom geometry
        fl_s = mem_val(p, 'flash', 'size')
        fl_p = mem_val(p, 'flash', 'page_size')
        ee_s = mem_val(p, 'eeprom', 'size')
        ee_p = mem_val(p, 'eeprom', 'page_size') or 1
        if fl_s and fl_p:
            e['flash_size'] = fl_s
            e['flash_page'] = fl_p
            e['spm_pc'] = ((fl_s // 2) - (fl_p // 2)) & 0xFFFF
        if ee_s:
            e['eep_size'] = ee_s
            e['eep_page'] = ee_p
        dw_map[desc] = e
    # collect in avrdude.conf order
    dw_entries = []
    for pid, p in sorted(parts.items(), key=lambda kv: kv[1].get('_order', 0)):
        if 'PM_debugWIRE' not in modes(p) or pid.startswith('.'):
            continue
        sig = sigval(p)
        if not sig:
            continue
        desc = p.get('desc', '')
        if desc not in dw_map:
            raise RuntimeError('missing debugWIRE data for ' + desc)
        dw_entries.append(dict(dw_map[desc]))

    # Special-case the ATtiny2313 / ATtiny2313A signature collision:
    # avrdude scripts place DWDR at 0x1F (ATtiny2313) vs 0x27 (ATtiny2313A).
    # Store primary 0x1F and alternate 0x27 so firmware can probe both.
    for e in dw_entries:
        e.setdefault('dwdr_alt', 0)
    groups = {}
    for e in dw_entries:
        groups.setdefault(tuple(e['sig']), []).append(e)
    for sig, es in groups.items():
        if sig == (0x1e, 0x91, 0x0a) and len(es) >= 2:
            addrs = sorted(set(x['dwdr'] for x in es))
            if addrs == [0x1f, 0x27]:
                es[0]['dwdr'] = 0x1f
                es[0]['dwdr_alt'] = 0x27
                es[0]['flags'] = 1  # ambiguous DWDR probe
                for x in es[1:]:
                    x['dwdr'] = 0x1f
                    x['dwdr_alt'] = 0x27
                    x['flags'] = 1
    dw_unique, dw_notes = merge_entries(dw_entries, 'debugWIRE', None)
    # merge_entries currently treats dwdr conflict: for 2313 pair, values made
    # identical above, so no conflict.

    xmega_unique, xmega_notes = merge_entries(extract_xmega(parts), 'XMEGA', None)
    upd_unique, upd_notes = merge_entries(extract_updi(parts), 'UPDI', None)
    jtag_manifest = parse_classic_jtag_bsdl()
    jtag_unique, jtag_notes = merge_entries(
        extract_classic_jtag(parts, dev_rgf, rgf, jtag_manifest), 'JTAG', None)
    return {
        'xmega': xmega_unique,
        'updi': upd_unique,
        'debugwire': dw_unique,
        'jtag': jtag_unique,
        'notes': xmega_notes + upd_notes + dw_notes + jtag_notes,
    }

def cstr(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

def u32(v):
    return '0x%08Xu' % (v & 0xFFFFFFFF)

def u16(v):
    return '0x%04Xu' % (v & 0xFFFF)

def u8(v):
    return '0x%02Xu' % (v & 0xFF)

def emit_cpp(data):
    L = []
    L.append('/*')
    L.append('  prog_device_db.cpp')
    L.append('  part of ATmegaProg-fixture')
    L.append('')
    L.append('  AUTO-GENERATED by tools/gen_device_tables.py from avrdude sources:')
    L.append('    src/avrdude.conf.in, src/avrintel.c, src/pickit5_lut_dw.c')
    L.append('    tools/classic_jtag_bsdl.json (primary BSDL/datasheet metadata)')
    L.append('  Do not edit by hand; regenerate with:')
    L.append('    python tools/gen_device_tables.py --write')
    L.append('  The table entries are in PROGMEM; see prog_device_db.h for the')
    L.append('  public lookup/getters and prog_device_apply.* for session binding.')
    L.append('*/')
    L.append('')
    L.append('#include "../config.h"')
    L.append('#include "../hal/pgm_compat.h"')
    L.append('#include "prog_device_db.h"')
    L.append('')
    L.append('const ProgXmegaDevice kXmegaDevices[] PROGMEM = {')
    for e in data['xmega']:
        if len(e['name']) > 19:
            raise RuntimeError('name too long: ' + e['name'])
        L.append('  {')
        L.append('    %s, {%s, %s, %s}, %s, %s,' % (
            cstr(e['name']), u8(e['sig'][0]), u8(e['sig'][1]), u8(e['sig'][2]),
            u8(e['flags']), u16(e['jtag_part'])))
        L.append('    %s, %s, %s,' % (u32(e['nvm_base']), u16(e['eep_page']),
                                      u16(e['flash_page'])))
        L.append('    %s, %s, %s, %s, %s,' % (
            u32(e['flash_base']), u32(e['flash_size']),
            u32(e['app_base']), u32(e['app_size']), u16(e['app_page'])))
        L.append('    %s, %s, %s,' % (
            u32(e['boot_base']), u32(e['boot_size']), u16(e['boot_page'])))
        L.append('    %s, %s, %s,' % (
            u32(e['eep_base']), u32(e['eep_size']), u16(e['eep_page'])))
        L.append('    %s, %s, %s,' % (
            u32(e['user_base']), u32(e['user_size']), u16(e['user_page'])))
        L.append('    %s, %s, %s, %s,' % (
            u32(e['fuse_base']), u32(e['fuse_size']),
            u32(e['lock_base']), u32(e['lock_size'])))
        L.append('    %s, %s, %s, %s, %s,' % (
            u32(e['prodsig_base']), u32(e['prodsig_size']),
            u16(e['prodsig_page']), u32(e['calib_base']), u32(e['calib_size'])))
        L.append('    %s, %s' % (u32(e['sigmem_base']), u16(e['sigmem_size'])))
        L.append('  },  // %s' % ', '.join(e.get('aliases', [e['name']])))
    L.append('};')
    L.append('const uint16_t kXmegaDeviceCount =')
    L.append('    (uint16_t)(sizeof(kXmegaDevices) / sizeof(kXmegaDevices[0]));')
    L.append('')
    L.append('const ProgUpdiDevice kUpdiDevices[] PROGMEM = {')
    fam_map = {'tinyAVR': 'PROG_UPDI_FAMILY_TINYAVR',
               'megaAVR': 'PROG_UPDI_FAMILY_MEGAAVR',
               'AVR': 'PROG_UPDI_FAMILY_AVR'}
    for e in data['updi']:
        if len(e['name']) > 19:
            raise RuntimeError('name too long: ' + e['name'])
        L.append('  {')
        L.append('    %s, {%s, %s, %s}, %s, %s, %s, %s,' % (
            cstr(e['name']), u8(e['sig'][0]), u8(e['sig'][1]), u8(e['sig'][2]),
            fam_map[e['family']], u8(ord(e['nvm_ver'])), u8(e['hvupdi']),
            u16(e['nvm_base'])))
        L.append('    %s, %s, %s,' % (
            u32(e['flash_base']), u32(e['flash_size']), u16(e['flash_page'])))
        L.append('    %s, %s, %s, %s,' % (
            u32(e['app_base']), u32(e['app_size']),
            u32(e['boot_base']), u32(e['boot_size'])))
        L.append('    %s, %s, %s,' % (
            u32(e['eep_base']), u32(e['eep_size']), u16(e['eep_page'])))
        L.append('    %s, %s, %s,' % (
            u32(e['user_base']), u32(e['user_size']), u16(e['user_page'])))
        L.append('    %s, %s, %s, %s,' % (
            u32(e['fuse_base']), u32(e['fuse_size']),
            u32(e['lock_base']), u32(e['lock_size'])))
        L.append('    %s, %s' % (u32(e['sig_base']), u16(e['sig_size'])))
        L.append('  },  // %s' % ', '.join(e.get('aliases', [e['name']])))
    L.append('};')
    L.append('const uint16_t kUpdiDeviceCount =')
    L.append('    (uint16_t)(sizeof(kUpdiDevices) / sizeof(kUpdiDevices[0]));')
    L.append('')
    L.append('const ProgDebugWireDevice kDebugWireDevices[] PROGMEM = {')
    for e in data['debugwire']:
        if len(e['name']) > 19:
            raise RuntimeError('name too long: ' + e['name'])
        L.append('  {')
        L.append('    %s, {%s, %s, %s}, %s,' % (
            cstr(e['name']), u8(e['sig'][0]), u8(e['sig'][1]), u8(e['sig'][2]),
            u8(e.get('flags', 0))))
        L.append('    %s, %s, %s, %s,' % (
            u16(e['flash_page']), u32(e['flash_size']),
            u16(e['eep_size']), u16(e['eep_page'])))
        L.append('    %s, %s, %s, %s, %s, %s, %s, %s,' % (
            u8(e['dwdr']), u8(e.get('dwdr_alt', 0)), u8(e['spmcsr']),
            u8(e['eearh']), u8(e['eearl']), u8(e['eecr']), u8(e['eedr']),
            u8(e['rampz'])))
        L.append('    %s, %s' % (u16(e['spm_pc']), u8(e.get('eep_mode', 0))))
        L.append('  },  // %s' % ', '.join(e.get('aliases', [e['name']])))
    L.append('};')
    L.append('const uint16_t kDebugWireDeviceCount =')
    L.append('    (uint16_t)(sizeof(kDebugWireDevices) / sizeof(kDebugWireDevices[0]));')
    L.append('')
    L.append('const ProgJtagDevice kClassicJtagDevices[] PROGMEM = {')
    for e in data['jtag']:
        if len(e['name']) > 19:
            raise RuntimeError('name too long: ' + e['name'])
        L.append('  {')
        L.append('    %s, {%s, %s, %s}, %s, %s,' % (
            cstr(e['name']), u8(e['sig'][0]), u8(e['sig'][1]), u8(e['sig'][2]),
            u8(e['flags']), u16(e['jtag_part'])))
        L.append('    %s, %s, %s, %s, %s, %s,' % (
            u8(e['page_mode']), u8(e['ocd_rev']), u16(e['flash_page']),
            u32(e['flash_size']), u16(e['eep_page']), u16(e['eep_size'])))
        L.append('    %s, %s, %s, %s, %s, %s, %s,' % (
            u8(e['ocdr']), u8(e['sreg']), u8(e['spl']), u8(e['sph']),
            u8(e['spmcsr']), u8(e['spmcsr_data']), u8(e['rampz'])))
        L.append('    %s, %s, %s, %s,' % (
            u8(e['eearh']), u8(e['eearl']), u8(e['eecr']), u8(e['eedr'])))
        L.append('    %s, %s,' % (u16(e['spm_pc']), u8(e.get('eep_mode', 0))))
        L.append('    %s, %s, {%s, %s, %s, %s, %s, %s}, %s' % (
            u8(e['bs_ir_bits']), u8(e['bs_op_valid']),
            u8(e['bs_opcode'][0]), u8(e['bs_opcode'][1]),
            u8(e['bs_opcode'][2]), u8(e['bs_opcode'][3]),
            u8(e['bs_opcode'][4]), u8(e['bs_opcode'][5]),
            u16(e['bs_bsr_bits'])))
        L.append('  },  // %s' % ', '.join(e.get('aliases', [e['name']])))
    L.append('};')
    L.append('const uint16_t kClassicJtagDeviceCount =')
    L.append('    (uint16_t)(sizeof(kClassicJtagDevices) / sizeof(kClassicJtagDevices[0]));')
    L.append('')
    L.append('uint16_t progDbXmegaCount(void) { return kXmegaDeviceCount; }')
    L.append('uint16_t progDbUpdiCount(void) { return kUpdiDeviceCount; }')
    L.append('uint16_t progDbDebugWireCount(void) { return kDebugWireDeviceCount; }')
    L.append('uint16_t progDbJtagCount(void) { return kClassicJtagDeviceCount; }')
    L.append('')
    L.append('bool progDbGetXmega(uint16_t idx, ProgXmegaDevice* out) {')
    L.append('  if (out == 0 || idx >= kXmegaDeviceCount) return false;')
    L.append('  memcpy_P(out, &kXmegaDevices[idx], sizeof(*out));')
    L.append('  return true;')
    L.append('}')
    L.append('bool progDbGetUpdi(uint16_t idx, ProgUpdiDevice* out) {')
    L.append('  if (out == 0 || idx >= kUpdiDeviceCount) return false;')
    L.append('  memcpy_P(out, &kUpdiDevices[idx], sizeof(*out));')
    L.append('  return true;')
    L.append('}')
    L.append('bool progDbGetDebugWire(uint16_t idx, ProgDebugWireDevice* out) {')
    L.append('  if (out == 0 || idx >= kDebugWireDeviceCount) return false;')
    L.append('  memcpy_P(out, &kDebugWireDevices[idx], sizeof(*out));')
    L.append('  return true;')
    L.append('}')
    L.append('bool progDbGetJtag(uint16_t idx, ProgJtagDevice* out) {')
    L.append('  if (out == 0 || idx >= kClassicJtagDeviceCount) return false;')
    L.append('  memcpy_P(out, &kClassicJtagDevices[idx], sizeof(*out));')
    L.append('  return true;')
    L.append('}')
    L.append('')
    L.append('bool progDbFindXmegaBySignature(uint8_t s0, uint8_t s1, uint8_t s2,')
    L.append('                                 uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kXmegaDeviceCount; i++) {')
    L.append('    if (pgm_read_byte(&kXmegaDevices[i].sig[0]) == s0 &&')
    L.append('        pgm_read_byte(&kXmegaDevices[i].sig[1]) == s1 &&')
    L.append('        pgm_read_byte(&kXmegaDevices[i].sig[2]) == s2) {')
    L.append('      *idx = i;')
    L.append('      return true;')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('bool progDbFindXmegaByJtagPart(uint16_t part, uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kXmegaDeviceCount; i++) {')
    L.append('    if (pgm_read_byte(&kXmegaDevices[i].flags) &')
    L.append('        PROG_XMEGA_FLAG_JTAG) {')
    L.append('      uint16_t jp = pgm_read_word(&kXmegaDevices[i].jtagPart);')
    L.append('      if (jp == part) {')
    L.append('        *idx = i;')
    L.append('        return true;')
    L.append('      }')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('bool progDbFindUpdiBySignature(uint8_t s0, uint8_t s1, uint8_t s2,')
    L.append('                                uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kUpdiDeviceCount; i++) {')
    L.append('    if (pgm_read_byte(&kUpdiDevices[i].sig[0]) == s0 &&')
    L.append('        pgm_read_byte(&kUpdiDevices[i].sig[1]) == s1 &&')
    L.append('        pgm_read_byte(&kUpdiDevices[i].sig[2]) == s2) {')
    L.append('      *idx = i;')
    L.append('      return true;')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('bool progDbFindDebugWireBySignature(uint8_t s0, uint8_t s1, uint8_t s2,')
    L.append('                                     uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kDebugWireDeviceCount; i++) {')
    L.append('    if (pgm_read_byte(&kDebugWireDevices[i].sig[0]) == s0 &&')
    L.append('        pgm_read_byte(&kDebugWireDevices[i].sig[1]) == s1 &&')
    L.append('        pgm_read_byte(&kDebugWireDevices[i].sig[2]) == s2) {')
    L.append('      *idx = i;')
    L.append('      return true;')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('bool progDbFindJtagBySignature(uint8_t s0, uint8_t s1, uint8_t s2,')
    L.append('                                uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kClassicJtagDeviceCount; i++) {')
    L.append('    if (pgm_read_byte(&kClassicJtagDevices[i].sig[0]) == s0 &&')
    L.append('        pgm_read_byte(&kClassicJtagDevices[i].sig[1]) == s1 &&')
    L.append('        pgm_read_byte(&kClassicJtagDevices[i].sig[2]) == s2) {')
    L.append('      *idx = i;')
    L.append('      return true;')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('bool progDbFindJtagByPart(uint16_t part, uint16_t* idx) {')
    L.append('  if (!idx) return false;')
    L.append('  for (uint16_t i = 0; i < kClassicJtagDeviceCount; i++) {')
    L.append('    if (pgm_read_word(&kClassicJtagDevices[i].jtagPart) == part) {')
    L.append('      *idx = i;')
    L.append('      return true;')
    L.append('    }')
    L.append('  }')
    L.append('  return false;')
    L.append('}')
    L.append('')
    return '\n'.join(L)

def main():
    ap = argparse.ArgumentParser(
        description='Generate prog_device_db.cpp from the vendored avrdude '
                    'snapshot (default, offline) or an external avrdude/src '
                    'checkout via --avrdude-src/AVRDUDE_SRC.')
    ap.add_argument('--avrdude-src',
                    default=os.environ.get('AVRDUDE_SRC') or DEFAULT_AVRDUDE_SRC,
                    help='optional avrdude src directory; default is the '
                         'vendored tools/avrdude_snapshot (offline)')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--write', action='store_true')
    ap.add_argument('--out', default=str(Path(__file__).resolve().parent.parent / 'src' / 'targets' / 'prog_device_db.cpp'))
    args = ap.parse_args()
    data = build(args.avrdude_src)
    print('avrdude source:', resolve_avrdude_source(args.avrdude_src))
    print('XMEGA entries:', len(data['xmega']))
    print('UPDI entries:', len(data['updi']))
    print('debugWIRE entries:', len(data['debugwire']))
    print('classic JTAG entries:', len(data['jtag']))
    print('ambiguity notes:', len(data['notes']))
    for n in data['notes'][:40]:
        print('  NOTE', n)
    if args.check or args.write:
        text = emit_cpp(data)
        out = Path(args.out)
        if args.check:
            if not out.exists():
                print('MISSING', out)
                return 1
            old = out.read_text(encoding='utf-8')
            if old != text:
                print('OUT OF DATE', out)
                return 1
            print('UP TO DATE', out)
        if args.write:
            out.write_text(text, encoding='utf-8', newline='\n')
            print('WROTE', out)
    return 0

if __name__ == '__main__':
    sys.exit(main() or 0)
