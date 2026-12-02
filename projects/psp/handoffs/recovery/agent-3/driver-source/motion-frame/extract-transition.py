from pathlib import Path

WII = Path('/Users/cameronhb/Developer/Wiicompiled/generated')
HERE = Path(__file__).resolve().parent
paths = WII / 'build_shards/base_common'

def region(shard, first, last):
    code = (paths / shard).read_text()
    return code.split(first, 1)[1].split(last, 1)[0]

step = region('shard_355be7060e2be5b34db9fdce.cpp',
              '    ctr = r12;\n    ctx->lr = 0x8055A618u;', 'loc_8055A694:')
step = step[step.index('    f0.d = MemoryInline::FlatReadFloat32((r28 + 8));'):]
step = step.replace('    f0.d = MemoryInline::FlatReadFloat32((r28 + 8));','    f0.d = rate;')
start = step.index('    r12 = MemoryInline::FlatRead32(r28);',step.index('loc_8055A64C:'))
core = step[:start]
old_weight = step.index('    f1.d = static_cast<double>(PpcForceSingleValueInline(f0.d - f31.d));',start)
core += '    f0.d = MemoryInline::FlatReadFloat32((r31 + 5000));\n'
core += step[old_weight:old_weight+len('    f1.d = static_cast<double>(PpcForceSingleValueInline(f0.d - f31.d));')]
core += '''
    const float previous = f1.d;
    return {previous, static_cast<float>(f31.d), f31.d == 1.0};
}
}
'''
loop_shard = next(p.name for p in paths.glob('*.cpp') if '#line 1 "func_80060500.cpp"' in p.read_text())
loop = region(loop_shard, 'loc_80060500:\n{', 'loc_80060558:')
loop = loop[loop.index('    f0.d = MemoryInline::FlatReadFloat32((r2 + -29568));'):]
(HERE/'transition-oracle.h').write_text('''RaceFx::DriverTransitionWeights OriginalAdvance(float active, float rate) {
    Fpr f0{}, f1{active}, f31{};
    unsigned r3{}, r31{}, cr{};
    {
''' + core + '''
float OriginalLoop(float start, float end, float frame) {
    Fpr f0{}, f1{start}, f2{end}, f3{frame}, f31{};
    struct FixtureContext { unsigned gpr[2]{}; Fpr fpr[3]{}; unsigned cr{}; } storage, *ctx = &storage;
    unsigned r0{}, r1{}, r2{}, cr{};
    {
''' + loop + '''loc_80060558:
    return f1.d;
}
''')
