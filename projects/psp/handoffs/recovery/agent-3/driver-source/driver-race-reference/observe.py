"""Capture supplied Wii driver selection and blend state with normal input."""
import json
import struct

import lldb

BASE = 0x8000000000
RACE_DATA = 0x809BD728
RACE_INFO = 0x809C0000 - 10456
RACE_TIMER = 0x809C0000 - 10448
OUTPUT = open("driver-race-state.jsonl", "x", buffering=1)
seen = {}


def read(process, address, size):
    error = lldb.SBError()
    data = process.ReadMemory(address, size, error)
    if not error.Success() or len(data) != size:
        raise ValueError(f"{address:#x}/{size}: {error.GetCString()}")
    return data


def guest(process, address, size):
    return read(process, BASE + address, size)


def word(process, address):
    return struct.unpack(">I", guest(process, address, 4))[0]


def word_if(process, pointer, displacement=0):
    return word(process, pointer + displacement) if pointer else 0


def floats(process, address, count):
    return struct.unpack(">" + str(count) + "f", guest(process, address, 4 * count))


def frames(process, transformer):
    if not transformer:
        return {}
    current = word_if(process, word(process, transformer + 36), 0)
    previous = word_if(process, word(process, transformer + 40), 0)
    holder = word_if(process, word(process, transformer + 44), 0)
    blend = word_if(process, holder, 12)
    current_res = word_if(process, current, 12)
    previous_res = word_if(process, previous, 12)
    children = word_if(process, blend, 28)
    weights = word_if(process, blend, 32)
    return {
        "transformer_flags": struct.unpack(">H", guest(process, transformer + 56, 2))[0],
        "frame": floats(process, current_res + 24, 2) if current_res else None,
        "previous_frame": floats(process, previous_res + 24, 2) if previous_res else None,
        "blend_children": struct.unpack(">4I", guest(process, children, 16)) if children else None,
        "blend_weights": floats(process, weights, 4) if weights else None,
        "blend_rate": floats(process, holder + 8, 1)[0] if holder else None,
    }


def trace(frame, location, _):
    process = frame.GetThread().GetProcess()
    name = frame.GetFunctionName()
    ctx = frame.FindRegister("x0").GetValueAsUnsigned()
    try:
        entity, arg4 = struct.unpack("<2I", read(process, ctx + 12, 8))
        race = word(process, RACE_DATA)
        timer = word(process, RACE_TIMER)
        if not race or not timer:
            return False
        course, engine, mode = struct.unpack(">3I", guest(process, race + 32 + 0xb48, 12))
        if (course, engine, mode) != (8, 0, 0):
            return False
        vehicle, driver = struct.unpack(">2I", guest(process, race + 48, 8))
        link = word(process, entity)
        kart = word_if(process, link)
        param = word_if(process, kart)
        if not param or guest(process, param + 16, 1)[0] != 0:
            return False
        beat = word(process, timer + 32)
        stage = word_if(process, word(process, RACE_INFO), 2928)
        key = (name, entity, beat)
        if stage == 0 or key in seen:
            return False
        seen[key] = True
        status = word(process, kart + 4)
        body = word(process, link + 8)
        movement = word(process, link + 40)
        holder = word_if(process, word_if(process, word(process, timer + 12)), 72)
        state = guest(process, entity, 748)
        demand = struct.unpack_from(">H", state, 250)[0]
        active, prior_active = struct.unpack_from(">2H", state, 244)
        row = {
            "where": name, "beat": beat, "stage": stage,
            "vehicle": vehicle, "driver": driver,
            "status": struct.unpack(">4I", guest(process, status + 4, 16)),
            "stick": floats(process, holder + 48, 2),
            "movement_speed": floats(process, movement + 32, 1)[0],
            "movement_hop_side": word(process, movement + 204),
            "movement_burnout_input": floats(process, movement + 640, 1)[0],
            "controller_lateral_yaw": struct.unpack_from(">5f", state, 84),
            "controller_prior_burnout": struct.unpack_from(">f", state, 744)[0],
            "side": list(state[77:79]),
            "body": floats(process, body + 148, 2),
            "active_clip": active, "previous_active_clip": prior_active,
            "selected_state": demand, "previous_state": struct.unpack_from(">H", state, 252)[0],
            "reduced_side": state[254],
            "requested_clip": arg4 if name == "func_807CC018" else None,
        }
        model = struct.unpack_from(">I", state, 108)[0]
        row.update(frames(process, word_if(process, model, 40)))
        OUTPUT.write(json.dumps(row) + "\n")
        if stage >= 2 and beat > 2200:
            location.GetBreakpoint().SetEnabled(False)
    except (struct.error, ValueError) as error:
        OUTPUT.write(json.dumps({"where": name, "error": str(error)}) + "\n")
    return False


def arm(frame, location, _):
    process = frame.GetThread().GetProcess()
    ctx = frame.FindRegister("x0").GetValueAsUnsigned()
    data = struct.unpack("<I", read(process, ctx + 12, 4))[0]
    settings = struct.unpack(">3I", guest(process, data + 0xc10 + 0xb48, 12))
    OUTPUT.write(json.dumps({"race_selection": settings}) + "\n")
    if settings == (8, 0, 0):
        target = process.GetTarget()
        for name in ("func_807CD32C", "func_807CC018"):
            breakpoint = target.BreakpointCreateByName(name)
            breakpoint.SetScriptCallbackFunction(__name__ + ".trace")
        location.GetBreakpoint().SetEnabled(False)
    return False


def __lldb_init_module(debugger, _):
    target = debugger.GetSelectedTarget()
    breakpoint = target.BreakpointCreateByName("func_805302C4")
    breakpoint.SetScriptCallbackFunction(__name__ + ".arm")
