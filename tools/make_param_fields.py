"""Writes src/manager/core/param_fields.inc, the field layout of every regulation.bin table, from ParamDef XML files.
Usage: python tools/make_param_fields.py <folder with the ParamDef *.xml>
The XML files used are ERModsMerger's Assets/ParamDefs (from the Paramdex / Smithbox community definitions)."""
import glob, os, re, sys, xml.etree.ElementTree as ET

SIZE = {'s8': 1, 'u8': 1, 'dummy8': 1, 's16': 2, 'u16': 2, 's32': 4, 'u32': 4, 'b32': 4, 'f32': 4, 'angle32': 4, 'f64': 8,
        'fixstr': 1, 'fixstrW': 2}
tables, fields = {}, []
for path in sorted(glob.glob(os.path.join(sys.argv[1], '*.xml'))):
    root = ET.parse(path).getroot()
    rows = []
    for field in root.find('Fields'):
        kind, name, count, bits = re.match(r'(\w+)\s+(\w+)\s*(?:\[(\d+)\])?\s*(?::\s*(\d+))?', field.get('Def')).groups()
        unit = ('u8' if kind == 'dummy8' else kind) if bits else None
        # name, size in bytes of the field (of its storage unit for a bit field), bits, unit group, versions
        rows.append((name, SIZE[kind] * (1 if bits else int(count or 1)), int(bits or 0),
                     sorted(SIZE).index(unit) if unit else 0, int(field.get('FirstVersion') or 0), int(field.get('RemovedVersion') or 0)))
    kind = root.findtext('ParamType')
    if kind in tables:
        assert tables[kind] == rows, 'two different layouts for ' + kind
    tables[kind] = rows

out = ['// Made by tools/make_param_fields.py. Do not edit.', 'constexpr FieldDef k_fields[] = {']
index = []
for kind, rows in sorted(tables.items()):
    index.append((kind, len(fields), len(rows)))
    for r in rows:
        fields.append(r)
        out.append('    { "%s", %d, %d, %d, %d, %d },' % r)
out += ['};', 'constexpr TableDef k_tables[] = { // sorted by type']
out += ['    { "%s", %d, %d },' % t for t in index]
out += ['};', '']
target = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'manager', 'core', 'param_fields.inc')
open(target, 'w', encoding='utf-8', newline='\n').write('\n'.join(out))
print(len(index), 'tables,', len(fields), 'fields')
