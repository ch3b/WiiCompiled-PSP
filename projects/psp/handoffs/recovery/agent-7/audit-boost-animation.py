from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory

root = Path(sys.argv[1])
archive_dir = Path(sys.argv[2])
pack = runpy.run_path(str(root / 'projects/psp/native-course/pack-course.py'))
for track in sorted(archive_dir.glob('*_course.szs')):
    archive = pack['EXTRACT'](track)
    with TemporaryDirectory(dir=root / 'build-psp/course-qa') as scratch:
        model_path = Path(scratch) / 'course_model.brres'
        model_path.write_bytes(archive[model_path.name])
        brres = pack['Brres'](str(model_path))
        print(track.stem, 'SRT', 'PAT', 'CLR', [getattr(a,'name','?') for a in getattr(brres,'srt0',[])], [a.name for a in getattr(brres,'pat0',[])], [a.name for a in brres.clr0])
        for model in brres.models:
            for material in model.materials:
                if not any(x in material.name.lower() for x in ('dush', 'dash', 'boost', 'arrow')):
                    continue
                print('  material', material.name)
                for i, l in enumerate(material.layers):
                    print('  layer', i, l.name, 'mode', l.map_mode, 'uv', l.coordinates, 'wrapping', l.uwrap, l.vwrap, 'scale', l.scale, 'translation', l.translation)
                animation = getattr(material, 'srt0', None)
                if animation:
                    print('  animation', vars(animation))
                    for i, layer in enumerate(animation.tex_animations):
                        print('  anim layer', i, vars(layer))
                        for thing in vars(layer).values():
                            if hasattr(thing, 'entries'):
                                print('  entries', vars(thing), [vars(v) for v in thing.entries])
