"""Stage original item mesh channels as aligned little-endian arrays for PSP."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import tempfile

import numpy as np

# ABMatt's geometry reader supports older NumPy aliases.
if "float" not in vars(np):
    np.float = float
if "int" not in vars(np):
    np.int = int

from abmatt.brres.brres import Brres


def store(bank, values, dtype):
    data = np.asarray(values, dtype=dtype)
    bank.write(bytes(-bank.tell() % 16))
    payload = data.tobytes()
    record = dict(offset=bank.tell(), size=len(payload), shape=data.shape, type=dtype)
    bank.write(payload)
    return record


def channel(bank, points, indices, dtype):
    return dict(values=store(bank, points, dtype), indices=store(bank, indices, "<u4"))


def material_record(material):
    def properties(source, names):
        return {name: getattr(source, name) for name in names.split()}

    result = properties(material,
        "cullmode colors constant_colors depth_test depth_update depth_function "
        "blend_enabled blend_source blend_dest blend_subtract blend_update_color blend_update_alpha "
        "blend_logic_enabled blend_logic ref0 ref1 comp0 comp1 logic")
    result["layers"] = [properties(layer,
        "name map_mode uwrap vwrap minfilter magfilter scale rotation translation lod_bias")
        for layer in material.layers]
    result["stages"] = [properties(stage,
        "sel_a sel_b sel_c sel_d sel_a_a sel_b_a sel_c_a sel_d_a "
        "bias oper clamp scale dest bias_a oper_a clamp_a scale_a dest_a "
        "map_id coord_id enabled texture_swap_sel raster_color raster_swap_sel constant constant_a")
        for stage in material.shader.stages]
    return result


def cook(archives, bank):
    result, materials = [], {}
    for archive in archives:
        resource = Brres(str(archive), read_file=True)
        materials[archive.name] = {}
        for model in resource.models:
            materials[archive.name][model.name] = {
                material.name: material_record(material) for material in model.materials
            }
            for shape in model.objects:
                geometry = shape.get_decoded()
                positions = channel(bank, geometry.vertices.points, geometry.vertices.face_indices, "<f4")
                texcoords = [channel(bank, uv.points, uv.face_indices, "<f4") for uv in geometry.texcoords]
                record = dict(archive=archive.name, model=model.name, polygon=shape.name,
                              material=shape.material.name, positions=positions, texcoords=texcoords)
                if geometry.linked_bone is not None:
                    record["linked_bone"] = geometry.linked_bone.name
                if geometry.normals is not None:
                    normals = geometry.normals
                    record["normals"] = channel(bank, normals.points, normals.face_indices, "<f4")
                if geometry.colors is not None:
                    colors = geometry.colors
                    record["colors"] = channel(bank, colors.rgba_colors, colors.face_indices, "u1")
                result.append(record)
    return result, materials


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("resources", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    archives = sorted(args.resources.glob("*.brres"))
    if not archives:
        raise ValueError("No staged item model archives")
    args.destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.destination) as tempdir:
        temporary = Path(tempdir)
        binary = temporary / "item-mesh-channels.bin"
        manifest = temporary / "item-mesh-channels.json"
        with binary.open("wb") as bank:
            meshes, materials = cook(archives, bank)
        source_hashes = {archive.name: sha256(archive.read_bytes()).hexdigest() for archive in archives}
        manifest.write_text(json.dumps(dict(source_sha256=source_hashes, meshes=meshes, materials=materials), indent=2) + "\n")
        binary.replace(args.destination / binary.name)
        manifest.replace(args.destination / manifest.name)
    print(f"Converted {len(meshes)} original polygons from {len(archives)} supplied item archives")


if __name__ == "__main__":
    main()
