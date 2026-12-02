"""Cook the farm actor meshes and rigid CHR0 transforms for PSP rendering."""

from collections import defaultdict
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import math
import runpy
import struct

import numpy as np


COURSE = runpy.run_path(str(Path(__file__).with_name("pack-course.py")))
MODELS = (
    ("cow", "cow", ("wait", "walk", "eat_st", "eat", "eat_ed", "run", "surprise")),
    ("choropu", "choropu", ("start", "jump")),
    ("choropu", "holl", ()),
)
HEADER = struct.Struct("<8s5I")
MODEL = struct.Struct("<5If")
BATCH = struct.Struct("<5I")
CLIP = struct.Struct("<3I")
VERTEX = struct.Struct("<2f4s3fI")
MAX_BYTES = 512 * 1024


def actor_tables(archive, decoder, scratch):
    textures, actors, draws, clips = {}, [], [], []
    for archive_name, model_name, animation_names in MODELS:
        source = scratch / (archive_name + ".brres")
        source.write_bytes(archive[source.name])
        brres = COURSE["Brres"](str(source))
        model = next(model for model in brres.models if model.name == model_name)
        brres.models[:] = [model]
        bone_ids = {bone.name: i for i, bone in enumerate(model.bones)}
        animations = {animation.name: animation for animation in brres.chr0}
        images = {texture.name: COURSE["decode"](texture, decoder, scratch)
                  for texture in brres.textures}
        batches = defaultdict(list)
        COURSE["model_batches"](brres, False, images, textures, batches, driving=True,
                                rigid_bones=bone_ids)
        corners = []
        first_draw, first_clip = len(draws), len(clips)
        for (texture, flags, _, _, _), triangles in batches.items():
            vertices, indices = {}, []
            for vertex in (vertex for triangle in triangles for vertex in triangle):
                indices.append(vertices.setdefault(vertex, len(vertices)))
            if len(vertices) > 1024 or len(indices) > 4096:
                raise ValueError(f"farm draw exceeds PSP bounds: {model_name}")
            corners.extend((*vertex[3:6], vertex[6]) for vertex in vertices)
            draws.append((texture, flags, vertices, indices))
        mesh = np.array(corners, dtype=np.float32)
        positions = np.column_stack((mesh[:, :3], np.ones(len(mesh), dtype=np.float32)))
        bindings = mesh[:, 3].astype(np.uint8)
        radius_squared = float(np.max(np.sum(mesh[:, :3] ** 2, axis=1)))

        raw = source.read_bytes()
        for name in animation_names:
            animation = animations[name]
            frames = bytearray()
            for frame in range(animation.framecount):
                pose = COURSE["driver_pose"](animation, model, raw, frame)
                matrices = np.array([pose[bone.name][:3] for bone in model.bones], dtype="<f4")
                matrices[:, :, 3] *= COURSE["SCALE"]
                if not np.isfinite(matrices).all():
                    raise ValueError(f"invalid {model_name} transform in {name} frame {frame}")
                frames.extend(matrices.tobytes())
                animated = np.einsum("nij,nj->ni", matrices[bindings], positions)
                radius_squared = max(radius_squared, float(np.max(np.sum(animated ** 2, axis=1))))
            clips.append((animation.framecount, int(animation.loop), frames))
        # Round up to the next representable PSP radius for a conservative cull.
        radius = float(np.nextafter(np.float32(math.sqrt(radius_squared)), np.float32(np.inf)))
        actors.append((first_draw, len(batches), first_clip, len(animation_names), len(bone_ids), radius))
    return textures, actors, draws, clips


def pack(course, decoder, output):
    with TemporaryDirectory() as tmp:
        tables = actor_tables(COURSE["EXTRACT"](course), decoder, Path(tmp))
    textures, actors, draws, clips = tables
    texture_header = COURSE["TEXTURE"]
    texture_at = HEADER.size + len(actors) * MODEL.size
    draw_at = texture_at + len(textures) * texture_header.size
    clip_at = draw_at + len(draws) * BATCH.size
    data = bytearray(clip_at + len(clips) * CLIP.size)

    def append(blob):
        data.extend(bytes(-len(data) % 16))
        start = len(data)
        data.extend(blob)
        return start

    for index, actor in enumerate(actors):
        MODEL.pack_into(data, HEADER.size + index * MODEL.size, *actor)
    texture_ids = {}
    for index, (key, (width, height, flags, pixels)) in enumerate(textures.items()):
        texture_ids[key] = index
        texture_header.pack_into(data, texture_at + index * texture_header.size,
                                 append(pixels), width, height, flags, key[1] != 0, key[2] != 0)
    for index, (key, flags, vertices, indices) in enumerate(draws):
        points_at = append(b"".join(VERTEX.pack(*vertex) for vertex in vertices))
        indices_at = append(struct.pack(f"<{len(indices)}H", *indices))
        BATCH.pack_into(data, draw_at + index * BATCH.size, points_at, indices_at,
                        len(vertices), len(indices), texture_ids[key] | flags << 16)
    for index, (frames, loop, matrices) in enumerate(clips):
        CLIP.pack_into(data, clip_at + index * CLIP.size, append(matrices), frames, loop)
    if len(data) > MAX_BYTES:
        raise ValueError(f"farm actor pack exceeds {MAX_BYTES} bytes")
    HEADER.pack_into(data, 0, b"WCFARM01", len(data), len(actors), len(textures), len(draws), len(clips))
    output.write_bytes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.course, args.decoder, args.output)
