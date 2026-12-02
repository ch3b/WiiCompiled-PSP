"""Capture the supplied route target's direct inputs and the subsequent position write."""

import json
from pathlib import Path
import struct

import lldb

from capture_cpu_actions import guest_bytes, host_bytes, tracked_strategies

output = Path(__file__).with_name('cpu-route-lateral-reference.jsonl')
routine = 'func_8073D98C'
entry_point = None
return_points = []
pending = {}


def read(process, address, fmt):
    data = guest_bytes(process, address, struct.calcsize(fmt))
    return struct.unpack(fmt, data) if data else None


def on_stop(frame, location, _):
    thread = frame.GetThread()
    process = thread.GetProcess()
    thread_id = thread.GetThreadID()
    bp = location.GetBreakpoint()
    if bp.GetID() == entry_point:
        context = host_bytes(process, frame.FindRegister('x0').GetValueAsUnsigned(), 168)
        if not context:
            return False
        actor, = struct.unpack_from('<I', context, 12)
        if actor not in tracked_strategies:
            return False
        indices = read(process, actor + 9, '>3B')
        state = read(process, actor + 32, '>3f')
        world_up = read(process, 0x80384BD0, '>3f')
        if not (indices and state and world_up):
            return False
        turn, width, lateral = state
        turn_bias, = struct.unpack_from('<d', context, 160)
        pending[thread_id] = dict(actor=actor, point_indices=indices, turn=turn, width=width,
                                  lateral=lateral, turn_bias=turn_bias, world_up=world_up)
        for done in return_points:
            done.SetEnabled(True)
    else:
        row = pending.pop(thread_id, None)
        if not pending:
            for done in return_points:
                done.SetEnabled(False)
        if row:
            target = read(process, row['actor'] + 20, '>3f')
            if target:
                row['target'] = target
                with output.open('a') as file:
                    file.write(json.dumps(row, separators=(',', ':')) + '\n')
    return False


def __lldb_init_module(debugger, _):
    global entry_point
    target = debugger.GetSelectedTarget()
    locations = target.FindFunctions(routine)
    if locations.GetSize() != 1:
        raise RuntimeError(f'unexpected source symbols for {routine}')
    symbol = locations.GetContextAtIndex(0).GetSymbol()
    for instruction in symbol.GetInstructions(target):
        if instruction.GetMnemonic(target) == 'ret':
            bp = target.BreakpointCreateBySBAddress(instruction.GetAddress())
            bp.SetScriptCallbackFunction(__name__ + '.on_stop')
            bp.SetEnabled(False)
            return_points.append(bp)
    if not return_points:
        raise RuntimeError(f'no explicit return in {routine}')
    bp = target.BreakpointCreateByName(routine)
    bp.SetScriptCallbackFunction(__name__ + '.on_stop')
    entry_point = bp.GetID()
    print(routine, bp.GetNumLocations(), len(return_points), 'explicit returns')
