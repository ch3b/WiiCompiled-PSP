from pathlib import Path
import hashlib
import json
import runpy
import struct
import tempfile

work = Path(__file__).resolve().parent
root = work.parents[2]
source = Path('/Users/cameronhb/Developer/Wiicompiled/Assets/DATA/files/Race/Common.szs')
cooker_dir = root / 'projects/psp/native-course'
cooker = runpy.run_path(str(cooker_dir / 'pack-race-fx.py'))
extract = runpy.run_path(str(cooker_dir.parent / 'native-menu/pack-cup-page.py'))['extract']
decoder = work.parent / 'exhaust-billboard-eac72d37/decode-texture'
common = extract(source)
records = cooker['read_effect_entries'](common['Effect/RKRace.breff'], b'REFF', 0)
textures = cooker['read_effect_entries'](common['Effect/RKRace.breft'], b'REFT', 32)
resources = {
    'rk_slipStreamPre': ('rk_wave0',),
    'rk_slipStreamPreS': ('rk_wave0',),
    'rk_slipStream': ('rk_wave5_5', 'rk_wave2'),
    'rk_slipStreamS': ('rk_wave5_5', 'rk_wave2'),
}
bindings = tuple((name, tex) for name, texes in resources.items() for tex in texes)
outputs = tuple(work / name for name in ('slipstream.u8', 'slipstream-repeat.u8'))
for output in outputs:
    with tempfile.TemporaryDirectory(dir=work) as scratch:
        cooker['write_effect_pack'](output, bindings, records, textures, decoder, Path(scratch))
assert outputs[0].read_bytes() == outputs[1].read_bytes()
entries = extract(outputs[0])
texture_names = {tex for _, tex in bindings}
assert set(entries) == ({name + '.reff' for name in resources} |
                        {name + '.rgba8' for name in texture_names})
metadata = {}
for emitter, texes in resources.items():
    original = bytes(records[emitter])
    assert entries[emitter + '.reff'] == original
    curves, emitter_data, particle_data = cooker['read_curve_tables'](original)
    references = tuple(sorted((particle_data.index(n.encode() + b'\0'), n) for n in texes))
    assert tuple(name for _, name in references) == texes
    metadata[emitter] = {
        'sha256': hashlib.sha256(original).hexdigest(),
        'resources': [name for _, name in references],
        'duration_lifetime': struct.unpack_from('>2H', emitter_data, 8),
        'draw': cooker['read_draw_setting'](original),
        'curves': curves,
    }

texels = 0
for name in sorted(texture_names):
    raw = textures[name]
    width, height, size, format_code = struct.unpack_from('>HHIB', raw, 4)
    assert format_code == 3 and size == width * height * 2
    psp = entries[name + '.rgba8']
    assert len(psp) == width * height * 4
    for y in range(height):
        for x in range(width):
            wiitile = ((y // 4) * (width // 4) + x // 4) * 32 + (4 * (y % 4) + x % 4) * 2 + 32
            alpha, intensity = raw[wiitile:wiitile + 2]
            getile = ((y // 8) * (width // 4) + x // 4) * 128 + 16 * (y % 8) + 4 * (x % 4)
            assert psp[getile:getile + 4] == bytes((intensity, intensity, intensity, alpha))
            texels += 1

p = bytes(outputs[0].read_bytes())
table = struct.unpack_from('>I', p, 4)[0]
count = struct.unpack_from('>I', p, table + 8)[0]
assert count == len(entries) + 1
for node in range(1, count):
    offset, size = struct.unpack_from('>II', p, table + 12 * node + 4)
    assert offset % 32 == 0 and size == len(tuple(entries.values())[node - 1])
(work / 'source-assets.json').write_text(json.dumps(metadata, indent=2) + '\n')
print(f'{len(resources)} byte-identical supplied REFF records and {texels} exact native RGBA texels.')
print(f'Deterministic aligned U8 pack {len(p)} bytes, SHA-256 {hashlib.sha256(p).hexdigest()}')
