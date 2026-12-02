from pathlib import Path
import struct, runpy, subprocess

here=Path(__file__).resolve().parent
root=Path('/Users/cameronhb/Developer/Wiicompiled/Assets/DATA/files/Scene/UI')
menu=runpy.run_path('projects/psp/native-menu/pack-cup-page.py')
ui=runpy.run_path('projects/psp/native-menu/wii-ui-source.py')
archive=menu['extract'](root/'Race.szs')
art=here/'lakitu-wii-reference'
layout=archive['game_image/blyt/wipe.brlyt']
pane, transform=ui['pane'](layout,b'Normal')
print('Normal BRLYT pane', transform, 'origin',pane[1], 'UV',struct.unpack_from('>8f',pane,88))
materials=dict(ui['chunks'](layout))[b'mat1']
mat=struct.unpack_from('>I',materials,4)[0]-8
print('Normal BRLYT mat signed TEV',struct.unpack_from('>8h',materials,mat+20))
tex=archive['game_image/timg/ij_wipe_a.tpl']
tex_header,=struct.unpack_from('>I',tex,12)
h,w,fmt,offset=struct.unpack_from('>HHII',tex,tex_header)
assert (h,w,fmt,offset)==(256,8,0,64)
(art/'ij_wipe_a.gx').write_bytes(tex[offset:])
subprocess.run([here/'lakitu-indexed-native/decode-texture',str(fmt),str(w),str(h),art/'ij_wipe_a.gx',art/'ij_wipe_a.rgba'],check=True)
pixels=(art/'ij_wipe_a.rgba').read_bytes()
assert all(pixels[y*w*4:y*w*4+4]*w==pixels[y*w*4:(y+1)*w*4] for y in range(h))
rows=[pixels[y*w*4] for y in range(h)]
print('Original I4 texture has identical columns, nonzero row intervals:')
active=False
for i,value in enumerate(rows+[0]):
    if bool(value)!=active:
        print(i,value,end='; ');active=bool(value)
print()
anim=dict(ui['chunks'](archive['game_image/anim/wipe_Normal.brlan']))[b'pai1']
assert anim[100:104]==b'RLTS' or b'RLTS' in bytes(anim)
frame_count,=struct.unpack_from('>H',anim)
print('Normal source frame count',frame_count)
print('Normal RLTS Hermite frame/value/slope',list(struct.iter_unpack('>3f',anim[-48:])))
