"""Capture the source pedal/drift checks and before/after state for one racer."""

import json
from pathlib import Path
import struct

import lldb

from capture_cpu_actions import guest_bytes, host_bytes, word


output = Path(__file__).with_name('cpu-drive-reference.jsonl')
entries = {}
exits = {}
exit_breakpoints = {}
pending = {}
seen = 0
last_phase = None


def state_snapshot(process, actor, work):
    state = guest_bytes(process, actor + 8, 24)
    buttons = guest_bytes(process, work + 12, 2)
    if not (state and buttons):
        return None
    phase, _, drift_steering, _, elapsed, age = struct.unpack('>I5f', state)
    return dict(phase=phase, drift_steering=drift_steering, elapsed=elapsed,
                age=age, buttons=int.from_bytes(buttons, 'big'))


def on_stop(frame, stop, _):
    global seen, last_phase
    thread = frame.GetThread()
    process = thread.GetProcess()
    target = process.GetTarget()
    bp = stop.GetBreakpoint()
    kind = entries.get(bp.GetID())
    if kind:
        data = host_bytes(process, frame.FindRegister('x0').GetValueAsUnsigned(), 20)
        if not data:
            return False
        actor, checks = struct.unpack_from('<2I', data, 12)
        work = word(process, actor + 4)
        accessor = word(process, word(process, work))
        param = word(process, accessor)
        slot = guest_bytes(process, param + 16, 1)
        if slot != b'\x01':
            return False
        before = state_snapshot(process, actor, work)
        config = guest_bytes(process, checks + 24, 17)
        status = guest_bytes(process, word(process, accessor + 4) + 4, 8)
        if not (before and config and status):
            return False
        seen += 1
        if seen >= 720:
            for entry in entries:
                target.FindBreakpointByID(entry).SetEnabled(False)
        sample = before['phase'] != last_phase or seen % 6 == 1
        last_phase = before['phase']
        if not sample:
            return False
        drift, drive, limit, start, end, keep, drift_option, drive_option = struct.unpack('>3f5B', config)
        status_low, status_high = struct.unpack('>2I', status)
        row = dict(tick=seen, slot=slot[0], transmission=kind, before=before,
                   checks=dict(drift_steering=drift, drive_steering=drive, drive_limit=limit,
                               start_drift=start, end_drift=end, keep_throttle=keep,
                               drift_option=drift_option, drive_option=drive_option),
                   status=dict(manual=bool(status_low & (1 << 3)), hop=bool(status_low & (1 << 19)),
                               auto=bool(status_low & (1 << 28)), bit61=bool(status_high & (1 << 29))))
        pending[(thread.GetThreadID(), kind)] = actor, work, row
        for done in exit_breakpoints[kind]:
            done.SetEnabled(True)
    else:
        kind = exits.get(bp.GetID())
        sample = pending.pop((thread.GetThreadID(), kind), None)
        if not any(action == kind for _, action in pending):
            for done in exit_breakpoints[kind]:
                done.SetEnabled(False)
        if sample:
            actor, work, row = sample
            row['after'] = state_snapshot(process, actor, work)
            if row['after']:
                with output.open('a') as file:
                    file.write(json.dumps(row, separators=(',', ':')) + '\n')
    return False


def __lldb_init_module(debugger, _):
    target = debugger.GetSelectedTarget()
    for method, name in (('func_80730BD8', 'manual'), ('func_807317E8', 'automatic')):
        frame_locations = target.FindFunctions(method)
        if frame_locations.GetSize() != 1:
            raise RuntimeError(f'unexpected source symbols for {method}')
        symbol = frame_locations.GetContextAtIndex(0).GetSymbol()
        return_instructions = [instruction for instruction in symbol.GetInstructions(target)
                               if instruction.GetMnemonic(target) == 'ret']
        if not return_instructions:
            raise RuntimeError(f'no explicit return in {method}')
        bp = target.BreakpointCreateByName(method)
        bp.SetScriptCallbackFunction(__name__ + '.on_stop')
        entries[bp.GetID()] = name
        exit_breakpoints[name] = []
        for instruction in return_instructions:
            done = target.BreakpointCreateBySBAddress(instruction.GetAddress())
            done.SetScriptCallbackFunction(__name__ + '.on_stop')
            done.SetEnabled(False)
            exits[done.GetID()] = name
            exit_breakpoints[name].append(done)
        print(name, bp.GetNumLocations(), f'{len(return_instructions)} explicit returns')
