"""Extract the original close-range item box for native PSP rendering."""

from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import runpy
from struct import Struct
from tempfile import TemporaryDirectory



HERE = Path(__file__).resolve().parent
HEADER = Struct("<8s5I")
PART = Struct("<4I")
IMAGE = Struct("<3I")
VERTEX = Struct("<8f")
LAYOUT = {
    "mat_boxin": ("ef_rainbows",),
    "mat_boxout": ("ef_envPlsts", "ef_dotRot5", "ef_cNoise", "ef_dotRotMask"),
    "mat_question": ("ef_hatenas",),
}
TEXTURES = tuple(layer for group in LAYOUT.values() for layer in group)

LOW_LAYOUT = {
    "mat_boxin": ("itemBoxMipColor6", 0, 4, 5, 1),
    "mat_boxout": ("ef_dotRot20s", 1, 1, 1, 1),
    "mat_question": ("ef_hatenas", 0, 4, 5, 1),
}


def append(bank, payload):
    bank.extend(bytes(-len(bank) % 16))
    offset = len(bank)
    bank.extend(payload)
    return offset


def mesh_bytes(shape, uv_scale=1):
    geometry = shape.get_decoded()
    positions = geometry.vertices.points[geometry.vertices.face_indices].reshape(-1, 3)
    normals = geometry.normals.points[geometry.normals.face_indices].reshape(-1, 3)
    uv = geometry.texcoords[0].points[geometry.texcoords[0].face_indices].reshape(-1, 2).copy()
    uv[:, 1] = 1 - uv[:, 1]
    return b"".join(VERTEX.pack(*st, *normal, *(point * .01))
                    for st, normal, point in zip(uv * uv_scale, normals, positions, strict=True))


