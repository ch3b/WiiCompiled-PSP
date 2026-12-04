"""Sample bone transforms from the stock driver's BRRES CHR0 clip."""

from bisect import bisect_right
import struct

import numpy as np


def _keyframes(data, offset, encoding, frame):
    if encoding == 6:
        # Wii 0x80054C9C: rotation keys are raw float32 samples and the
        # interval between adjacent frames is linear.
        low = int(frame)
        first, = struct.unpack_from(">f", data, offset + 4 * low)
        if low == frame:
            return first
        second, = struct.unpack_from(">f", data, offset + 4 * (low + 1))
        return first + (second - first) * (frame - low)

    if encoding == 4:
        step, base = struct.unpack_from(">2f", data, offset)
        low = int(frame)
        first = data[offset + 8 + low]
        second = data[offset + 8 + low + 1] if low != frame else first
        return base + step * (first + (second - first) * (frame - low))

    count, = struct.unpack_from(">H", data, offset)
    if not count:
        raise ValueError("CHR0 channel has no keys")
    if encoding == 1:
        scale, base = struct.unpack_from(">2f", data, offset + 8)
        keys = []
        for i in range(count):
            packed, = struct.unpack_from(">I", data, offset + 16 + 4 * i)
            tangent = ((packed & 0xfff) ^ 0x800) - 0x800
            keys.append((packed >> 24, base + scale * ((packed >> 12) & 4095), tangent / 32))
    elif encoding == 2:
        scale, base = struct.unpack_from(">2f", data, offset + 8)
        keys = []
        for i in range(count):
            index, value, tangent = struct.unpack_from(">hHh", data, offset + 16 + 6 * i)
            keys.append((index / 32, base + scale * value, tangent / 256))
    elif encoding == 3:
        keys = [struct.unpack_from(">3f", data, offset + 8 + 12 * i) for i in range(count)]
    else:
        raise ValueError(f"unsupported CHR0 channel format {encoding}")
    right = bisect_right(keys, frame, key=lambda key: key[0])
    if not right or right == len(keys):
        return keys[0 if not right else -1][1]
    a, va, ta = keys[right - 1]
    b, vb, tb = keys[right]
    t, span = (frame - a) / (b - a), b - a
    return va + t * t * (3 - 2 * t) * (vb - va) + span * t * (1 - t) * ((1 - t) * ta - t * tb)


def _channels(data, node, frame):
    flags, = struct.unpack_from(">I", data, node + 4)
    cursor = node + 8
    result = []
    for index, (isotropic, fixed, encoding, default) in enumerate((
        (4, 13, (flags >> 25) & 3, 1),
        (5, 16, (flags >> 27) & 7, 0),
        (6, 19, flags >> 30, 0),
    )):
        values = []
        if flags & (1 << (22 + index)):
            for axis in range(1 if flags & (1 << isotropic) else 3):
                if flags & (1 << (fixed + axis)):
                    value, = struct.unpack_from(">f", data, cursor)
                else:
                    offset, = struct.unpack_from(">I", data, cursor)
                    value = _keyframes(data, node + offset, encoding, frame)
                values.append(value)
                cursor += 4
        else:
            values.append(default)
        result.append(values * 3 if len(values) == 1 else values)
    return flags, result


def _rotation(angles):
    x, y, z = np.deg2rad(angles)
    sx, sy, sz = np.sin((x, y, z))
    cx, cy, cz = np.cos((x, y, z))
    return np.array(((cy*cz, sx*sy*cz - cx*sz, cx*sy*cz + sx*sz),
                     (cy*sz, sx*sy*sz + cx*cz, cx*sy*sz - sx*cz),
                     (-sy, sx*cy, cx*cy)))


def driver_pose(animation, model, raw, frame):
    raw = bytes(raw)
    payload = raw.index(animation.data)
    start = raw.rindex(b"CHR0", 0, payload)
    size, version, _, group_offset = struct.unpack_from(">4I", raw, start + 4)
    if version != 5 or start + size != payload + len(animation.data):
        raise ValueError("unexpected driver CHR0 header")
    group = start + group_offset
    count, = struct.unpack_from(">I", raw, group + 4)
    samples = {}
    for index in range(count):
        name, node = struct.unpack_from(">II", raw, group + 16 * (index + 1) + 16)
        name += group
        node += group
        samples[raw[name:raw.index(0, name)].decode("ascii")] = _channels(raw, node, frame)

    world, skin = {}, {}
    for bone in model.bones:
        bind = np.array(bone.get_transform_matrix())
        local, parent = bind.copy(), np.eye(4)
        if bone.b_parent is not None:
            local = np.array(bone.b_parent.get_inv_transform_matrix()) @ bind
            parent = world[bone.b_parent.name]
        if bone.name in samples:
            flags, (scale, rotation, translation) = samples[bone.name]
            if not flags & (1 << 8):
                local[:3, :3] = _rotation(rotation) * (bone.scale if flags & (1 << 7) else scale)
            if not flags & (1 << 9):
                local[:3, 3] = translation
        world[bone.name] = parent @ local
        skin[bone.name] = world[bone.name] @ np.array(bone.get_inv_transform_matrix())
    return skin
