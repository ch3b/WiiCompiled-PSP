"""Audit and convert the supplied English lap boards for the native GU."""
import argparse
from pathlib import Path
import runpy
import struct
import tempfile

import numpy as np
from abmatt.brres.brres import Brres

NATIVE = Path(__file__).resolve().parent.parent / "projects/psp/native-course"

def get_frames(material):
    if material.pat0 is None:
        return [material.layers[0].name]
    pat = material.pat0
    if (pat.framecount, pat.loop, pat.has_texture, pat.has_palette) != (8, 0, 1, 0):
        raise ValueError("unexpected supplied lap number pattern")
    return [pat.get_frame(i).tex for i in range(pat.framecount)]


def cook(archive, decoder, output):
    source = runpy.run_path(str(NATIVE / "pack-lakitu.py"))
    course = runpy.run_path(str(NATIVE / "pack-course.py"))
    files = course["EXTRACT"](archive)
    binned = []
    specular_bytes = None
    with tempfile.TemporaryDirectory(prefix="wii-lap-boards-") as work:
        directory = Path(work)
        for state, name in enumerate(("jugemu_lap", "jugemu_lapf")):
            asset = directory / f"{name}.brres"
            asset.write_bytes(files[asset.name])
            brres = Brres(str(asset))
            model, = brres.models
            if model.name != name or len(model.bones) != 1:
                raise ValueError("expected a rigid original lap model")
            by_name = {tex.name: tex for tex in brres.textures}
            specular = by_name["shell_spe"]
            projected = source["rgba4444"](course["decode"](specular, decoder, directory))
            if specular_bytes not in (None, projected) or (specular.width, specular.height) != (32, 32):
                raise ValueError("lap board environment maps differ")
            specular_bytes = projected
            for polygon in model.objects:
                material = polygon.material
                base, env = material.layers
                if ((env.name, env.map_mode, env.coordinates, env.normalize, env.scn0_camera_ref) !=
                        ("shell_spe", 1, 1, 1, -1)):
                    raise ValueError("unexpected lap board environment coordinates")
                st = material.shader.stages
                if (len(st) != 2 or tuple(getattr(x, "sel_" + c) for x in st for c in "abcd") !=
                        (15, 8, 10, 15, 15, 1, 8, 0)):
                    raise ValueError("unexpected lap board TEV")
                names = get_frames(material)
                base_tex = by_name[names[0]]
                print(state, polygon.name, material.name, names)
                v = source["triangles"](polygon, {model.bones[0].name: 0}, course)
                geometry = polygon.get_decoded()
                normals = geometry.normals.points[geometry.normals.face_indices].reshape(-1, 3)
                norms = np.linalg.norm(normals, axis=1, keepdims=True)
                if np.any(~np.isfinite(norms) | (norms == 0)):
                    raise ValueError("invalid lap board normal")
                packed_normals = np.rint(normals / norms * 32767).astype("<i2").tobytes()
                rgba = []
                for tex_name in names:
                    tex = by_name[tex_name]
                    if (tex.width, tex.height) != (base_tex.width, base_tex.height):
                        raise ValueError("lap number texture dimensions differ")
                    image = course["decode"](tex, decoder, directory)
                    rgba.append(source["rgba4444"](image))
                binned.append(struct.pack("<7I", state, len(v) // 36, base_tex.width, base_tex.height,
                                          base.uwrap, base.vwrap, len(rgba)) + v + packed_normals + b"".join(rgba))
    output.write_bytes(struct.pack("<8s3I", b"WCLAP001", len(binned), 32, 32) + specular_bytes + b"".join(binned))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("common", type=Path)
    cli.add_argument("decoder", type=Path)
    cli.add_argument("output", type=Path)
    args = cli.parse_args()
    cook(args.common, args.decoder.resolve(), args.output)
