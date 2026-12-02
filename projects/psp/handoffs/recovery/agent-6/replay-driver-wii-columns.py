import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import time
import threading

work = Path(__file__).resolve().parent
up = Path('/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled')
tools = up / 'build-psp/physical-hardware'

ap = argparse.ArgumentParser()
ap.add_argument('package', type=Path)
ap.add_argument('output', type=Path)
ap.add_argument('--driver-columns',type=int,choices=(2,3,4),default=2)
ap.add_argument('--mirror', action='store_true')
ap.add_argument('--occupied', action='store_true')
ap.add_argument('--occupied-save', type=Path)
ap.add_argument('--licence-slots', action='store_true')
ap.add_argument('--clean-licence-capture', action='store_true')
ap.add_argument('--two-guests', action='store_true')
ap.add_argument('--male', action='store_true')
ap.add_argument('--no-capture', action='store_true')
ap.add_argument('--cpu-clock', type=int, help='PPSSPP CPU clock lock in MHz')
args = ap.parse_args()
package = args.package.resolve()
run = args.output.resolve()
run.mkdir(parents=True)
end_monitor = threading.Event()

def observe_log():
    offset = 0
    with (run / 'host-wall.tsv').open('w', buffering=1) as output:
        while not end_monitor.is_set():
            rows = read(boot)[offset:]
            for line in rows.splitlines(keepends=True):
                if not line.endswith('\n'):
                    break
                offset += len(line)
                output.write(f'{time.monotonic_ns()}\t{line}')
            end_monitor.wait(.006)
for row in (package / "package.sha256").read_text().splitlines():
    name = row.split(maxsplit=1)[1]
    dest = run / name
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(package / name, dest)
shutil.copyfile(package / 'package.sha256', run / 'package.sha256')

relative_save = Path('NAND/title/00010004/524d4350/data/rksys.dat')
if args.occupied:
    save_target = run / 'WiiCompiled' / relative_save
    save_target.parent.mkdir(parents=True)
    supplied_save = args.occupied_save or (tools / 'wii-reference-host' / 'UserData' / relative_save)
    shutil.copyfile(supplied_save, save_target)
isolated = run / 'home'
isolated.mkdir()
(run / 'memstick').mkdir()
settings = run / 'run.ini'
base_settings = (tools / 'luigi-preview.ini').read_text()
if args.cpu_clock:
    base_settings = re.sub(r'^LockedCPUSpeed[^\n]*\n', '', base_settings, flags=re.M)
    assert base_settings.count('[CPU]') == 1
    base_settings = base_settings.replace('[CPU]', f'[CPU]\nCPUSpeed = {args.cpu_clock}')
settings.write_text(base_settings + '''
[General]
PauseOnLostFocus = False
PauseWhenMinimized = False
''')

app = Path('/Applications/PPSSPPSDL.app/Contents/MacOS/PPSSPPSDL')
boot = run / 'native-boot.log'
race = run / 'luigi-drive.log'
keys = {'cross': 6, 'circle': 7, 'up': 126, 'down': 125, 'left': 123, 'right': 124, 'start': 36}

def read(path):
    return path.read_text() if path.exists() else ''

def wait(test, description, seconds=10):
    end = time.monotonic() + seconds
    while time.monotonic() < end and process.poll() is None:
        if result := test():
            return result
        time.sleep(.06)
    raise RuntimeError(f"{description}, process={process.poll()}\n{read(boot)}\n{read(race)[-3000:]}")

def press(key, duration=.13):
    subprocess.run([tools / 'native-key', str(process.pid), str(keys[key]), str(duration)], check=True)
    time.sleep(.10)

def shot(name):
    if args.no_capture:
        return
    window = wait(lambda: subprocess.check_output([tools / 'window-for-pid', str(process.pid)], text=True).strip(),
                  'waiting for process window')
    subprocess.run(['screencapture', '-x', '-o', '-l', window, run / (name + '.png')], check=True)

def opened(page_id, name, *, since=0, settled=True):
    def current():
        entries = list(re.finditer(r'^page=(\d+) us=(\d+)$', read(boot), re.M))
        if entries and entries[-1].start() >= since and int(entries[-1][1]) == page_id:
            return entries[-1]
    event = wait(current, f'open {name}')
    if settled:
        row = wait(lambda: re.search(r'^page-90-frame-us=(\d+) ', read(boot)[event.end():], re.M),
                   f'{name} has 90 frames')
        print(f'{name} {row[1]} us {90e6 / int(row[1]):.3f} FPS', flush=True)
    else:
        time.sleep(.24)
    if page_id == 6 and name == '01-licence' and (args.licence_slots or args.clean_licence_capture):
        time.sleep(2.3)
    shot(name)

