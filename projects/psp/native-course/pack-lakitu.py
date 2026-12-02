"""Cook the supplied Lakitu meshes, rigs and wrong-way sign for the PSP GU."""

import argparse
from pathlib import Path
import runpy
import struct
import tempfile

import numpy as np
from abmatt.brres.brres import Brres

HERE = Path(__file__).resolve().parent
VERTEX = struct.Struct("<5f4B2B2x2f")
TEXTURE = struct.Struct("<4H")
HEADER = struct.Struct("<8s6I")
BODY_CLIPS = ("wait", "jg_ww", "jg_cd", "jg_no", "jg_st", "jg_wy")
ROD_CLIPS = BODY_CLIPS[:-1] + ("pickup",)
# Player::LoadGraphics attaches the hair and rod to the actor, and the board to the rod.
MODELS = (
    ("jugemu.brres", "jugemu"),
    ("rod.brres", "rod"),
    ("jugemu.brres", "jugemu_hair"),
    ("jugem_reverse.brres", "board_reverse"),
)


def triangles(polygon, bones, course):
    geometry = polygon.get_decoded()
    material = polygon.material
    layer = material.layers[0]
    uv = course["uv_for"](geometry, layer)
    if layer.uwrap == 2:
        uv[..., 0] *= .5
    if layer.vwrap == 2:
        uv[..., 1] *= .5
    faces = geometry.vertices.face_indices
    colors = (geometry.colors.rgba_colors[geometry.colors.face_indices] if geometry.colors else
              np.full((*faces.shape, 4), 255, dtype=np.uint8))
    points = geometry.vertices.points
    influences = geometry.influences.influences
    rigid = next(iter(influences.values())) if len(influences) == 1 else None
    output = bytearray()
    for face, texture, tint in zip(faces, uv, colors):
        for index, (u, v), rgba in zip(face, texture, tint):
            skin = rigid if rigid is not None else influences[index]
            weights = [(bones[w.bone.name], w.weight) for w in skin.bone_weights.values()]
            if not 1 <= len(weights) <= 2:
                raise ValueError(f"{polygon.name}: expected one or two authored skin weights")
            (first, a), (second, b) = (weights + [(0, 0.0)])[:2]
            output.extend(VERTEX.pack(u, v, *points[index], *rgba, first, second, a, b))
    return output


def arrow_frames(resource, original):
    clip = next(a for a in resource.clr0 if a.name == "board_reverse")
    track, = clip.animations
    if (track.name, clip.framecount, clip.loop) != ("yajirushi", 60, 1) or (
            track.entry_masks != [(0, 0, 0, 0)] * 2):
        raise ValueError("unexpected reverse arrow CLR0")
    color, bias = (np.asarray(values, dtype=np.uint16) for values in track.entries)
    # yajirushi TEV stage 0 multiplies its UV-mapped texture by C0 and adds C2.
    # Alpha uses TEXA times KONST. The environment highlight is a separate stage.
    artwork = np.array(original, dtype=np.uint16)
    for c0, c2 in zip(color, bias, strict=True):
        rgba = artwork.copy()
        rgba[..., :3] = np.minimum(255, (artwork[..., :3] * c0[:3] + 127) // 255 + c2[:3])
        rgba[..., 3] = (artwork[..., 3] * 105 + 127) // 255
        yield rgba


def rgba4444(rgba):
    nibbles = np.asarray(rgba, dtype=np.uint16) >> 4
    return (nibbles[..., 0] | (nibbles[..., 1] << 4) | (nibbles[..., 2] << 8) |
            (nibbles[..., 3] << 12)).astype("<u2").tobytes()


def animated_texture(frames):
    # The same texel keeps its palette index for the complete CLR0 cycle.
    # Group by the full color sequence so each PSP frame reproduces RGBA4444.
    pixels = np.array([np.frombuffer(frame, dtype="<u2") for frame in frames]).T
    sequences, indices = np.unique(pixels, axis=0, return_inverse=True)
    if len(sequences) > 64:
        raise ValueError("Lakitu arrow requires more than 64 palette entries")
    palette = np.zeros((len(frames), 64), dtype="<u4")
    for shift in range(0, 16, 4):
        channel = ((sequences.T >> shift) & 15).astype(np.uint32) * 17
        palette[:, :len(sequences)] |= channel << (shift * 2)
    return indices.astype(np.uint8).tobytes() + palette.tobytes()


def cook(common, decoder, directory):
    course = runpy.run_path(str(HERE / "pack-course.py"))
    rig_cook = runpy.run_path(str(HERE / "pack-driver-rig.py"))["cook"]
    resources = {}
    archives = course["EXTRACT"](common)
    for name, _ in MODELS:
        if name not in resources:
            raw = bytes(archives[name])
            path = directory / name
            path.write_bytes(raw)
            resources[name] = raw, Brres(str(path))
    meshes = []
    bones = []
    rigs = []
    for part, (name, model_name) in enumerate(MODELS):
        raw, resource = resources[name]
        model = next(m for m in resource.models if m.name == model_name)
        bone_ids = {bone.name: i for i, bone in enumerate(model.bones)}
        bones.append(bone_ids)
        if part < 2:
            rigs.append(rig_cook(raw, model, resource.chr0, (BODY_CLIPS, ROD_CLIPS)[part]))
        for polygon in model.objects:
            material = polygon.material
            layer = material.layers[0]
            texture = next(t for t in resource.textures if t.name == layer.name)
            original = course["decode"](texture, decoder, directory)
            wrapped = int(layer.uwrap != 0) | int(layer.vwrap != 0) << 1
            if layer.uwrap > 2 or layer.vwrap > 2:
                raise ValueError(f"{material.name}: unsupported original texture wrap")
            arrow = material.name == "yajirushi"
            if arrow:
                if material.constant_colors[3][3] != 105:
                    raise ValueError("unexpected arrow alpha konst")
            textures = arrow_frames(resource, original) if arrow else (np.asarray(original),)
            width = texture.width * (1 + (layer.uwrap == 2))
            height = texture.height * (1 + (layer.vwrap == 2))
            frames = []
            for rgba in textures:
                if layer.uwrap == 2:
                    rgba = np.concatenate((rgba, rgba[:, ::-1]), axis=1)
                if layer.vwrap == 2:
                    rgba = np.concatenate((rgba, rgba[::-1]), axis=0)
                frames.append(rgba4444(rgba))
            vertices = triangles(polygon, bone_ids, course)
            image = animated_texture(frames) if arrow else frames[0]
            meshes.append((material.blend_enabled,
                           struct.pack("<4I", part, len(vertices) // VERTEX.size,
                                       material.blend_enabled, len(frames)) +
                           TEXTURE.pack(width, height, wrapped, 0) + vertices + image))

    # NW4R submits opaque shapes before translucent shapes.
    meshes.sort(key=lambda mesh: mesh[0])
    return (HEADER.pack(b"WCLAKTU2", len(meshes), *map(len, rigs), bones[0]["CON_ROD"],
                        bones[0]["ef_head"], bones[1]["ef_hook"]) + b"".join(rigs) +
            b"".join(mesh for _, mesh in meshes))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="psp-lakitu-") as tmp:
        args.output.write_bytes(cook(args.common, args.decoder.resolve(), Path(tmp)))
