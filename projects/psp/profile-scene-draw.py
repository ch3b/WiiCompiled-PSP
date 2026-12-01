#!/usr/bin/env python3
"""Add targeted timing around the translated scene draw call sites."""

import re
import sys
from pathlib import Path


SCOPES = {
    "scene": ("80564D60", {
        "MKW_STATIC_TRANSLATED_CALL(0x805624CCu, func_805624CC, ctx);": ("0x805624CCu",),
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
        "MKW_STATIC_TRANSLATED_CALL(0x80562520u, func_80562520, ctx);": ("0x80562520u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805635E4u, func_805635E4, ctx);": ("0x805635E4u",),
    }),
    "menu": ("8059F508", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
        "InvokeDirectCpu<0x80622764u>(ctx);": ("0x8059F564u", "0x8059F590u"),
        "InvokeDirectCpu<0x80565DA0u>(ctx);": ("0x80565DA0u", "0x80565DA0u"),
    }),
    "menu-passes": ("8059F508", {
        "MKW_STATIC_TRANSLATED_CALL(0x805649E8u, func_805649E8, ctx);": ("0x805649E8u",),
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
        "MKW_STATIC_TRANSLATED_CALL(0x80566BB8u, func_80566BB8, ctx);": ("0x80566BB8u",) * 2,
        "InvokeDirectCpu<0x80565DA0u>(ctx);": ("0x8059F54Cu", "0x8059F57Cu"),
        "MKW_STATIC_TRANSLATED_CALL(0x80566C20u, func_80566C20, ctx);": ("0x80566C20u",) * 2,
        "InvokeDirectCpu<0x80622764u>(ctx);": ("0x8059F568u", "0x8059F594u"),
        "InvokeDirectCpu<0x80565CB8u>(ctx);": ("0x80565CB8u",),
        "MKW_STATIC_TRANSLATED_CALL(0x80564A14u, func_80564A14, ctx);": ("0x80564A14u",),
    }),
    "menu-pass-children": ("80565DA0", {
        "InvokeIndirectCpu(ctr, ctx);": ("0x80565E44u", "0x80565E60u"),
    }),
    "section": ("80622764", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr", "ctr"),
        "MKW_STATIC_TRANSLATED_CALL(0x8060235Cu, func_8060235C, ctx);": ("0x8060235Cu", "0x8060235Cu"),
    }),
    "control": ("805C2948", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
    }),
    "layout-control": ("8063DB84", {
        "MKW_STATIC_TRANSLATED_CALL(0x805E91A8u, func_805E91A8, ctx);": ("0x805E91A8u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805E91BCu, func_805E91BC, ctx);": ("0x805E91BCu",),
        "MKW_STATIC_TRANSLATED_CALL(0x805E9268u, func_805E9268, ctx);": ("0x805E9268u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805C2948u, func_805C2948, ctx);": ("0x805C2948u",),
    }),
    "layout-draw": ("805E9268", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
    }),
    "layout-prep": ("805E91BC", {
        "InvokeIndirectCpu(ctr, ctx);": ("ctr", "ctr"),
        "MKW_STATIC_TRANSLATED_CALL(0x80025FB0u, func_80025FB0, ctx);": ("0x80025FB0u",),
    }),
    "layout-calc": ("8007A970", {
        "InvokeIndirectJump(ctr, ctx);": ("ctr",),
    }),
    "pane-calc": ("80078EF0", {
        "InvokeDirectCpu<0x8019A188u>(ctx);": ("0x8019A188u",) * 3,
        "MKW_STATIC_TRANSLATED_CALL(0x80199D64u, func_80199D64, ctx);": ("0x80199D64u",) * 5,
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
    }),
    "picture-draw": ("805E7F38", {
        "MKW_STATIC_TRANSLATED_CALL(0x805E7700u, func_805E7700, ctx);": ("0x805E8020u",),
        "InvokeIndirectCpu(ctr, ctx);": ("ctr",),
    }),
    "picture-material": ("8007B220", {
        "MKW_STATIC_TRANSLATED_CALL(0x800797D0u, func_800797D0, ctx);": ("0x800797D0u",),
        "MKW_STATIC_TRANSLATED_CALL(0x80084610u, func_80084610, ctx);": ("0x80084610u",),
        "InvokeDirectCpu<0x80084D20u>(ctx);": ("0x80084D20u",),
        "InvokeIndirectCpu(ctr, ctx);": ("ctr", "ctr"),
    }),
    "text-draw": ("805E805C", {
        "MKW_STATIC_TRANSLATED_CALL(0x805E7700u, func_805E7700, ctx);": ("0x805E8148u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805CEE08u, func_805CEE08, ctx);": ("0x805CEE08u",),
    }),
    "text-glyphs": ("805CEE08", {
        "MKW_STATIC_TRANSLATED_CALL(0x805CF2BCu, func_805CF2BC, ctx);": ("0x805CF2BCu",),
        "MKW_STATIC_TRANSLATED_CALL(0x805CF598u, func_805CF598, ctx);": ("0x805CF598u",),
        "MKW_STATIC_TRANSLATED_CALL(0x805CF680u, func_805CF680, ctx);": ("0x805CF680u",),
    }),
}


def instrument(source, scope="scene", include_logger=True, timer="ScenePhaseTimer"):
    address, calls = SCOPES[scope]
    start = f'#line 1 "func_{address}.cpp"\n'
    before, tail = source.split(start)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]
    for phase, targets in calls.items():
        parts = body.split(phase)
        if len(parts) != len(targets) + 1:
            raise ValueError(f"unexpected draw phase: {phase}")
        body = parts[0] + "".join(
            f"{{\n        {timer} phaseTimer({target});\n        {phase}\n    }}{part}"
            for target, part in zip(targets, parts[1:])
        )
    logger = LOGGER if include_logger else ""
    if scope == "text-glyphs":
        logger = logger.replace("RecordScenePhase", "RecordGlyphPhase")
    elif scope == "picture-material":
        logger = logger.replace("RecordScenePhase", "RecordPictureMaterialPhase")
    if timer != "ScenePhaseTimer":
        logger = logger.replace("ScenePhaseTimer", timer).replace("RecordScenePhase", timer + "Record")
    return before + logger + start + body + after


