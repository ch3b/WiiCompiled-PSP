from pathlib import Path
import re

here = Path(__file__).resolve().parent
wii = Path('/Users/cameronhb/Developer/Wiicompiled/generated/build_shards/base_common')
blocks = []
for shard, addresses in (
        ('shard_731fc3775c7fcd650b4075b4.cpp', ('80045DE0', '80045040', '80044B40')),
        ('shard_4fdd2cff0fa67a3564d0f936.cpp', ('800851E0','80085AB0')),
        ('shard_7db093e5dc9c15b6720d9a3f.cpp', ('80036FF0','8003E220')),
        ('shard_ed60942cd5fc653538845a05.cpp', ('80199D64',))):
    code = (wii / shard).read_text()
    for addr in addresses:
        body = code.split(f'#line 1 "func_{addr}.cpp"', 1)[1].split('#line 1 "func_', 1)[0]
        body = re.sub(r'^#include "(abi_bridge|memory|ppc_runtime|recomp_mod_loader)\.h"\n',
                      '', body, flags=re.M)
        body = re.sub(r'(?:MKW_STATIC_TRANSLATED_CALL\(0x([0-9A-F]{8})u, func_\1, ctx\)|InvokeDirectCpu<0x([0-9A-F]{8})u>\(ctx\))',
                      lambda x: f'Call(0x{x[1] or x[2]}u, ctx)', body)
        blocks.append(body)
(here / 'source-tube.h').write_text('\n'.join(blocks))

abi = (here.parent / 'driver-source/bike-handle/guest_abi/guest_abi.h').read_text()
abi = abi.replace('inline float FlatReadFloat32', '''inline void FlatWrite32(uint32_t addr, uint32_t word) { FlatWriteRam32(addr, word); }
inline float FlatReadFloat32''')
abi = abi.replace('static_assert(W == 1 && I == 3);\n    return PpcPackPairedInline(MemoryInline::FlatRead16(addr), 1.0f);',
    '''static_assert(I == 0 || I == 3);
    if constexpr (I == 0)
        return PPC_PsqLGqrInline<W, I>(nullptr, 0, addr);
    else
        return PpcPackPairedInline(MemoryInline::FlatRead16(addr), W ? 1.0f : MemoryInline::FlatRead16(addr + 2));''')

abi = abi.replace('    assert(gqr == 0);\n    return PpcPackPairedInline(MemoryInline::FlatReadFloat32(addr),',
'''    assert(gqr == 0);
    if constexpr (I == 3)
        return PpcPackPairedInline(MemoryInline::FlatRead16(addr), W ? 1.0f : MemoryInline::FlatRead16(addr + 2));
    return PpcPackPairedInline(MemoryInline::FlatReadFloat32(addr),''')
abi = abi.replace('    MemoryInline::FlatWriteRamFloat32(addr, PpcGetPs0Inline(value));',
'''    if constexpr (I == 3) {
        MemoryInline::FlatWriteRam16(addr, static_cast<uint16_t>(PpcGetPs0Inline(value)));
        if constexpr (!W) MemoryInline::FlatWriteRam16(addr + 2, static_cast<uint16_t>(PpcGetPs1Inline(value)));
        return;
    }
    MemoryInline::FlatWriteRamFloat32(addr, PpcGetPs0Inline(value));''')
(here / 'tube-abi.h').write_text(abi)
