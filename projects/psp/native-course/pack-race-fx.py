"""Cook a swizzled PSP race effect atlas from the supplied Wii race archive."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile


ATLAS_WIDTH = ATLAS_HEIGHT = 128
HEADER = struct.Struct("<8s4H")
REGION = struct.Struct("<4H")
FLOAT32 = struct.Struct(">f")

# ParticleManager::Calc (0x800338B0) dispatches on the third header byte.
PARTICLE_CURVE_ROUTINES = {
    0: ("AnimCurveExecuteU8", "0x80029E20"),
    2: ("particle field step", "0x800348C0"),
    3: ("AnimCurveExecuteF32", "0x8002B100"),
    4: ("AnimCurveExecuteTexture", "0x8002D160"),
    5: ("AnimCurveExecuteChild", "0x8002D8A0"),
    6: ("AnimCurveExecuteRotate", "0x8002C0B0"),
    7: ("particle field parameters", "0x80033FA4"),
}

# Stable texture IDs. Rectangles hold the source images at their original size.
# Linear sampling should use a half-texel inset so adjacent regions stay separate.
REGIONS = (
    ("rk_itemBox_hahen", "itemBox1", 0, 0, 64, 64),
    ("rk_itemBox_chip", "rk_firechip", 96, 96, 8, 16),
    ("rk_driftSmoke", "rk_smoke2", 96, 64, 32, 32),
    ("rk_blueSpark00", "sparkTex2", 64, 0, 64, 64),
    ("rk_blueSpark01", "flash2", 0, 64, 32, 64),
    ("rk_driftSpark1L_Spark01S", "flash8_B", 32, 64, 32, 64),
    ("rk_driftSpark2L_Spark01S", "flash7_O", 64, 64, 32, 64),
)

# Effects::Player initialization binds the three variants to the exhaust
# sockets. The test emitter in RKRace.breff is outside those bindings.
EXHAUST_EFFECTS = (
    ("rk_gasSmoke", "rk_smoke1"),
    ("rk_gasSmokeOneT", "rk_smoke1"),
    ("rk_gasSmokeOneTS", "rk_smoke1"),
)

# LoadEffects fills the kart and alternate startup slots read by
# UpdateStartUpEffects (0x8069B394) with these same source aliases.
STARTUP_EFFECTS = (
    ("rk_start0", "rk_smokeQrt"),
    ("rk_start1", "rk_smokeDir"),
    ("rk_start2", "rk_wave"),
    ("rk_startS", "rk_smokeDir"),
)

# LoadEffects binds dust separately from the two Automatic drift slots.
# Each side has kart, alternate vehicle and corresponding S resources.
DRIFT_EFFECTS = (("rk_driftSmoke", "rk_smoke2"),) + tuple(
    (f"rk_autoDrift{side}{variant}", "rk_flash")
    for side in ("L", "R") for variant in ("", "S", "B", "BS")
)

# Effects::Player binds the normal and split-screen roots to +668 for
# contact. Each root's command 5 spawns its corresponding child.
CONTACT_EFFECTS = (
    ("rk_hitA", "rk_spark1"),
    ("rk_hitAS", "rk_spark1"),
    ("rk_hitA1", "firechip3"),
    ("rk_hitA1S", "firechip3"),
)


def read_effect_entries(data, magic, resource_header_size):
    file_magic, byte_order, version, length, section, section_count = struct.unpack_from(
        ">4sHHIHH", data
    )
    if (file_magic, byte_order, version, length, section_count) != (
        magic, 0xFEFF, 9, len(data), 1
    ):
        raise ValueError("unsupported race effect file header")

    section_magic, section_length, table_offset = struct.unpack_from(">4sII", data, section)
    if section_magic != magic or section + 8 + section_length != len(data):
        raise ValueError("invalid race effect section")
    table = section + 8 + table_offset
    table_size, entry_count = struct.unpack_from(">IH", data, table)
    cursor = table + 8
    end = table + table_size
    if not cursor <= end <= len(data):
        raise ValueError("invalid race effect name table")

    entries = {}
    for _ in range(entry_count):
        name_size, = struct.unpack_from(">H", data, cursor)
        cursor += 2
        if name_size < 2 or cursor + name_size + 8 > end or data[cursor + name_size - 1]:
            raise ValueError("invalid race effect name")
        name = bytes(data[cursor:cursor + name_size - 1]).decode("ascii")
        cursor += name_size
        offset, payload_size = struct.unpack_from(">II", data, cursor)
        cursor += 8
        start = table + offset
        limit = start + resource_header_size + payload_size
        if name in entries or not end <= start < limit <= len(data):
            raise ValueError(f"invalid race effect entry {name!r}")
        entries[name] = data[start:limit]
    if any(data[cursor:end]):
        raise ValueError("unexpected race effect name table data")
    return entries


def decode_texture(texture, decoder, scratch, width, height):
    source_width, source_height, size, gx_format = struct.unpack_from(">HHIB", texture, 4)
    if (source_width, source_height) != (width, height) or size != len(texture) - 32:
        raise ValueError("race effect texture does not match its atlas rectangle")

    encoded, decoded = scratch / "texture.gx", scratch / "texture.rgba"
    encoded.write_bytes(texture[32:])
    subprocess.run([decoder, str(gx_format), str(width), str(height), encoded, decoded], check=True)
    rgba = decoded.read_bytes()
    if len(rgba) != width * height * 4:
        raise ValueError("invalid decode-texture output size")
    return rgba


def read_curve_tables(emitter):
    # These are the two pointer/length tables that BreffRelocate (0x80035950)
    # fixes up after the emitter and particle parameter blocks.
    emitter_size, = struct.unpack_from(">I", emitter, 4)
    particle_start = 8 + emitter_size
    particle_size, = struct.unpack_from(">I", emitter, particle_start)
    table = particle_start + particle_size + 4
    if emitter_size < 140 or particle_size < 48 or table > len(emitter):
        raise ValueError("invalid REFF parameter block sizes")

    sections = []
    for target in ("particle", "emitter"):
        count, initial_count = struct.unpack_from(">HH", emitter, table)
        lengths = struct.unpack_from(f">{count}I", emitter, table + 4 + 4 * count)
        table += 4 + count * 8
        if initial_count > count or table > len(emitter):
            raise ValueError("invalid REFF curve index")
        sections.append((target, initial_count, lengths))

    curves = []
    for target, initial_count, lengths in sections:
        for index, length in enumerate(lengths):
            if length < 32 or table + length > len(emitter):
                raise ValueError("invalid REFF curve length")
            curve = emitter[table:table + length]
            block_sizes = struct.unpack_from(">5I", curve, 12)
            if curve[0] not in (0xAB, 0xAC) or sum(block_sizes) + 32 != length:
                raise ValueError("invalid REFF curve header")
            cursor = 32
            blocks = []
            for size in block_sizes:
                blocks.append(bytes(curve[cursor:cursor + size]))
                cursor += size
            record = {
                "target": target,
                "in_initial_prefix": index < initial_count,
                "header_hex": bytes(curve[:32]).hex(),
                "command": curve[2],
                "blocks_hex": [block.hex() for block in blocks],
            }
            if target == "particle":
                record["dispatch"] = PARTICLE_CURVE_ROUTINES.get(curve[2], ("unmapped", None))
                if curve[2] in (0, 3):
                    # The dispatch adds the second header byte to the particle
                    # object's +32 parameter block. Keep the raw field offset.
                    record["parameter_byte_offset"] = curve[1]
            if curve[2] == 5:
                record["child_names"] = read_child_names(blocks[3])
            curves.append(record)
            table += length
    if table != len(emitter):
        raise ValueError("unexpected trailing data after REFF curve tables")
    return curves, emitter[8:particle_start], emitter[particle_start + 4:particle_start + particle_size]


def read_child_names(data):
    # RelocateCurveChild (0x80036100) reads the name count, skips one u32
    # relocation slot per name and advances through the length-prefixed names.
    count, = struct.unpack_from(">H", data)
    cursor = 4 + count * 4
    names = []
    for _ in range(count):
        name_size, = struct.unpack_from(">H", data, cursor)
        cursor += 2
        end = cursor + name_size
        if name_size < 2 or end > len(data) or data[end - 1]:
            raise ValueError("invalid REFF child name")
        names.append(data[cursor:end - 1].decode("ascii"))
        cursor = end
    if any(data[cursor:]):
        raise ValueError("unexpected REFF child name padding")
    return names


def single(value):
    return FLOAT32.unpack(FLOAT32.pack(value))[0]


def evaluate_particle_life(seed, base_ticks, randomness_percent):
    """Evaluate a single PAL CalcLife call, returning lifetime and next seed.

    The caller owns all other uses of the emitter RNG. This matches the
    function's lifetime calculation only; it cannot predict spawn RNG order.
    """
    if not 0 <= seed <= 0xFFFFFFFF or not 0 <= base_ticks <= 0xFFFF:
        raise ValueError("invalid REFF lifetime seed or base duration")
    if not -128 <= randomness_percent <= 127:
        raise ValueError("invalid REFF lifetime randomness byte")
    # CalcLife (0x80037B00) tests the fraction before any random state access.
    if not randomness_percent:
        return base_ticks, seed
    seed = (seed * 214013 + 2531011) & 0xFFFFFFFF
    # The caller normalizes the signed resource byte in Emission (0x80028E90).
    randomness = single(randomness_percent / 100)
    reduction = single(single(base_ticks * ((seed >> 16) / 65536)) * randomness)
    adjusted = single(base_ticks - reduction)
    if adjusted < 1:
        return 1, seed
    if adjusted > 65535:
        return 65535, seed
    # The original truncates the reduction before integer subtraction.
    return base_ticks - int(reduction), seed


def read_draw_setting(resource):
    # EmitterResource::GetEmitterDrawSetting (0x80040B20) and
    # DrawStrategyImpl::_InitTev (0x8003C4A0) read these exact offsets.
    draw = resource[156:]
    flags, = struct.unpack_from(">H", draw)
    return {
        "flags": flags,
        "gx_blend_mode_source_dest_logic": list(draw[92:96]),
        "gx_depth_test_compare_update": [bool(flags & 1), draw[112], bool(flags & 2)],
        "gx_z_compare_before_texture": bool(flags & 4),
        # DrawNormalBillboard supplies flags & 0x800 to its virtual particle
        # cursors (0x8003DEA0 / 0x8003DEC0).
        "billboard_particle_list_order": "elders_first" if flags & 0x800 else "younger_first",
    }


def make_source_report(emitters, extra_bindings=()):
    names = {
        "rk_itemBox", "rk_itemBoxS", "rk_itemBox_hahenS", "rk_itemBox_chipS",
        "rk_driftSpark1R_Spark01S", "rk_driftSpark2R_Spark01S",
    }
    names.update(emitter for emitter, *_ in REGIONS)
    names.update(emitter for emitter, _ in extra_bindings)
    report = {
        "pickup": {
            "pal_event": "Objects::Itembox::OnCollision 0x80828CB8",
            "pal_dispatch": "Effects::Mgr::CreateOneTimeEffect(mtx) 0x806B5B28",
            "normal_root": "rk_itemBox",
            "split_screen_root": "rk_itemBoxS",
        },
        "unmapped": [
            "Unmapped particle curve channels, value interpolation and time normalization",
            "Particle movement, world transform inheritance and RNG use outside CalcLife",
            "Cross-emitter draw order and full GX TEV material",
            "Drift emitter slot binding and enable/disable conditions",
        ],
        "emitters": {},
    }
    for name in sorted(names):
        resource = emitters[name]
        curves, parameters, particle = read_curve_tables(resource)
        # InitializeDatas (0x80027F90) copies flags, duration and rate at
        # these offsets. CalcEmitter (0x800292E0) checks duration, and
        # Emission (0x80028E90) passes the resource's particle life to the form.
        life, randomness = struct.unpack_from(">Hb", parameters, 10)
        life_checks = []
        for seed in (0, 0x12345678, 0xFFFFFFFF):
            ticks, next_seed = evaluate_particle_life(seed, life, randomness)
            life_checks.append({"seed": seed, "particle_life_ticks": ticks, "next_seed": next_seed})
        report["emitters"][name] = {
            "sha256": hashlib.sha256(resource).hexdigest(),
            "emitter_flags": struct.unpack_from(">II", parameters),
            "emitter_duration_ticks": struct.unpack_from(">H", parameters, 8)[0],
            "base_particle_life_ticks": life,
            "particle_life_randomness_raw": randomness,
            "calc_life_isolated_checks": life_checks,
            "emission_interval_randomness_raw": struct.unpack_from(">b", parameters, 14)[0],
            "emission_count_randomness_raw": struct.unpack_from(">b", parameters, 15)[0],
            "emission_count_base": struct.unpack_from(">f", parameters, 16)[0],
            "emission_start_delay_ticks": struct.unpack_from(">H", parameters, 20)[0],
            "emission_interval_counter_reload": struct.unpack_from(">H", parameters, 24)[0],
            "fixed_emission_count": struct.unpack_from(">H", parameters, 52)[0],
            "emitter_parameters_hex": bytes(parameters).hex(),
            "particle_parameters_hex": bytes(particle).hex(),
            # _SetupTevReg uses the first 16 bytes as four RGBA sources;
            # Draw_GetSizeX/Y combine the size/scale values from this block.
            "particle_color_source_rgba": [list(particle[i:i + 4]) for i in range(0, 16, 4)],
            "particle_base_size": struct.unpack_from(">2f", particle, 16),
            "particle_base_scale": struct.unpack_from(">2f", particle, 24),
            "draw_setting": read_draw_setting(resource),
            "curves": curves,
        }
    return report


def swizzle(pixels, row_bytes, height):
    # The GE's swizzle layout uses tiles of eight rows and sixteen bytes per row.
    result = bytearray()
    for tile_y in range(0, height, 8):
        for tile_x in range(0, row_bytes, 16):
            for row in range(tile_y, tile_y + 8):
                start = row * row_bytes + tile_x
                result.extend(pixels[start:start + 16])
    return result


def write_effect_pack(output, bindings, emitters, textures, decoder, scratch):
    files = {}
    for emitter, texture in bindings:
        resource = bytes(emitters[emitter])
        if texture.encode("ascii") + b"\0" not in resource:
            raise ValueError(f"effect emitter {emitter!r} does not reference {texture!r}")
        files[f"{emitter}.reff"] = resource
    for texture in sorted({texture for _, texture in bindings}):
        resource = textures[texture]
        width, height = struct.unpack_from(">HH", resource, 4)
        if width not in (8, 16, 32, 64, 128, 256, 512) or height not in (8, 16, 32, 64, 128, 256, 512):
            raise ValueError(f"effect texture {texture!r} has unsupported swizzle dimensions")
        rgba = decode_texture(resource, decoder, scratch, width, height)
        # Preserve the texture's eight-bit channels in GU_PSM_8888.
        files[f"{texture}.rgba8"] = swizzle(rgba, width * 4, height)
    physics_cooker = Path(__file__).with_name("pack-physics-archives.py")
    pack_u8 = runpy.run_path(str(physics_cooker))["pack_u8"]
    output.write_bytes(pack_u8(files))


def cook(common_path, decoder, source_report=None, exhaust_pack=None, startup_pack=None, drift_pack=None,
         contact_pack=None):
    menu_cooker = Path(__file__).resolve().parents[1] / "native-menu" / "pack-cup-page.py"
    extract = runpy.run_path(str(menu_cooker))["extract"]
    common = extract(common_path)
    emitters = read_effect_entries(common["Effect/RKRace.breff"], b"REFF", 0)
    textures = read_effect_entries(common["Effect/RKRace.breft"], b"REFT", 32)
    pixels = bytearray(ATLAS_WIDTH * ATLAS_HEIGHT * 2)
    regions = bytearray()
    occupied = set()
    packs = (
        (exhaust_pack, EXHAUST_EFFECTS), (startup_pack, STARTUP_EFFECTS),
        (drift_pack, DRIFT_EFFECTS), (contact_pack, CONTACT_EFFECTS),
    )
    with tempfile.TemporaryDirectory() as scratch:
        for emitter, name, x, y, width, height in REGIONS:
            if name.encode("ascii") + b"\0" not in bytes(emitters[emitter]):
                raise ValueError(f"effect emitter {emitter!r} does not reference {name!r}")
            if x + width > ATLAS_WIDTH or y + height > ATLAS_HEIGHT:
                raise ValueError(f"effect texture {name!r} exceeds the atlas bounds")
            region = {(x + column, y + row) for row in range(height) for column in range(width)}
            if occupied & region:
                raise ValueError(f"effect texture {name!r} overlaps another atlas region")
            occupied.update(region)
            rgba = decode_texture(textures[name], decoder, Path(scratch), width, height)
            for row in range(height):
                for column in range(width):
                    source = (row * width + column) * 4
                    r, g, b, a = (channel >> 4 for channel in rgba[source:source + 4])
                    dest = ((y + row) * ATLAS_WIDTH + x + column) * 2
                    struct.pack_into("<H", pixels, dest, r | (g << 4) | (b << 8) | (a << 12))
            regions.extend(REGION.pack(x, y, width, height))
        for output, bindings in packs:
            if output is not None:
                write_effect_pack(output, bindings, emitters, textures, decoder, Path(scratch))

    pixel_offset = (HEADER.size + len(regions) + 63) & ~63
    header = HEADER.pack(b"WCRFX001", ATLAS_WIDTH, ATLAS_HEIGHT, len(REGIONS), pixel_offset)
    atlas = (header + regions).ljust(pixel_offset, b"\0") + swizzle(pixels, ATLAS_WIDTH * 2, ATLAS_HEIGHT)
    if source_report is not None:
        extra_bindings = tuple(binding for output, bindings in packs if output is not None for binding in bindings)
        source_report.write_text(json.dumps(make_source_report(emitters, extra_bindings), indent=2) + "\n",
                                 encoding="utf-8")
    return atlas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("common", type=Path, help="supplied Race/Common.szs")
    parser.add_argument("decoder", type=Path, help="host decode-texture executable")
    parser.add_argument("output", type=Path, help="destination race FX atlas")
    parser.add_argument("--source-report", type=Path,
                        help="optional REFF parameter and curve audit JSON")
    parser.add_argument("--exhaust-pack", type=Path,
                        help="optional U8 with authored exhaust emitters and swizzled RGBA8 smoke")
    parser.add_argument("--startup-pack", type=Path,
                        help="optional U8 with authored startup emitters and swizzled RGBA8 textures")
    parser.add_argument("--drift-pack", type=Path,
                        help="optional U8 with authored drift dust and Automatic drift effects")
    parser.add_argument("--contact-pack", type=Path,
                        help="optional U8 with authored contact effects and swizzled RGBA8 textures")
    args = parser.parse_args()
    try:
        args.output.write_bytes(cook(args.common, args.decoder.resolve(strict=True), args.source_report,
                                     args.exhaust_pack, args.startup_pack, args.drift_pack, args.contact_pack))
    except (KeyError, OSError, subprocess.CalledProcessError, ValueError, struct.error) as error:
        parser.exit(1, f"pack-race-fx: {error}\n")


if __name__ == "__main__":
    main()