def optimize_text_writer(source):
    targets = ("805CEE08", "805CF2BC", "805CF598", "805CF680", "805CF7E4")
    for address in targets:
        marker = f'#line 1 "func_{address}.cpp"\n'
        if marker not in source:
            continue
        before, tail = source.split(marker)
        stop = tail.index("\n#line ")
        function, after = tail[:stop], tail[stop:]
        declaration = f'extern "C" void func_{address}('
        if function.count(declaration) != 1:
            raise ValueError(f"expected one text routine at {address}")
        function = function.replace(declaration, declaration.replace("void", '__attribute__((optimize("O2"))) void'))
        source = before + marker + function + after
    return source


def profile_model_pass(source):
    marker = '#line 1 "func_8059F508.cpp"\n'
    before, tail = source.split(marker)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]
    call = "InvokeIndirectCpu(ctr, ctx);"
    if body.count(call) != 1:
        raise ValueError("unexpected RendererMenu::Draw indirect call count")
    layout_call = "InvokeDirectCpu<0x80622764u>(ctx);"
    if body.count(layout_call) != 2:
        raise ValueError("unexpected RendererMenu::Draw layout call count")
    body = body.replace(layout_call, "if (!PspQaBypassClassLayout()) " + layout_call)
    declaration = (
        'extern "C" bool PspQaBypassClassLayout();\n'
        'extern "C" void PspMeasureMenuModelPass(uint32_t target, '
        'void (*draw)(uint32_t, void*), void* context);\n'
    )
    probe = """PspMeasureMenuModelPass(ctr, [](uint32_t target, void* context) {
        InvokeIndirectCpu(target, static_cast<CpuContext*>(context));
    }, ctx);"""
    return before + declaration + marker + body.replace(call, probe) + after


def profile_rotation_inputs(source):
    marker = '#line 1 "func_80078EF0.cpp"\n'
    before, tail = source.split(marker)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]
    call = "InvokeDirectCpu<0x8019A188u>(ctx);"
    if body.count(call) != 3:
        raise ValueError("unexpected pane rotation call count")
    logger = r"""
#include <bit>
#include <cstdio>
namespace {
void RecordPaneRotationInput(double radians) {
    static unsigned calls = 0, positiveZero = 0, negativeZero = 0;
    const auto bits = std::bit_cast<uint64_t>(radians);
    positiveZero += bits == 0;
    negativeZero += bits == (uint64_t{1} << 63);
    if (++calls % 4096 == 0) {
        char line[128];
        std::snprintf(line, sizeof(line),
                      "[psp pane rotation] calls=%u positive_zero=%u negative_zero=%u\n",
                      calls, positiveZero, negativeZero);
        std::fputs(line, stderr);
    }
}
}
"""
    body = body.replace(call, "RecordPaneRotationInput(ctx->fpr[1].d);\n    " + call)
    return before + logger + marker + body + after


