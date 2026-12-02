"""Read the supplied 807312D0 steering inputs and the returned accumulator value."""

import json
from pathlib import Path
import struct

import lldb

from capture_cpu_actions import guest_bytes, host_bytes, word


output = Path(__file__).with_name('cpu-steering-reference.jsonl')
entry_point = None
return_points = {}
pending = {}
samples = 0


def value(process, address, fmt):
    data = guest_bytes(process, address, struct.calcsize(fmt))
    return struct.unpack(fmt, data) if data else None


def capture(frame, stop, _):
    global samples
    thread = frame.GetThread()
    process = thread.GetProcess()
    target = process.GetTarget()
    bp = stop.GetBreakpoint()
    if bp.GetID() == entry_point:
        context = frame.FindRegister('x0').GetValueAsUnsigned()
        native = host_bytes(process, context, 168)
        caller = frame.FindRegister('lr').GetValueAsUnsigned()
        if not native or not caller:
            return False
        actor, forward, target_offset, road_normal = struct.unpack_from('<4I', native, 12)
        gain = struct.unpack_from('<d', native, 160)[0]
        work = word(process, actor + 4)
        kart_link = word(process, work)
        accessor = word(process, kart_link)
        param = word(process, accessor)
        slot = value(process, param + 16, '>B')
        if slot != (1,):
            return False
        row = {'owner': slot[0], 'gain': gain, 'forward': value(process, forward, '>3f'),
               'target_offset': value(process, target_offset, '>3f'),
               'road_normal': value(process, road_normal, '>3f')}
        if not all(row[field] for field in ('forward', 'target_offset', 'road_normal')):
            return False
        done = return_points.get(caller)
        if done is None:
            done = target.BreakpointCreateByAddress(caller)
            done.SetScriptCallbackFunction(__name__ + '.capture')
            return_points[caller] = done
        done.SetEnabled(True)
        pending[(thread.GetThreadID(), caller)] = (work, row)
    else:
        addr = frame.GetPC()
        event = pending.pop((thread.GetThreadID(), addr), None)
        bp.SetEnabled(any(pc == addr for _, pc in pending))
        if event:
            work, row = event
            steer = value(process, work + 16, '>f')
            if steer:
                row['source_steer'] = steer[0]
                with output.open('a') as file:
                    file.write(json.dumps(row, separators=(',', ':')) + '\n')
                samples += 1
            if samples >= 180:
                target.FindBreakpointByID(entry_point).SetEnabled(False)
    return False


def __lldb_init_module(debugger, _):
    global entry_point
    bp = debugger.GetSelectedTarget().BreakpointCreateByName('func_807312D0')
    bp.SetScriptCallbackFunction(__name__ + '.capture')
    entry_point = bp.GetID()
    print('steering', bp.GetNumLocations())
