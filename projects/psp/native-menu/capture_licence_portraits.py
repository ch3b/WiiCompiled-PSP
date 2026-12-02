"""LLDB script for exporting Licence portraits from the supplied Apple Silicon WiiCompiled build.

Run LLDB from a private output directory. Import this script with
`command script import`, then run the desktop build to Select Licence.
Pass each emitted licence-slot-N.gx to pack-licence.py with the same save.
Visiting the Guest tab also exports authored guest-0.gx through guest-5.gx.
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
PAGES = {}
GUEST_ICONS = {}
GUEST_FRAMES = 0
GUEST_DRAW = None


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
    address = PENDING.pop(location.GetBreakpoint().GetID(), None)
    if address is None:
        return False
    capture_pixels(frame, address)
    if address in GUEST_ICONS:
        write_portrait(f"guest-{GUEST_ICONS[address]}", address)
    return False


def capture_pixels(frame, address):
    host = host_call(frame, "GuestToHostPtr", "void*(*)(unsigned int, unsigned long)",
                     f"{address:#x}, {PORTRAIT_BYTES}")
    if host_call(frame, "aurora_flush_efb_copy_to_ram", "bool(*)(void*)", f"(void*){host:#x}"):
        CAPTURED[address] = read_guest(frame.GetThread().GetProcess(), address, PORTRAIT_BYTES)


def texture_address(process, group, index):
    texture_array, = struct.unpack(">I", read_guest(process, group + 8, 4))
    if not texture_array:
        return None
    packed, pointer = struct.unpack(">II", read_guest(process, texture_array + 36 * index + 8, 8))
    w, h, fmt = (packed & 1023) + 1, (packed >> 10 & 1023) + 1, packed >> 20 & 15
    if (w, h, fmt) == (WIDTH, HEIGHT, RGB5A3):
        return 0x80000000 | ((pointer & 0xffffff) << 5)
    return None


def write_portrait(stem, address):
    if address not in CAPTURED:
        return
    output = Path(f"{stem}.gx")
    data = struct.pack("<3H", WIDTH, HEIGHT, RGB5A3) + CAPTURED[address]
    if not output.exists():
        output.write_bytes(data)
        print(f"Exported supplied portrait: {output.resolve()}", flush=True)
    elif output.read_bytes() != data:
        print(f"Portrait output already exists with different pixels: {output}", flush=True)


def licence_slot(frame, location, _):
    # LicenseSelect::SetControlMii supplies a slot, MiiGroup and icon index.
    process = frame.GetThread().GetProcess()
    slot, group, index = arguments(frame, 5, 6, 7)
    if slot < 4 and index < 4 and group:
        write_portrait(f"licence-slot-{slot}", texture_address(process, group, index))
    return False


def mii_icons(frame, location, _):
    global GUEST_DRAW
    if GUEST_DRAW is not None:
        GUEST_DRAW.SetEnabled(False)
        GUEST_DRAW = None
    thread = frame.GetThread()
    process = thread.GetProcess()
    page, = arguments(frame, 3)
    GUEST_ICONS.clear()
    tab, = struct.unpack(">I", read_guest(process, page + 3484, 4))
    if tab != 1:
        return False
    stop = process.GetTarget().BreakpointCreateByAddress(frame.FindRegister("lr").GetValueAsUnsigned())
    stop.SetThreadID(thread.GetThreadID())
    stop.SetOneShot(True)
    stop.SetScriptCallbackFunction(__name__ + ".mii_icons_ready")
    PAGES[stop.GetID()] = page
    return False


def mii_icons_ready(frame, location, _):
    global GUEST_DRAW, GUEST_FRAMES
    # MiiSelect::SetMiiIcons loads RFL's six defaults into the Guest tab's MiiGroup.
    page = PAGES.pop(location.GetBreakpoint().GetID(), None)
    if page is None:
        return False
    process = frame.GetThread().GetProcess()
    group, = struct.unpack(">I", read_guest(process, page + 68, 4))
    if not group:
        return False
    for index in range(6):
        address = texture_address(process, group, index)
        if address is not None:
            GUEST_ICONS[address] = index
    # The visible portrait can be copied to the bound texture after SetMiiIcons returns.
    if len(GUEST_ICONS) == 6:
        GUEST_FRAMES = 0
        GUEST_DRAW = process.GetTarget().BreakpointCreateByName("GX__CopyDisp_8016fc38")
        GUEST_DRAW.SetScriptCallbackFunction(__name__ + ".guest_frame")
    return False


def guest_frame(frame, location, _):
    global GUEST_FRAMES
    GUEST_FRAMES += 1
    if GUEST_FRAMES < 12:
        return False
    for address, index in GUEST_ICONS.items():
        if not Path(f"guest-{index}.gx").exists():
            capture_pixels(frame, address)
            write_portrait(f"guest-{index}", address)
    if GUEST_FRAMES >= 30 or all(Path(f"guest-{index}.gx").is_file() for index in range(6)):
        location.GetBreakpoint().SetEnabled(False)
    return False


def __lldb_init_module(debugger, _):
    debugger.HandleCommand("settings set target.skip-prologue false")
    target = debugger.GetSelectedTarget()
    for symbol, callback in (("func_80214C74", "capture_start"),
                             ("func_805EAE94", "licence_slot"), ("func_80848F94", "mii_icons")):
        stop = target.BreakpointCreateByName(symbol)
        if not stop.GetNumLocations():
            raise RuntimeError(f"missing supplied desktop symbol {symbol}")
        stop.SetScriptCallbackFunction(__name__ + "." + callback)
