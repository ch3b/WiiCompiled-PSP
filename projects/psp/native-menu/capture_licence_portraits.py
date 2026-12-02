"""LLDB script for exporting Licence portraits from the supplied Apple Silicon WiiCompiled build.

Run LLDB from a private output directory. Import this script with
`command script import`, then run the desktop build to Select Licence.
Pass each emitted licence-slot-N.gx to pack-licence.py with the same save.
"""
from pathlib import Path
import struct

import lldb

# The Apple Silicon view in the supplied runtime's guest_flat_memory.h.
GUEST_BASE = 0x0000008000000000
WIDTH = HEIGHT = 96
RGB5A3 = 5
PORTRAIT_BYTES = WIDTH * HEIGHT * 2
PENDING = {}
CAPTURED = {}


def read_guest(process, address, size):
    error = lldb.SBError()
    data = process.ReadMemory(GUEST_BASE + address, size, error)
    if error.Fail() or len(data) != size:
        raise RuntimeError(f"cannot read WiiCompiled memory at {address:08x}: {error}")
    return data


def arguments(frame, *indices):
    process = frame.GetThread().GetProcess()
    context = frame.FindRegister("x0").GetValueAsUnsigned()
    for index in indices:
        error = lldb.SBError()
        value = process.ReadUnsignedFromMemory(context + index * 4, 4, error)
        if error.Fail():
            raise RuntimeError(f"cannot read guest argument {index}: {error}")
        yield value


def host_call(frame, name, signature, arguments):
    target = frame.GetThread().GetProcess().GetTarget()
    choices = target.FindFunctions(name, lldb.eFunctionNameTypeAuto)
    symbol = choices.GetContextAtIndex(0).GetSymbol()
    address = symbol.GetStartAddress().GetLoadAddress(target)
    if address == lldb.LLDB_INVALID_ADDRESS:
        raise RuntimeError(f"missing desktop capture function {name}")
    options = lldb.SBExpressionOptions()
    options.SetIgnoreBreakpoints(True)
    options.SetSuppressPersistentResult(True)
    options.SetTimeoutInMicroSeconds(3_000_000)
    value = frame.EvaluateExpression(f"(unsigned long long)(({signature}){address:#x})({arguments})", options)
    if value.GetError().Fail():
        raise RuntimeError(f"{name}: {value.GetError()}")
    return value.GetValueAsUnsigned()


def capture_start(frame, location, _):
    # EGG::CapTexture::copyFromEFB reads dimensions, format and image address
    # from its CapTexture. Argument 7 can override the stored pixel format.
    thread = frame.GetThread()
    process = thread.GetProcess()
    obj, fmt = arguments(frame, 3, 7)
    header = read_guest(process, obj, 16)
    w, h = struct.unpack_from(">HH", header)
    if (w, h, header[5] if fmt == 0xffffffff else fmt) == (WIDTH, HEIGHT, RGB5A3):
        address, = struct.unpack_from(">I", header, 12)
        stop = process.GetTarget().BreakpointCreateByAddress(frame.FindRegister("lr").GetValueAsUnsigned())
        stop.SetThreadID(thread.GetThreadID())
        stop.SetOneShot(True)
        stop.SetScriptCallbackFunction(__name__ + ".capture_end")
        PENDING[stop.GetID()] = address
    return False


def capture_end(frame, location, _):
    address = PENDING.pop(location.GetBreakpoint().GetID())
    host = host_call(frame, "GuestToHostPtr", "void*(*)(unsigned int, unsigned long)",
                     f"{address:#x}, {PORTRAIT_BYTES}")
    copied = host_call(frame, "aurora_flush_efb_copy_to_ram", "bool(*)(void*)", f"(void*){host:#x}")
    if copied:
        CAPTURED[address] = read_guest(frame.GetThread().GetProcess(), address, PORTRAIT_BYTES)
    return False


def licence_slot(frame, location, _):
    # LicenseSelect::SetControlMii supplies a slot, MiiGroup and icon index.
    # MiiGroup::GetMiiTexObj indexes the first texture array by 36-byte GXTexObj.
    process = frame.GetThread().GetProcess()
    slot, group, index = arguments(frame, 5, 6, 7)
    if slot >= 4 or index >= 4 or not group:
        return False
    textures, = struct.unpack(">I", read_guest(process, group + 8, 4))
    if not textures:
        return False
    packed, pointer = struct.unpack(">II", read_guest(process, textures + 36 * index + 8, 8))
    address = 0x80000000 | ((pointer & 0xffffff) << 5)
    w, h, fmt = (packed & 1023) + 1, (packed >> 10 & 1023) + 1, packed >> 20 & 15
    if (w, h, fmt) == (WIDTH, HEIGHT, RGB5A3) and address in CAPTURED:
        output = Path(f"licence-slot-{slot}.gx")
        data = struct.pack("<3H", w, h, fmt) + CAPTURED[address]
        if not output.exists():
            output.write_bytes(data)
        if output.read_bytes() == data:
            print(f"Licence slot {slot}: {output.resolve()}", flush=True)
        else:
            print(f"Licence slot {slot}: output already exists with different pixels", flush=True)
    return False


def __lldb_init_module(debugger, _):
    debugger.HandleCommand("settings set target.skip-prologue false")
    target = debugger.GetSelectedTarget()
    for symbol, callback in (("func_80214C74", "capture_start"), ("func_805EAE94", "licence_slot")):
        stop = target.BreakpointCreateByName(symbol)
        if not stop.GetNumLocations():
            raise RuntimeError(f"missing supplied desktop symbol {symbol}")
        stop.SetScriptCallbackFunction(__name__ + "." + callback)
