// gx_lighting.cpp - Lighting and Channel Control
#include "gx_internal.h"
#include "runtime_log.h"
#include "psp_gx_target.h"

#include <cstdio>

namespace {

// GXLightObj is an opaque 64-byte guest object. The Revolution SDK leaves
// three words at the front unused, then stores the exact 13 XF light words
// loaded by GXLoadLightObjImm. Aurora's host-side GXLightObj implementation is
// compact (it starts at color), so a guest pointer must never be passed to the
// host implementation directly.
constexpr uint32_t kLightObjSize = 0x40;
constexpr uint32_t kColorOffset = 0x0c;
constexpr uint32_t kAttnAOffset = 0x10;
constexpr uint32_t kAttnKOffset = 0x1c;
constexpr uint32_t kPositionOffset = 0x28;
constexpr uint32_t kDirectionOffset = 0x34;

bool ValidateGuestLightObj(uint32_t addr, const char* operation) {
    if (addr != 0 && Memory::Contains(addr, kLightObjSize)) {
        return true;
    }
    RT_LOGF(RT_TAG_GX, "%s: invalid GXLightObj @0x%08X\n", operation, addr);
    std::fflush(stderr);
    return false;
}

void WriteXfWord(unsigned address, uint32_t value) {
    const uint8_t bytes[] = {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
    PspGx::WriteXf(address, bytes);
}

} // namespace

// ============================================================================
// Light Object Load
// ============================================================================

extern "C" void GX__LoadLightObjImm_80170320(uint32_t la, uint32_t lid) {
    if (!ValidateGuestLightObj(la, "GXLoadLightObjImm")) return;
    if (lid == 0 || lid > 128 || (lid & (lid - 1))) return;
    unsigned light = 0;
    while (lid >>= 1) ++light;
    PspGx::WriteXf(0x600 + light * 16 + 3,
                  {Memory::GetPointer(la + kColorOffset, kLightObjSize - kColorOffset),
                   kLightObjSize - kColorOffset});
}
PPC_NATIVE_OVERRIDE_VOID(80170320, GX__LoadLightObjImm_80170320, (uint32_t la, uint32_t lid), (la, lid));

// ============================================================================
// Channel Control
// ============================================================================

extern "C" void GX__SetChanAmbColor_8017039c(uint32_t c, uint32_t cp) {
    EnsureAuroraFrameActive();
    if (c == GX_COLOR0 || c == GX_ALPHA0 || c == GX_COLOR0A0)
        PspGx::SetChannelColor(0x100a, c, Memory::Read32(cp));
}
PPC_NATIVE_OVERRIDE_VOID(8017039c, GX__SetChanAmbColor_8017039c, (uint32_t c, uint32_t cp), (c, cp));

extern "C" void GX__SetChanMatColor_80170474(uint32_t c, uint32_t cp) {
    EnsureAuroraFrameActive();
    if (c == GX_COLOR0 || c == GX_ALPHA0 || c == GX_COLOR0A0)
        PspGx::SetChannelColor(0x100c, c, Memory::Read32(cp));
}
PPC_NATIVE_OVERRIDE_VOID(80170474, GX__SetChanMatColor_80170474, (uint32_t c, uint32_t cp), (c, cp));

extern "C" void GX__SetNumChans_8017054c(uint32_t n) {
    WriteXfWord(0x1009, n);
}
PPC_NATIVE_OVERRIDE_VOID(8017054c, GX__SetNumChans_8017054c, (uint32_t n), (n));

extern "C" void GX__SetChanCtrl_80170570(uint32_t ch, uint32_t en, uint32_t as, uint32_t ms, uint32_t lm, uint32_t df, uint32_t af) {
    const uint32_t value = (ms & 1) | (uint32_t(en != 0) << 1) | ((lm & 15) << 2) |
        ((as & 1) << 6) | ((af == GX_AF_SPEC ? 0u : df & 3) << 7) |
        (uint32_t(af != GX_AF_NONE) << 9) | (uint32_t(af != GX_AF_SPEC) << 10) |
        ((lm & 240) << 7);
    if (ch == GX_COLOR0 || ch == GX_COLOR0A0) WriteXfWord(0x100e, value);
    if (ch == GX_ALPHA0 || ch == GX_COLOR0A0) WriteXfWord(0x1010, value);
}
PPC_NATIVE_OVERRIDE_VOID(80170570, GX__SetChanCtrl_80170570, (uint32_t ch, uint32_t en, uint32_t as, uint32_t ms, uint32_t lm, uint32_t df, uint32_t af), (ch, en, as, ms, lm, df, af));
