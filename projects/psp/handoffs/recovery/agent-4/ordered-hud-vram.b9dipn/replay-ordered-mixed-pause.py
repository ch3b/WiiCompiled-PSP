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
parser.add_argument('--engine', type=int, choices=(0, 2), default=0)
parser.add_argument('--seed', type=lambda value: int(value, 16), default=0x12345678)
parser.add_argument('--expected-pairs', type=Path)
parser.add_argument('--expected-payload', type=int)
parser.add_argument('--pause-proof', action='store_true')
parser.add_argument('--effect-origin', action='store_true', help='Check the private effect sink log.')
args = parser.parse_args()
if args.pause_proof and not args.field:
    parser.error('--pause-proof requires --field')
if not 0 <= args.seed < 2**32:
    parser.error('--seed must be a 32-bit hexadecimal value')
run = args.run.resolve()
force_fixture = args.mode.startswith('force-')
mode = args.mode.removeprefix('force-')
package = args.package or lane / ('package-merged-force' if force_fixture else
                  'package-merged-order' if mode == 'merged' else 'package-diagnostic')
run.mkdir(parents=True)
for row in (package / 'package.sha256').read_text().splitlines():
    digest, name = row.split(maxsplit=1)
    with (package / name).open('rb') as file:
        assert hashlib.file_digest(file, 'sha256').hexdigest() == digest
    (run / name).parent.mkdir(exist_ok=True, parents=True)
    subprocess.run(['cp', '-c', str(package / name), str(run / name)], check=True)
shutil.copyfile(package / 'package.sha256', run / 'package.sha256')
if args.field:
    (run / 'qa-ordered-field').write_bytes(struct.pack('<I', args.seed))
    (run / 'qa-ordered-arenas-first').touch()
    (run / 'qa-ordered-hud-vram').touch()
    if not args.pause_proof:
        (run / 'qa-preview-capture').touch()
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


def page_change(key, page):
    offset = len(read_log('native-boot.log'))
    press(key)
    wait_for('native-boot.log', rf'^page={page} ', offset)
    time.sleep(.22)


