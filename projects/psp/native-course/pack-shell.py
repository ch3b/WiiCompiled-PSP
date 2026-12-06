"""Preserve the authored Red and Green Shell meshes, textures and shared shadow."""
import argparse
import hashlib
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import numpy as np

if "float" not in vars(np):
    np.float = float
if "int" not in vars(np):
    np.int = int

from abmatt.brres.brres import Brres

HEADER = struct.Struct("<8s11I6f")
VERTEX = struct.Struct("<2f4B6f")


def field(blob, data):
    blob.extend(bytes(-len(blob) % 16))
    start = len(blob)
    blob.extend(data)
    return start


def mesh(path):
    brres = Brres(str(path), read_file=True)
    shape, = brres.models[0].objects
    geometry = shape.get_decoded()
    if not np.array_equal(geometry.linked_bone.get_transform_matrix(), np.eye(4)):
        raise ValueError(f"Unexpected shell root in {path}")
    return brres, shape.material, geometry


def mip_payloads(texture, scratch, decoder, mirrored):
    tile = {5: 4, 14: 8}[texture.format]
    position = 0
    for level in range(texture.num_images):
        width = texture.width >> level
        height = texture.height >> level
        size = ((width + tile - 1) // tile) * ((height + tile - 1) // tile) * 32
        source, target = scratch / "mip.gx", scratch / "mip.rgba"
        source.write_bytes(texture.data[position:position + size])
        subprocess.run([decoder, str(texture.format), str(width), str(height), source, target], check=True)
        image = np.frombuffer(target.read_bytes(), dtype=np.uint8).reshape(height, width, 4)
        if mirrored:
            image = np.concatenate((image, image[:, ::-1]), axis=1)
            image = np.concatenate((image, image[::-1]), axis=0)
        yield image.tobytes()
        position += size
    if position != len(texture.data):
        raise ValueError(f"Unconsumed source mip data for {texture.name}")


def pack(shell, shadow, target, scratch, decoder):
    brres, material, geometry = mesh(shell)
    _, _, shadow_geometry = mesh(shadow)
    base, environment = material.layers
    stages = tuple((s.sel_a, s.sel_b, s.sel_c, s.sel_d) for s in material.shader.stages)
    alpha = tuple((s.sel_a_a, s.sel_b_a, s.sel_c_a, s.sel_d_a)
                  for s in material.shader.stages)
    if (stages != ((15, 8, 10, 6), (15, 8, 1, 0)) or material.blend_enabled or
        alpha != ((7, 4, 5, 7), (7, 7, 7, 0)) or material.cullmode != 2 or
        tuple(material.colors[2]) != (0, 0, 0, 0) or
        not material.depth_test or not material.depth_update or
        material.textureMatrixMode != 0 or base.rotation != 0 or
        tuple(base.translation) != (0.0, 0.0) or
        (base.map_mode, environment.map_mode) != (0, 1) or
        (base.uwrap, base.vwrap, environment.uwrap, environment.vwrap) != (2, 2, 0, 0)):
        raise ValueError(f"Unexpected authored TEV state in {shell}")
    tex = {t.name: t for t in brres.textures}
    points = geometry.vertices.points[geometry.vertices.face_indices] * .01
    normals = geometry.normals.points[geometry.normals.face_indices]
    uv = geometry.texcoords[0].points[geometry.texcoords[0].face_indices].copy()
    uv[..., 1] = 1 - uv[..., 1]
    # Wii 8006B290 applies scale and a T offset of (1 - scaleT) in Maya mode.
    # Divide both coordinates by two because the PSP texture packs two mirror periods.
    uv *= np.asarray(base.scale)
    uv[..., 1] += 1.0 - base.scale[1]
    uv *= .5
    colors = geometry.colors.rgba_colors[geometry.colors.face_indices]
    vertices = bytearray()
    for point, n, st, rgba in zip(points.reshape(-1, 3), normals.reshape(-1, 3),
                                  uv.reshape(-1, 2), colors.reshape(-1, 4), strict=True):
        vertices.extend(VERTEX.pack(*st, *rgba, *n, *point))
    shadow_points = shadow_geometry.vertices.points[shadow_geometry.vertices.face_indices] * .01
    data = bytearray(HEADER.size)
    body_at = field(data, vertices)
    shadow_at = field(data, shadow_points.astype("<f4").tobytes())
    base_levels = [field(data, pixels) for pixels in mip_payloads(tex[base.name], scratch, decoder, True)]
    env_levels = [field(data, pixels) for pixels in mip_payloads(tex[environment.name], scratch, decoder, False)]
    HEADER.pack_into(data, 0, b"WCSHELL1", len(data), len(vertices) // VERTEX.size,
        len(shadow_points) * 3, body_at, shadow_at, *base_levels, *env_levels,
        *environment.scale, *environment.translation, base.lod_bias, environment.lod_bias)
    target.write_bytes(data)
    print(f"{target.name} body={len(points)} shadow={len(shadow_points)} "
          f"base_mips={len(base_levels)} highlight_mips={len(env_levels)} sha256={hashlib.sha256(data).hexdigest()}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("common", type=Path)
    ap.add_argument("decoder", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--workspace", type=Path, required=True)
    args = ap.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    extract = runpy.run_path(str(args.workspace / "projects/psp/native-menu/pack-cup-page.py"))["extract"]
    supplied = extract(args.common)
    with tempfile.TemporaryDirectory(dir=args.output) as directory:
        scratch = Path(directory)
        for name in ("koura_green", "koura_red", "koura_s"):
            (scratch / f"{name}.brres").write_bytes(supplied[f"{name}.brres"])
        for name in ("koura_green", "koura_red"):
            pack(scratch / f"{name}.brres", scratch / "koura_s.brres",
                 args.output / f"{name}.psp", scratch, args.decoder.resolve())


if __name__ == "__main__":
    main()
