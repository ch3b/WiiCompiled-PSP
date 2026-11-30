// gx_indirect.cpp - Indirect Texture / Bump Mapping
#include "gx_internal.h"
#include "runtime_log.h"

// ============================================================================
// Indirect Texture Stages
// ============================================================================

extern "C" void GX__SetNumIndStages_80171b38(uint32_t n) {
    // Zero stages is the normal direct-texture mode of the PSP renderer.
    // Until indirect stages are implemented, render the material directly.
    static bool reported = false;
    if (n && !reported) {
        RT_LOGF(RT_TAG_GX, "PSP GX: rendering indirect materials with direct texture coordinates\n");
        reported = true;
    }
}
PPC_NATIVE_OVERRIDE_VOID(80171b38, GX__SetNumIndStages_80171b38, (uint32_t n), (n));

extern "C" void GX__SetTevDirect_80171b58(uint32_t) {
    // PSP rendering already uses direct texture coordinates.
}
PPC_NATIVE_OVERRIDE_VOID(80171b58, GX__SetTevDirect_80171b58, (uint32_t s), (s));

extern "C" void GX__SetTevIndirect_801717ac(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                                           uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {
    // The PSP material path draws with direct coordinates.
}
PPC_NATIVE_OVERRIDE_VOID(801717ac, GX__SetTevIndirect_801717ac,
                        (uint32_t ts, uint32_t is, uint32_t f, uint32_t bs, uint32_t ms,
                         uint32_t ws, uint32_t wt, uint32_t ap, uint32_t il, uint32_t as),
                        (ts, is, f, bs, ms, ws, wt, ap, il, as));

// StateGX resets these registers even when indirect stages are disabled.
// The PSP material path uses direct coordinates for every stage.
extern "C" void GX__SetIndTexMtx_80171814(uint32_t, uint32_t, uint32_t) {}
PPC_NATIVE_OVERRIDE_VOID(80171814, GX__SetIndTexMtx_80171814, (uint32_t id, uint32_t ma, uint32_t se), (id, ma, se));

extern "C" void GX__SetIndTexCoordScale_80171968(uint32_t, uint32_t, uint32_t) {}
PPC_NATIVE_OVERRIDE_VOID(80171968, GX__SetIndTexCoordScale_80171968,
                         (uint32_t stage, uint32_t s, uint32_t t), (stage, s, t));

extern "C" void GX__SetIndTexOrder_80171a6c(uint32_t, uint32_t, uint32_t) {}
PPC_NATIVE_OVERRIDE_VOID(80171a6c, GX__SetIndTexOrder_80171a6c,
                         (uint32_t stage, uint32_t coord, uint32_t map), (stage, coord, map));

extern "C" void GX__SetTevIndWarp_80171ba0(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
PPC_NATIVE_OVERRIDE_VOID(80171ba0, GX__SetTevIndWarp_80171ba0,
                         (uint32_t tev, uint32_t stage, uint32_t sign, uint32_t replace, uint32_t matrix),
                         (tev, stage, sign, replace, matrix));
