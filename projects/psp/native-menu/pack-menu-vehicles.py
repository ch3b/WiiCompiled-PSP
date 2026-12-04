"""Cook the supplied per-driver menu MDL0s and CHR0 driver-on-vehicle poses."""
from collections import Counter
from pathlib import Path
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

source, decoder, output = map(Path, sys.argv[1:])
scene = source / "Assets/DATA/files/Scene/Model"
course = runpy.run_path(str(Path(__file__).resolve().parents[1] / "native-course" / "pack-course.py"))
extract, brres, np = (course[key] for key in ("EXTRACT", "Brres", "np"))
pose = course["driver_pose"]
texture_levels = runpy.run_path(str(Path(__file__).with_name("gx-texture-levels.py")))["texture_levels"]
data = (source / "generated/data_sections_init_blobs/StaticR.bin").read_bytes()
base = 0x805102e0


def names(address, count):
    return [data[at:data.index(0, at)].decode("ascii") for pointer in
            struct.unpack_from(f">{count}I", data, address - base) for at in (pointer - base,)]


drivers = names(0x808b3a90, 48)
vehicles = names(0x808b3b50, 36)
driver_archive = extract(scene / "Driver.szs")
single = extract(scene.parent / "UI/MenuSingle.szs")
seat_table = single["parameter/kartDriverDispParam.bin"]
vehicle_count, driver_count = struct.unpack_from(">2I", seat_table)
if (vehicle_count, driver_count) != (36, 48) or len(seat_table) != 8 + vehicle_count * driver_count * 56:
    raise ValueError("unexpected menu KartDriverDisp table")
height_offsets = struct.unpack_from(">24f", data, 0x808D8BA8 - base)
model_values = struct.unpack_from(">41f", data, 0x808AC9F8 - base)


def menu_pose(driver, vehicle):
    y, z = struct.unpack_from(">2f", seat_table, 8 + (vehicle * driver_count + driver) * 56)
    # MenuKartModel::Update applies the same weight-based scale to the
    # vehicle, rider and rotated seat offset. Vehicle ID 5 overrides it.
    scale_index = 40 if vehicle == 5 else 37 + vehicle % 3
    return y + height_offsets[driver], z, model_values[scale_index]


def color_recipe(stage):
    return (stage.coord_id, stage.map_id, stage.raster_color,
            stage.sel_a, stage.sel_b, stage.sel_c, stage.sel_d, stage.bias,
            stage.oper, stage.clamp, stage.scale, stage.dest,
            stage.texture_swap_sel, stage.raster_swap_sel)


def raster_colors(material, stages, geometry, indices):
    # GX CPREV = TEXC * RASC, with identity channel swizzles and no RGB addend.
    base = color_recipe(stages[0])
    ordinary = base[:6] == (0, 0, 0, 15, 8, 10) and base[7:] == (0, 0, 1, 0, 0, 0, 0)
    # Some opaque parts route no raster color to the base stage. The vertex
    # channel is used by the scaled environment stage instead.
    doubled_environment = (
        len(stages) == 2 and not material.blend_enabled
        and base == (0, 0, 7, 15, 8, 10, 4, 0, 0, 1, 0, 0, 0, 0)
        and color_recipe(stages[1]) == (1, 1, 0, 15, 8, 10, 0, 0, 0, 1, 1, 0, 0, 0))
    if not (ordinary or doubled_environment):
        return b""
    if base[6] != 15 and (base[6] != 4 or any(material.colors[1][:3])):
        return b""
    if len(material.lightChannels) != 1:
        return b""
    light = material.lightChannels[0]
    channel = light.colorLightControl
    # The supplied MDL0 channel has no resolved static lamps here.
    if channel.enabled and (channel.light0123 or channel.light4567 or channel.ambientSourceVertex):
        return b""
    if channel.materialSourceVertex:
        if not geometry.colors:
            raise ValueError(f"missing raster colors in {geometry.name}")
        colors = np.asarray(geometry.colors.rgba_colors[geometry.colors.face_indices], dtype=np.uint16)
    else:
        colors = np.broadcast_to(np.asarray(light.materialColor, dtype=np.uint16), (*indices.shape, 4))
    assert colors.shape == (*indices.shape, 4)
    if channel.enabled:
        colors = (colors * np.asarray(light.ambientColor, dtype=np.uint16) + 127) // 255
    rgba = colors.astype(np.uint8, copy=True)
    rgba[..., 3] = 255
    return rgba.tobytes()


output.mkdir(parents=True, exist_ok=True)

