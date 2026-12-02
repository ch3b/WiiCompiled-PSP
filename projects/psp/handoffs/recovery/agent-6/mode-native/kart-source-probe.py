from pathlib import Path
import runpy
import struct

q = runpy.run_path("projects/psp/native-menu/pack-mode-pages.py")
ui = Path("/Users/cameronhb/Developer/Wiicompiled/Assets/DATA/files/Scene/UI")
title, title_en, single, single_en, fonts = (
    q["extract"](ui / (name + ".szs"))
    for name in ("Title", "Title_E", "MenuSingle", "MenuSingle_E", "Font"))
labels = dict(q["messages"](single_en["message/Common.bmg"], keep_scales=True))
labels.update(q["messages"](single_en["message/Menu.bmg"], keep_scales=True))
cw,ch,imagew,_=q["_licence"]["backdrop"](title_en,title)
page=q["Page"](cw,ch,imagew,fonts)

def full_width(position):
    x,y,sx,sy=position
    return x*imagew/cw,y,sx*imagew/cw,sy

base_name="control/ctrl/MachineSelectNULL3.brctr"
base_names=(b"MachineSelectNULL",)+tuple(f"MachineSelectNULL{i}".encode() for i in range(7))
parent,*groups=q["controls"](single[base_name],base_names)
button=next(q["controls"](single["button/ctrl/MachineSelect1_3.brctr"],(b"Button0",b"Button1")))
style="common_w035_machine_3"
path=f"button/blyt/{style}.brlyt"
ids=(1,4,7)
for row in range(3):
    anchor=full_width(q["compose"](q["compose"](parent,groups[row]),button))
    visual,_=q["button_visual"](single,path,style,anchor,row==0)
    inner,=page.layout(single,path,visual,(b"color_base",))
    page.layers.append(inner)
    for layer in page.layout(single,path,visual,(b"shadow",b"fuchi_black",b"fuchi_pattern")):
        page.layers.extend(q["rim"](layer,inner[0]))
    if row:
        page.layers.extend(page.layout(single,path,visual,(b"color_down",)))
name="control/blyt/common_w028_machine_name.brlyt"
loc=q["first_control"](single,"control/ctrl/MachineSelectName.brctr",b"MachineSelectName",page)
page.layers.extend(page.layout(single,name,loc,(b"black_parts_t",b"line_t")))
for suffix in (b"shadow",b"mii_name"):
    page.text(single,name,loc,suffix,labels[9100+ids[0]])
# The source graph adds its driver and vehicle S16 values, then offsets
# by 10/5 and divides by 35/30 (CtrlMenuMachineGraph at 0x807E7E20).
parameters=bytes(single["parameter/machine_para.bin"])
driver_values=struct.unpack_from(">7h",parameters,0)
kart_values=struct.unpack_from(">7h",parameters,14*(27+ids[0]))
ratios=[(a+b+(10 if i==0 else 5))/(35 if i==0 else 30)
        for i,(a,b) in enumerate(zip(driver_values,kart_values))]
parent=next(q["controls"](single["control/ctrl/MachineAbilityNULL.brctr"],(b"MachineAbilityNULL",b"MachineAbilityNULL2")))
positions=q["controls"](single["control/ctrl/MachineAbility.brctr"],(b"Speed",b"Weight",b"Accel",b"Handling",b"Drift",b"Dirt",b"Miniturbo"))
# Extract the graph pane without its separate rotated caption. The prototype stores the
# original caption projection inputs along with the preview for the next GE conversion.
path="control/blyt/common_w099_machine_ability.brlyt"
d=bytearray(single[path])
offset,count=struct.unpack_from(">HH",d,12)
for _ in range(count):
    kind,size=struct.unpack_from(">4sI",d,offset)
    if kind==b"txt1" and d[offset+12:offset+24]==b"ability_text":
        angles=struct.unpack_from(">3f",d,offset+48)
        assert angles==(20.,20.,0.)
        struct.pack_into(">3f",d,offset+48,0,0,0)
    offset+=size
single[path]=d
for i,pos in enumerate(positions):
    anchor=full_width(q["compose"](parent,pos))
    graph,=page.layout(single,path,anchor,(b"ability_graph",))
    bounds,uv,tev,color,texture,wrap,opacity=graph
    x,y,w,h=bounds
    page.layers.append(((x,y,w*ratios[i],h),uv,tev,color,texture,wrap,opacity))
    page.text(single,path,anchor,b"ability_text",labels[3311+i])
title_pane=q["first_control"](title,"bg/ctrl/MenuObiTitleText.brctr",b"MenuObiTitleText",page)
page.text(title,"bg/blyt/obi_top_text.brlyt",title_pane,b"text",labels[3403])
background=page.layout(single,"bg/blyt/bg.brlyt",q["IDENTITY"],(b"black_parts",b"line0"))
background.extend(q["_licence"]["chrome"](title,cw,imagew))
pixels=q["raster"](background,page.bounds,q["WIDTH"],q["HEIGHT"],opaque=True)
header=bytearray(q["HEADER"])
struct.pack_into("<8sI",header,0,b"WCMODE02",0)
out=Path(__file__).parent/"kart-source.view"
out.write_bytes(header+page.background(pixels)+page.state())
print("Original Standard Kart M + Mario stat fractions",ratios)
