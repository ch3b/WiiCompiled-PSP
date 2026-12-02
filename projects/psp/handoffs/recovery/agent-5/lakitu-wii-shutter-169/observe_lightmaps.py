"""Capture the supplied desktop renderer's course-generated Lakitu light textures."""
import json
import lldb
from pathlib import Path
import struct

GUEST = 0x8000000000
ARM = Path("lightmaps.request")
TEX_NAMES = (b"lm_0", b"lm_1")
armed = None
captures = {}
bp_copy = None
bp_display = None


def read(process, address, length):
    error = lldb.SBError()
    data = process.ReadMemory(address, length, error)
    if not error.Success() or len(data) != length:
        raise RuntimeError(str(error))
    return data


def copy_light_start(frame, _, internal):
    global armed
    if not ARM.exists() or len(captures) == len(TEX_NAMES):
        return False
    process = frame.GetThread().GetProcess()
    try:
        context = frame.FindRegister("x0").GetValueAsUnsigned()
        texture, = struct.unpack("<I", read(process, context + 12, 4))
        name = read(process, GUEST + texture + 80, 8).split(b"\0")[0]
        if name in TEX_NAMES and name not in captures:
            armed = name
            bp_copy.SetEnabled(True)
    except RuntimeError as error:
        print(error)
    return False


def copy_destination(frame, _, internal):
    global armed
    bp_copy.SetEnabled(False)
    if armed is None:
        return False
    process = frame.GetThread().GetProcess()
    target = process.GetTarget()
    try:
        value = target.FindFirstGlobalVariable("g_texCopyState")
        if value.IsValid():
            address = value.GetLoadAddress()
        else:
            address = target.FindSymbols("g_texCopyState").GetContextAtIndex(0).GetSymbol().GetStartAddress().GetLoadAddress(target)
        _, _, _, _, width, height, fmt, _ = struct.unpack("<6HII", read(process, address, 20))
        if (width, height) == (64, 64):
            captures[armed] = frame.FindRegister("w0").GetValueAsUnsigned(), width, height, fmt
        if len(captures) == len(TEX_NAMES):
            bp_display.SetEnabled(True)
    except RuntimeError as error:
        print(error)
    armed = None
    return False


def dump_after_copies(frame, _, internal):
    bp_display.SetEnabled(False)
    process = frame.GetThread().GetProcess()
    options = lldb.SBExpressionOptions()
    options.SetIgnoreBreakpoints(True)
    options.SetStopOthers(False)
    options.SetTimeoutInMicroSeconds(5_000_000)
    flushed = frame.EvaluateExpression("(bool)aurora_flush_efb_copies_to_ram()", options)
    if not flushed.GetError().Success() or not flushed.GetValueAsUnsigned():
        print("Light map readback failed", flushed.GetError())
        return False
    output = {}
    for name, (address, width, height, fmt) in captures.items():
        try:
            key = name.decode("ascii")
            # Keep enough guest bytes for all GX color formats; the format and
            # dimensions in the sidecar identify the exact copy extent.
            Path(f"{key}-readback.gx").write_bytes(read(process, GUEST + address, width * height * 4))
            output[key] = {"address": f"{address:08x}", "width": width, "height": height, "format": fmt}
        except RuntimeError as error:
            print(error)
    Path("lightmaps-readback.json").write_text(json.dumps(output, indent=2) + "\n")
    return False


def __lldb_init_module(debugger, _):
    global bp_copy, bp_display
    target = debugger.GetSelectedTarget()

    def on(symbol, callback, enabled):
        bp = target.BreakpointCreateByName(symbol)
        if not bp.GetNumLocations():
            raise RuntimeError(f"could not find {symbol}")
        bp.SetScriptCallbackFunction(__name__ + "." + callback)
        bp.SetEnabled(enabled)
        return bp

    on("func_8022E410", "copy_light_start", True)
    bp_copy = on("GX__CopyTex_8016fd74", "copy_destination", False)
    bp_display = on("GX__CopyDisp_8016fc38", "dump_after_copies", False)
