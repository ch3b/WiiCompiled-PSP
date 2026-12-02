from pathlib import Path
import re
from struct import unpack_from

wii = Path("/Users/cameronhb/Developer/Wiicompiled")
generated = wii / "generated"
shard = generated / "build_shards/base_common/shard_c10695479de93e7738add513.cpp"
start = shard.read_text().split('extern "C" void func_80790AFC(CpuContext* MKW_RESTRICT ctx)')[1]
init = start.split("// RECOMP_GUEST_ABI", 1)[0]
memory = (generated / "data_sections_init_blobs/StaticR.bin").read_bytes()
pattern = re.compile(r"r4 = 0x([0-9A-F]+)u;(?:(?!MKW_STATIC_TRANSLATED_CALL).)*?"
                     r"r4 = \(r4 \+ (-?[0-9]+)\);(?:(?!MKW_STATIC_TRANSLATED_CALL).)*?"
                     r"MKW_STATIC_TRANSLATED_CALL\(0x80790E7Cu", re.S)
addresses = [int(high, 16) + int(low) for high, low in pattern.findall(init)]
assert addresses[:3] == [0x808A5D40, 0x808A5A38, 0x808A5388]
for object_index, address in enumerate(addresses):
    base = address - 0x805102E0
    radius_course, radius_held, radius_free = unpack_from(">3f", memory, base + 56)
    hits, destroyed, reacts = memory[base + 88:base + 91]
    print(f"{object_index:2}  {address:08x}  KCL {radius_course:g} / radius held {radius_held:g} / "
          f"radius free {radius_free:g} / kart contact bytes {hits},{destroyed},{reacts}")
