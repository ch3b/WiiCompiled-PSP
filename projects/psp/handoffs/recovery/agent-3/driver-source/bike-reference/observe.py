"""Read-only steering observer for the supplied WiiCompiled desktop binary."""
import json
import struct

import lldb

BASE = 0x8000000000
RACE_DATA = 0x809BD728
FUNCS = ("func_807CB360", "func_807CD32C", "func_80590350", "func_8056DD54")
output = open("bike-steering.jsonl", "x", buffering=1)


def read(process, address, size):
    error = lldb.SBError()
    data = process.ReadMemory(address, size, error)
    if not error.Success() or len(data) != size:
        raise ValueError(f"{address:#x}/{size}: {error.GetCString()}")
    return data


def word(process, address):
    return struct.unpack(">I", read(process, BASE + address, 4))[0]


def trace(frame, location, _):
    process = frame.GetThread().GetProcess()
    try:
        ctx = frame.FindRegister("x0").GetValueAsUnsigned()
        entity, arg4, arg5 = struct.unpack("<3I", read(process, ctx + 12, 12))
        name = frame.GetFunctionName()
        data = word(process, RACE_DATA)
        if not data:
            return False
        track, speed, mode = struct.unpack(">3I", read(process, BASE + data + 32 + 0xb48, 12))
        if (track, mode) != (8, 0):
            return False
        vehicle, driver = struct.unpack(">2I", read(process, BASE + data + 48, 8))
        if vehicle < 18:
            return False
        link = word(process, entity)
        kart = word(process, link)
        param = word(process, kart)
        slot = read(process, BASE + param + 16, 1)[0]
        if slot:
            return False
        status = word(process, kart + 4)
        body = word(process, link + 8)
        body_angles = struct.unpack(">2f", read(process, BASE + body + 148, 8))
        result = dict(actor=name, vehicle=vehicle, driver=driver,
                      params0=word(process, param), arg4=arg4, arg5=arg5,
                      status=struct.unpack(">4I", read(process, BASE + status + 4, 16)),
                      body148=body_angles[0], body152=body_angles[1])
        if name != "func_8056DD54":
            state = read(process, BASE + entity, 256)
            result.update(flags77_78=list(state[77:79]), variant254=state[254],
                          steering_floats=struct.unpack_from(">5f", state, 84),
                          clip=struct.unpack_from(">H", state, 244)[0],
                          state=struct.unpack_from(">H", state, 250)[0])
        output.write(json.dumps(result) + "\n")
    except (struct.error, ValueError) as error:
        output.write(json.dumps({"error": str(error)}) + "\n")
    return False


def arm(frame, location, _):
    process = frame.GetThread().GetProcess()
    ctx = frame.FindRegister("x0").GetValueAsUnsigned()
    data = struct.unpack("<I", read(process, ctx + 12, 4))[0]
    if struct.unpack(">3I", read(process, BASE + data + 0xC10 + 0xB48, 12))[:3:2] == (8, 0):
        target = process.GetTarget()
        for name in FUNCS:
            target.BreakpointCreateByName(name).SetScriptCallbackFunction(__name__ + ".trace")
        location.GetBreakpoint().SetEnabled(False)
    return False


def __lldb_init_module(debugger, _):
    debugger.GetSelectedTarget().BreakpointCreateByName("func_805302C4").SetScriptCallbackFunction(
        __name__ + ".arm")
