#!/usr/bin/env python3
"""Capture PPSSPP PCs from a separate diagnostic run (requires websocket-client)."""

import argparse
import json
import random
import re
import time
from pathlib import Path

import websocket

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("start", type=int)
    parser.add_argument("end", type=int)
    parser.add_argument("--port", type=int, required=True)
    args = parser.parse_args()
    if not 0 <= args.start < args.end:
        parser.error("expected 0 <= start < end")
    capture(args)


def capture(args):
    with args.log.open() as stream:
        sample(stream, args)


def sample(stream, args):
    conn = websocket.create_connection(f'ws://127.0.0.1:{args.port}/debugger', timeout=4,
                                       subprotocols=['debugger.ppsspp.org'])
    def send(event):
        conn.send(json.dumps({'event': event}))

    def receive(event):
        while True:
            msg = json.loads(conn.recv())
            if msg['event'] == event:
                return msg
            if msg['event'] == 'error':
                raise RuntimeError(msg)

    frame = 0
    deadline = time.monotonic() + 180
    resume_pending = False
    try:
        while time.monotonic() < deadline:
            for line in stream:
                match = re.search(r'\[display timing\] shown=(\d+)', line)
                if match:
                    frame = int(match[1])
            if frame >= args.end:
                return
            if frame < args.start:
                time.sleep(0.1)
                continue
            time.sleep(random.uniform(0.003, 0.012))
            send('cpu.stepping')
            resume_pending = True
            msg = receive('cpu.stepping')
            send('cpu.resume')
            receive('cpu.resume')
            resume_pending = False
            print(frame, f"{msg['pc']:08x}", msg['ticks'], flush=True)
        raise SystemExit(f"timed out waiting for frame {args.end}; last frame {frame}")
    finally:
        try:
            if resume_pending:
                send('cpu.resume')
        finally:
            conn.close()


if __name__ == "__main__":
    main()
