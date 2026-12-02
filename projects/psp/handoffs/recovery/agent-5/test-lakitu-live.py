from pathlib import Path
import re, subprocess, sys, time

pid, mode = sys.argv[1:]
tools = Path('/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled/build-psp/physical-hardware')
race = Path('luigi-drive.log')
CROSS, BRAKE, LEFT, RIGHT, R = 6, 7, 123, 124, 15

def log():
    return race.read_text() if race.exists() else ''

def wait(signal, seconds=10):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if result := re.search(signal, log(), re.M):
            return result
        time.sleep(.025)
    raise AssertionError((signal, log()[-8000:]))

def send(duration, *keys):
    subprocess.run([tools / 'native-chord', pid, str(duration), *map(str, keys)], check=True)

def capture(label, expect_cue=True):
    window = subprocess.check_output([tools / 'window-for-pid', pid], text=True).strip()
    subprocess.run(['screencapture', '-x', '-l', window, label + '.png'], check=True)
    note = wait(r'^lakitu-(?:wrong|rescue)-start race_ms=\d+$')[0] if expect_cue else latest_kart()
    print(label, note, flush=True)

def latest_kart():
    samples = re.findall(r'^sample .*? x=([^ ]+) y=([^ ]+) z=([^ ]+) heading=([^ ]+) speed=([^ ]+)', log(), re.M)
    return samples[-1]

wait(r'^lakitu-assets batches=7$')
wait(r'^sample .*stage=2 ')
if mode in ('wrong', 'wrong-right', 'wrong-clear'):
    send(3.0 if mode == 'wrong-clear' else .7, CROSS)
    steps = (LEFT, LEFT, RIGHT, RIGHT) if mode != "wrong-right" else (RIGHT, RIGHT, LEFT, LEFT)
    for steering in steps:
        send(1.35, CROSS, steering)
        print('after steering', steering, latest_kart(), flush=True)
        if 'lakitu-wrong-start' in log():
            break
    wait(r'^lakitu-wrong-start', 3)
    time.sleep(.65)
    capture('wrong-way')
    time.sleep(.45)
    capture('wrong-way-continuation')
elif mode == 'wrong-coast':
    send(3.0, CROSS)
    send(2.70, CROSS, LEFT)
    print('coast', latest_kart(), flush=True)
    wait(r'^lakitu-wrong-start', 3)
    for frame in range(13):
        capture(f'wrong-coast-{frame:02}')
        time.sleep(.16)
elif mode in ('gorge', 'gorge-clear', 'gorge-view'):
    if mode == 'gorge-view':
        send(3.0, CROSS)
        capture('gorge-before', False)
        run = subprocess.Popen([tools / 'native-chord', pid, '2.35', str(CROSS), str(LEFT)])
        try:
            time.sleep(2.15)
            for frame in range(18):
                capture(f'gorge-timeline-{frame}', False)
                time.sleep(.25)
        finally:
            run.wait(timeout=5)
        wait(r'^lakitu-rescue-start', 3)
        wait(r'^lakitu-rescue-end', 5)
        capture('gorge-released')
        sys.exit(0)
    if mode == 'gorge-clear':
        send(3.0, CROSS)
        print('after straight', latest_kart(), flush=True)
    run = subprocess.Popen([tools / 'native-chord', pid, '2.35', str(CROSS), str(LEFT)])
    try:
        wait(r'^lakitu-rescue-start', 6)
        capture('rescue')
        time.sleep(.30)
        capture('rescue-continuation')
    finally:
        run.wait(timeout=5)
elif mode == 'fall':
    send(3.8, CROSS)
    for steering, duration in ((LEFT, 1.15), (RIGHT, 1), (RIGHT, 1.15), (LEFT, 1.5)):
        if 'lakitu-rescue-start' in log():
            break
        send(duration, CROSS, steering)
        print('after steering', steering, latest_kart(), flush=True)
    wait(r'^lakitu-rescue-start', 4)
    capture('rescue')
    time.sleep(.35)
    capture('rescue-continuation')
else:
    raise ValueError(mode)
