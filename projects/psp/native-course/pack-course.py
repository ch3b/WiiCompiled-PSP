"""Cook static WiiCompiled course assets for the PSP Graphics Engine."""

import argparse
from collections import Counter, defaultdict
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image

# ABMatt's decoder still uses these names with current NumPy.
if "float" not in vars(np):
    np.float = float
if "int" not in vars(np):
    np.int = int

from abmatt.brres.brres import Brres

pose_tools = runpy.run_path(str(Path(__file__).with_name("chr-pose.py")))
driver_pose, rotation_matrix = pose_tools["driver_pose"], pose_tools["_rotation"]

EXTRACT = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                             "native-menu" / "pack-cup-page.py"))["extract"]
SCALE = 0.01
CELL_SIZE = 128
DRIVE_CELL_SIZE = 48
SKY, CUTOUT, BLEND, DOUBLE_RGB = 1, 2, 4, 8
KART = 16
KART_STRIP = 1 << 14
ROAD_TEXTURE = 1 << 8
TEXTURE_SCROLL = 1 << 9
TEXTURE_SPECULAR = 1 << 10
ROAD_NAME = "mainROAD_all_mip"
ROAD_BANDS = (0, 352, 704, 1024)
ROAD_MARGIN = 64
FARM_SURFACE_LEVELS = {
    "road_kusa_03": (1, 2),
    "t_waki_da107b": (1, 2),
    "tuti": (1, 2, 3, 4),
    "tuti_tire05": (0,),
}
WHEEL_SHIFT = 5
DRIVER_FRAME_SHIFT = 8
ITEM_BOX = 1 << 11
ITEM_QUESTION = 1 << 12
ITEM_FAR = 1 << 13
HEADER = struct.Struct("<8s5I")
TEXTURE = struct.Struct("<IHHHBB")
BATCH = struct.Struct("<4I4f")
MAX_PACKAGE_BYTES = 12 * 1024 * 1024
MAX_TEXTURES = 128
MAX_BATCHES = 4096
MAX_PROJECTED_VERTICES = 2048


def decode_payload(data, format_id, width, height, decoder, directory):
    src, dst = directory / "texture.gx", directory / "texture.rgba"
    src.write_bytes(data)
    subprocess.run([decoder, str(format_id), str(width), str(height),
                    src, dst], check=True)
    return Image.frombytes("RGBA", (width, height), dst.read_bytes())


def decode(texture, decoder, directory):
    return decode_payload(texture.data, texture.format, texture.width, texture.height, decoder, directory)


