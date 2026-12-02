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
for name in ('rk_wave5_5', 'rk_wave2','rk_wave0','rk_smoke1'):
    (work / (name+'.reft')).write_bytes(textures[name])
for name in ('rk_slipStream','rk_slipStreamPre','rk_gasSmoke','rk_gasSmokeOneT'):
    curves, params, part = cooker['read_curve_tables'](records[name])
    print(name,hex(struct.unpack_from('>H',records[name],156)[0]),part.hex())
    print([(c['header_hex'][:8],c['target']) for c in curves])