def capture_window(label):
    finder = helper.with_name('window-for-pid')
    window = subprocess.check_output([finder, str(process.pid)], text=True).strip()
    assert window.isdigit(), window
    output = run / f'{label}.png'
    subprocess.run(['/usr/sbin/screencapture', '-x', '-l', window, output], check=True)
    assert output.read_bytes().startswith(b'\x89PNG\r\n\x1a\n'), output
    return output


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
        wait_for('native-boot.log', r'^page=6 ')
        time.sleep(.34)
        page_change(cross, 7)
        press(126)
        press(123)
        page_change(cross, 7)
        press(124)
        page_change(cross, 7)
        press(124)
        page_change(cross, 2)
        if args.engine == 2:
            for focus in (1, 2):
                offset = len(read_log('native-boot.log'))
                press(125)  # D-pad Down advances the authored class list.
                wait_for('native-boot.log', rf'^focus={focus} us=', offset)
        for page in (3, 5, 1, 0, 4):
            page_change(cross, page)
        press(cross, .90)
        wait_for('native-boot.log', rf'^race-class={args.engine} ', seconds=8)
        wait_for('luigi-drive.log', r'^first-frame ', seconds=18)
        if args.field:
            press(12, 1.25)  # Q, the existing PSP L / rear-view mapping.
        wait_for('luigi-drive.log', r'^sample .* stage=2 ', seconds=18)
        press(cross, 3.0)
        race = read_log('luigi-drive.log')
        race_models = {
            (int(slot), int(driver), int(vehicle))
            for slot, vehicle, driver in re.findall(r'^kart-stat sample=(\d+) vehicle=(\d+) driver=(\d+)', race, re.M)
        }
        if mode != 'merged' and not force_fixture:
            assert set(slot for slot, _, _ in race_models) == {0, 1}, race_models
            assert all(vehicle == 1 for _, _, vehicle in race_models), race_models
        if args.field:
            assert f'ordered-field-selection seed={args.seed:08x}' in race
            bank = [tuple(map(int, row)) for row in re.findall(
                r'^ordered-bank slot=(\d+) driver=(\d+) vehicle=(\d+)$', race, re.M)]
            physics = [tuple(map(int, row)) for row in re.findall(
                r'^ordered-slot slot=(\d+) driver=(\d+) vehicle=(\d+) .* pad=1$', race, re.M)]
            positions = [tuple(map(float, row)) for row in re.findall(
                r'^ordered-slot .* x=(\S+) y=(\S+) z=(\S+) pad=1$', race, re.M)]
            assert len(bank) == 12 and [slot for slot, _, _ in bank] == list(range(12)), bank
            assert len({driver for _, driver, _ in bank}) == 12, bank
            if args.expected_pairs:
                expected = [
                    (slot, *map(int, row.split()))
                    for slot, row in enumerate(args.expected_pairs.read_text().splitlines())
                ]
                assert bank == expected, (bank, expected)
            if args.engine == 2:
                assert {vehicle < 18 for _, _, vehicle in bank} == {False, True}, bank
            assert bank == physics, (bank, physics)
            render = [tuple(map(int, row)) for row in re.findall(
                r'^ordered-render-slot slot=(\d+) driver=(\d+) vehicle=(\d+) front_wheels=[12]$', race, re.M)]
            assert render == bank, (render, bank)
            assert 'ordered-hud-vram bytes=589824 ' in race
            compact = re.search(r'^ordered-compact-payload bytes=(\d+) reserve=(\d+)$', race, re.M)
            assert compact and 0 < int(compact[1]) <= int(compact[2]) == 10876425
            if args.expected_payload:
                assert int(compact[1]) == args.expected_payload, compact[0]
            submits = [int(value, 16) for value in re.findall(r'^ordered-render-draw .* total=([0-9a-f]+)$', race, re.M)]
            assert submits and submits[-1] == 0xfff, submits
            print(f'All 12 slots submitted by GU across the replay, compact payload {compact[1]} bytes')
            assert len(set(positions)) == 12 and all(math.isfinite(v) for p in positions for v in p)
            print("12 exact bank-to-physics associations with unique grid positions and stable pads")
            print(bank)
        else:
            assert 'rival-loaded' in race
        rows = [line for line in race.splitlines() if line.startswith('contact-')]
        pair = [line for line in rows if line.startswith('contact-pair ')]
        if mode in ('control', 'merged'):
            assert not rows, rows
        else:
            assert sum(line.startswith('contact-fixture ') for line in rows) == 1, rows
            assert sum(line.startswith('contact-fixture-complete ') for line in rows) == 1, rows
            if mode == 'miss':
                assert not pair, rows
            else:
                assert len(pair) == 1 and 'slots=0,1' in pair[0], rows
                a, b, expected = [tuple(map(float, row.split(','))) for row in re.search(
                    r' a=(\S+) b=(\S+) expected=(\S+)$', pair[0]).groups()]
                assert sum(x*x for x in a) > .001, pair[0]
                assert all(abs(x+y) < .00001 and abs(x-e) < .00001 for x, y, e in zip(a,b,expected)), pair[0]
        if args.effect_origin:
            events = [line for line in rows if line.startswith('contact-effect-origin ')]
            if mode in ('side', 'rear'):
                assert len(events) == 1, rows
                payload = re.fullmatch(r'contact-effect-origin owner=0 other=1 pos=(\S+)', events[0])
                assert payload, events
                position = tuple(map(float, payload[1].split(',')))
                assert len(position) == 3 and all(math.isfinite(axis) for axis in position), events
                assert rows.index(events[0]) < rows.index(pair[0]), rows
            else:
                assert not events, events
        if force_fixture:
            forces = [line for line in rows if line.startswith('contact-force ')]
            ticks = [line for line in rows if line.startswith('contact-force-tick ')]
            if mode == 'miss':
                assert not forces and not ticks, rows
            else:
                pattern = (r' slot=(\d+) accepted=1 repeated=0 before=(\S+) after=(\S+)'
                           r' force=(\S+) repeat=0.00000,0.00000,0.00000$')
                assert len(forces) == 2, rows
                decoded = [re.search(pattern, line).groups() for line in forces]
                assert sorted(int(entry[0]) for entry in decoded) == [0, 1], forces
                assert all(abs(float(before)) > abs(float(after)) for _, before, after, _ in decoded), forces
                if mode == 'side':
                    assert all(sum(float(v) ** 2 for v in force.split(',')) > .001
                               for _, _, _, force in decoded), forces
                assert len(ticks) == 12 and all('active=1,1' in line for line in ticks[:9]), ticks
                assert all('active=0,0' in line for line in ticks[9:]), ticks
        assert subprocess.check_output(['pgrep', '-x', 'PPSSPPSDL'], text=True).split() == [str(process.pid)]
        if mode != 'merged' and not force_fixture:
            print('source scenario order', sorted(race_models))
        moving = [60e6 / int(re.search(r'\bus=(\d+)', row)[1]) for row in race.splitlines()
                  if row.startswith('sample ') and ' stage=2 ' in row
                  and float(re.search(r'\bspeed=(-?[\d.]+)', row)[1]) > 5]
        assert len(moving) >= 2, moving
        print(f'{len(moving)} moving windows, median {statistics.median(moving):.3f} FPS')
        if args.pause_proof:
            before = capture_window('pause-0-driving')
            offset = len(read_log('luigi-drive.log'))
            press(49)  # Existing keyboard mapping for PSP Start.
            opened = wait_for('luigi-drive.log', r'^pause-open race_ms=(\d+)$', offset)
            time.sleep(.40)
            overlay = capture_window('pause-1-open')
            assert not re.search(r'^pause-resume ', read_log('luigi-drive.log')[offset:], re.M)
            press(49)
            resumed = wait_for('luigi-drive.log', r'^pause-resume race_ms=(\d+)$', offset)
            assert opened[1] == resumed[1], (opened[0], resumed[0])
            offset = len(read_log('luigi-drive.log'))
            press(cross, 1.5)
            restarted = wait_for('luigi-drive.log', r'^sample .* speed=(-?[\d.]+) .* stage=2 ', offset)
            assert float(restarted[1]) > 5.0, restarted[0]
            after = capture_window('pause-2-resumed')
            screenshots = {hashlib.sha256(frame.read_bytes()).hexdigest() for frame in (before, overlay, after)}
            assert len(screenshots) == 3
            print(f'Pause and resume both recorded at race time {opened[1]} ms')
        print('\n'.join(rows))
        print(args.mode, 'passed at 333 MHz')
    finally:
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)