def specialize_rotation_zero_conversion(source):
    for address in ("8001AED0", "80019708"):
        marker = f'#line 1 "func_{address}.cpp"\n'
        before, tail = source.split(marker)
        stop = tail.index("\n#line ")
        body, after = tail[:stop], tail[stop:]
        cast = "f0.d = PPC_Fctiwz(f1.d);"
        if body.count(cast) != 1:
            raise ValueError(f"unexpected rotation conversion in {address}")
        # The packed result for either sign of zero is the all-zero word.
        # Leave the original stack, CR and register updates in place.
        body = body.replace(cast,
            "f0.d = (PpcBitCastToU64Inline(f1.d) << 1) == 0 ? 0.0 : PPC_Fctiwz(f1.d);")
        source = before + marker + body + after
    return source


def instrument_control_sort(source, exact):
    start = '#line 1 "func_805C2948.cpp"\n'
    before, tail = source.split(start)
    stop = tail.index("\n#line ")
    body, after = tail[:stop], tail[stop:]

    def replace(original, replacement):
        nonlocal body
        if body.count(original) != 1:
            raise ValueError(f"unexpected control sort phase: {original}")
        body = body.replace(original, replacement)

    replace("    goto loc_805C2948;",
            "    const uint64_t sortStart = sceKernelGetSystemTimeWide();\n    goto loc_805C2948;")
    replace("loc_805C2A00:\n{", """loc_805C2A00:
{
    RecordScenePhaseSort(0x805c2948u, sceKernelGetSystemTimeWide() - sortStart);""")
    if exact:
        replace("    const uint64_t sortStart", """    uint32_t z0 = 0, z1 = 0;
    bool readZ0 = false, readZ1 = false;
    const uint64_t sortStart""")
        replace("    f1.d = MemoryInline::FlatReadFloat32((r8 + 124));",
                "    z1 = MemoryInline::FlatRead32(r8 + 124);\n    readZ1 = true;")
        replace("    f0.d = MemoryInline::FlatReadFloat32((r5 + 124));",
                "    z0 = MemoryInline::FlatRead32(r5 + 124);\n    readZ0 = true;")
        replace("    SetCRFloatResident(cr, 0, f0.d, f1.d);", "    SetCRSingleBitsResident(cr, 0, z0, z1);")
        replace("    f1.d = f0.d;", "    z1 = z0;")
        replace("    RecordScenePhaseSort", """    if (readZ0) f0.d = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(z0));
    if (readZ1) f1.d = PpcBitCastToDoubleInline(PpcConvertToDoubleBitsInline(z1));
    RecordScenePhaseSort""")
    logger = LOGGER.replace("RecordScenePhase", "RecordScenePhaseSort")
    return before + logger + start + body + after


def specialize_picture_vertex_format(source):
    start = '#line 1 "func_8007B220.cpp"\n'
    before, tail = source.split(start)
    end = tail.index("\n#line ")
    picture = tail[:end]
    call = "MKW_STATIC_TRANSLATED_CALL(0x800846D0u, func_800846D0, ctx);"
    if picture.count(call) != 1:
        raise ValueError("expected one picture layout vertex-format call")
    picture = picture.replace(
        call, "SetLayoutVertexFormat_800846d0(ctx->gpr[3], static_cast<int32_t>(ctx->gpr[4]));")
    declaration = 'extern "C" void SetLayoutVertexFormat_800846d0(uint32_t, int32_t);\n'
    return before + declaration + start + picture + tail[end:]


def specialize_glyph_runs(source):
    start = '#line 1 "func_805CEE08.cpp"\n'
    before, tail = source.split(start)
    end = tail.index("\n#line ")
    writer = tail[:end]
    entry = "loc_805CEE68:\n{\n"
    if writer.count(entry) != 1:
        raise ValueError("unexpected text writer loop")
    # Keep the first glyph and at least one matching successor on the original
    # path so the writer's material cache and volatile guest registers are set
    # up and emitted by the translated code.
    writer = writer.replace(entry, entry + """    if (r30 != 0) {
        const unsigned consumed = PspTryDrawGlyphRun(r29, r1 + 8, r30);
        r30 += consumed;
        r31 += 24 * consumed;
    }
""")
    declaration = 'extern "C" unsigned PspTryDrawGlyphRun(uint32_t, uint32_t, uint32_t);\n'
    return before + declaration + start + writer + tail[end:]


