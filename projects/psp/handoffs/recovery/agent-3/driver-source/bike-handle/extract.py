from pathlib import Path
import runpy
import struct

out = Path(__file__).resolve().parent
workspace = out.parents[3]
ref = Path('/Users/cameronhb/Developer/Wiicompiled')
shards = ref / 'generated/build_shards/base_common'
blobs = ref / 'generated/data_sections_init_blobs'
headers = {'abi_bridge.h', 'memory.h', 'ppc_runtime.h', 'recomp_mod_loader.h'}

functions = {
    'a2f2fda62f751fc7ed31480b': ('8056DD54',),
    'aad8c4ff7f785b02179a7f65': ('8022FE14', '8022FF98', '80230118', '80230410', '8022F860', '8022F86C'),
    '4fdd2cff0fa67a3564d0f936': ('80085110', '80085180'),
    'ed60942cd5fc653538845a05': ('80199D64',),
}
chunks = ['#include "guest_abi/guest_abi.h"']
all_functions = [address for addresses in functions.values() for address in addresses]
chunks.extend(f'extern "C" void func_{address}(CpuContext*);' for address in all_functions)
for name, addresses in functions.items():
    source = (shards / f'shard_{name}.cpp').read_text()
    for address in addresses:
        marker = f'#line 1 "func_{address}.cpp"\n'
        selected = source.split(marker, 1)[1].partition('#line 1 "func_')[0]
        chunks.append(marker + '\n'.join(line for line in selected.splitlines()
                                         if line not in {f'#include "{h}"' for h in headers}))
(out / 'original.h').write_text('\n'.join(chunks))
extract = runpy.run_path(str(workspace / 'projects/psp/native-menu/pack-cup-page.py'))['extract']
display = extract(ref / 'Assets/DATA/files/Race/Common.szs')['bikePartsDispParam.bin']
assert len(display) == 4+18*176 and struct.unpack_from('>I', display)[0] == 18
(out / 'handles').write_bytes(b''.join(display[4+i*176+12:4+i*176+36] for i in range(18)))
for name in ('_sdata', '_sdata2'):
    (out / name).write_bytes((blobs / f'{name}.bin').read_bytes())
ro = (blobs / '_rodata.bin').read_bytes()
i = 0x80248010 - 0x80244ec0
(out / 'trig').write_bytes(ro[i:i+4096])
static = (blobs / 'StaticR.bin').read_bytes()
i = 0x80890000 + 5896 - 0x805102e0
(out / 'math').write_bytes(static[i:i+20])
