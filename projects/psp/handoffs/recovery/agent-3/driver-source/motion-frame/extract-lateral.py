from pathlib import Path

WII = Path('/Users/cameronhb/Developer/Wiicompiled/generated')
HERE = Path(__file__).resolve().parent
code = (WII / 'build_shards/base_common/shard_d0d03fcb1fa45e8f72498874.cpp').read_text()
code = code.split('extern "C" void func_807CD32C(', 1)[1]
start = code.index('    r0 = (r0 & 262144);', code.index('loc_807CD32C:'))
end = code.index('loc_807CD558:', start)
body = code[start:end]

# Supply the return from the stick getter and relocate the two other
# external objects into the fixture's small memory image.
call_start = body.index('    r3 = r30;', body.index('loc_807CD440:'))
call_end = body.index('    f1.d = MemoryInline::FlatReadFloat32(r3);', call_start)
body = body[:call_start] + '    f1.d = aiStick;\n' + body[call_end:].split('\n', 1)[1]
body = body.replace('MemoryInline::FlatRead32((r3 + 40))', '12288u')
body = body.replace('MemoryInline::FlatRead32((r3 + -10456))', '12288u')

(HERE / 'lateral-oracle.h').write_text('''void OriginalLateral(unsigned r30, unsigned r31, float aiStick) {
    Fpr f0{}, f1{}, f2{}, f3{}, f4{}, f31{};
    unsigned r3 = r30, r4{}, cr{}, r0{}, r0_rot_0{}, xer{};
    const auto* guest_range_0 = static_cast<const uint8_t*>(nullptr);
    r4 = MemoryInline::FlatRead32(r3);
    r4 = MemoryInline::FlatRead32(r4 + 4);
    r0 = MemoryInline::FlatRead32(r4 + 8);
    {
''' + body + '''loc_807CD558:
    return;
}
''')