def farm_surface_mips(texture, decoder, directory):
    wanted = FARM_SURFACE_LEVELS[texture.name]
    block_width, block_height, block_bytes = {6: (4, 4, 64), 14: (8, 8, 32)}[texture.format]
    if wanted[-1] >= texture.num_images:
        raise ValueError(f"missing original Farm texture levels: {texture.name}")
    result = []
    offset = 0
    for level in range(wanted[-1] + 1):
        width, height = texture.width >> level, texture.height >> level
        bytes_at_level = ((width + block_width - 1) // block_width *
                          ((height + block_height - 1) // block_height) * block_bytes)
        if level in wanted:
            result.append(decode_payload(texture.data[offset:offset + bytes_at_level],
                                         texture.format, width, height, decoder, directory))
        offset += bytes_at_level
    return result


def texture_pixels(image, alpha):
    rgba = np.asarray(image).astype(np.uint16)
    r, g, b, a = rgba.transpose(2, 0, 1)
    if alpha:
        return (r >> 4) | ((g >> 4) << 4) | ((b >> 4) << 8) | ((a >> 4) << 12)
    return (r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11)


def pack_texture(image, driving, key, source_mips=None):
    # Preserve larger near-field art and keep the whole texture set in EDRAM.
    cap = 256 if driving and ("kart_model" in key[3] or "driver_model" in key[3]) else 128
    if not driving:
        cap = 512
    width, height = image.size
    is_road = driving and key[0] == ROAD_NAME
    width_cap = 512 if is_road else cap
    if driving and key[0] == "t_tree_otubo":
        width_cap = cap = 64
    width, height = max(8, min(width, width_cap)), max(8 if driving else 1, min(height, cap))
    if source_mips:
        width, height = source_mips[0].size
        mip_count = len(source_mips) - 1
        alpha = any(level.getextrema()[3][0] < 255 for level in source_mips)
    else:
        image = image.resize((width, height), Image.Resampling.LANCZOS)
        alpha = image.getextrema()[3][0] < 255
        mip_count = min(3, min(width, height).bit_length() - 4) if driving else 0
    levels = []
    for level in range(mip_count + 1):
        w, h = width >> level, height >> level
        if source_mips:
            mip = source_mips[level]
        else:
            mip = image if not level else image.resize((w, h), Image.Resampling.LANCZOS)
        pixels = texture_pixels(mip, alpha).astype("<u2")
        if driving:
            # PSP swizzle tiles contain eight rows of 16 bytes each.
            pixels = pixels.reshape(h // 8, 8, w // 8, 8).transpose(0, 2, 1, 3)
        levels.append(pixels.tobytes())
    flags = int(alpha) | (mip_count << 1)
    if is_road:
        flags |= ROAD_TEXTURE
    return width, height, flags, b"".join(levels)


def uv_for(geometry, layer, animated_srt=None):
    texcoord = layer.coordinates - 5
    if layer.map_mode != 0 or texcoord not in range(len(geometry.texcoords)):
        raise ValueError(f"unsupported base coordinates for {geometry.name}")
    stream = geometry.texcoords[texcoord]
    coords = stream.points[stream.face_indices].copy()
    # ABMatt exposes OBJ-style v. DDS/GX and the PSP sample from the top.
    coords[..., 1] = 1 - coords[..., 1]
    if animated_srt is not None:
        scale, rotation = animated_srt
        return maya_uv(coords, scale, rotation)
    if not layer.rotation:
        return coords * layer.scale + layer.translation
    if layer.parent.textureMatrixMode != 0 or tuple(layer.translation) != (0.0, 0.0):
        raise ValueError(f"unsupported rotated texture matrix in {geometry.name}")
    return maya_uv(coords, layer.scale, layer.rotation)


def maya_uv(coords, scale, rotation):
    # NW4R Maya rotates about the unit center, then applies the scaled origin.
    if not rotation:
        return coords * scale + (0, 1 - scale[1])
    sine, cosine = np.sin(np.deg2rad(rotation)), np.cos(np.deg2rad(rotation))
    sx, sy = scale
    return (coords - .5) @ np.array(((sx * cosine, -sy * sine), (sx * sine, sy * cosine))) + (
        sx * .5, 1 - sy * .5,
    )


def specular_source(brres, geom, layer):
    # Mode 4 with the current camera and a fixed SCN0 specular light.
    if (not geom.normals or len(brres.scn0) != 1 or layer.coordinates != 1 or
            layer.scn0_camera_ref != -1 or not layer.normalize or layer.projection != 1 or
            layer.parent.textureMatrixMode != 0 or tuple(layer.scale) != (1, 1) or
            layer.rotation or layer.parent.srt0 or not layer.enable_identity_matrix or
            layer.uwrap == 2 or layer.vwrap == 2):
        raise ValueError(f"unsupported specular projection in {geom.name}")
    scene = brres.scn0[0]
    light = next((light for light in scene.lights if light.real_id == layer.scn0_light_ref), None)
    if (not light or scene.framecount != 1 or light.usage_flags & 3 != 1 or
            not light.usage_flags & 8):
        raise ValueError(f"missing fixed SCN0 specular light in {geom.name}")
    direction = np.array(light.start_point) - light.end_point
    length = np.linalg.norm(direction)
    normals = geom.normals.points[geom.normals.face_indices].copy()
    lengths = np.linalg.norm(normals, axis=2, keepdims=True)
    if not np.isfinite(length) or length == 0 or np.any(~np.isfinite(lengths) | (lengths == 0)):
        raise ValueError(f"invalid specular light or normals in {geom.name}")
    shift_u, shift_v = layer.translation
    return normals / lengths, struct.pack("<5f", *(direction / length), -shift_u, shift_v)


def srt_samples(curve, frame_count):
    keys = curve.entries
    frames = np.arange(frame_count, dtype=np.float64)
    result = np.full(frame_count, keys[0].value)
    for start, end in zip(keys, keys[1:]):
        use = (frames >= start.index) & (frames <= end.index)
        span = end.index - start.index
        t = (frames[use] - start.index) / span
        result[use] = (start.value + t * (end.value - start.value) +
                       t * (t - 1) * ((t - 1) * (span * start.delta - end.value + start.value) +
                                      t * (span * end.delta - end.value + start.value)))
    result[frames >= keys[-1].index] = keys[-1].value
    return result


def boost_scroll(material, layer_index):
    animation = material.srt0
    if not animation:
        return None
    layer = material.layers[layer_index]
    track = animation.get_tex_animation_by_id(layer_index)
    if not track:
        return None
    channels = track.animations
    count = animation.framecount
    if material.textureMatrixMode != 0 or not animation.loop or not 0 < count <= 4096 or any(
        len(channels[name].entries) != 1 for name in ("xscale", "yscale", "rot")
    ):
        raise ValueError(f"unsupported boost texture animation in {material.name}")
    scale = np.array([channels[name].entries[0].value for name in ("xscale", "yscale")])
    rotation = channels["rot"].entries[0].value
    offset = np.column_stack([srt_samples(channels[name], count)
                              for name in ("xtranslation", "ytranslation")])
    # Maya texture translation is scaled and applies in bottom-up SRT space.
    offset *= scale * (-1, 1)
    offset /= [2 if wrap == 2 else 1 for wrap in (layer.uwrap, layer.vwrap)]
    return (scale, rotation), struct.pack("<I", count) + offset.astype("<f4").tobytes()


def sample_light(image, coords):
    rgba = np.asarray(image).astype(np.float32) / 255
    height, width = rgba.shape[:2]
    u, v = coords.transpose(2, 0, 1)
    x = u * width - 0.5
    y = v * height - 0.5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = (x - x0)[..., None], (y - y0)[..., None]
    return ((1 - fy) * ((1 - fx) * rgba[y0 % height, x0 % width] +
                        fx * rgba[y0 % height, (x0 + 1) % width]) +
            fy * ((1 - fx) * rgba[(y0 + 1) % height, x0 % width] +
                  fx * rgba[(y0 + 1) % height, (x0 + 1) % width]))


def diffuse_lightmap(material):
    stages = material.shader.stages
    if len(material.layers) != 2 or len(stages) != 2:
        return None
    shadow, diffuse = stages
    if any(not stage.enabled or stage.map_id not in (0, 1) or
           stage.map_id != stage.coord_id or stage.ind_matrix or
           stage.bias or stage.oper or stage.dest or not stage.clamp or
           stage.bias_a or stage.oper_a or stage.dest_a or stage.scale_a or not stage.clamp_a
           for stage in stages) or shadow.map_id == diffuse.map_id:
        return None
    light_layer = material.layers[shadow.map_id]
    if light_layer.name != "kage" or light_layer.uwrap != 1 or light_layer.vwrap != 1:
        return None
    rgb = [(stage.sel_a, stage.sel_b, stage.sel_c, stage.sel_d, stage.scale) for stage in stages]
    if rgb != [(2, 10, 8, 15, 0), (15, 8, 0, 15, 1)]:
        return None
    alpha = [(stage.sel_a_a, stage.sel_b_a, stage.sel_c_a, stage.sel_d_a) for stage in stages]
    if alpha == [(7, 4, 6, 7), (7, 4, 5, 7)]:
        keep_vertex_alpha = True
    elif alpha == [(7, 4, 6, 7), (4, 7, 6, 0)] and all(stage.constant_a == 31 for stage in stages):
        # K3A mixes the two map alphas. When coverage matters, preserve the
        # materials whose authored coefficient is zero (diffuse alpha only).
        if (material.blend_enabled or material.ref0) and material.constant_colors[3][3]:
            return None
        keep_vertex_alpha = False
    else:
        return None
    return diffuse.map_id, light_layer, keep_vertex_alpha


def posed_vertices(geometry, pose):
    result = geometry.vertices.points.copy()
    influences = geometry.influences.influences
    rigid = next(iter(influences.values())) if len(influences) == 1 else None
    for index, position in enumerate(result.copy()):
        weights = (rigid if rigid else influences[index]).bone_weights.values()
        if weights:
            point = np.append(position, 1.0)
            result[index] = sum(weight.weight * (pose[weight.bone.name] @ point)[:3] for weight in weights)
    return result


def vertex_skin(geometry, bones, weighted):
    influences = geometry.influences.influences
    rigid = next(iter(influences.values())) if len(influences) == 1 else None
    result = []
    for index in range(len(geometry.vertices.points)):
        weights = tuple((rigid or influences[index]).bone_weights.values())
        if len(weights) == 1 and weights[0].weight == 1:
            bone = bones[weights[0].bone.name]
            result.append((bone, 1.0, 0.0) if weighted else (bone,))
        elif weighted and len(weights) == 2:
            first, second = weights
            packed = bones[first.bone.name] | bones[second.bone.name] << 8
            result.append((packed, first.weight, second.weight))
        else:
            raise ValueError(f"{geometry.name} has an unsupported skin binding at {index}")
    return [[result[index] for index in face] for face in geometry.vertices.face_indices]


def road_textures(image, key, textures):
    if image.size != (1024, 128) or key[1] != 1:
        raise ValueError("unexpected stock road texture dimensions or wrapping")
    keys = tuple((key[0], 0, *key[2:], n) for n in range(len(ROAD_BANDS) - 1))
    for index, tile in enumerate(keys):
        if tile not in textures:
            columns = np.arange(512) + ROAD_BANDS[index] - ROAD_MARGIN
            pixels = np.asarray(image)[:, columns % image.width]
            textures[tile] = pack_texture(Image.fromarray(pixels), True, tile)
    return keys


def clip_u(vertices, boundary, keep_greater):
    output = []
    before = vertices[-1]
    before_inside = before[0] >= boundary if keep_greater else before[0] <= boundary
    for vertex in vertices:
        inside = vertex[0] >= boundary if keep_greater else vertex[0] <= boundary
        if inside != before_inside:
            mix = (boundary - before[0]) / (vertex[0] - before[0])
            output.append(before + mix * (vertex - before))
        if inside:
            output.append(vertex)
        before, before_inside = vertex, inside
    return output


def road_triangles(tex, color, pos, keys):
    # Split UV space on the host. Overlap around every band keeps bilinear
    # sampling and mip filtering continuous across the original 1024 texels.
    vertices = np.column_stack((tex[:, 0] * 1024, tex[:, 1], color, pos))
    low, high = vertices[:, 0].min(), vertices[:, 0].max()
    for period in range(int(low // 1024), int(high // 1024) + 1):
        for index, key in enumerate(keys):
            start = 1024 * period + ROAD_BANDS[index]
            end = 1024 * period + ROAD_BANDS[index + 1]
            if high < start or low > end or (low == high == end):
                continue
            band = vertices
            if low < start:
                band = clip_u(band, start, True)
            if len(band) < 3:
                continue
            if high > end:
                band = clip_u(band, end, False)
            cooked = [(float((v[0] - start + ROAD_MARGIN) / 512), float(v[1]),
                       bytes(np.rint(v[2:6]).astype(np.uint8)), *v[6:]) for v in band]
            for i in range(1, len(cooked) - 1):
                triangle = [cooked[0], cooked[i], cooked[i + 1]]
                if len(set(triangle)) == 3:
                    yield key, triangle


def vertex_color_surface(material, geometry, textures):
    stages = material.shader.stages
    if len(stages) != 1 or len(material.lightChannels) != 1 or not geometry.colors:
        raise ValueError(f"unsupported untextured material {material.name}")
    stage, channel = stages[0], material.lightChannels[0]
    swap_rgba = tuple(command.data & 15 for command in material.shader.swap_table[:2])
    # GX passes primary raster RGBA through unchanged with these selectors.
    if ((stage.sel_a, stage.sel_b, stage.sel_c, stage.sel_d) != (10, 15, 15, 15) or
            (stage.sel_a_a, stage.sel_b_a, stage.sel_c_a, stage.sel_d_a) != (5, 7, 7, 7) or
            any((stage.raster_color, stage.raster_swap_sel, stage.scale, stage.scale_a,
                 stage.bias, stage.bias_a, stage.oper, stage.oper_a, stage.dest, stage.dest_a)) or
            swap_rgba != (4, 14) or not channel.is_vertex_color_enabled() or
            channel.colorLightControl.enabled or channel.alphaLightControl.enabled or
            material.constant_alpha_enabled or material.blend_logic_enabled or
            (material.blend_enabled and (material.blend_subtract or
                                         (material.blend_source, material.blend_dest) != (4, 5)))):
        raise ValueError(f"unsupported untextured vertex RGBA stage in {material.name}")
    # The PSP texture combiner multiplies vertex RGBA by this identity constant.
    # Eight pixels per side also fit one swizzle tile with no mip levels.
    key = ("vertex-rgba", 0, 0, "", 0)
    textures.setdefault(key, (8, 8, 0, b"\xff" * 128))
    return key, np.zeros((*geometry.vertices.face_indices.shape, 2))


def model_batches(brres, sky, images, textures, batches, placement=None,
                  kart_part=None, driving=False, pose=None, wheel=0, driver_frame=0,
                  full_road=False, item_box=False, kart_slot=0, part_transform=None,
                  skin_bones=None, weighted_skin=False, source_mips=None):
    for model in brres.models:
        if kart_part and model.name != kart_part:
            continue
        for polygon in model.objects:
            material = polygon.material
            geom = polygon.get_decoded()
            skin = vertex_skin(geom, skin_bones, weighted_skin) if skin_bones is not None else None
            # The PSP pass uses the authored arrow gradient from the boost material.
            is_boost = tuple(layer.name for layer in material.layers) == (
                "ef_rainbowRed2", "ef_arrowBumpS", "ef_arrowGradS",
            )
            lightmap = diffuse_lightmap(material)
            layer_index = 2 if is_boost else lightmap[0] if lightmap else 0
            layer = material.layers[layer_index] if material.layers else None
            scroll = boost_scroll(material, 2) if is_boost else None
            specular = layer is not None and layer.map_mode == 4
            if layer is None:
                texture_key, uv = vertex_color_surface(material, geom, textures)
            else:
                texture_key = (layer.name, layer.uwrap, layer.vwrap, brres.name, kart_slot)
            if specular:
                if sky or kart_part or item_box or placement is not None:
                    raise ValueError("specular projection requires course geometry in world space")
                normals, projection = specular_source(brres, geom, layer)
                uv = np.zeros((*normals.shape[:2], 2))
                texture_key = (*texture_key, material.name, projection)
            elif layer is not None:
                uv = uv_for(geom, layer, scroll[0] if scroll else None)
            if scroll:
                _, animation = scroll
                texture_key = (*texture_key, material.name)
            road_keys = None
            if layer is not None and full_road and layer.name == ROAD_NAME:
                road_keys = road_textures(images[layer.name], texture_key, textures)
            elif layer is not None and texture_key not in textures:
                image = images[layer.name]
                if layer.uwrap == 2 or layer.vwrap == 2:
                    # Mirror the texture itself so the GE can repeat it.
                    width, height = image.size
                    if layer.uwrap == 2:
                        mirror = Image.new("RGBA", (2 * width, height))
                        mirror.paste(image, (0, 0))
                        mirror.paste(image.transpose(Image.Transpose.FLIP_LEFT_RIGHT), (width, 0))
                        image = mirror
                    if layer.vwrap == 2:
                        mirror = Image.new("RGBA", (image.width, 2 * height))
                        mirror.paste(image, (0, 0))
                        mirror.paste(image.transpose(Image.Transpose.FLIP_TOP_BOTTOM), (0, height))
                        image = mirror
                mips = source_mips.get(layer.name) if source_mips else None
                if mips and (layer.uwrap == 2 or layer.vwrap == 2):
                    raise ValueError(f"unsupported mirrored Farm surface {layer.name}")
                packed = pack_texture(image, driving, texture_key, mips)
                if scroll:
                    width, height, flags, pixels = packed
                    packed = width, height, flags | TEXTURE_SCROLL, pixels + animation
                if specular:
                    width, height, flags, pixels = packed
                    packed = width, height, flags | TEXTURE_SPECULAR, pixels + projection
                textures[texture_key] = packed
            if layer is not None and layer.uwrap == 2:
                uv[..., 0] *= 0.5
            if layer is not None and layer.vwrap == 2:
                uv[..., 1] *= 0.5

            points = geom.vertices.points if pose is None else posed_vertices(geom, pose)
            positions = points[geom.vertices.face_indices]
            if part_transform is not None:
                position, rotation = part_transform
                positions = positions @ rotation.T + position
            elif placement is not None:
                position, yaw, scale = placement
                sine, cosine = np.sin(yaw), np.cos(yaw)
                rotation = np.array(((cosine, 0, sine), (0, 1, 0), (-sine, 0, cosine)))
                positions = (positions * scale) @ rotation.T + position
            positions = positions * SCALE
            colors = (geom.colors.rgba_colors[geom.colors.face_indices].astype(np.float32)
                      if geom.colors else np.full((*positions.shape[:2], 4), 255.0))
            flags = SKY if sky else 0
            if item_box:
                flags |= ITEM_BOX
                if material.name == "mat_question":
                    flags |= ITEM_QUESTION | CUTOUT
            if kart_part:
                flags |= KART | (wheel << WHEEL_SHIFT) | (driver_frame << DRIVER_FRAME_SHIFT)
            flags |= BLEND if material.blend_enabled else CUTOUT if material.ref0 else 0
            stages = material.shader.stages
            if stages[-1].scale == 1:
                flags |= DOUBLE_RGB
            if lightmap or (len(material.layers) > 1 and material.layers[1].name.endswith("_kage_04")):
                light_layer = lightmap[1] if lightmap else material.layers[1]
                light = sample_light(images[light_layer.name], uv_for(geom, light_layer))
                # The terrain TEV stage mixes its authored shadow colour
                # with the original vertex colour using the lightmap RGB.
                shadow = np.array(material.colors[0][:3])
                colors[..., :3] = shadow + (colors[..., :3] - shadow) * light[..., :3]
                if lightmap and not lightmap[2]:
                    colors[..., 3] = 255

            cell_size = DRIVE_CELL_SIZE if driving else CELL_SIZE
            for i, (pos, tex, col) in enumerate(zip(positions, uv, colors.astype(np.uint8))):
                cell = (0, 0) if sky or kart_part or item_box or skin is not None else tuple(
                    np.floor(pos.mean(axis=0)[[0, 2]] / cell_size)
                )
                if road_keys:
                    for tile, triangle in road_triangles(tex, col, pos, road_keys):
                        batches[tile, flags, *cell, kart_slot].append(triangle)
                else:
                    triangle = [
                        (float(t[0]), float(t[1]), bytes(c), *p) for p, t, c in zip(pos, tex, col)
                    ]
                    if specular:
                        triangle = [(*vertex, *normal) for vertex, normal in zip(triangle, normals[i])]
                    if skin is not None:
                        triangle = [(*vertex, *binding) for vertex, binding in zip(triangle, skin[i])]
                    batches[texture_key, flags, *cell, kart_slot].append(triangle)


def kmp_section(kmp, tag):
    _, count, base = struct.unpack_from(">IHH", kmp, 4)
    for offset in struct.unpack_from(f">{count}I", kmp, 16):
        start = base + offset
        if kmp[start:start + 4] == tag:
            return struct.unpack_from(">H", kmp, start + 4)[0], start + 8
    raise ValueError(f"missing KMP section {tag!r}")


def luigi_statue(kmp):
    count, data = kmp_section(kmp, b"GOBJ")
    for index in range(count):
        entry = struct.unpack_from(">2H9f", kmp, data + index * 0x3c)
        if entry[0] == 0x2e1:  # MiiStatueL3, from the game's ObjFlow.bin
            x, y, z, pitch, yaw, roll, sx, sy, sz = entry[2:]
            if pitch or roll:
                raise ValueError("unexpected Luigi statue rotation")
            return (x, y, z), np.radians(yaw), (sx, sy, sz)
    return None


def distant_box(triangles):
    """Collapse the rounded shell to its eight corners, preserving its UVs."""
    magnitudes = np.abs([vertex[3:] for triangle in triangles for vertex in triangle])
    half_size = (magnitudes.min(axis=0) + magnitudes.max(axis=0)) * 0.5
    faces = {}
    for triangle in triangles:
        corners = tuple(tuple(1 if component >= 0 else -1 for component in vertex[3:])
                        for vertex in triangle)
        if len(set(corners)) < 3:
            continue
        faces.setdefault(tuple(sorted(corners)), [
            (*vertex[:3], *(corner * half_size))
            for vertex, corner in zip(triangle, corners)
        ])
    return list(faces.values())


def roster_file(path):
    for number, raw in enumerate(path.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        try:
            driver, vehicle, archive = line.split(maxsplit=2)
            yield int(driver, 0), int(vehicle, 0), path.parent / archive
        except ValueError as exc:
            raise ValueError(f"{path}:{number}: expected DRIVER VEHICLE ARCHIVE") from exc


def stock_kart_parts(brres, archive_path, vehicle_id):
    names = {model.name for model in brres.models}
    if vehicle_id == 15:
        # KartParam marks the Blue Falcon as a three-wheel kart. The PAL
        # physics initialization skips wheel slot zero and compacts the rest.
        parts = ("body", "tire_fr", "tire_rl", "tire_rr")
    elif vehicle_id >= 18:
        parts = ("body", "tire_f", "tire_r")
    else:
        # Wheel::LoadModel falls back to the same side's front tire for rear tires.
        parts = ("body", "tire_fl", "tire_fr",
                 "tire_rl" if "tire_rl" in names else "tire_fl",
                 "tire_rr" if "tire_rr" in names else "tire_fr")
    if not set(parts) <= names:
        raise ValueError(f"{archive_path}: missing stock vehicle parts {sorted(set(parts) - names)}")
    return tuple((part, (0, 0, 0), (1, 1, 1)) for part in parts)


def add_vehicle(archive_path, decoder, directory, textures, batches, slot, stock_pose,
                vehicle_id, bike_display=None):
    vehicle = EXTRACT(archive_path)
    parts_to_pack = (
        ("kart_model.brres", (("body", (0, 40, 0), (1, 1, 1)),
                            ("tire_fl", (67, 28, 64), (2.2, 1, 1)),
                            ("tire_fr", (-67, 28, 64), (2.2, 1, 1)),
                            ("tire_fl", (65, 28, -72), (2.8, 1, 1)),
                            ("tire_fr", (-65, 28, -72), (2.8, 1, 1)))),
        ("driver_model.brres", (("model_lod", (0, 50, -26), (0.68, 0.68, 0.68)),)),
    )
    if stock_pose:
        parts_to_pack = (
            ("kart_model.brres", None),
            ("driver_model.brres", (("model", (0, 0, 0), (1, 1, 1)),)),
        )
    for name, parts in parts_to_pack:
        model_file = directory / name
        raw = vehicle[name]
        model_file.write_bytes(raw)
        model = Brres(str(model_file))
        if parts is None:
            parts = stock_kart_parts(model, archive_path, vehicle_id)
        images = {texture.name: decode(texture, decoder, directory)
                  for texture in model.textures}
        if bike_display is not None and name == "kart_model.brres":
            record = 4 + (vehicle_id - 18) * 176
            # PAL BodyBike::SetDispParams assigns the two authored transforms.
            for part, offset in (("handle", 0x0c), ("swingarm", 0x24)):
                if any(mesh.name == part for mesh in model.models):
                    x, y, z, rx, ry, rz = struct.unpack_from(">6f", bike_display, record + offset)
                    model_batches(model, False, images, textures, batches, kart_part=part,
                                  driving=True, kart_slot=slot,
                                  part_transform=((x, y, z), rotation_matrix((rx, ry, rz))))
        clips = ((None, 0),)
        if stock_pose and name == "driver_model.brres":
            lod0 = next(mesh for mesh in model.models if mesh.name == "model")
            clips = (("drive", 15),) + tuple((clip, frame)
                for clip in ("drift_l", "drift_r") for frame in (5, 15, 29))
        for frame_id, (clip, frame) in enumerate(clips, 1):
            pose = None
            if clip:
                animation = next(anm for anm in model.chr0 if anm.name == clip)
                pose = driver_pose(animation, lod0, raw, frame)
            for index, (part, position, scale) in enumerate(parts):
                wheel = index if stock_pose and name == "kart_model.brres" else 0
                model_batches(model, False, images, textures, batches,
                              (position, 0, scale), kart_part=part, driving=True, pose=pose,
                              wheel=wheel, driver_frame=frame_id if clip else 0, kart_slot=slot)


def pack(course, decoder, output, kart=None, stock_pose=False, full_road=False, variants=(), bank=None, common=None,
         banked_scenery=False):
    if banked_scenery and (kart or variants or bank):
        raise ValueError("banked scenery uses an existing kart bank")
    if (variants or bank) and not (kart and stock_pose):
        raise ValueError("kart variants require a stock-pose base kart")
    roster = [(7, 1, kart), *variants] if kart else []
    limit = 24 * 12 if bank else 255
    if len(roster) > limit or len({(d, v) for d, v, _ in roster}) != len(roster):
        raise ValueError(f"kart roster has duplicate pairs or more than {limit} entries")
    for driver, vehicle, archive_path in roster:
        if not 0 <= driver < 24 or not 0 <= vehicle < (36 if bank else 18):
            raise ValueError(f"unsupported PSP driver/vehicle IDs: {driver}/{vehicle}")
        if not archive_path.is_file():
            raise ValueError(f"missing archive for {driver}/{vehicle}: {archive_path}")
    if bank and not any((driver, vehicle) == (0, 1) for driver, vehicle, _ in roster):
        raise ValueError("the kart bank requires Mario/Standard Kart M for the existing grid")
    bike_display = None
    if any(vehicle >= 18 for _, vehicle, _ in roster):
        if not common:
            raise ValueError("bike parcels require --common with the supplied Race/Common.szs")
        bike_display = EXTRACT(common)["bikePartsDispParam.bin"]
        if len(bike_display) != 4 + 18 * 176 or struct.unpack_from(">I", bike_display)[0] != 18:
            raise ValueError("unexpected bikePartsDispParam.bin layout")
    archive = EXTRACT(course)
    kmp = archive["course.kmp"]
    driving = bool(kart) or banked_scenery
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        textures, batches = {}, defaultdict(list)
        models = [("vrcorn_model.brres", None), ("course_model.brres", None)]
        statue = luigi_statue(kmp)
        if statue and "MiiStatueL3.brres" in archive:
            models.append(("MiiStatueL3.brres", statue))
        for name, placement in models:
            model_file = directory / name
            model_file.write_bytes(archive[name])
            model = Brres(str(model_file))
            images = {texture.name: decode(texture, decoder, directory)
                      for texture in model.textures}
            source_mips = {
                texture.name: farm_surface_mips(texture, decoder, directory)
                for texture in model.textures if texture.name in FARM_SURFACE_LEVELS
            } if course.stem == "farm_course" and name == "course_model.brres" and driving else None
            model_batches(model, name.startswith("vrcorn"), images, textures, batches,
                          placement, driving=driving, full_road=full_road, source_mips=source_mips)
        if stock_pose and "itembox.brres" in archive:
            source = directory / "itembox.brres"
            source.write_bytes(archive[source.name])
            item_box = Brres(str(source))
            images = {tex.name: decode(tex, decoder, directory) for tex in item_box.textures}
            item_box.models[:] = [model for model in item_box.models if model.name == "itembox-low"]
            if len(item_box.models) != 1:
                raise ValueError("missing stock low-detail item box model")
            model_batches(item_box, False, images, textures, batches, driving=True, item_box=True)
            distant = {
                (key, flags | ITEM_FAR, x, z, slot): distant_box(triangles)
                for (key, flags, x, z, slot), triangles in batches.items()
                if flags & ITEM_BOX and not flags & ITEM_QUESTION
            }
            if all(len(triangles) == 12 for triangles in distant.values()):
                batches.update(distant)
        if not bank:
            for slot, (_, vehicle, archive_path) in enumerate(roster, 1 if variants else 0):
                add_vehicle(archive_path, decoder, directory, textures, batches, slot, stock_pose, vehicle)
        result = encode_course(kmp, textures, batches, driving, roster if variants and not bank else ())
        output.write_bytes(result)
        _, size, texture_count, batch_count, triangle_count, _ = HEADER.unpack_from(result)
        print(f"{triangle_count:,} original triangles, {batch_count} batches, "
              f"{texture_count} textures, {size:,} bytes")
        if bank:
            pack_kart_bank(bank, roster, decoder, directory, bike_display)


def triangle_strip(indices):
    triangles = list(zip(indices[::3], indices[1::3], indices[2::3]))
    if any(len(set(triangle)) != 3 for triangle in triangles):
        return indices

    def rotations(triangle):
        return (triangle, triangle[1:] + triangle[:1], triangle[2:] + triangle[:2])

    edges = defaultdict(list)
    for face, triangle in enumerate(triangles):
        for first, second, third in rotations(triangle):
            edges[first, second].append((face, third))
    remaining = set(range(len(triangles)))

    def extend(face, start):
        strip = list(start)
        used = {face}
        while True:
            edge = tuple(strip[-2:])
            if len(strip) & 1:
                edge = edge[::-1]
            step = next(((neighbor, vertex) for neighbor, vertex in edges.get(edge, ())
                         if neighbor in remaining and neighbor not in used), None)
            if step is None:
                return strip, used
            neighbor, vertex = step
            strip.append(vertex)
            used.add(neighbor)

    result = []
    for face, triangle in enumerate(triangles):
        if face not in remaining:
            continue
        run, used = max((extend(face, start) for start in rotations(triangle)),
                        key=lambda candidate: len(candidate[0]))
        remaining.difference_update(used)
        if result:
            result.extend((result[-1], run[0]))
            if len(result) & 1:
                result.append(run[0])
        result.extend(run)
    if len(result) >= len(indices):
        return indices

    decoded = Counter()
    for index, (first, second, third) in enumerate(zip(result, result[1:], result[2:])):
        if len({first, second, third}) != 3:
            continue
        triangle = (second, first, third) if index & 1 else (first, second, third)
        decoded[min(rotations(triangle))] += 1
    if decoded != Counter(min(rotations(triangle)) for triangle in triangles):
        raise ValueError("kart triangle strip changed the source faces or their winding")
    return result


def encode_course(kmp, textures, batches, driving, roster=(), kart_strips=False):
    origin, heading = (0.0, 0.0, 0.0), 0.0
    if kmp:
        _, start = kmp_section(kmp, b"KTPT")
        origin = struct.unpack_from(">3f", kmp, start)
        heading, = struct.unpack_from(">f", kmp, start + 16)

    if len(textures) > MAX_TEXTURES or len(batches) > MAX_BATCHES:
        raise ValueError(f"course has {len(textures)} textures and {len(batches)} batches "
                         f"(PSP limits: {MAX_TEXTURES} textures and {MAX_BATCHES} batches)")
    buffer = bytearray(HEADER.size + 16 + len(textures) * TEXTURE.size + len(batches) * BATCH.size)

    def append(blob):
        buffer.extend(bytes((-len(buffer)) % 16))
        start = len(buffer)
        buffer.extend(blob)
        return start

    texture_indices = {}
    texture_offsets = {}
    for index, (key, (width, height, flags, pixels)) in enumerate(textures.items()):
        texture_indices[key] = index
        # Keep separate material IDs and their original draw order.
        offset = texture_offsets.get(pixels)
        if offset is None:
            offset = texture_offsets[pixels] = append(pixels)
        TEXTURE.pack_into(buffer, HEADER.size + 16 + index * TEXTURE.size,
                          offset, width, height, flags, key[1] != 0, key[2] != 0)

    # Keep blended meshes after opaque and alpha-tested surfaces.
    def draw_order(item):
        key, flags, _, _, _ = item[0]
        if flags & SKY:
            return 0, 0, 0
        if flags & KART:
            return 2, flags, texture_indices[key]
        if flags & BLEND:
            return 3, 0, 0
        return 1, flags, texture_indices[key]

    ordered = sorted(batches.items(), key=draw_order)
    triangle_count = projected_vertices = 0
    for index, ((key, flags, _, _, _), triangles) in enumerate(ordered):
        vertices, indices = {}, []
        for triangle in triangles:
            for vertex in triangle:
                indices.append(vertices.setdefault(vertex, len(vertices)))
        verts = b"".join(struct.pack("<2f4s3f", *vertex[:6]) for vertex in vertices)
        if textures[key][2] & TEXTURE_SPECULAR:
            projected_vertices += len(vertices)
            if projected_vertices > MAX_PROJECTED_VERTICES:
                raise ValueError(f"course exceeds {MAX_PROJECTED_VERTICES} projected vertices")
            verts += b"".join(struct.pack("<3f", *vertex[6:]) for vertex in vertices)
        if kart_strips and flags & KART and not flags & BLEND:
            strip = triangle_strip(indices)
            if len(strip) < len(indices):
                indices = strip
                flags |= KART_STRIP
        ib = struct.pack(f"<{len(indices)}H", *indices)
        pos = np.array([v[3:6] for v in vertices])
        low, high = pos.min(axis=0), pos.max(axis=0)
        center = (low + high) * 0.5
        radius = float(np.linalg.norm(high - low)) * 0.5
        BATCH.pack_into(buffer, HEADER.size + 16 + len(textures) * TEXTURE.size + index * BATCH.size,
                        append(verts), append(ib), len(indices), texture_indices[key] | flags << 16,
                        *center, radius)
        triangle_count += len(triangles)
    variants_at = 0
    if roster:
        pairs = bytes(value for driver, vehicle, _ in roster for value in (driver, vehicle))
        slots = bytes(batch[0][4] for batch in ordered)
        variants_at = append(bytes([len(roster)]) + pairs + slots)
    version = b"WCTRACK6" if roster else b"WCTRACK5" if driving else b"WCTRACK2"
    HEADER.pack_into(buffer, 0, version, len(buffer), len(textures), len(batches),
                     triangle_count, variants_at)
    struct.pack_into("<4f", buffer, HEADER.size, *(value * SCALE for value in origin), heading)
    if len(buffer) > MAX_PACKAGE_BYTES:
        raise ValueError(f"course uses {len(buffer)} bytes (PSP limit: {MAX_PACKAGE_BYTES})")
    return buffer


def pack_kart_bank(output, roster, decoder, directory, bike_display):
    entry_size = struct.calcsize("<BB2xII")
    payload_at = 12 + entry_size * len(roster)
    index = bytearray(struct.pack("<8sI", b"WCKART01", len(roster)))
    maximum = 0
    temporary = output.with_name(output.name + ".tmp")
    try:
        with temporary.open("wb") as file:
            file.seek(payload_at)
            for driver, vehicle, archive in roster:
                textures, batches = {}, defaultdict(list)
                add_vehicle(archive, decoder, directory, textures, batches, 0, True, vehicle,
                            bike_display if vehicle >= 18 else None)
                payload = encode_course(None, textures, batches, True, kart_strips=True)
                index.extend(struct.pack("<BB2xII", driver, vehicle, file.tell(), len(payload)))
                file.write(payload)
                maximum = max(maximum, len(payload))
            file.seek(0)
            file.write(index)
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(f"{len(roster)} driver/vehicle pairs, largest parcel {maximum:,} bytes, "
          f"{output.stat().st_size:,} bytes on disk")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("course", type=Path)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--kart", type=Path, help="local Luigi standard kart archive")
    parser.add_argument("--stock-pose", action="store_true", help="cook the full driver and separate wheels")
    parser.add_argument("--full-road", action="store_true", help="preserve the 1024-texel road in padded bands")
    parser.add_argument("--kart-variant", nargs=3, action="append", default=[],
                        metavar=("DRIVER", "VEHICLE", "ARCHIVE"),
                        help="add a PAL driver and vehicle pair from a local stock archive")
    parser.add_argument("--kart-roster", type=Path,
                        help="read extra PAL DRIVER VEHICLE ARCHIVE rows; paths relative to the file")
    parser.add_argument("--kart-bank", type=Path,
                        help="store course scenery separately from selectable models")
    parser.add_argument("--banked-scenery", action="store_true",
                        help="cook race scenery for use with an existing kart bank")
    parser.add_argument("--common", type=Path,
                        help="supplied Race/Common.szs for authored bike display parameters")
    options = parser.parse_args()
    try:
        variants = [(int(driver, 0), int(vehicle, 0), Path(path))
                    for driver, vehicle, path in options.kart_variant]
        if options.kart_roster:
            variants.extend(roster_file(options.kart_roster))
        pack(options.course, options.decoder, options.output, options.kart, options.stock_pose,
             options.full_road, variants, options.kart_bank, options.common, options.banked_scenery)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
