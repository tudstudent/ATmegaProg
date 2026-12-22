# Vendored avrdude source snapshot (offline device-table generation)

`tools/gen_device_tables.py`, `tools/check_device_tables.py` and
`tools/test_device_tables.py` run completely offline on a fresh clone using
this minimal snapshot of the three avrdude source inputs required to build and
verify `src/targets/prog_device_db.cpp`.

- Upstream: <https://github.com/avrdudes/avrdude>
- Commit: `2ba635560fd9ed3828f39cb69d39c242ccc9ad7f`
- Files (gzip-compressed to keep the repository small):
  - `avrdude.conf.in.gz` - part signatures/geometry/prog_modes
  - `avrintel.c.gz` - classic AVR register maps
  - `pickit5_lut_dw.c.gz` - debugWIRE DWDR addresses / scripts
- `manifest.json` records the exact commit, uncompressed/gzip sizes and
  SHA-256 hashes (verified by `test_device_tables.py`).

`tools/classic_jtag_bsdl.json` (already in the repository) supplies the cited
classic AVR JTAG BSDL/datasheet metadata.

## Refreshing from a full avrdude checkout (optional)

The snapshot is only an input for reproducible generation; updating the
generated tables against a newer avrdude checkout is optional:

```powershell
python tools\gen_device_tables.py --avrdude-src C:\path\to\avrdude\src --check
python tools\gen_device_tables.py --avrdude-src C:\path\to\avrdude\src --write
python tools\check_device_tables.py --avrdude-src C:\path\to\avrdude\src
```

`AVRDUDE_SRC` may be used instead of `--avrdude-src`. If the override does
not contain `avrdude.conf.in`, the tools print a notice and fall back to this
vendored snapshot, so the standard test suite always works offline.

To refresh the snapshot itself, gzip the three files from the newer checkout
(e.g. `gzip -9 -c avrdude.conf.in > avrdude.conf.in.gz`) and update
`manifest.json` (commit, sizes, SHA-256).

## License

avrdude is distributed under the GNU General Public License v2 or later; see
the upstream project and `THIRD_PARTY_NOTICES.md` in the repository root.
The snapshot is included solely as build/test input for the independently
implemented firmware tables.
