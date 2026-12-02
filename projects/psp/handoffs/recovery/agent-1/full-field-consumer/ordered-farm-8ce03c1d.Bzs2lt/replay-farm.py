'''Run the native PSP menu and race with ordinary PPSSPP controller events.'''
import argparse
import hashlib
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import statistics
import struct
import time


lane = Path('/Users/cameronhb/.codex/worktrees/2d28/Wiicompiled/build-psp/ai-lane/full-field-consumer')
helper = Path('/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled/build-psp/physical-hardware/native-key')
app = lane.parent / 'PPSSPP-AI.app/Contents/MacOS/PPSSPPSDL'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('run', type=Path)
parser.add_argument('mode', choices=('control', 'side', 'rear', 'miss', 'merged', 'force-side', 'force-rear', 'force-miss'))
parser.add_argument('--package', type=Path, help='Override the isolated package directory.')
parser.add_argument('--field', action='store_true')
parser.add_argument('--effect-origin', action='store_true', help='Check the private effect sink log.')
args = parser.parse_args()
run = args.run.resolve()
force_fixture = args.mode.startswith('force-')
mode = args.mode.removeprefix('force-')
package = args.package or lane / ('package-merged-force' if force_fixture else
                  'package-merged-order' if mode == 'merged' else 'package-diagnostic')
assert args.field and args.mode == 'merged', 'this replay uses the pinned ordered field'
assert hashlib.sha256((package / 'package.sha256').read_bytes()).hexdigest() == (
    'ab9397e0e32393d5b7f50f176c99c1dcb5ab957af0cf22c827a3e49628c9145f'
)
run.mkdir(parents=True)
for row in (package / 'package.sha256').read_text().splitlines():
    digest, name = row.split(maxsplit=1)
    with (package / name).open('rb') as file:
        assert hashlib.file_digest(file, 'sha256').hexdigest() == digest
    (run / name).parent.mkdir(exist_ok=True, parents=True)
    subprocess.run(['cp', '-c', str(package / name), str(run / name)], check=True)
shutil.copyfile(package / 'package.sha256', run / 'package.sha256')
if args.field:
    (run / 'qa-ordered-field').write_bytes(struct.pack('<I', 0x12345678))
(run / 'qa-ordered-arenas-first').touch()
# Round one only. Farm uses normal controller input.
shutil.copyfile('/Users/cameronhb/.codex/worktrees/psp-consolidated/Wiicompiled/build-psp/consolidated/hud-7bd1737-qa/qa-gp-route.bin',
                run / 'qa-gp-route.bin')
(run / 'qa-gp-finish-flow').write_text('manual')
assert hashlib.sha256((run / 'qa-gp-route.bin').read_bytes()).hexdigest() == (
    'c5901fc99b3a9e6f9083b05f1e64399fbe04a1a8bbe7023e59fcfe0b8c4a370f'
)
for i in ('memstick', 'home'):
    (run / i).mkdir()
settings = run / 'private.ini'
shutil.copyfile(lane.parent / 'solo-333/private.ini', settings)
assert re.search(r'(?m)^CPUSpeed\s*=\s*333\s*$', settings.read_text())
if mode != 'merged' and not force_fixture:
    (run / 'qa-kart-stat-trace').touch()  # Records lookup results from the loaded scenario.
if mode in ('side', 'rear', 'miss'):
    (run / 'qa-kart-contact-response').write_text(mode[0])


def read_log(name):
    path = run / name
    return path.read_text(errors='replace') if path.exists() else ''


def wait_for(name, pattern, offset=0, seconds=12):
    end = time.monotonic() + seconds
    while time.monotonic() < end and process.poll() is None:
        match = re.search(pattern, read_log(name)[offset:], re.MULTILINE)
        if match:
            return match
        time.sleep(.04)
    raise RuntimeError(f'{pattern}, process={process.poll()}\n{read_log("native-boot.log")}\n{read_log("luigi-drive.log")[-2500:]}')


def press(key, duration=.14):
    subprocess.run([helper, str(process.pid), str(key), str(duration)], check=True)
    time.sleep(.08)


