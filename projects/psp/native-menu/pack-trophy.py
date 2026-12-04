"""Cook the supplied Wii BackModel trophy for the PSP menu renderer."""
from pathlib import Path
import runpy
import struct
import sys
from tempfile import TemporaryDirectory

course = runpy.run_path(str(Path(__file__).resolve().parents[1] / "native-course" / "pack-course.py"))
np, decode, texture_pixels = (course[key] for key in ("np", "decode", "texture_pixels"))


def pack_geometry(resource, model, decoder, output):
    def texture_key(layer):
        return layer.name, layer.uwrap == 2, layer.vwrap == 2


    textures = {key: index for index, key in enumerate(dict.fromkeys(
        texture_key(layer) for polygon in model.objects for layer in polygon.material.layers
    ))}
    source_textures = {texture.name: texture for texture in resource.textures}
    payload = bytearray(struct.pack("<8s4I", b"WCTRG003", len(textures), len(model.objects), 0, 0))
    triangles = reflected = 0
    with TemporaryDirectory() as tmp:
        for name, mirror_u, mirror_v in textures:
            image = decode(source_textures[name], decoder, Path(tmp))
            texels = texture_pixels(image, True).reshape(image.height, image.width)
            if mirror_u:
                texels = np.concatenate((texels, texels[:, ::-1]), axis=1)
            if mirror_v:
                texels = np.concatenate((texels, texels[::-1, :]), axis=0)
            height, width = texels.shape
            assert width <= 512 and height <= 512
            texels = texels.astype("<u2", copy=False)
            payload.extend(struct.pack("<HHI", width, height, texels.nbytes))
            payload.extend(texels.tobytes())
    for polygon in model.objects:
        geometry = polygon.get_decoded()
        material = polygon.material
        indices = geometry.vertices.face_indices
        positions = geometry.vertices.points
        normals = geometry.normals.points[geometry.normals.face_indices]
        assert positions.shape[1] == 3 and normals.shape == (*indices.shape, 3)
        assert indices.max() < len(positions) < 65536 and np.isfinite(normals).all()
        stages = [stage for stage in material.shader.stages if stage.enabled]
        payload.extend(struct.pack("<IIBBBB", len(positions), len(indices), len(material.layers),
                                   len(stages), int(material.blend_enabled), material.ref0))
        payload.extend(struct.pack("<12h16BB", *(channel for color in material.colors for channel in color),
                                   *(channel for color in material.constant_colors for channel in color),
                                   material.cullmode))
        payload.extend(positions.astype("<f4").tobytes())
        payload.extend(indices.astype("<u2").tobytes())
        payload.extend(normals.astype("<f4").tobytes())
        for layer in material.layers:
            payload.extend(struct.pack("<8B5f", textures[texture_key(layer)], layer.map_mode,
                                       min(layer.uwrap, 1), min(layer.vwrap, 1), layer.coordinates,
                                       int(layer.normalize), layer.projection, 0,
                                       *layer.scale, *layer.translation, layer.rotation))
            if layer.map_mode == 0:
                uv = course["uv_for"](geometry, layer)
                assert uv.shape == (*indices.shape, 2) and np.isfinite(uv).all()
                uv = uv * (0.5 if layer.uwrap == 2 else 1.0, 0.5 if layer.vwrap == 2 else 1.0)
                payload.extend(uv.astype("<f4").tobytes())
            else:
                assert layer.map_mode == 1 and layer.normalize
        for stage in stages:
            payload.extend(bytes(getattr(stage, name) for name in (
                "coord_id", "map_id", "raster_color", "constant", "sel_a", "sel_b", "sel_c",
                "sel_d", "bias", "oper", "clamp", "scale", "dest", "constant_a",
                "sel_a_a", "sel_b_a", "sel_c_a", "sel_d_a", "bias_a", "oper_a", "clamp_a",
                "scale_a", "dest_a", "texture_swap_sel", "raster_swap_sel")))
        triangles += len(indices)
        reflected += int(len(stages) > 1)
    struct.pack_into("<2I", payload, 16, triangles, reflected)
    output.write_bytes(payload)


def pack_reflections(resource, model, decoder, output):
    textures = {texture.name: texture for texture in resource.textures}
    by_settings = {}
    parts = []
    with TemporaryDirectory() as tmp:
        for polygon in model.objects:
            material = polygon.material
            stages = [stage for stage in material.shader.stages if stage.enabled]
            if len(stages) == 1:
                parts.append(255)
                continue
            base, reflection = stages
            assert (base.sel_a, base.sel_b, base.sel_c, base.sel_d) == (15, 8, 2, 15)
            assert (reflection.sel_a, reflection.sel_b, reflection.sel_c, reflection.sel_d,
                    reflection.constant, reflection.bias, reflection.oper, reflection.clamp) == (8, 15, 14, 0, 31, 2, 0, 1)
            layer = material.layers[reflection.map_id]
            assert layer.map_mode == 1 and layer.normalize and (layer.uwrap, layer.vwrap) == (0, 0)
            key = layer.name, material.constant_colors[3][3]
            if key not in by_settings:
                texture, alpha = key
                image = decode(textures[texture], decoder, Path(tmp)).convert("RGBA")
                # GX's signed integer intermediate maps 255 to a full 256 weight.
                signed = (np.asarray(image, dtype=np.int32)[..., :3] * (256 - (alpha + (alpha >> 7))) >> 8) - 128
                halves = []
                for channels in (np.maximum(signed, 0), np.maximum(-signed, 0)):
                    rgb = np.zeros((image.height, image.width, 4), dtype=np.uint8)
                    rgb[..., :3] = channels
                    halves.append(rgb.tobytes())
                by_settings[key] = (len(by_settings), image.width, image.height, *halves)
            parts.append(by_settings[key][0])

    with output.open("wb") as stream:
        stream.write(struct.pack("<8sII", b"WCTRE001", len(parts), len(by_settings)))
        stream.write(bytes(parts))
        for _, width, height, positive, negative in by_settings.values():
            stream.write(struct.pack("<HH", width, height))
            stream.write(positive)
            stream.write(negative)


def pack(archive, decoder, output):
    data = bytes(course["EXTRACT"](archive)["trophy_kinoko.brres"])
    with TemporaryDirectory() as scratch:
        brres = Path(scratch) / "trophy_kinoko.brres"
        brres.write_bytes(data)
        resource = course["Brres"](str(brres))
        model, = resource.models
        animation, = resource.chr0
        bone, = model.bones
        if animation.name != "loop" or not animation.loop or not animation.framecount:
            raise ValueError("expected the supplied looping Kinoko trophy CHR0")
        pack_geometry(resource, model, decoder, output / "trophy.mesh")
        pack_reflections(resource, model, decoder, output / "trophy.refl")
        with (output / "trophy.pose").open("wb") as stream:
            stream.write(struct.pack("<8sII", b"WCTRP001", animation.framecount, 1))
            for frame in range(animation.framecount):
                matrix = course["driver_pose"](animation, model, data, frame)[bone.name]
                stream.write(matrix[:3].astype("<f4").tobytes())


if __name__ == "__main__":
    pack(*map(Path, sys.argv[1:]))
