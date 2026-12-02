"""Cook the supplied Banana BRRES meshes and unmodified TEX0 samples for the PSP."""

import argparse
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

import numpy as np

# ABMatt's geometry reader supports older NumPy aliases.
if "float" not in vars(np):
    np.float = float
if "int" not in vars(np):
    np.int = int

from abmatt.brres.brres import Brres


HEADER = struct.Struct("<8s8I6f4I")
VERTEX = struct.Struct("<2f4B6f")


def collect(model):
    if len(model.models) != 1 or len(model.models[0].objects) != 1:
        raise ValueError("unexpected banana BRRES mesh layout")
    shape = model.models[0].objects[0]
    geometry = shape.get_decoded()
    if not np.array_equal(geometry.linked_bone.get_transform_matrix(), np.eye(4)):
        raise ValueError("expected the authored rigid Banana root")
    return shape.material, geometry


def verify_material(material, shadow):
    if shadow.name != "mat_shadow" or shadow.layers:
        raise ValueError("unexpected Banana shadow material")
    stages = material.shader.stages
    names = tuple(layer.name for layer in material.layers)
    layers = tuple(layer.map_mode for layer in material.layers)
    colors = tuple((s.sel_a, s.sel_b, s.sel_c, s.sel_d) for s in stages)
    alphas = tuple((s.sel_a_a, s.sel_b_a, s.sel_c_a, s.sel_d_a, s.constant_a) for s in stages)
    if (material.name != "banana_top" or names != ("i_banana", "shell_spe") or layers != (0, 1)
            or colors != ((2, 8, 10, 15), (15, 1, 8, 0))
            or alphas != ((7, 4, 6, 7, 31), (6, 7, 7, 7, 31)) or material.blend_enabled
            or not material.depth_test or not material.depth_update or material.cullmode != 0
            or (material.comp0, material.comp1) != (7, 7)
            or any(s.oper or s.oper_a or s.bias or s.bias_a or s.scale or s.scale_a
                   or s.dest or s.dest_a or not s.clamp or not s.clamp_a for s in stages)):
        raise ValueError("unexpected Banana TEV state")
    base, environment = material.layers
    if ((base.uwrap, base.vwrap) != (2, 2) or (environment.uwrap, environment.vwrap) != (0, 0)
            or environment.coordinates != 1 or not environment.normalize
            or material.textureMatrixMode != 0 or environment.rotation != 0
            or not environment.projection or tuple(base.scale) != (1, 1)
            or tuple(base.translation) != (0, 0) or base.rotation):
        raise ValueError("unexpected Banana texture-coordinate setup")


def target_texture(texture, levels, decoder, temp, mirror):
    # RGB5A3 uses 4x4 tiles. I8 uses 8x4 tiles.
    tile_width = {5: 4, 1: 8}[texture.format]
    raw = memoryview(texture.data)
    position = 0
    pixels = []
    for mip in range(levels):
        width, height = texture.width >> mip, texture.height >> mip
        count = ((width + tile_width - 1) // tile_width) * ((height + 3) // 4) * 32
        if position + count > len(raw):
            raise ValueError(f"missing authored mip {mip} in {texture.name}")
        source, output = temp / "level.gx", temp / "level.rgba"
        source.write_bytes(raw[position:position + count])
        subprocess.run([decoder, str(texture.format), str(width), str(height), source, output], check=True)
        rgba = np.frombuffer(output.read_bytes(), dtype=np.uint8).reshape(height, width, 4)
        if mirror:
            # The GU repeats the doubled base tile. This reproduces GX mirror wrapping.
            rgba = np.concatenate((rgba, rgba[:, ::-1]), axis=1)
            rgba = np.concatenate((rgba, rgba[::-1]), axis=0)
        pixels.append(rgba.tobytes())
        position += count
    if position != len(raw):
        raise ValueError(f"unexpected bytes in {texture.name}")
    return tuple(pixels)


def append_aligned(blob, value):
    blob.extend(bytes(-len(blob) % 16))
    offset = len(blob)
    blob.extend(value)
    return offset


def build(common, output, decoder):
    menu_packer = Path(__file__).resolve().parents[1] / "native-menu" / "pack-cup-page.py"
    extract = runpy.run_path(str(menu_packer))["extract"]
    archive = extract(common)
    with tempfile.TemporaryDirectory(prefix="banana-asset.", dir=output.parent) as tmp:
        temp = Path(tmp)
        for name in ("banana.brres", "banana_s.brres"):
            (temp / name).write_bytes(archive[name])
        model = Brres(str(temp / "banana.brres"), read_file=True)
        material, geometry = collect(model)
        shadow, shadow_geometry = collect(Brres(str(temp / "banana_s.brres"), read_file=True))
        verify_material(material, shadow)
        base, environment = material.layers
        textures = {texture.name: texture for texture in model.textures}
        base_mips = target_texture(textures[base.name], 3, decoder, temp, mirror=True)
        env, = target_texture(textures[environment.name], 1, decoder, temp, mirror=False)

    points = geometry.vertices.points[geometry.vertices.face_indices] * .01
    normals = geometry.normals.points[geometry.normals.face_indices]
    coordinates = geometry.texcoords[0].points[geometry.texcoords[0].face_indices].copy()
    coordinates[..., 1] = 1 - coordinates[..., 1]
    coordinates *= .5
    colors = geometry.colors.rgba_colors[geometry.colors.face_indices]
    verts = bytearray()
    for point, normal, uv, color in zip(points.reshape(-1,3), normals.reshape(-1,3),
                                          coordinates.reshape(-1,2), colors.reshape(-1,4), strict=True):
        verts.extend(VERTEX.pack(*uv, *color, *normal, *point))
    shadow_positions = shadow_geometry.vertices.points[shadow_geometry.vertices.face_indices] * .01
    blob = bytearray(HEADER.size)
    vertex_at = append_aligned(blob,verts)
    shadow_at = append_aligned(blob,shadow_positions.astype("<f4").tobytes())
    base_at = [append_aligned(blob,level) for level in base_mips]
    env_at = append_aligned(blob,env)
    HEADER.pack_into(blob,0,b"WCBANAN1",len(blob),len(verts)//VERTEX.size,len(shadow_positions)*3,
                     vertex_at,shadow_at,*base_at,*environment.scale,*environment.translation,
                     base.lod_bias,environment.lod_bias,env_at,*material.colors[0][:3])
    # Both stage alphas use the authored K3A byte, preserved separately from texture alpha.
    blob.extend(struct.pack("<I",material.constant_colors[3][3]))
    struct.pack_into("<I",blob,8,len(blob))
    output.write_bytes(blob)
    print(f"{len(points)} body triangles, {len(shadow_positions)} shadow triangles, "
          f"{len(base_mips)} original i_banana mip levels, shell_spe and both texture transforms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.common, args.output, args.decoder.resolve())


if __name__ == "__main__":
    main()
