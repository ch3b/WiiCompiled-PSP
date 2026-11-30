"""Build optional PSP archives from a local Wii disc extraction."""

import argparse
import struct
from pathlib import Path


ARCHIVES = ("MenuOther", "Title", "MenuSingle", "Race", "Font")
U32 = struct.Struct(">I")
NODE = struct.Struct(">III")


def decode_yaz0(data):
    if data[:4] != b"Yaz0":
        raise ValueError("expected Yaz0 archive")
    size = U32.unpack_from(data, 4)[0]
    output = bytearray()
    pos = 16
    while len(output) < size:
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(output) == size:
                break
            if flags & (1 << bit):
                output.append(data[pos])
                pos += 1
                continue
            first, second = data[pos:pos + 2]
            pos += 2
            distance = ((first & 15) << 8 | second) + 1
            count = first >> 4
            if count:
                count += 2
            else:
                count = data[pos] + 18
                pos += 1
            if distance > len(output) or len(output) + count > size:
                raise ValueError("invalid Yaz0 back reference")
            for _ in range(count):
                output.append(output[-distance])
    return bytes(output)


def halve_tpl(data):
    # IA8, RGB565 and RGB5A3 all store 16 pixels per 4x4 tile.
    if len(data) < 4096 or data[:4] != b"\x00\x20\xaf\x30":
        return data
    count, table = struct.unpack_from(">II", data, 4)
    if count != 1:
        return data
    header, palette = struct.unpack_from(">II", data, table)
    height, width, fmt, pixels = struct.unpack_from(">HHII", data, header)
    if palette or fmt not in (3, 4, 5) or min(width, height) < 16:
        return data
    tiles_x = (width + 3) // 4
    end = pixels + tiles_x * ((height + 3) // 4) * 32
    # Preserve textures with extra mip levels or non-padding data.
    if data[header + 34] != 0 or end > len(data) or len(data) - end > 31 or any(data[end:]):
        return data
    result = bytearray(data[:pixels])
    out_width, out_height = width // 2, height // 2
    struct.pack_into(">HH", result, header, out_height, out_width)
    for tile_y in range(0, out_height, 4):
        for tile_x in range(0, out_width, 4):
            for y in range(tile_y, tile_y + 4):
                for x in range(tile_x, tile_x + 4):
                    sx = min(x, out_width - 1) * 2
                    sy = min(y, out_height - 1) * 2
                    off = pixels + ((sy // 4 * tiles_x + sx // 4) * 16 + sy % 4 * 4 + sx % 4) * 2
                    result += data[off:off + 2]
    return bytes(result)


def shared_race_hud_texture(path):
    filename = path.rsplit("/", 1)[-1].lower()
    return filename.endswith(".tpl") and filename.startswith(("st_battle_icon_", "tt_mario_battle_font_"))


def omit_file(archive_name, path):
    parts = path.split("/")
    filename = parts[-1].lower()
    if archive_name == "MenuSingle":
        # The Grand Prix cup selector also initializes the shared battle icons.
        return filename in ("tt_ghost_data_10.tpl", "tt_ghost_new_icon.tpl")
    if (archive_name == "Title" and filename.endswith(".tpl") and
            ("title" in parts or "press_start" in parts) and
            not filename.startswith(("tt_title_", "tt_pattern_chek")) and
            filename not in (
                "tt_title_screen_mario.tpl",
                "tt_title_screen_mario0.tpl",
                "tt_title_screen_mario0_bokeboke.tpl",
                "tt_title_screen_mario_bokeboke.tpl",
                "tt_title_screen_title_rogo_tm_only.tpl",
                "tt_title_screen_title_rogo_bokeboke.tpl",
            )):
        # Keep the tiny controls, layouts, and animation bindings needed while
        # the title section initializes. The PSP boot path still enters that
        # section before routing to the license screen, so removing its BRCTR/
        # BRLYT entries leaves MainLayout::Build with an empty resource name.
        # Title initialization cycles through this splash family. Keep these
        # images; the archive compactor halves supported textures below.
        # Keep the full checker-pattern family used by title and prompt panes.
        return True
    if archive_name == "MenuOther":
        # These models are loaded by GlobeMii for the online globe.
        if filename in ("ma_mii_f.brres", "ma_mii_m.brres"):
            return True
    if archive_name == "Race" and shared_race_hud_texture(path):
        # Grand Prix initializes the shared HUD materials from this archive,
        # including the inactive battle controls. Their textures must exist.
        return False
    return filename.endswith(".tpl") and (
        filename.startswith(("st_battle_icon_", "tt_mario_battle_font_", "tt_ghost_data_")) or
        (archive_name == "MenuOther" and "ending" in parts)
    )


def hide_picture_panes(data, names):
    if data[:6] != b"RLYT\xfe\xff":
        return data
    result = bytearray(data)
    offset, count = struct.unpack_from(">HH", data, 12)
    for _ in range(count):
        if offset + 8 > len(data):
            return data
        kind, size = struct.unpack_from(">4sI", data, offset)
        if size < 8 or offset + size > len(data):
            return data
        if kind == b"pic1" and size >= 0x4c:
            name = data[offset + 12:offset + 28].split(b"\0", 1)[0]
            if name in names:
                result[offset + 8] &= ~1
                result[offset + 10] = 0
                # Keep the named panes for stock animation bindings, with
                # zero size so a visibility keyframe cannot draw the glint.
                struct.pack_into(">II", result, offset + 0x44, 0, 0)
        offset += size
    return bytes(result)


def simplify_animation(data, is_glint_loop=False):
    if data[:8] != b"RLAN\xfe\xff\x00\x0a":
        return data
    offset, count = struct.unpack_from(">HH", data, 12)
    for _ in range(count):
        if offset + 8 > len(data):
            return data
        kind, size = struct.unpack_from(">4sI", data, offset)
        if size < 8 or offset + size > len(data):
            return data
        if kind == b"pai1":
            break
        offset += size
    else:
        return data
    if size < 20:
        return data
    result = bytearray(data)
    _, _, contents, offsets = struct.unpack_from(">HHHI", data, offset + 10)
    end = offset + size

    def offset_table(at, base, entries, minimum):
        if at + entries * 4 > end:
            raise ValueError
        for index in range(entries):
            address = base + U32.unpack_from(data, at + index * 4)[0]
            if not offset + 20 <= address <= end - minimum:
                raise ValueError
            yield address

    try:
        for content in offset_table(offset + offsets, offset, contents, 24):
            if is_glint_loop:
                if data[content:content + 20].split(b"\0", 1)[0] != b"fuchi_pattern2":
                    return data
                continue
            for tag in offset_table(content + 24, content, data[content + 20], 8):
                for track in offset_table(tag + 8, tag, data[tag + 4], 12):
                    key_type = data[track + 2]
                    keys = struct.unpack_from(">H", data, track + 4)[0]
                    key = track + U32.unpack_from(data, track + 8)[0]
                    stride = {1: 8, 2: 12}.get(key_type)
                    if not stride or not keys or key < track + 12 or key + keys * stride > end:
                        return data
                    last = key + (keys - 1) * stride
                    result[key:key + stride] = bytes(4) + data[last + 4:last + 8] + bytes(stride - 8)
                    struct.pack_into(">H", result, track + 4, 1)
    except ValueError:
        return data
    struct.pack_into(">H", result, offset + 8, 1)
    if is_glint_loop:
        struct.pack_into(">H", result, offset + 14, 0)
    return bytes(result)


def compact_pal_font(data):
    # Preserve the original ASCII and Latin glyphs in the top of the IA4
    # atlas. The rest of the original pages are mostly Japanese characters.
    if data[:8] != b"RFNT\xfe\xff\x01\x04":
        return data
    offset, count = struct.unpack_from(">HH", data, 12)
    blocks = []
    for _ in range(count):
        if offset + 8 > len(data):
            return data
        kind, size = struct.unpack_from(">4sI", data, offset)
        if size < 8 or offset + size > len(data):
            return data
        blocks.append((kind, offset, size))
        offset += size
    if offset != len(data) or [block[0] for block in blocks[:2]] != [b"FINF", b"TGLP"]:
        return data
    _, info, _ = blocks[0]
    _, sheet, block_size = blocks[1]
    size, pages, fmt, columns, rows, width, height, pixels = struct.unpack_from(
        ">I6HI", data, sheet + 12)
    if (size, pages, fmt, columns, rows, width, height) != (1048576, 2, 2, 23, 19, 1024, 1024):
        return data
    if pixels + size * pages != sheet + block_size or pixels < sheet + 32:
        return data
    crop_height = 512
    crop_rows = crop_height // (data[sheet + 9] + 1)
    crop_size = width * crop_height
    glyph_limit = columns * crop_rows
    removed = size * pages - crop_size
    result = bytearray(data[:pixels + crop_size] + data[pixels + size * pages:])
    U32.pack_into(result, 8, len(result))
    U32.pack_into(result, sheet + 4, block_size - removed)
    struct.pack_into(">I6HI", result, sheet + 12,
                     crop_size, 1, fmt, columns, crop_rows, width, crop_height, pixels)
    struct.pack_into(">H", result, info + 10, ord("?") - ord(" "))

    def move_pointer(at):
        pointer = U32.unpack_from(result, at)[0]
        if pointer:
            U32.pack_into(result, at, pointer - removed)

    move_pointer(info + 20)
    move_pointer(info + 24)
    for kind, offset, length in blocks[2:]:
        offset -= removed
        if kind == b"CWDH" and length >= 16:
            move_pointer(offset + 12)
        elif kind == b"CMAP" and length >= 22:
            first, last, method = struct.unpack_from(">HHH", result, offset + 8)
            move_pointer(offset + 16)
            start = offset + 20
            if method == 0:
                base = struct.unpack_from(">H", result, start)[0]
                if base + last - first >= glyph_limit:
                    return data
                continue
            if method == 1:
                indices = range(start, start + (last - first + 1) * 2, 2)
            elif method == 2:
                count = struct.unpack_from(">H", result, start)[0]
                indices = range(start + 4, start + 2 + count * 4, 4)
            else:
                return data
            if indices and indices[-1] + 2 > offset + length:
                return data
            for index in indices:
                glyph = struct.unpack_from(">H", result, index)[0]
                if glyph >= glyph_limit:
                    struct.pack_into(">H", result, index, 0xffff)
        else:
            return data
    return bytes(result)


def compact_u8(archive, archive_name, grand_prix_only):
    magic, root, header_size, first_data = struct.unpack_from(">IIII", archive)
    if magic != 0x55AA382D:
        raise ValueError("expected U8 archive")
    count = U32.unpack_from(archive, root + 8)[0]
    names = root + count * NODE.size
    nodes = []
    next_index = [0]
    directories = [(count, "")]
    for index in range(count):
        while index >= directories[-1][0]:
            directories.pop()
        tag, start, size = NODE.unpack_from(archive, root + index * NODE.size)
        name_start = names + (tag & 0xffffff)
        name = archive[name_start:archive.index(0, name_start)].decode("ascii")
        path = directories[-1][1] + "/" + name
        keep = bool(tag >> 24) or not (grand_prix_only and omit_file(archive_name, path))
        if keep:
            nodes.append((tag, start, size, path))
        if index and tag >> 24:
            directories.append((size, path))
        next_index.append(len(nodes))
    removed_bytes = (count - len(nodes)) * NODE.size
    output = bytearray(archive[:root])
    output += bytes(len(nodes) * NODE.size)
    output += archive[names:root + header_size]
    output += bytes(first_data - len(output))
    U32.pack_into(output, 8, header_size - removed_bytes)
    stored = {}
    for index, (tag, start, size, path) in enumerate(nodes):
        node = root + index * NODE.size
        if tag >> 24:
            NODE.pack_into(output, node, tag, next_index[start], next_index[size])
            continue
        if start > len(archive) or size > len(archive) - start:
            raise ValueError("file extends beyond U8 archive")
        payload = halve_tpl(archive[start:start + size])
        if grand_prix_only and archive_name == "Race" and shared_race_hud_texture(path):
            # The shared materials bind these palettes at startup, but Grand
            # Prix never draws the battle controls. Keep their valid TPLs small.
            while (smaller := halve_tpl(payload)) != payload:
                payload = smaller
        if (grand_prix_only and archive_name == "Title" and
                ("/title/timg/tt_title_screen_" in path or
                 path.endswith("/tt_title_bokeboke.tpl"))):
            # These non-gameplay title images are skipped on PSP. Keep them
            # tiny because the Wii TPL initializer needs mutable copies.
            for _ in range(3):
                payload = halve_tpl(payload)
        license_card = "/common_w076_license_icon_" in path
        if (grand_prix_only and archive_name in ("Title", "MenuSingle", "MenuOther") and
                path.endswith(".brlyt") and
                ("/button/" in path or license_card)):
            glints = (b"waku_light", b"waku_light_01", b"waku_light_02")
            if license_card:
                glints += (b"fuchi_pattern2",)
            payload = hide_picture_panes(payload, glints)
        if (grand_prix_only and archive_name == "MenuSingle" and
                path.endswith("/model_set_p.brlyt")):
            payload = hide_picture_panes(payload, (b"model_set_p",))
        simplify_license = grand_prix_only and license_card and path.endswith((
                "_loop.brlan", "_free_to_select.brlan", "_select_to_free.brlan",
                "_text_light_01_ok.brlan", "_text_light_02_select.brlan"))
        static_menu_background = (grand_prix_only and archive_name == "MenuSingle" and
                                  path.endswith("/bg/anim/bg_Loop.brlan"))
        if simplify_license or static_menu_background:
            before = payload
            payload = simplify_animation(payload, simplify_license and path.endswith("_loop.brlan"))
            if static_menu_background and payload != before:
                print(f"Static menu background animation: {path}")
        if grand_prix_only and archive_name == "Font" and path.endswith("/kart_kanji_font.brfnt"):
            payload = compact_pal_font(payload)
        if grand_prix_only and "/pad_recognize/timg/" in path:
            payload = halve_tpl(payload)
        if grand_prix_only and archive_name == "MenuSingle" and len(payload) >= 4096:
            payload = halve_tpl(payload)
        if payload not in stored:
            output += bytes(-len(output) % 32)
            stored[payload] = len(output)
            output += payload
        NODE.pack_into(output, node, tag, stored[payload], len(payload))
    return bytes(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="original DATA directory")
    parser.add_argument("output", type=Path, help="separate DATA-PSP output directory")
    parser.add_argument("--grand-prix-only", action="store_true",
                        help="omit selected online and non-racing textures")
    parser.add_argument("--race-archives-only", action="store_true",
                        help="prepare the common race archive and Luigi Circuit")
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        parser.error("source and output directories must differ")
    paths = [Path("files/Scene/Model") / (name + ".szs")
             for name in ("Driver", "Earth", "BackModel", "MiiBody")]
    paths.extend(Path("files/Scene/UI") / (name + suffix + ".szs")
                 for name in ARCHIVES for suffix in ("", "_E", "_F", "_G", "_I", "_S")
                 if not suffix or (args.source / "files/Scene/UI" / (name + suffix + ".szs")).is_file())
    if args.race_archives_only:
        paths = [Path("files/Race/Common.szs"), Path("files/Race/Course/beginner_course.szs")]
        paths.extend(Path("files/Race") / asset.name
                     for asset in sorted((args.source / "files/Race").glob("Common_?.szs")))
    for path in paths:
        archive = decode_yaz0((args.source / path).read_bytes())
        compact = compact_u8(archive, path.stem.split("_")[0], args.grand_prix_only)
        target = args.output / path
        target.parent.mkdir(parents=True, exist_ok=True)
        # The PSP loads this expanded U8 directly into its final heap.
        target.write_bytes(compact)
        print(f"{path.stem}: {len(archive):,} → {len(compact):,} bytes in guest memory")


if __name__ == "__main__":
    main()
