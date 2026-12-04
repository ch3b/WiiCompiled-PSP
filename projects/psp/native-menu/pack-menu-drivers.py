"""Cook the supplied Wii Character Select meshes, textures and skin animation."""
from pathlib import Path
from tempfile import TemporaryDirectory
import runpy
import struct
import sys

tools = runpy.run_path(str(Path(__file__).resolve().parents[1] / "native-course" / "pack-course.py"))
np = tools["np"]


def pack(source, decoder, output):
    output.mkdir(parents=True, exist_ok=True)
    drivers = tools["EXTRACT"](source / "Assets/DATA/files/Scene/Model/Driver.szs")
    static = (source / "generated/data_sections_init_blobs/StaticR.bin").read_bytes()
    base = 0x805102e0
    names = struct.unpack_from(">48I", static, 0x808b3a90 - base)
    with TemporaryDirectory() as scratch:
        work = Path(scratch)
        for ident in range(24):
            menu = {15: 46, 16: 45, 23: 47}.get(ident, ident)
            at = names[menu] - base
            name = static[at:static.index(0, at)].decode("ascii") + ".brres"
            raw = drivers[name]
            path = work / name
            path.write_bytes(raw)
            resource = tools["Brres"](str(path))
            model = resource.models[0]
            texture_ids = {tex.name: i for i, tex in enumerate(resource.textures)}
            body = bytearray(struct.pack("<8s4B", b"WCMMESH1", ident, len(resource.textures),
                                         len(model.objects), len(model.bones)))
            for texture in resource.textures:
                image = tools["decode"](texture, decoder, work)
                width, height = image.size
                flags = int(np.asarray(image)[..., 3].min() < 255)
                texels = tools["texture_pixels"](image, bool(flags)).astype("<u2", copy=False)
                body.extend(struct.pack("<HHB3x", width, height, flags))
                body.extend(texels.tobytes())
            for polygon in model.objects:
                geom = polygon.get_decoded()
                indices = geom.vertices.face_indices
                positions = geom.vertices.points
                normals = geom.normals.points[geom.normals.face_indices]
                layers = polygon.material.layers
                assert len(positions) < 65536 and np.isfinite(positions).all() and np.isfinite(normals).all()
                assert indices.min() >= 0 and indices.max() < len(positions)
                body.extend(struct.pack("<HIBB", len(positions), len(indices), len(layers),
                                         int(polygon.material.blend_enabled)))
                body.extend(positions.astype("<f4").tobytes())
                body.extend(indices.astype("<u2").tobytes())
                body.extend(normals.astype("<f4").tobytes())
                for layer in layers:
                    assert layer.map_mode in (0, 1)
                    body.extend(struct.pack("<8B5f", texture_ids[layer.name], layer.map_mode,
                                            layer.uwrap, layer.vwrap, layer.coordinates,
                                            bool(layer.normalize), layer.projection, 0,
                                            *layer.scale, *layer.translation, layer.rotation))
                    if layer.map_mode == 0:
                        uv = tools["uv_for"](geom, layer)
                        assert uv.shape == (*indices.shape, 2) and np.isfinite(uv).all()
                        body.extend(uv.astype("<f4").tobytes())
            (output / f"{ident:02}.mesh").write_bytes(body)
            bone_ids = {bone.name: index for index, bone in enumerate(model.bones)}
            assert len(bone_ids) < 256
            clips = tuple(clip for clip in resource.chr0 if clip.name in ("sel_wait", "sel_gut"))
            assert len(clips) == 2
            payload = bytearray(struct.pack("<8s4B", b"WCMSKIN1", ident, len(bone_ids),
                                           len(model.objects), len(clips)))
            for clip in clips:
                frames = np.asarray([
                    [pose[bone.name][:3, :] for bone in model.bones]
                    for frame in range(clip.framecount)
                    for pose in (tools["driver_pose"](clip, model, raw, frame),)
                ], dtype="<f4")
                payload.extend(struct.pack("<8sH2x", clip.name.encode(), len(frames)))
                payload.extend(frames.tobytes())
            for poly in model.objects:
                geom = poly.get_decoded()
                positions = geom.vertices.points
                influence = geom.influences.influences
                rigid = next(iter(influence.values())) if len(influence) == 1 else None
                encoded = []
                for index in range(len(positions)):
                    weights = (rigid if rigid else influence[index]).bone_weights.values()
                    encoded.append(tuple((bone_ids[w.bone.name], float(w.weight)) for w in weights))
                payload.extend(struct.pack("<H2x", len(encoded)))
                for weights in encoded:
                    payload.extend(struct.pack("<B", len(weights)))
                    for bone, weight in weights:
                        payload.extend(struct.pack("<Bf", bone, weight))
            (output / f"{ident:02}.skin").write_bytes(payload)


if __name__ == "__main__":
    pack(*map(Path, sys.argv[1:]))