def cook(courses, decoder, distant=False):
    tools = runpy.run_path(str(HERE / "pack-course.py"))
    from abmatt.brres.brres import Brres

    originals = [bytes(tools["EXTRACT"](course)["itembox.brres"]) for course in courses]
    raw = originals[0]
    if any(source != raw for source in originals[1:]):
        raise ValueError("The supplied courses use different close-range item box art")

    with TemporaryDirectory() as temporary:
        directory = Path(temporary)
        source = directory / "itembox.brres"
        source.write_bytes(raw)
        model = Brres(str(source), read_file=True)
        high = next(mesh for mesh in model.models if mesh.name == "itembox")
        polygons = {shape.material.name: shape for shape in high.objects}
        if set(polygons) != set(LAYOUT) or len(high.objects) != len(polygons):
            raise ValueError("Unexpected item box material groups")
        low = next(mesh for mesh in model.models if mesh.name == "itembox-low")
        low_materials = {}
        for shape in low.objects:
            material = shape.material
            (layer,) = material.layers
            low_materials[material.name] = (
                layer.name, material.blend_enabled, material.blend_source,
                material.blend_dest, material.depth_update,
            )
        if len(low.objects) != len(LOW_LAYOUT) or low_materials != LOW_LAYOUT:
            raise ValueError("Unexpected distant item-box materials")
        if (tuple(shape.material.xlu for shape in high.objects) != (0, 1, 0) or
                {shape.material.name: shape.priority for shape in low.objects} !=
                {"mat_boxin": 1, "mat_question": 128, "mat_boxout": 255}):
            raise ValueError("Unexpected item-box material draw order")
        # The SRT0 file includes mat_question texture slot 1. Both authored
        # question materials use just texcoord 0 and have indirect texturing off.
        # Validate this before cooking the single question-mark texture pass.
        for shapes in (high.objects, low.objects):
            (question,) = (shape.material for shape in shapes if shape.material.name == "mat_question")
            if len(question.layers) != 1 or any(
                stage.enabled and (stage.map_id != 0 or stage.coord_id != 0 or stage.ind_matrix != 0)
                for stage in question.shader.stages
            ) or any(getattr(stage, "ind_use_prev", 0) for stage in question.shader.stages):
                raise ValueError("Unsupported question-mark texture stage")
        layout = LAYOUT
        texture_names = TEXTURES
        magic = b"WCBOXHI1"
        if distant:
            layout = {name: (settings[0],) for name, settings in LOW_LAYOUT.items()}
            texture_names = tuple(layers[0] for layers in layout.values())
            polygons = {shape.material.name: shape for shape in low.objects}
            magic = b"WCBOXLO1"
        textures = {tex.name: tex for tex in model.textures}
        texture_table = HEADER.size + len(layout) * PART.size
        bank = bytearray(texture_table + len(texture_names) * IMAGE.size)
        for i, (name, layers) in enumerate(layout.items()):
            shape = polygons[name]
            material = shape.material
            if tuple(layer.name for layer in material.layers) != layers:
                raise ValueError(f"{name}: unexpected authored layers")
            if name == "mat_boxout" and not distant and (
                    material.blend_enabled, material.blend_source, material.blend_dest,
                    material.depth_update, material.depth_function) != (1, 4, 1, 0, 3):
                raise ValueError("Unexpected item-box source-alpha additive shell settings")
            if name == "mat_question" and (
                    material.compareBeforeTexture, material.logic,
                    material.comp0, material.ref0, material.comp1, material.ref1,
                    material.blend_enabled, material.depth_update) != (0, 0, 6, 165, 3, 255, 0, 1):
                raise ValueError("Unexpected item-box question-mark alpha or depth settings")
            mesh = mesh_bytes(shape, .5 if distant and name == "mat_boxout" else 1)
            offset = append(bank, mesh)
            PART.pack_into(bank, HEADER.size + i * PART.size, len(mesh) // VERTEX.size,
                           offset, material.cullmode, material.depth_update)
        for i, name in enumerate(texture_names):
            texture = textures[name]
            image = tools["decode"](texture, decoder, directory)
            if name == "ef_dotRotMask":
                # Subtractive stage 1 uses 1 - TEXC. Store that input
                # so the GU subtracts it after the first texture pass.
                image.putdata(tuple((255 - r, 255 - g, 255 - b, a)
                                    for r, g, b, a in image.getdata()))
            if name == "ef_hatenas":
                # High-detail question TEV interpolates C1 toward C0 with
                # TEXC and passes texture alpha through unchanged.
                material = polygons["mat_question"].material
                c0, c1 = material.colors[:2]
                if distant:
                    c0, c1 = c1, c0
                image.putdata(tuple(
                    tuple((hi * value + lo * (255 - value) + 127) // 255
                          for hi, lo, value in zip(c0[:3], c1[:3], pixel[:3], strict=True))
                    + (pixel[3],) for pixel in image.getdata()
                ))
            if name == "itemBoxMipColor6":
                rgb = polygons["mat_boxin"].material.colors[0][:3]
                image.putdata(tuple(
                    tuple((value * factor + 127) // 255 for value, factor in zip(pixel[:3], rgb, strict=True))
                    + (pixel[3],) for pixel in image.getdata()
                ))
            if name == "ef_dotRot20s":
                # GU repeat with a mirrored 2×2 period reproduces GX mirror wrap.
                width, height = image.size
                mirrored = image.resize((2 * width, 2 * height))
                from PIL.Image import Transpose
                flipped = image.transpose(Transpose.FLIP_LEFT_RIGHT)
                mirrored.paste(image, (0, 0))
                mirrored.paste(flipped, (width, 0))
                mirrored.paste(image.transpose(Transpose.FLIP_TOP_BOTTOM), (0, height))
                mirrored.paste(flipped.transpose(Transpose.FLIP_TOP_BOTTOM), (width, height))
                pixel = Struct("<H")
                payload = b"".join(pixel.pack((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
                                              | ((a > 0) << 15))
                                    for r, g, b, a in mirrored.getdata())
                image = mirrored
            else:
                payload = image.tobytes()
            offset = append(bank, payload)
            IMAGE.pack_into(bank, texture_table + i * IMAGE.size, *image.size, offset)
        HEADER.pack_into(bank, 0, magic, len(bank), len(layout), len(texture_names), texture_table, 0)
        return bank


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("decoder", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("courses", type=Path, nargs="+")
    parser.add_argument("--distant", action="store_true", help="Convert the original distant item box")
    args = parser.parse_args()
    data = cook(args.courses, args.decoder.resolve(), args.distant)
    args.output.write_bytes(data)
    print(f"Item box bytes={len(data)} sha256={sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
