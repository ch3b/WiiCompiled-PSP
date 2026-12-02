from pathlib import Path
import re

out = Path(__file__).resolve().parent
root = Path('/Users/cameronhb/Developer/Wiicompiled/generated')
shards = root / 'build_shards/base_common'
functions = {
    'shard_731fc3775c7fcd650b4075b4.cpp': (
        '80055540', '80055130', '80055150', '800551E0', '80055250', '80055290',
        '80055340', '800553E0', '80055480', '80054ED0', '80054460', '80053D00',
        '80053FB0', '800540F0', '80054270'),
    'shard_8838dbc28f5d7fb110837a5b.cpp': ('8005C180',),
}
trig_shard = next(x for x in shards.glob('*.cpp') if '#line 1 "func_80085940.cpp"' in x.read_text())
functions.setdefault(trig_shard.name, ())
functions[trig_shard.name] += ('80085940',)
names = [i for group in functions.values() for i in group]
blocks = []
calls = set()
for shard, addresses in functions.items():
    source = (shards / shard).read_text()
    for address in addresses:
        tag = f'#line 1 "func_{address}.cpp"'
        part = source.split(tag, 1)[1].split('#line 1 "func_', 1)[0]
        part = re.sub(r'^#include "(abi_bridge|memory|ppc_runtime|recomp_mod_loader)\.h"\n',
                      '', part, flags=re.M)
        calls |= set(re.findall(r'InvokeDirectCpu<0x([0-9A-F]{8})u', part))
        blocks.append(tag + part)
unused = set(['80084F00', '80084FA0', '8019AF48', '8019B178'])
dispatch = '\n'.join(f'    if constexpr (Address == 0x{x}u) func_{x}(ctx);'
                     for x in sorted(calls))
fallbacks = '\n'.join(f'inline void func_{x}(CpuContext*) {{ std::abort(); }}' for x in sorted(unused))
declarations = '\n'.join(f'extern "C" void func_{x}(CpuContext*);' for x in names)
(out / 'source-blend.h').write_text('''
#include "source-abi.h"
''' + declarations + '\n' + fallbacks + '''
template<uint32_t Address>
void InvokeDirectCpu(CpuContext* ctx)
{
''' + dispatch + '''
}
void InvokeIndirectJump(uint32_t target, CpuContext* ctx)
{
    switch(target) {
''' + '\n'.join(f'    case 0x{x}u: func_{x}(ctx); return;'
               for x in names if x.startswith('80055') and x != '80055540') + '''
    default: std::abort();
    }
}

void InvokeIndirectCpu(uint32_t target, CpuContext* ctx)
{
    using namespace MemoryInline;
    if (target != 0xfedcba98) std::abort();
    const auto child = ctx->gpr[3], destination = ctx->gpr[4], index = ctx->gpr[5];
    ctx->gpr[3] = child + 4;
    ctx->gpr[4] = destination;
    ctx->gpr[5] = FlatRead16(FlatRead32(child + 20) + 2 * index);
    ctx->fpr[1].d = FlatReadFloat32(child + 8);
    func_80055540(ctx);
    ctx->gpr[3] = destination;
}

''' + '\n'.join(blocks))
old = (out.parent / 'bike-handle/guest_abi/guest_abi.h').read_text()
curve = (out.parent / 'curves/guest_abi/guest_abi.h').read_text()
start = old.index('extern "C"')
end = old.index('namespace MemoryInline')
old = old[:start] + '#include <cstdlib>\n#include <algorithm>\n#define MKW_STATIC_TRANSLATED_CALL(address, name, ctx) name(ctx)\n\n'+old[end:]
old = old.replace('inline uint16_t FlatRead16', 'inline void Write8(uint32_t addr, uint8_t value) { ram[addr & 0xffffff] = value; }\ninline uint16_t FlatRead16')
old = old.replace('inline uint8_t ReadResolved8', 'inline uint16_t ReadResolved16(uint8_t*, unsigned, uint32_t addr) { return FlatRead16(addr); }\ninline uint8_t ReadResolved8')

old = old.replace('inline float FlatReadFloat32', 'inline void FlatWrite32(uint32_t addr, uint32_t word) { FlatWriteRam32(addr, word); }\ninline float FlatReadFloat32')
start = old.index('template<unsigned W, unsigned I>\ndouble PPC_PsqLGqrInline')
end = old.index('\n}',start) + 2
orig = curve.index('    static_assert(W && (I == 2')
tail = curve.index('\n}', orig)
old = old[:start] + old[start:end].replace('    assert(gqr == 0);', '    if constexpr (I == 0) {\n        assert(gqr == 0);')[:-1] + '    } else {\n' + curve[orig:tail] + '\n    }\n}' + old[end:]
start = old.index('template<unsigned W, unsigned I>\nvoid PPC_PsqStStackInline')
tail = curve.index('template<unsigned W, unsigned I>\ndouble PPC_PsqLStackInline')
old = old[:start] + curve[tail:]
old = old.replace('static_assert(W && (I == 2 || I == 3 || I == 6 || I == 7));',
                  'static_assert(I == 3 || (W && (I == 2 || I == 6 || I == 7)));')
old = old.replace('if constexpr (I == 3) return PpcPackPairedInline(word, 1.0f);',
                  'if constexpr (I == 3) return PpcPackPairedInline(word, W ? 1.0f : MemoryInline::FlatRead16(addr + 2));')
old = old.replace('static_assert(I == 0 || (W && (I == 2 || I == 3 || I == 6)));',
                  'static_assert(I == 0 || I == 3 || (W && (I == 2 || I == 6)));')
old = old.replace(
    'MemoryInline::FlatWriteRam16(addr, static_cast<uint16_t>(std::clamp(value, 0.0f, 65535.0f)));',
    'MemoryInline::FlatWriteRam16(addr, static_cast<uint16_t>(std::clamp(value, 0.0f, 65535.0f)));\n'
    '        if constexpr (!W) MemoryInline::FlatWriteRam16(addr + 2, static_cast<uint16_t>(std::clamp(PpcGetPs1Inline(pair), 0.0f, 65535.0f)));')
(out/'source-abi.h').write_text(old)
