from pathlib import Path
import re

out = Path(__file__).resolve().parent
ref = Path('/Users/cameronhb/Developer/Wiicompiled/generated')
src = (ref / 'build_shards/base_common/shard_8838dbc28f5d7fb110837a5b.cpp').read_text()
start, end = 'loc_8005C684:\n', 'loc_8005C750:'
body = src.split(start, 1)[1].split(end, 1)[0]
temps = sorted(set(re.findall(r'\br\d+_psq_tmp_\d+\b', body)))
ranges = sorted(set(re.findall(r'\bguest_range_\d+\b', body)))
registers = sorted(set(re.findall(r'\br\d+\b', body)) - {'r1', 'r2', 'r25'})
floats = sorted(set(re.findall(r'\bf\d+\b', body)))
wrappers = chr(10).join((
    'void OriginalFinishDriverBlendBasis(CpuContext* ctx, unsigned r25) {',
    '    uint32_t r1 = ctx->gpr[1], r2 = ctx->gpr[2], cr = 0, mkw_gqr0 = 0;',
    '    uint32_t ' + ', '.join(x + '{}' for x in registers + temps) + ';',
    '    uint8_t* ' + ', *'.join(x + '{}' for x in ranges) + ';',
    '    PPC_FPR ' + ', '.join(x + '{}' for x in floats) + ';',
))
(out / 'blend-basis-oracle.h').write_text(wrappers + '\n' + body + end + '\n    return;\n}\n')