with TemporaryDirectory() as scratch:
    scratch = Path(scratch)

    def load(name, blob):
        raw = scratch / name
        raw.write_bytes(blob)
        return brres(str(raw))

    def pack_mesh(resource, model, filename, placement):
        textures = {texture.name: index for index, texture in enumerate(resource.textures)}
        parts = []
        mip_textures = set()
        for polygon in model.objects:
            geometry = polygon.get_decoded()
            material = polygon.material
            stages = [stage for stage in material.shader.stages if stage.enabled]
            indices = geometry.vertices.face_indices
            vertices = geometry.vertices.points
            normals = geometry.normals.points[geometry.normals.face_indices]
            assert 0 < len(vertices) < 65536 and (0 <= indices).all() and indices.max() < len(vertices)
            assert np.isfinite(vertices).all() and np.isfinite(normals).all()
            assert normals.shape == (*indices.shape, 3)
            matrix_mode = material.textureMatrixMode
            if matrix_mode not in (0, 1, 2):
                raise ValueError(f"unexpected texture matrix convention {matrix_mode} in {model.name}")
            layers = []
            for layer in material.layers:
                assert layer.map_mode in (0, 1), (model.name, polygon.name, layer.map_mode)
                trilinear = layer.minfilter == 5 and resource.textures[textures[layer.name]].num_images > 1
                if trilinear:
                    mip_textures.add(layer.name)
                layer_data = struct.pack("<8B5f", textures[layer.name], layer.map_mode,
                                         layer.uwrap, layer.vwrap, layer.coordinates,
                                         bool(layer.normalize), layer.projection, matrix_mode | (0x80 if trilinear else 0),
                                         *layer.scale, *layer.translation, layer.rotation)
                if layer.map_mode == 0:
                    uv = course["uv_for"](geometry, layer)
                    assert uv.shape == (*indices.shape, 2) and np.isfinite(uv).all()
                    layer_data += uv.astype("<f4").tobytes()
                layers.append(layer_data)
            raster = raster_colors(material, stages, geometry, indices)
            stage_field = len(stages) | (0x80 if raster else 0)
            part = bytearray(struct.pack("<HHBBBB", len(vertices), len(indices), len(layers), stage_field,
                                         material.cullmode, bool(material.blend_enabled)))
            part.extend(struct.pack("<12h16B", *(c for color in material.colors for c in color),
                                    *(c for color in material.constant_colors for c in color)))
            part.extend(vertices.astype("<f4").tobytes())
            part.extend(indices.astype("<u2").tobytes())
            part.extend(normals.astype("<f4").tobytes())
            part.extend(raster)
            part.extend(b"".join(layers))
            for stage in stages:
                part.extend(bytes(getattr(stage, field) for field in (
                    "coord_id", "map_id", "raster_color", "constant", "sel_a", "sel_b", "sel_c", "sel_d",
                    "bias", "oper", "clamp", "scale", "dest", "constant_a", "sel_a_a", "sel_b_a",
                    "sel_c_a", "sel_d_a", "bias_a", "oper_a", "clamp_a", "scale_a", "dest_a",
                    "texture_swap_sel", "raster_swap_sel")))
            parts.append(part)
        with filename.open("wb") as out:
            out.write(struct.pack("<8sHHI3f", b"WCMKART5", len(textures), len(parts), 0, *placement))
            for texture in resource.textures:
                image = course["decode"](texture, decoder, scratch)
                w, h = image.size
                assert w <= 512 and h <= 512
                alpha = int(np.asarray(image)[..., 3].min() < 255)
                levels = list(texture_levels(texture))[1:8] if texture.name in mip_textures else []
                out.write(struct.pack("<HHBB2x", w, h, alpha, len(levels)))
                out.write(image.tobytes())
                for width, height, pixels in levels:
                    raw, rgba = scratch / "mip.gx", scratch / "mip.rgba"
                    raw.write_bytes(pixels)
                    subprocess.run([decoder, str(texture.format), str(width), str(height), raw, rgba], check=True)
                    decoded = rgba.read_bytes()
                    if len(decoded) != width * height * 4:
                        raise ValueError(f"Unexpected decoded mip size for {texture.name}")
                    out.write(decoded)
            for part in parts:
                out.write(part)
        return sum(struct.unpack_from("<H", part, 2)[0] for part in parts)

    baked = Counter()
    for ident, stem in enumerate(drivers[:24]):
        driver_name = drivers[{15: 46, 16: 45, 23: 47}.get(ident, ident)]
        name = driver_name + ".brres"
        driver_model = load(name, driver_archive[name]).models[0]
        kart_archive = extract(scene / "Kart" / f"{stem}-allkart.szs")
        animations = bytes(kart_archive["driver_anim.brres"])
        clips = load("driver_anim.brres", animations).chr0
        with (output / f"{ident:02}.kpose").open("wb") as stream:
            stream.write(struct.pack("<8sBBH", b"WCMKP001", ident, len(driver_model.bones), len(clips)))
            for clip in clips:
                stream.write(struct.pack("<32sHBx", clip.name.encode("ascii"), clip.framecount, clip.loop))
                for frame in range(clip.framecount):
                    matrices = pose(clip, driver_model, animations, frame)
                    stream.write(np.array([matrices[bone.name][:3, :] for bone in driver_model.bones],
                                          dtype="<f4").tobytes())
                baked["clips"] += 1
        for vehicle, stem in enumerate(vehicles):
            name = stem + ".brres"
            if name not in kart_archive:
                continue
            resource = load(name, kart_archive[name])
            model = next(model for model in resource.models if model.name == "menu")
            baked["triangles"] += pack_mesh(resource, model, output / f"{ident:02}-{vehicle:02}.kart", menu_pose(ident, vehicle))
            baked["models"] += 1
    if baked["models"] != 288:
        raise ValueError(f"unexpected menu model roster {baked}")
    print(baked)