def change(key, page_id, name, *, settled=True):
    mark = len(read(boot))
    press(key)
    opened(page_id, name, since=mark, settled=settled)

def focus_at(key, expected):
    mark = len(read(boot))
    press(key)
    wait(lambda: f'focus={expected} ' in read(boot)[mark:], f'focus {expected} after {key}')


def assert_disabled(key):
    mark = len(read(boot))
    press(key)
    changes = read(boot)[mark:]
    assert not re.search(r'^(?:page|focus)=', changes, re.M), (key, changes)


with (run / 'ppsspp.log').open('wb') as log:
    process = subprocess.Popen([app, '-j', '--windowed', f'--root={run}',
                                f'--appendconfig={settings}', run / 'EBOOT.PBP'],
                               cwd=run, env=dict(os.environ, HOME=str(isolated),
                                                 CFFIXED_USER_HOME=str(isolated), SDL_AUDIODRIVER='dummy'),
                               stdout=log, stderr=subprocess.STDOUT)
    monitor = threading.Thread(target=observe_log)
    monitor.start()
    try:
        opened(6, '01-licence', settled=False)
        assert_disabled('up')
        if args.occupied:
            change('cross', 10, '02-main')
        else:
            change('cross', 7, '02-mii', settled=False)
            assert_disabled('up')
            focus_at('down', 5)
            change('cross', 10, '02-main')
        for key in ('right', 'down', 'up'):
            assert_disabled(key)
        shot('02a-main-disabled')
        change('cross', 11, '03-single')
        for key in ('down', 'up', 'right'):
            assert_disabled(key)
        shot('03a-single-disabled')
        change('cross', 2, '04-class')
        focus_at('up', 3 if args.mirror else 2)
        shot('04a-class-wrap')
        focus_at('down', 0)
        focus_at('down', 1 if args.mirror else 2)
        focus_at('up', 0)
        if args.mirror:
            for key_code in (49, 76, 36):
                keys['start'] = key_code
                mark = len(read(boot))
                press('start', .20)
                if 'class-vehicles=0 ' in read(boot)[mark:]:
                    print(f'Start accepted macOS key code {key_code}.', flush=True)
                    break
            else:
                raise RuntimeError('No Start key in candidate mappings')
            shot('04b-class-vehicles-0')
            mark = len(read(boot))
            press('start', .20)
            wait(lambda: 'class-vehicles=3 ' in read(boot)[mark:], 'Class vehicle toggle 3')
            shot('04b-class-vehicles-3')
        change('circle', 11, '05-single-return', settled=False)
        change('circle', 10, '06-main-return', settled=False)
        change('circle', 6, '07-licence-return', settled=False)
        change('cross', 10, '08-main-repeat', settled=False)
        change('cross', 11, '09-single-repeat', settled=False)
        change('cross', 2, '10-class-repeat', settled=False)
        change('cross', 3, '04-driver')
        press('right')
        shot('04a-other-driver')
        press('left')
        change('cross', 5, '05-kart', settled=False)
        change('cross', 1, '06-drift', settled=False)
        press('down')
        shot('06a-drift-alternate')
        change('cross', 0, '07-cup', settled=False)
        change('cross', 4, '08-confirmation', settled=False)
        change('circle', 0, '09-cup-after-back', settled=False)
        change('cross', 4, '10-confirmation-repeat', settled=False)
        press('cross', .90)
        wait(lambda: re.search(r'^first-frame ', read(race), re.M), 'race first frame', 20)
        wait(lambda: re.search(r'^sample .* stage=2 ', read(race), re.M), 'green flag', 20)
        shot('11-race-live')
        events = read(boot)
        assert 'driver-view=1 ' in events, events
        assert f'driver-columns={args.driver_columns} ' in events, events
        assert 'guest-portraits=6 ' in events, events
        if args.occupied:
            assert 'licence-name-font=1 ' in events, events
        assert len(re.findall(r'^class-movie=1 ', events, re.M)) == 2, events
        assert re.search(r'^class-movie-frame=[1-9]\d* ', events, re.M), events
        assert events.count('race-confirm=') == 1, events
        for entry in ('race-confirm=0', 'race-class=0', 'race-vehicle=1', 'page=9'):
            assert entry + ' ' in events, events
        if not args.occupied:
            assert 'race-mii-guest=5 ' in events, events
        assert len(re.findall(r'^mode-movie=1 ', events, re.M)) == 6, events
        assert len(re.findall(r'^mode-movie-frame=[1-9]\d* ', events, re.M)) >= 2, events
        assert 'grand-prix ' in read(race), read(race)
        print('Confirmed a single 50cc Mushroom Cup handoff and a rendered live Luigi Circuit race.', flush=True)
    finally:
        end_monitor.set()
        monitor.join(timeout=1)
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)
