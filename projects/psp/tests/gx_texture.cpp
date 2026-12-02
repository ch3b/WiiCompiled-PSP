#include "psp_gx_texture.h"
#include "psp_gx_target.h"
#include <dolphin/gx/GXTexture.h>
#include <array>
#include <cassert>
#include <vector>

int g_gxFrameCount = 0;
static PspGx::TextureView bound{};
void PspGx::BindTexture(TextureView view) { bound = view; }

int main()
{
    std::array<uint8_t, 64> bytes{};
    std::array<uint32_t, 8> pixels{};
    assert(PspGx::TextureBytes(GX_TF_RGBA8, 4, 4) == 64);
    bytes[0] = 0x44; bytes[1] = 0x11; bytes[32] = 0x22; bytes[33] = 0x33;
    assert(PspGx::DecodeTexture(GX_TF_RGBA8, 1, 1, bytes, pixels, 2));
    assert(pixels[0] == 0x44332211 && pixels[1] == 0);
    assert(!PspGx::DecodeTexture(GX_TF_RGBA8, 1, 1, std::span(bytes).first(63), pixels, 2));

    bytes.fill(0);
    bytes[0] = 0x01;
    const std::array<uint8_t, 4> palette{0xf8, 0, 0, 0x1f};
    assert(PspGx::DecodeTexture(GX_TF_C4, 2, 1, bytes, pixels, 2, palette, GX_TL_RGB565));
    assert(pixels[0] == 0xff0000ff && pixels[1] == 0xffff0000);
    assert(!PspGx::DecodeTexture(GX_TF_C4, 2, 1, bytes, pixels, 2,
                                 std::span(palette).first(2), GX_TL_RGB565));

    bytes.fill(0);
    bytes[2] = 0xf8; bytes[4] = 0x30;
    assert(PspGx::DecodeTexture(GX_TF_CMPR, 2, 1, bytes, pixels, 2));
    assert(pixels[0] == 0xff000000 && pixels[1] == 0x0000007f);

    // A reduced I8 surface still follows the GX tile layout.
    bytes.fill(0);
    bytes[4] = 0x40;
    bytes[32] = 0x80;
    assert(PspGx::DecodeTexture(GX_TF_I8, 9, 1, bytes, pixels, 3, {}, GX_TL_IA8, 4));
    assert(pixels[0] == 0 && pixels[1] == 0x40404040u && pixels[2] == 0x80808080u);

    assert(GXGetTexBufferSize(8, 8, GX_TF_I4, GX_TRUE, 6) == 128);
    assert(GXGetTexBufferSize(5, 5, GX_TF_Z24X8, GX_FALSE, 0) == 256);
    GXTexObj texture{};
    bytes[0] = 0xff;
    GXInitTexObj(&texture, bytes.data(), 1, 1, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXLoadTexObj(&texture, GX_TEXMAP0);
    PspGx::RefreshTexture();
    assert(bound.pixels && bound.pixels[0] == 0xffffffffu);
    bytes[0] = 0x40;
    // A flush outside the active texture must leave the decoded pixels
    // intact. A flush of the last byte in its GX tile must refresh them.
    PspGx::InvalidateTextureRange(bytes.data() + 32, 1);
    PspGx::RefreshTexture();
    assert(bound.pixels[0] == 0xffffffffu);
    PspGx::InvalidateTextureRange(bytes.data() + 31, 1);
    PspGx::RefreshTexture();
    assert(bound.pixels[0] == 0x40404040u);
    bytes[0] = 0x80;
    GXInvalidateTexAll();
    PspGx::RefreshTexture();
    assert(bound.pixels && bound.pixels[0] == 0x80808080u);

    std::vector<uint8_t> copy(PspGx::TextureBytes(GX_TF_RGBA8, 304, 228), 0xff);
    PspGx::MarkCopiedTexture(copy.data(), static_cast<uint32_t>(copy.size()));
    GXInitTexObj(&texture, copy.data(), 304, 228, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXLoadTexObj(&texture, GX_TEXMAP0);
    PspGx::RefreshTexture();
    assert(bound.pixels && bound.pixels[0] == 0xffffffffu);
    assert(bound.width == 152 && bound.height == 114 && bound.sampleStep == 2);

    assert(PspGx::TrimDecodedTextureCache());
    PspGx::RefreshTexture();
    assert(bound.pixels && bound.pixels[0] == 0xffffffffu && bound.sampleStep == 2);

    ++g_gxFrameCount;
    PspGx::InvalidateTextureRange(copy.data(), 1);
    PspGx::RefreshTexture();
    assert(bound.pixels && bound.width == 304 && bound.height == 228 && bound.sampleStep == 1);
}
