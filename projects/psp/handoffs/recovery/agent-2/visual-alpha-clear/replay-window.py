import collections
import configparser
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import threading
import time

root = Path(__file__).resolve().parents[3]
reference = Path('/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled/build-psp/physical-hardware')
fixture = root/'runs/pow-lock333-combined-fixture-d58862a-201648'
emu = root/'PPSSPPItems.app/Contents/MacOS/PPSSPPSDL'
key = reference/'native-key'
window_for_pid = reference/'window-for-pid'

def verify_eboot(package):
    manifest = (package/'package.sha256').read_text().splitlines()
    recorded = next(line.split(maxsplit=1)[0] for line in manifest if line.split(maxsplit=1)[1] == 'EBOOT.PBP')
    actual = hashlib.sha256((package/'EBOOT.PBP').read_bytes()).hexdigest()
    if actual != recorded:
        raise ValueError(f'EBOOT package manifest mismatch: {package} ({actual})')
    expected = os.environ.get('PSP_ITEMS_TEST_EBOOT_SHA')
    if expected and actual != expected:
        raise ValueError(f'Expected EBOOT {expected}, got {actual} in {package}')
    print(f'Verified EBOOT {actual} in {package}', flush=True)


def run(package, case):
    run = root/'runs'/case
    run.mkdir(parents=True)
    for line in (package/'package.sha256').read_text().splitlines():
        name = line.split(maxsplit=1)[1]
        dst = run/name
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.symlink_to(package/name)
    profile = run/'profile'
    profile.mkdir()
    directory = profile/'.config/ppsspp'
    directory.mkdir(parents=True)
    local_system = directory/'PSP/SYSTEM'
    local_system.mkdir(parents=True)
    (local_system/'controls.ini').write_text('[ControlMapping]\nTriangle = 1-47\nCross = 1-54\nL = 1-32\n')
    config = run/'race.ini'
    settings = configparser.ConfigParser()
    settings.optionxform = str
    with (root/'ppsspp-333.ini').open() as preset:
        settings.read_file(preset)
    locked_clock = settings.getint('CPU', 'CPUSpeed')
    if locked_clock != 333:
        raise ValueError(f'Expected a 333 MHz PPSSPP override, got {locked_clock}')
    settings['General']['MemStickDirectory'] = str(directory)
    settings['General']['ConfirmButton'] = '1'
    with config.open('w') as config_file:
        settings.write(config_file)
    (run/'qa-gp-mario').touch()
    (run/'qa-first-banana').touch()
    (run/'qa-live-triangle').touch()
    (run/'qa-race-capture-ticks').write_text('380 392 405 416 426 436 451 465\n')
    (run/'qa-gp-item-trace').touch()
    (run/'qa-gp-route.bin').write_bytes((fixture/'qa-gp-route.bin').read_bytes())
    (run/'qa-gp-item-rank').write_bytes(bytes([1]))
    (run/'qa-gp-rng-seed').write_bytes((207).to_bytes(4, 'little'))
    drive = run/'luigi-drive.log'

    pow_result = None
    with (run/'ppsspp.log').open('wb') as out:
        competing = subprocess.run(['pgrep','-x','-l','PPSSPPSDL'],capture_output=True,text=True).stdout.strip()
        if competing:
            raise RuntimeError('Standalone window is occupied: ' + competing)
        proc = subprocess.Popen([emu, '-j', f'--appendconfig={config}', str(run/'EBOOT.PBP')],
                                cwd=run, env=dict(os.environ, HOME=str(profile),
                                CFFIXED_USER_HOME=str(profile), XDG_CONFIG_HOME=str(profile/'.config'),
                                SDL_AUDIODRIVER='dummy'), stdout=out, stderr=subprocess.STDOUT)
        def log():
            return drive.read_text() if drive.is_file() else ''
        observed = []
        peers = set()
        stop_monitor = threading.Event()
        def monitor():
            last_seen = 0
            next_check = 0
            while not stop_monitor.wait(.012):
                now = time.monotonic()
                if now >= next_check:
                    found = subprocess.run(['pgrep','-x','PPSSPPSDL'],capture_output=True,text=True).stdout.split()
                    peers.update(p for p in found if p != str(proc.pid))
                    next_check = now + .35
                samples = re.findall(r'^sample frames=(\d+) us=(\d+).* stage=(\d+) ',log(),re.M)
                if len(samples) > last_seen:
                    observed.extend((now, *map(int, row)) for row in samples[last_seen:])
                    last_seen = len(samples)
        thread = threading.Thread(target=monitor,daemon=True)
        thread.start()
        screenshots = []
        capture_error = []
        def record_window():
            seen = set()
            helper = None
            while not stop_monitor.wait(.013):
                if proc.poll() is not None:
                    return
                ticks = set(map(int,re.findall(r'^race-tick-capture tick=(\d+)',log(),re.M)))
                for tick in sorted(ticks - seen):
                    seen.add(tick)
                    try:
                        if helper is None:
                            helper = subprocess.check_output([window_for_pid,str(proc.pid)],text=True).strip()
                        path = run/f'view-{tick}-window.png'
                        subprocess.run(['/usr/sbin/screencapture','-x','-l',helper,path],check=True)
                        assert path.stat().st_size>512
                        screenshots.append(path.name)
                    except (OSError,AssertionError,subprocess.CalledProcessError) as exc:
                        capture_error.append(str(exc))
                        return
        capture_thread = threading.Thread(target=record_window,daemon=True)
        capture_thread.start()
        def wait(pattern, timeout=18):
            deadline = time.monotonic()+timeout
            while time.monotonic()<deadline and proc.poll() is None:
                got = re.search(pattern, log(), re.M)
                if got:
                    return got
                time.sleep(.015)
            raise RuntimeError(f'{case}: {pattern}\n{log()[-3500:]}')
        def tap(seconds=.12):
            subprocess.run([key,str(proc.pid),'1',str(seconds)],check=True)
        try:
            start = wait(r'^item-box-pickup id=(\d+) race_ms=(\d+)',30)
            # Keep the first item press after minimum roulette age. The route
            # supplies steering and throttle. The item button comes from SDL.
            time.sleep(1.11)
            tap()
            stop = wait(r'^item-roulette-stop id=(\d+) race_ms=(\d+)')
            got = wait(r'^item-award id=(\d+) race_ms=(\d+)')
            assert int(got[1]) == 2, got.groups()
            rear = subprocess.Popen([key,str(proc.pid),'2','1.6'])
            tap(.16)
            attached = wait(r'^item-banana-attach racer=(\d+) actor=(\d+) race_ms=(\d+)')
            released = wait(r'^item-banana-release racer=(\d+) actor=(\d+) race_ms=(\d+) forward=(\d+)')
            landed = wait(r'^item-banana-land racer=(\d+) actor=(\d+) race_ms=(\d+) age=(\d+) surface=(\w+)')
            assert attached.groups()[:2] == released.groups()[:2] == landed.groups()[:2]
            assert int(attached[3]) < int(released[3]) < int(landed[3])
            assert released[4] == '0' and int(landed[5],16) & 1
            draw=wait(r'^item-banana-draw models=(\d+) race_ms=(\d+)')
            assert draw[1]=='1'
            rear.wait(timeout=4)
            time.sleep(2.5)
        finally:
            stop_monitor.set()
            thread.join()
            capture_thread.join(timeout=2)
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
    rates = [frames*1e6/microseconds for _,frames,microseconds,stage in observed
             if stage==2 and microseconds>0]
    assert rates and not peers, (rates,peers)
    result = dict(box_ms=int(start[2]), stop_ms=int(stop[2]), award_ms=int(got[2]),
                  attach_ms=int(attached[3]), release_ms=int(released[3]), landing_ms=int(landed[3]),
                  landed_after_frames=int(landed[4]), draw_ms=int(draw[2]), fps=statistics.median(rates), samples=len(rates),
                  cpu_mhz=locked_clock, eboot_sha256=hashlib.sha256((package/'EBOOT.PBP').read_bytes()).hexdigest(),
                  fixture="award banana, existing steering route, SDL Triangle and L for rear view")
    result['captures'] = sorted(path.name for path in run.glob('view-*-culled.ppm'))
    assert result['captures']
    result['window_captures'] = screenshots
    result['window_capture_error'] = capture_error
    assert screenshots and not capture_error, capture_error
    (run/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2),flush=True)

if __name__ == '__main__':
    package=Path(sys.argv[2]).resolve()
    verify_eboot(package)
    run(package, 'banana-visual-lock333-'+sys.argv[1])
