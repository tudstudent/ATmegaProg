#!/usr/bin/env python3
"""unittest wrapper for the built-in device table integrity checker.

Offline/reproducible: defaults to the vendored gzipped avrdude snapshot in
tools/avrdude_snapshot/ (manifest.json pins the upstream commit and hashes).
AVRDUDE_SRC/--avrdude-src optionally points at a full avrdude/src checkout;
an invalid override falls back to the snapshot with a notice.
"""
import collections
import gzip
import hashlib
import json
import os
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gen_device_tables as gen  # noqa: E402
import check_device_tables as chk  # noqa: E402


def _src():
    return gen.resolve_avrdude_source(
        os.environ.get('AVRDUDE_SRC') or gen.DEFAULT_AVRDUDE_SRC)


class DeviceTableTests(unittest.TestCase):
    def test_avrdude_source_available(self):
        src = _src()
        conf = Path(src) / 'avrdude.conf.in'
        with gen.open_text(conf) as f:
            head = f.read(64)
        self.assertIn('avrdude', head.lower())
        # Vendored snapshot manifest pins the upstream commit and hashes.
        snap = gen.SNAPSHOT_AVRDUDE_SRC
        manifest = json.loads((snap / 'manifest.json').read_text(encoding='utf-8'))
        self.assertEqual(manifest['project'], 'avrdude')
        self.assertEqual(len(manifest['commit']), 40)
        for name in gen.REQUIRED_AVRDUDE_FILES:
            entry = manifest['files'][name]
            gz = (snap / entry['gzip']).read_bytes()
            self.assertEqual(hashlib.sha256(gz).hexdigest(),
                             entry['sha256_gzip'])
            data = gzip.decompress(gz)
            self.assertEqual(hashlib.sha256(data).hexdigest(),
                             entry['sha256_uncompressed'])

    def test_missing_avrdude_src_override_falls_back_to_snapshot(self):
        # Fresh-clone/offline behaviour: an explicit but nonexistent/non-
        # checkout AVRDUDE_SRC must not break the standard test suite.
        resolved = gen.resolve_avrdude_source('Z:/definitely/missing/avrdude/src')
        self.assertEqual(Path(resolved), gen.SNAPSHOT_AVRDUDE_SRC)
        errors, stats = chk.check_tables('Z:/definitely/missing/avrdude/src')
        self.assertEqual(errors, [], '\n'.join(errors[:60]))
        self.assertEqual(stats['jtag_entries'], 55)

    def test_tables_up_to_date_with_avrdude_sources(self):
        data = gen.build(_src())
        text = chk.CPP_PATH.read_text(encoding='utf-8')
        self.assertEqual(text, gen.emit_cpp(data),
                         'regenerate via python tools/gen_device_tables.py --write')

    def test_integrity_uniqueness_and_source_consistency(self):
        errors, stats = chk.check_tables(_src())
        self.assertEqual(errors, [], '\n'.join(errors[:60]))
        self.assertEqual(stats['xmega_entries'], 38)
        self.assertEqual(stats['updi_entries'], 131)
        self.assertEqual(stats['debugwire_entries'], 54)
        self.assertEqual(stats['jtag_entries'], 55)
        self.assertEqual(stats['xmega_parts'], 50)
        self.assertEqual(stats['updi_parts'], 140)
        self.assertEqual(stats['debugwire_parts'], 87)
        self.assertEqual(stats['jtag_parts'], 81)

    def test_conf_spot_values_match_table(self):
        tables = chk.parse_cpp_tables()
        parts = gen.parse_conf(Path(_src()) / 'avrdude.conf.in')
        # XMEGA: 128A1 geometry straight from avrdude.conf.
        p = next(p for p in parts.values() if p.get('desc') == 'ATxmega128A1')
        e = next(e for e in tables['xmega'] if e['name'] == 'ATxmega128A1')
        self.assertEqual(e['nvmBase'], 0x01000000 | int(p['nvm_base'], 0))
        self.assertEqual(e['flashSize'],
                         int(p['mem']['flash']['size'], 0))
        self.assertEqual(e['appSize'],
                         int(p['mem']['application']['size'], 0))
        self.assertEqual(e['bootBase'],
                         int(p['mem']['boot']['offset'], 0))
        self.assertEqual(e['eepPageSize'],
                         int(p['mem']['eeprom']['page_size'], 0))
        # UPDI: ATtiny1624 geometry + SIB NVM version.
        p = next(p for p in parts.values() if p.get('desc') == 'ATtiny1624')
        e = next(e for e in tables['updi'] if e['name'] == 'ATtiny1624')
        self.assertEqual(e['nvmVer'], ord('0'))
        self.assertEqual(e['flashBase'], int(p['mem']['flash']['offset'], 0))
        self.assertEqual(e['flashPage'], int(p['mem']['flash']['page_size'], 0))
        self.assertEqual(e['eepPage'], int(p['mem']['eeprom']['page_size'], 0))
        self.assertEqual(e['bootSize'], int(p['boot_section_size'], 0))
        # debugWIRE: ATmega328P flash/page and EEPROM geometry from conf.
        p = next(p for p in parts.values() if p.get('desc') == 'ATmega328P')
        e = next(e for e in tables['debugwire'] if e['name'] == 'ATmega328P')
        self.assertEqual(e['flashPage'], int(p['mem']['flash']['page_size'], 0))
        self.assertEqual(e['flashSize'], int(p['mem']['flash']['size'], 0))
        self.assertEqual((e['eearh'], e['eearl'], e['eecr'], e['eedr']),
                         (0x22, 0x21, 0x1F, 0x20))
        self.assertEqual(e['dwdr'], 0x31)
        # Classic AVR JTAG: ATmega128 extended SPMCSR + ATmega16U4 FDBR.
        p = next(p for p in parts.values() if p.get('desc') == 'ATmega128')
        e = next(e for e in tables['jtag'] if e['name'] == 'ATmega128')
        self.assertEqual(e['jtagPart'], 0x9702)
        self.assertEqual(e['flashPage'], 256)
        self.assertEqual(e['ocdr'], 0x22)
        self.assertEqual(e['ocdr'], int(p['idr'], 0))
        self.assertEqual(e['ocdRev'], 1)
        self.assertEqual(e['ocdRev'], int(p['ocdrev'], 0))
        self.assertEqual((e['spmcsr'], e['spmcsrData']), (0, 0x68))
        self.assertEqual(e['rampz'], 0x3B)
        self.assertEqual(e['pageMode'], 1)
        self.assertEqual(e['bsBsrBits'], 205)
        self.assertEqual((e['eearh'], e['eearl'], e['eecr'], e['eedr']),
                         (0x1F, 0x1E, 0x1C, 0x1D))
        e = next(e for e in tables['jtag'] if e['name'] == 'ATmega16U4')
        self.assertEqual(e['jtagPart'], 0x9488)
        self.assertEqual(e['flashPage'], 128)
        self.assertEqual(e['ocdRev'], 3)
        self.assertEqual(e['pageMode'], 2)
        self.assertEqual(e['bsBsrBits'], 89)
        self.assertEqual((e['ocdr'], e['spmcsr'], e['rampz']), (0x31, 0x37, 0))
        e = next(e for e in tables['jtag'] if e['name'] == 'ATmega324PB')
        self.assertEqual(e['pageMode'], 1)
        self.assertEqual(e['bsBsrBits'], 59)
        e = next(e for e in tables['jtag'] if e['name'] == 'ATmega406')
        self.assertEqual(e['bsBsrBits'], 0)
        self.assertEqual((e['flags'] & 1), 0)
        self.assertEqual(e['pageMode'], 2)
        manifest = gen.parse_classic_jtag_bsdl()
        self.assertEqual(len(manifest), 55)
        self.assertEqual(manifest[0x9702]['bsr_bits'], 205)
        self.assertEqual(manifest[0x9488]['page_mode'], 2)

    def test_classic_jtag_ocdrev_distribution_and_validation(self):
        tables = chk.parse_cpp_tables()
        rows = tables['jtag']
        by_name = {e['name']: e for e in rows}
        # ocdrev comes from avrdude.conf.in (ATDF/JTAGICE3 metadata).
        self.assertEqual(by_name['ATmega128']['ocdRev'], 1)
        self.assertEqual(by_name['ATmega64']['ocdRev'], 2)
        self.assertIn('ATmega64A', by_name['ATmega64']['aliases'])
        self.assertEqual(by_name['ATmega16U4']['ocdRev'], 3)
        self.assertEqual(by_name['ATmega2560']['ocdRev'], 4)
        self.assertEqual(
            collections.Counter(e['ocdRev'] for e in rows),
            collections.Counter({1: 1, 2: 6, 3: 44, 4: 4}))
        self.assertEqual(
            collections.Counter(e['ocdRev'] for e in rows
                                for _ in e['aliases']),
            collections.Counter({1: 3, 2: 11, 3: 63, 4: 4}))
        parts = gen.parse_conf(Path(_src()) / 'avrdude.conf.in')
        src_rev = {}
        for p in parts.values():
            if (p['_id'].startswith('.') or 'PM_JTAG' not in gen.modes(p) or
                    not gen.sigval(p) or
                    p.get('desc', '').startswith('ATxmega')):
                continue
            src_rev[p['desc']] = int(p['ocdrev'], 0)
        for e in rows:
            for alias in e['aliases']:
                self.assertEqual(e['ocdRev'], src_rev[alias], alias)

        self.assertEqual(
            gen.classic_jtag_ocd_rev({'ocdrev': '2'}, 'TEST'), 2)
        for bad in (None, '', '0', '5', 'bogus'):
            p = {} if bad is None else {'ocdrev': bad}
            with self.assertRaises(RuntimeError):
                gen.classic_jtag_ocd_rev(p, 'TEST')
        conflict = [
            {'name': 'A', 'aliases': ['A'], 'sig': (0x1E, 0x96, 0x02),
             'ocd_rev': 1},
            {'name': 'B', 'aliases': ['B'], 'sig': (0x1E, 0x96, 0x02),
             'ocd_rev': 2},
        ]
        with self.assertRaises(RuntimeError):
            gen.merge_entries(conflict, 'JTAG', None)

    def test_xmega_jtag_idcode_parts_are_real_bsdl_values(self):
        # XMEGA IDCODE part number is DEVID1:DEVID2 = (sig1<<8)|sig2.
        tables = chk.parse_cpp_tables()
        by_name = {e['name']: e for e in tables['xmega']}
        expected = {
            'ATxmega128A1': 0x974C,
            'ATxmega128A1revD': 0x9741,
            'ATxmega64A1': 0x964E,
            'ATxmega128A3': 0x9742,
            'ATxmega64A3': 0x9642,
            'ATxmega192A3': 0x9744,
            'ATxmega256A3': 0x9842,
            'ATxmega256A3B': 0x9843,
        }
        for name, part in expected.items():
            self.assertIn(name, by_name)
            self.assertEqual(by_name[name]['jtagPart'], part, name)
            self.assertEqual(by_name[name]['jtagPart'],
                             (by_name[name]['sig1'] << 8) |
                             by_name[name]['sig2'], name)
        # Every JTAG-flagged XMEGA row follows the same rule and has a
        # cross-check entry.
        jtag_rows = [e for e in tables['xmega'] if e['flags'] & 2]
        self.assertEqual(len(jtag_rows), 16)
        self.assertEqual(set(e['name'] for e in jtag_rows),
                         set(chk.XMEGA_BSDL_IDCODE))
        for e in jtag_rows:
            self.assertEqual(e['jtagPart'], chk.XMEGA_BSDL_IDCODE[e['name']])


if __name__ == '__main__':
    unittest.main(verbosity=2)