def specialize_glyph_fifo(source, native=False):
    start = '#line 1 "func_805CF598.cpp"\n'
    before, tail = source.split(start)
    end = tail.index("\n#line ")
    glyph = tail[:end]
    declaration = "uint8_t mkw_fifo_burst_0[18];"
    last_write = "GX_HLE_FIFO_WriteBurst(mkw_fifo_burst_0, 18u);"
    if glyph.count(declaration) != 1 or glyph.count(last_write) != 1:
        raise ValueError("unexpected glyph FIFO layout")
    writes = re.findall(r"GX_HLE_FIFO_Write16\(static_cast<uint16_t>\((r\d+)\)\);", glyph)
    if len(writes) != 7:
        raise ValueError("expected seven individual glyph FIFO words")
    if sorted(set(re.findall(r"mkw_fifo_burst_0\[(\d+)\] =", glyph)), key=int) != [
        str(index) for index in range(18)
    ]:
        raise ValueError("expected one complete glyph FIFO tail")
    glyph = re.sub(r"mkw_fifo_burst_0\[(\d+)\](?= =)",
                   lambda match: f"mkw_fifo_burst_0[{int(match[1]) + 14}]", glyph)
    glyph = glyph.replace(declaration, "uint8_t mkw_fifo_burst_0[32];")
    for index, register in enumerate(writes):
        write = f"GX_HLE_FIFO_Write16(static_cast<uint16_t>({register}));"
        glyph = glyph.replace(write, (
            f"mkw_fifo_burst_0[{2 * index}] = static_cast<uint8_t>({register} >> 8);\n"
            f"    mkw_fifo_burst_0[{2 * index + 1}] = static_cast<uint8_t>({register});"
        ), 1)
    submit = "PspSubmitGlyphQuad" if native else "GX_HLE_FIFO_WriteBurst"
    glyph = glyph.replace(last_write, f"{submit}(mkw_fifo_burst_0, 32u);")
    declaration = 'extern "C" void PspSubmitGlyphQuad(uint8_t const*, uint32_t);\n' if native else ""
    return before + declaration + start + glyph + tail[end:]


def specialize_native_gx_calls(source, target, wrappers):
    start = f'#line 1 "func_{target}.cpp"\n'
    before, tail = source.split(start)
    end = tail.index("\n#line ")
    body = tail[:end]
    declarations = []
    for address, (name, count) in wrappers.items():
        function = f"GX__{name}_{address.lower()}"
        signature = ", ".join(["uint32_t"] * count)
        arguments = ", ".join(f"ctx->gpr[{index}]" for index in range(3, count + 3))
        original = f"InvokeDirectCpu<0x{address}u>(ctx);"
        if original not in body:
            raise ValueError(f"missing {target} call to {name}")
        declarations.append(f'extern "C" void {function}({signature});\n')
        body = body.replace(
            original, f"ApplyRuntimeCallOptions(0x{address}u, ctx);\n    {function}({arguments});"
        )
    return before + "".join(declarations) + start + body + tail[end:]


def specialize_material_tev_calls(source, all_gx=False):
    wrappers = {
        "8017214C": ("SetTevOrder", 4),
        "80171CE0": ("SetTevColorIn", 5),
        "80171D20": ("SetTevAlphaIn", 5),
        "8017200C": ("SetTevSwapModeTable", 5),
        "80171ED4": ("SetTevKColor", 2),
        "80171E70": ("SetTevColorS10", 2),
        "80171F30": ("SetTevKColorSel", 2),
        "80171F80": ("SetTevKAlphaSel", 2),
    }
    if all_gx:
        wrappers.update({
            "80170B64": ("InitTexObjTlut", 2),
            "80170F2C": ("LoadTexObj", 2),
            "80170FA8": ("LoadTlut", 2),
            "801722A8": ("SetNumTevStages", 1),
            "80171D60": ("SetTevColorOp", 6),
            "80171DB8": ("SetTevAlphaOp", 6),
            "80171FD0": ("SetTevSwapMode", 3),
            "80171B38": ("SetNumIndStages", 1),
            "80171B58": ("SetTevDirect", 1),
            "8017277C": ("SetBlendMode", 4),
            "80172088": ("SetAlphaCompare", 5),
            "80170474": ("SetChanMatColor", 2),
            "8017054C": ("SetNumChans", 1),
            "80170570": ("SetChanCtrl", 7),
            "80173234": ("LoadTexMtxImm", 3),
            "8016E5A4": ("SetNumTexGens", 1),
            "8016E37C": ("SetTexCoordGen2", 6),
        })
    return specialize_native_gx_calls(source, "80081210", wrappers)


