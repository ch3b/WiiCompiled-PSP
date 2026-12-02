from pathlib import Path

reference = Path('/Users/cameronhb/Developer/Wiicompiled/generated')
proof = Path(__file__).resolve().parent
source = (reference / 'build_shards/base_common/shard_d0d03fcb1fa45e8f72498874.cpp').read_text()
source = source.split('extern "C" void func_807CD32C(', 1)[1]
frame = source.split('loc_807CD720:\n', 1)[1].split('    if (((cr', 1)[0]
frame += '  return f30.d;\n}\n'
body = source.split('    xer = ctx->xer;\n    f0.d = MemoryInline::FlatReadFloat32((r30 + 88));', 1)[1]
body = '    f0.d = MemoryInline::FlatReadFloat32((r30 + 88));' + body.split('    r3 = r30;\n    ctx->lr = 0x807CD98Cu;', 1)[0]
body += '    return f30.d;\n}\n'
(proof / 'original.h').write_text(
    'float OriginalFrame(unsigned r30, unsigned r31, const uint8_t* guest_range_0)\n'
    '{ Fpr f0{}, f1{}, f30{}; unsigned r0{}, r3{}, cr{}, xer{};\n' + frame[2:].replace('}\n\nloc_807CD738:\n{\n', '') +
    '\nfloat OriginalYaw(unsigned r30, unsigned r31, Fpr f31)\n'
    '{\n    Fpr f0{}, f1{}, f30{}; unsigned r0{}, r3{}, r0_rot_16{}, cr{}, xer{};\n{\n' + body.replace('    return f30.d;\n}\n', '    return f30.d;\n}\n}\n')
)
blob = (reference / 'data_sections_init_blobs/StaticR.bin').read_bytes()
start = 0x808A0000 + 26416 - 0x805102e0
(proof / 'constants').write_bytes(blob[start:start + 2732])