assert subprocess.run(['pgrep', '-x', 'PPSSPPSDL'], capture_output=True).returncode == 1
with (run / 'ppsspp.log').open('wb') as log:
    process = subprocess.Popen([app, '-j', '--windowed', f'--root={run}',
                                f'--appendconfig={settings}', run / 'EBOOT.PBP'],
                               cwd=run, env=dict(os.environ, HOME=str(run / 'home'),
                                                 CFFIXED_USER_HOME=str(run / 'home'), SDL_AUDIODRIVER='dummy'),
                               stdout=log, stderr=subprocess.STDOUT)
    (run / 'emulator.pid').write_text(f'{process.pid}\n')
    try:
        cross = 6
        wait_for('native-boot.log', r'^race-confirm=0 ', seconds=25)
        boot = read_log('native-boot.log')
        assert re.findall(r'^page=(\d+) ', boot, re.M) == [
            '6', '7', '10', '11', '2', '3', '5', '1', '0', '4', '9',
        ]
        assert 'race-driver=7 ' in boot and 'race-vehicle=1 ' in boot
        wait_for('luigi-drive.log', r'^gp-course id=8 round=1$')
        wait_for('luigi-drive.log', r'^first-frame ', seconds=18)
        wait_for('luigi-drive.log', r'^qa-grand-prix-route$')
        print('Luigi diagnostic started. Waiting for cup transition.', flush=True)
        wait_for('luigi-drive.log', r'^trial ', seconds=240)
        for pattern, button in (
                (r'^results-open ', cross),
                (r'^cup-standings-open round=1$', cross),
                (r'^gp-end-open round=1 final=0 next_enabled=1$', 7),
                (r'^gp-next-race from=8 to=1$', cross)):
            for _ in range(6):
                if re.search(pattern, read_log('luigi-drive.log'), re.M):
                    break
                press(button)
                time.sleep(.52)
            wait_for('luigi-drive.log', pattern, seconds=15)
            time.sleep(1.35)
        transition = wait_for('luigi-drive.log', r'^gp-course id=1 round=2$', seconds=22)
        offset = transition.start()
        wait_for('luigi-drive.log', r'^first-frame ', offset, seconds=30)
        wait_for('luigi-drive.log', r'^sample .* stage=2 ', offset, seconds=20)
        press(12, 1.25)
        press(cross, 2.4)
        press(123, .22)
        press(cross, 1.3)
        race = read_log('luigi-drive.log')[offset:]
        (run / 'farm-race.log').write_text(race)
        assert 'qa-grand-prix-route' not in race
        assert re.search(r'^ordered-farm-actors-loaded ', race, re.M)
        assert re.search(r'^lakitu-assets batches=7$', race, re.M)
        phases = re.findall(r'^ordered-arena phase=(\S+) requested=8388608 reserved=1 ', race, re.M)
        assert phases == ['before-course', 'after-course-before-hud', 'after-hud', 'after-actors'], phases
        course = re.search(r'^ordered-compact-payload bytes=(\d+) reserve=10876425$', race, re.M)
        assert course and 0 < int(course[1]) <= 10876425
        selection = re.findall(r'^ordered-bank slot=(\d+) driver=(\d+) vehicle=(\d+)$', race, re.M)
        physics = re.findall(r'^ordered-slot slot=(\d+) driver=(\d+) vehicle=(\d+) .* pad=1$', race, re.M)
        renderer = re.findall(r'^ordered-render-slot slot=(\d+) driver=(\d+) vehicle=(\d+) front_wheels=[12]$', race, re.M)
        assert len(selection) == 12 and selection == physics == renderer
        masks = re.findall(r'^ordered-render-draw current=([0-9a-f]+) total=([0-9a-f]+)$', race, re.M)
        assert masks
        moving = []
        for line in race.splitlines():
            if line.startswith('sample ') and ' stage=2 ' in line:
                row = dict(re.findall(r'(\w+)=([^ ]+)', line))
                if float(row['speed']) > 5:
                    moving.append((int(row['frames']) * 1e6 / int(row['us']), float(row['speed'])))
        assert moving, race[-3500:]
        fps, speed = zip(*moving)
        summary = (f'Farm reached first frame with {course[1]} course bytes, both actors and 12 matching slots\n'
            f'GU masks {masks}, speed {max(speed):.2f} m/s, {len(fps)} moving 333 MHz windows, '
            f'{statistics.median(fps):.3f} FPS median and {min(fps):.3f} to {max(fps):.3f} range\n')
        (run / 'summary.log').write_text(summary)
        print(summary, end='')
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=8)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=8)
        (run / 'emulator-exit.txt').write_text(f'PID {process.pid} exit {process.returncode}\n')
        print(f'PID {process.pid} exit {process.returncode}', flush=True)
