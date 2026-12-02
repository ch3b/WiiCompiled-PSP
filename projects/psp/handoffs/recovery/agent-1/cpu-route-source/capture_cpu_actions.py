"""Capture supplied desktop CPU construction and sample one racer's decision output."""

from collections import Counter
import json
from pathlib import Path
import struct

import lldb


out = Path(__file__).with_name('cpu-actions.jsonl')
entries = {}
child_returns = {}
pending = {}
ticks = Counter()
tracked_strategies = set()
field_offsets = (324, 328, 332, 340, 344)
method_offsets = (16, 24, 28, 48, 56, 88)


def host_bytes(process, address, count):
    error = lldb.SBError()
    data = process.ReadMemory(address, count, error)
    return bytes(data) if error.Success() and len(data) == count else b''


def guest_bytes(process, address, count):
    ranges = ((0x80000000, 0x81800000), (0x90000000, 0x94000000))
    if not any(low <= address and address + count <= high for low, high in ranges):
        return b''
    return host_bytes(process, 0x8000000000 + address, count)


def word(process, address):
    return int.from_bytes(guest_bytes(process, address, 4), 'big')


def resolve_slot(process, actor):
    control = word(process, actor + 320)
    kart_link = word(process, control)
    accessor = word(process, kart_link)
    param = word(process, accessor)
    slot = guest_bytes(process, param + 16, 1)
    return slot[0] if slot else None


def snapshot(process, actor, slot, event, tick):
    record = {'event': event, 'actor': actor, 'slot': slot, 'tick': tick}
    recovery_flags = guest_bytes(process, actor + 352, 4)
    if recovery_flags:
        record['recovery_flags_352_355'] = list(recovery_flags)
    control = word(process, actor + 320)
    if slot is not None:
        accessor = word(process, word(process, control))
        body = word(process, word(process, accessor + 8) + 144)
        dynamics = word(process, body + 4)
        position = guest_bytes(process, dynamics + 104, 12)
        status = guest_bytes(process, word(process, accessor + 4) + 4, 4)
        if position and status:
            record['kart_position'] = struct.unpack('>3f', position)
            record['grounded'] = bool(int.from_bytes(status, 'big') & (1 << 18))
    work = guest_bytes(process, control + 12, 8)
    if work:
        buttons, steer = struct.unpack('>Hxxf', work)
        record.update(buttons_before_encoding=buttons, steer_before_encoding=steer)
    packet = guest_bytes(process, word(process, actor + 336) + 4, 17)
    if packet:
        buttons, previous, x, y, raw_x, raw_y, trick, raw_trick, flags = struct.unpack('>HHffBBBBB', packet)
        record['packet'] = dict(buttons=buttons, previous=previous, x=x, y=y, raw_x=raw_x,
                                raw_y=raw_y, trick=trick, raw_trick=raw_trick, flags=flags)
    trick_action = word(process, actor + 340)
    if trick_action:
        points = word(process, word(process, trick_action + 4) + 8)
        point_action = word(process, points + 12)
        point_vtable = word(process, point_action)
        target_owner = word(process, points + 20)
        target_indices = guest_bytes(process, target_owner + 9, 3)
        target_position = guest_bytes(process, target_owner + 20, 12)
        target_gates = guest_bytes(process, points + 36, 28)
        if target_indices and target_position and target_gates:
            if event == 'packet' and slot == 1:
                tracked_strategies.add(target_owner)
            mode, default_mode, active_mode, threshold, next_threshold, window, distance = struct.unpack(
                '>3I4f', target_gates)
            record['route_target'] = dict(
                controller=points, strategy=target_owner,
                choose_point_handler=word(process, word(process, target_owner) + 24),
                position=struct.unpack('>3f', target_position),
                point_indices=list(target_indices), mode=mode, default_mode=default_mode,
                active_mode=active_mode, threshold=threshold, next_threshold=next_threshold,
                window=window, distance=distance)
        strategy_owners = word(process, 0x809C0000 + 11240)
        strategy = word(process, strategy_owners + 132)
        record['trick_action'] = {
            'latch': int.from_bytes(guest_bytes(process, trick_action + 8, 1), 'big'),
            'active_point': int.from_bytes(guest_bytes(process, points + 4, 1), 'big'),
            'point_allows_handler': word(process, point_vtable + 20),
            'point_down_handler': word(process, point_vtable + 24),
            'strategy_suppresses_up': bool(strategy and word(process, strategy) == strategy + 188),
        }
    if event != 'packet':
        actions = {}
        for offset in field_offsets:
            field = word(process, actor + offset)
            vtable = word(process, field if offset in (328, 340) else field + 52)
            actions[str(offset)] = {'object': field, 'vtable': vtable,
                                    'methods': {str(n): word(process, vtable + n) for n in method_offsets}}
        record['actions'] = actions
    return record


def on_stop(frame, location, _):
    thread = frame.GetThread()
    process = thread.GetProcess()
    target = process.GetTarget()
    bp = location.GetBreakpoint()
    event = entries.get(bp.GetID())
    if event:
        caller = frame.FindRegister('lr').GetValueAsUnsigned()
        context = frame.FindRegister('x0').GetValueAsUnsigned()
        data = host_bytes(process, context, 20)
        if caller and data:
            actor = struct.unpack_from('<I', data, 12)[0]
            slot = resolve_slot(process, actor)
            tick = None
            if event == 'packet':
                if slot != 1:
                    return False
                ticks[actor] += 1
                tick = ticks[actor]
                if tick >= 1_200:
                    bp.SetEnabled(False)
                if tick > 10 and tick % 12 != 0:
                    return False
            if caller not in child_returns:
                done = target.BreakpointCreateByAddress(caller)
                done.SetScriptCallbackFunction(__name__ + '.on_stop')
                child_returns[caller] = done
            done = child_returns[caller]
            done.SetEnabled(True)
            recovery_before = list(guest_bytes(process, actor + 352, 4)) if event == 'packet' else None
            pending[(thread.GetThreadID(), caller)] = (actor, slot, event, tick, recovery_before)
    else:
        entry = pending.pop((thread.GetThreadID(), frame.GetPC()), None)
        bp.SetEnabled(any(address == frame.GetPC() for _, address in pending))
        if entry:
            actor, slot, event, tick, recovery_before = entry
            row = snapshot(process, actor, resolve_slot(process, actor) if slot is None else slot, event, tick)
            if recovery_before:
                row['recovery_flags_before'] = recovery_before
            with out.open('a') as file:
                file.write(json.dumps(row, separators=(',', ':')) + '\n')
    return False


def __lldb_init_module(debugger, _):
    target = debugger.GetSelectedTarget()
    for routine, event in (('func_807319C4', 'construct'),
                           ('func_807331B4', 'reconfigure'),
                           ('func_80732A70', 'packet')):
        bp = target.BreakpointCreateByName(routine)
        bp.SetScriptCallbackFunction(__name__ + '.on_stop')
        entries[bp.GetID()] = event
        print(routine, bp.GetNumLocations())
