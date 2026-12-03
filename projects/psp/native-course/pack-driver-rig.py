"""Cook model bone bindings and original driving CHR0 animation for native PSP."""

import argparse
from pathlib import Path
import runpy
import struct
import tempfile

import numpy as np

from abmatt.brres.brres import Brres


CLIPS = ("drive", "drift_l", "drift_r")
MAX_BONES = 64
HEADER = struct.Struct("<4sHH")
BONE = struct.Struct("<i27f")
CLIP = struct.Struct("<4I")
HERE = Path(__file__).resolve().parent
extract = runpy.run_path(str(HERE.parent / "native-menu/pack-cup-page.py"))["extract"]


def u32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def read_clip(raw, animation, bone_ids):
    payload = raw.index(animation.data)
    start = raw.rindex(b"CHR0", 0, payload)
    size, version, _, group = struct.unpack_from(">4I", raw, start + 4)
    if version != 5 or start + size != payload + len(animation.data):
        raise ValueError(f"{animation.name}: inconsistent CHR0 header")
    final_frame, = struct.unpack_from(">H", raw, start + 32)
    loop = u32(raw, start + 36)
    group += start
    count = u32(raw, group + 4)
    nodes = [0] * len(bone_ids)
    for index in range(count):
        name, node = struct.unpack_from(">2I", raw, group + 32 + 16 * index)
        name += group
        node += group
        name = raw[name:raw.index(0, name)].decode("ascii")
        if name in bone_ids:
            bone = bone_ids[name]
            if nodes[bone] or not start < node <= start + size - 8:
                raise ValueError(f"{animation.name}/{name}: invalid CHR0 node")
            nodes[bone] = node - start
    if not any(nodes):
        raise ValueError(f"{animation.name}: CHR0 has no model bone bindings")
    return final_frame, loop, nodes, raw[start:start + size]


def cook(raw, model, animations, clip_names=CLIPS, maya_segments=False):
    bone_ids = {bone.name: index for index, bone in enumerate(model.bones)}
    count = len(model.bones)
    if not 0 < count <= MAX_BONES or count != len(bone_ids):
        raise ValueError(f"{model.name}: invalid skeleton bone count or names")

    clips = {animation.name: animation for animation in animations if animation.name in clip_names}
    if len(clips) != len(clip_names):
        raise ValueError(f"{model.name}: required CHR0 clips are missing")

    if maya_segments and model.scaling_rule != 2:
        raise ValueError(f"{model.name}: expected the original Maya bone scaling rule")
    output = bytearray(HEADER.pack(b"DCHR", 2 if maya_segments else 1, count))
    for index, bone in enumerate(model.bones):
        bind = np.asarray(bone.get_transform_matrix(), dtype=np.float64)
        inverse = np.asarray(bone.get_inv_transform_matrix(), dtype=np.float64)
        parent = -1
        if bone.b_parent is not None:
            parent = bone_ids[bone.b_parent.name]
            if parent >= index:
                raise ValueError(f"{bone.name}: parent did not precede child")
            bind = np.asarray(bone.b_parent.get_inv_transform_matrix()) @ bind
            if maya_segments and bone.seg_scale_comp_apply:
                # An authored compensated bind has already cancelled the
                # parent's scale in its basis. Encode a plain R,T for sampling.
                bind[:3, :3] *= np.asarray(bone.b_parent.scale)[:, None]
                parent |= 1 << 30
        if maya_segments:
            if any(scale == 0 or not np.isfinite(scale) for scale in bone.scale):
                raise ValueError(f"{bone.name}: degenerate authored bind scale")
            bind[:3, :3] /= np.asarray(bone.scale)[None, :]
        output.extend(BONE.pack(parent, *bind[:3].flat, *inverse[:3].flat, *bone.scale))

    table = len(output)
    output.extend(bytes((CLIP.size + 4 * count) * len(clip_names)))
    for index, name in enumerate(clip_names):
        final_frame, loop, nodes, original = read_clip(raw, clips[name], bone_ids)
        output.extend(bytes(-len(output) % 4))
        entry = table + index * (CLIP.size + 4 * count)
        CLIP.pack_into(output, entry, final_frame, loop, len(output), len(original))
        struct.pack_into(f"<{count}I", output, entry + CLIP.size, *nodes)
        output.extend(original)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    raw = bytes(extract(args.archive)["driver_model.brres"])
    with tempfile.TemporaryDirectory(prefix="psp-driver-rig-") as path:
        source = Path(path) / "driver_model.brres"
        source.write_bytes(raw)
        brres = Brres(str(source))
        model = next(mesh for mesh in brres.models if mesh.name == "model")
        args.output.write_bytes(cook(raw, model, brres.chr0))


if __name__ == "__main__":
    main()
