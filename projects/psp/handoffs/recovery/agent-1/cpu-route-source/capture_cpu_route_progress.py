"""Capture one supplied Grand Prix racer's route progression before and after each update."""

from collections import Counter
import json
from pathlib import Path
import struct

from capture_cpu_actions import host_bytes, tracked_strategies, word
from capture_cpu_lateral_target import read


output = Path(__file__).with_name('cpu-route-progress-reference.jsonl')
routine = 'func_8073B690'
entry = None
returns = []
pending = {}
updates = Counter()


def snapshot(process, owner, strategy):
    current_profile = word(process, owner + 12)
    next_profile = word(process, owner + 16)
    return dict(
        indices=read(process, strategy + 9, '>5B'),
        target=read(process, strategy + 20, '>3f'),
        turn_and_lateral=read(process, strategy + 32, '>4f'),
        selector=word(process, word(process, strategy) + 24),
        flags=read(process, owner + 32, '>3B'),
        active_point=read(process, owner + 4, '>B'),
        modes=read(process, owner + 36, '>3I'),
        threshold_bias_distance=read(process, owner + 48, '>4f'),
        current_profile=read(process, current_profile + 4, '>IIBxxxf'),
        next_profile=read(process, next_profile + 4, '>IIBxxxf'),
    )


def on_stop(frame, location, _):
    thread = frame.GetThread()
    process = thread.GetProcess()
    ident = thread.GetThreadID()
    if location.GetBreakpoint().GetID() == entry:
        context = host_bytes(process, frame.FindRegister('x0').GetValueAsUnsigned(), 20)
        if not context:
            return False
        owner, kart_link = struct.unpack_from('<II', context, 12)
        strategy = word(process, owner + 20)
        if strategy not in tracked_strategies:
            return False
        updates[strategy] += 1
        if updates[strategy] > 600:
            return False
        accessor = word(process, kart_link)
        body = word(process, word(process, accessor + 8) + 144)
        dynamics = word(process, body + 4)
        position = read(process, dynamics + 104, '>3f')
        if not position:
            return False
        pending[ident] = (owner, strategy, dict(
            step=updates[strategy], kart_position=position,
            before=snapshot(process, owner, strategy),
        ))
        for point in returns:
            point.SetEnabled(True)
    else:
        hit = pending.pop(ident, None)
        if not pending:
            for point in returns:
                point.SetEnabled(False)
        if hit:
            owner, strategy, record = hit
            record.update(owner=owner, strategy=strategy, after=snapshot(process, owner, strategy))
            with output.open('a') as file:
                file.write(json.dumps(record, separators=(',', ':')) + '\n')
    return False


def __lldb_init_module(debugger, _):
    global entry
    target = debugger.GetSelectedTarget()
    locations = target.FindFunctions(routine)
    if locations.GetSize() != 1:
        raise RuntimeError(f'unexpected source symbols for {routine}')
    symbol = locations.GetContextAtIndex(0).GetSymbol()
    for instruction in symbol.GetInstructions(target):
        if instruction.GetMnemonic(target) == 'ret':
            point = target.BreakpointCreateBySBAddress(instruction.GetAddress())
            point.SetScriptCallbackFunction(__name__ + '.on_stop')
            point.SetEnabled(False)
            returns.append(point)
    if not returns:
        raise RuntimeError(f'no explicit return in {routine}')
    breakpoint = target.BreakpointCreateByName(routine)
    breakpoint.SetScriptCallbackFunction(__name__ + '.on_stop')
    entry = breakpoint.GetID()
    print(routine, breakpoint.GetNumLocations(), len(returns), 'explicit returns')