LOGGER = r"""
#include <cstdio>
#include <pspthreadman.h>
extern "C" int g_gxFrameCount;
namespace {
void __attribute__((noinline)) RecordScenePhase(uint32_t target, uint64_t elapsed) {
    struct Phase { uint32_t target, calls; uint64_t micros; };
    static Phase phases[32]{};
    for (Phase& phase : phases) {
        if (phase.target != 0 && phase.target != target)
            continue;
        phase.target = target;
        phase.micros += elapsed;
        if (++phase.calls % 32 == 0) {
            char line[144];
            std::snprintf(line, sizeof(line),
                          "[psp scene phase] frame=%d target=%08x calls=%u micros=%llu\n",
                          g_gxFrameCount, target, phase.calls,
                          static_cast<unsigned long long>(phase.micros));
            std::fputs(line, stderr);
        }
        return;
    }
}
struct ScenePhaseTimer {
    uint32_t target;
    uint64_t start = sceKernelGetSystemTimeWide();
    __attribute__((always_inline)) ~ScenePhaseTimer() {
        RecordScenePhase(target, sceKernelGetSystemTimeWide() - start);
    }
};
}
"""


if __name__ == "__main__":
    scope = sys.argv[3] if len(sys.argv) == 4 else "scene"
    source, output = map(Path, sys.argv[1:3])
    content = source.read_text()
    if scope in ("sort", "exact-sort"):
        output.write_text(instrument_control_sort(content, scope == "exact-sort"))
    elif scope == "picture-vertex-format":
        output.write_text(specialize_picture_vertex_format(content))
    elif scope == "picture-native-gx":
        content = specialize_picture_vertex_format(content)
        output.write_text(specialize_native_gx_calls(content, "80079770", {
            "8017310C": ("LoadPosMtxImm", 2),
            "80173214": ("SetCurrentMtx", 1),
        }))
    elif scope == "text-o2":
        output.write_text(optimize_text_writer(content))
    elif scope == "model-pass":
        output.write_text(profile_model_pass(content))
    elif scope == "glyph-runs":
        output.write_text(specialize_glyph_runs(content))
    elif scope in ("glyph-fifo", "glyph-native-quad"):
        output.write_text(specialize_glyph_fifo(content, native=scope == "glyph-native-quad"))
    elif scope in ("material-tev-calls", "material-gx-calls"):
        output.write_text(specialize_material_tev_calls(content, all_gx=scope == "material-gx-calls"))
    elif scope == "glyph-gx-calls":
        output.write_text(specialize_native_gx_calls(content, "805CF598", {
            "80170F2C": ("LoadTexObj", 2),
            "8016F0F0": ("Begin", 3),
        }))
    elif scope == "menu-passes":
        output.write_text(instrument(content, scope, timer="MenuPassTimer"))
    elif scope == "menu-pass-children":
        output.write_text(instrument(content, scope, timer="MenuPassChildTimer"))
    elif scope == "pane-draw":
        content = instrument(content, "picture-draw")
        content = instrument(content, "text-draw", include_logger=False)
        output.write_text(instrument(content, "layout-draw", include_logger=False))
    elif scope == "layout-prep":
        target = '#line 1 "func_805E91BC.cpp"'
        prior = content.split(target, 1)[0]
        output.write_text(instrument(content, scope, include_logger="struct ScenePhaseTimer" not in prior))
    elif scope == "layout-calc":
        timer = "LayoutCalcPhaseTimer"
        content = instrument(content, "pane-calc", timer=timer)
        output.write_text(instrument(content, scope, include_logger=False, timer=timer))
    elif scope == "rotation-inputs":
        output.write_text(profile_rotation_inputs(content))
    elif scope == "rotation-zero-conversion":
        output.write_text(specialize_rotation_zero_conversion(content))
    else:
        output.write_text(instrument(content, scope))
