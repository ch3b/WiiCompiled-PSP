from pathlib import Path
import runpy
import struct

q = runpy.run_path("projects/psp/native-menu/pack-mode-pages.py")
ui = Path("/Users/cameronhb/Developer/Wiicompiled/Assets/DATA/files/Scene/UI")
title, title_en, single, single_en, fonts = [
    q["extract"](ui / (name + ".szs"))
    for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font")]
menu = dict(q["messages"](single_en["message/Common.bmg"], keep_scales=True))
menu.update(q["messages"](single_en["message/Menu.bmg"], keep_scales=True))
roster = (6, 1, 8, 14, 0, 7, 10, 16, 11, 2, 9, 3)
canvasw, canvash, imagew, _ = q["_licence"]["backdrop"](title_en, title)
page = q["Page"](canvasw, canvash, imagew, fonts)
base = page.on_canvas(next(q["controls"](single["control/ctrl/CharacterSelectNULL.brctr"], (b"CharacterSelectNULL", b"CharacterSelectNULLCenter"))))
base = (*base[:2], base[2] * imagew / canvasw, base[3])
style = "common_w026_chara_large"
path = "button/blyt/" + style + ".brlyt"
source_id_names = q["_cup"]["DRIVERS"]
selected = 0
for group in range(3):
    ctrl = f"button/ctrl/CharacterSelect2_{group}.brctr"
    names = tuple(f"Button{i}".encode() for i in range(9))
    raw = list(q["controls"](single[ctrl], names))
    for index, position in enumerate(raw[:4], group * 4):
        local = q["compose"](base, position)
        visual, _ = q["button_visual"](single, path, style, local, roster[index] == selected)
        inner, = page.layout(single, path, visual, (b"black_base",))
        page.layers.append(inner)
        page.frame(single, path, visual, inner[0])
        head, = page.layout(single, path, visual, (b"chara",))
        file = f"button/timg/tt_{source_id_names[roster[index]]}_64x64.tpl"
        tex = q["_cup"]["texture"](single[file])
        page.layers.append((*head[:4],tex,*head[5:]))
name_bar = "control/blyt/common_w027_chara_name.brlyt"
name_layout = single[name_bar]
position = next(q["controls"](single["control/ctrl/CharacterSelectName.brctr"],
                               (b"CharacterSelectName", b"CharacterSelectName1P2", b"CharacterSelectName2P2",
                                b"CharacterSelectName1P4", b"CharacterSelectName2P4", b"CharacterSelectName3P4",
                                b"CharacterSelectName4P4")))
position = page.on_canvas(position)
page.layers.extend(page.layout(single, name_bar, position, (b"black_parts_t", b"line_t")))
for label in (b"shadow", b"mii_name"):
    page.text(single, name_bar, position, label, menu[9000+selected])
title_pane = q["first_control"](title, "bg/ctrl/MenuObiTitleText.brctr", b"MenuObiTitleText", page)
page.text(title, "bg/blyt/obi_top_text.brlyt", title_pane, b"text", menu[3402])
background = page.layout(single, "bg/blyt/bg.brlyt", q["IDENTITY"], (b"black_parts", b"line0"))
background.extend(q["_licence"]["chrome"](title, canvasw, imagew))
pixels = q["raster"](background, page.bounds, q["WIDTH"], q["HEIGHT"], opaque=True)
header = bytearray(q["HEADER"])
struct.pack_into("<8sI", header, 0, b"WCMODE02", 0)
out = Path(__file__).parent / "driver-source.view"
out.write_bytes(header + page.background(pixels) + page.state())
