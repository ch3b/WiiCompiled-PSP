from pathlib import Path
import re
import shutil

here = Path(__file__).resolve().parent
wii = Path('/Users/cameronhb/Developer/Wiicompiled')
code = (wii / 'generated/build_shards/base_common/shard_7db093e5dc9c15b6720d9a3f.cpp').read_text()
parts = []
for address in ('8003BF30', '8003C3C0', '8003C4A0'):
    section = code.split(f'#line 1 "func_{address}.cpp"', 1)[1].split('#line 1 "func_', 1)[0]
    section = re.sub(r'^#include "(abi_bridge|memory|ppc_runtime|recomp_mod_loader)\.h"\n',
                     '', section, flags=re.M)
    section = re.sub(r'(?:MKW_STATIC_TRANSLATED_CALL\(0x([0-9A-F]{8})u, func_\1, ctx\)|InvokeDirectCpu<0x([0-9A-F]{8})u>\(ctx\))',
                     lambda m: f'Call(0x{m[1] or m[2]}u, ctx)', section)
    parts.append(section)
(here / 'source-material.h').write_text('\n'.join(parts))
aurora = (wii / 'aurora-main/lib/gx/shader.cpp').read_text()
arithmetic = aurora.split('fn tev_regular_i32(',1)[1].split('fn tev_regular_f32(',1)[0]
arithmetic = arithmetic[arithmetic.index('{{'):]
arithmetic = arithmetic.replace('{{','{').replace('}}','}').replace('var ', 'int ').replace('let ', 'const int ')
arithmetic = arithmetic.replace('select(128, 127, is_sub)', '(is_sub ? 127 : 128)')
arithmetic = arithmetic.replace('select(d_part + lerp, d_part - lerp, is_sub)', '(is_sub ? d_part - lerp : d_part + lerp)')
(here / 'source-tev-arithmetic.h').write_text(
    'int OriginalTev(int a, int b, int c, int d, int bias, unsigned scale, bool is_sub) ' + arithmetic)
