#include "psp_native_menu_atlas.h"

#include <pspgu.h>

namespace PspNativeMenu {

bool DrawCupSprites(std::span<const uint8_t> pack, std::span<const CupSprite> sprites)
{
    if (sprites.empty()) return true;
    const auto* pixels = CupAtlasTexels(pack);
    if (!pixels || sprites.size() > 64) return false;
    for (const auto& sprite : sprites)
        if (!CupImageRect(sprite.image).width || !(sprite.width > 0 && sprite.height > 0)) return false;

    struct Vertex { float u, v, x, y, z; };
    auto* vertices = static_cast<Vertex*>(sceGuGetMemory(sprites.size() * 2 * sizeof(Vertex)));
    if (!vertices) return false;
    const auto* const firstVertex = vertices;
    for (const auto& sprite : sprites) {
        const auto rect = CupImageRect(sprite.image);
        *vertices++ = {float(rect.x), float(rect.y), sprite.x, sprite.y, 0};
        *vertices++ = {float(rect.x + rect.width), float(rect.y + rect.height),
                       sprite.x + sprite.width, sprite.y + sprite.height, 0};
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, GU_TRUE);
    sceGuTexImage(0, kAtlasWidth, kAtlasHeight, kAtlasWidth, pixels);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFlush();
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   sprites.size() * 2, nullptr, firstVertex);
    return true;
}

} // namespace PspNativeMenu
