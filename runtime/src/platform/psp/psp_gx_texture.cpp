#include "psp_gx_texture.h"

#include <array>

namespace {
struct Tile { unsigned width, height, bytes; };

Tile Layout(unsigned format)
{
    switch (format) {
    case GX_TF_I4: case GX_TF_C4: case GX_TF_CMPR: return {8, 8, 32};
    case GX_TF_I8: case GX_TF_C8: case GX_TF_IA4: return {8, 4, 32};
    case GX_TF_C14X2: case GX_TF_IA8: case GX_TF_RGB565: case GX_TF_RGB5A3: return {4, 4, 32};
    case GX_CTF_R4: case GX_CTF_Z4: return {8, 8, 32};
    case GX_TF_Z8: case GX_CTF_RA4: case GX_CTF_A8: case GX_CTF_R8:
    case GX_CTF_G8: case GX_CTF_B8: case GX_CTF_Z8M: case GX_CTF_Z8L:
        return {8, 4, 32};
    case GX_TF_Z16: case GX_CTF_RA8: case GX_CTF_RG8: case GX_CTF_GB8: case GX_CTF_Z16L:
        return {4, 4, 32};
    case GX_TF_RGBA8: case GX_TF_Z24X8: case GX_CTF_YUVA8: return {4, 4, 64};
    default: return {};
    }
}

unsigned Word(const uint8_t* bytes) { return (unsigned(bytes[0]) << 8) | bytes[1]; }

uint32_t Color(unsigned r, unsigned g, unsigned b, unsigned a = 255)
{
    return r | (g << 8) | (b << 16) | (a << 24);
}

uint32_t Gray(unsigned y, unsigned a) { return Color(y, y, y, a); }
unsigned Five(unsigned x) { return (x << 3) | (x >> 2); }
unsigned Six(unsigned x) { return (x << 2) | (x >> 4); }

uint32_t RGB565(unsigned value)
{
    return Color(Five((value >> 11) & 31), Six((value >> 5) & 63), Five(value & 31));
}

uint32_t RGB5A3(unsigned value)
{
    if (value & 0x8000)
        return Color(Five((value >> 10) & 31), Five((value >> 5) & 31), Five(value & 31));
    const unsigned a = (value >> 12) & 7;
    return Color(((value >> 8) & 15) * 17, ((value >> 4) & 15) * 17, (value & 15) * 17,
                 (a << 5) | (a << 2) | (a >> 1));
}

uint32_t Blend(uint32_t a, uint32_t b, unsigned wa, unsigned wb, unsigned divisor)
{
    uint32_t result = 0xff000000;
    for (unsigned shift = 0; shift < 24; shift += 8)
        result |= ((((a >> shift) & 255) * wa + ((b >> shift) & 255) * wb) / divisor) << shift;
    return result;
}

std::array<uint32_t, 4> CmprColors(const uint8_t* block)
{
    const auto a = Word(block);
    const auto b = Word(block + 2);
    const auto c0 = RGB565(a);
    const auto c1 = RGB565(b);
    if (a > b) return {c0, c1, Blend(c0, c1, 5, 3, 8), Blend(c0, c1, 3, 5, 8)};
    const auto midpoint = Blend(c0, c1, 1, 1, 2);
    return {c0, c1, midpoint, midpoint & 0xffffff};
}

uint32_t Texel(unsigned format, const uint8_t* tile, unsigned i)
{
    switch (format) {
    case GX_TF_I4: {
        const unsigned y = ((tile[i / 2] >> ((i & 1) ? 0 : 4)) & 15) * 17;
        return Gray(y, y);
    }
    case GX_TF_I8: return Gray(tile[i], tile[i]);
    case GX_TF_IA4: return Gray((tile[i] & 15) * 17, (tile[i] >> 4) * 17);
    case GX_TF_IA8: return Gray(tile[i*2 + 1], tile[i*2]);
    case GX_TF_RGB565: return RGB565(Word(tile + i*2));
    case GX_TF_RGB5A3: return RGB5A3(Word(tile + i*2));
    case GX_TF_RGBA8: return Color(tile[i*2 + 1], tile[32 + i*2], tile[33 + i*2], tile[i*2]);
    default: return 0;
    }
}
}

namespace PspGx {
std::size_t TextureBytes(unsigned format, unsigned width, unsigned height)
{
    const auto tile = Layout(format);
    if (!tile.bytes || !width || !height || width > 1024 || height > 1024) return 0;
    return ((width + tile.width - 1) / tile.width) *
           ((height + tile.height - 1) / tile.height) * tile.bytes;
}

bool DecodeTexture(unsigned format, unsigned width, unsigned height,
                   std::span<const uint8_t> source, std::span<uint32_t> output,
                   unsigned stride, std::span<const uint8_t> palette, GXTlutFmt paletteFormat,
                   unsigned sampleStep)
{
    if (sampleStep != 1 && sampleStep != 2 && sampleStep != 4) return false;
    if (format > GX_TF_RGBA8 && format != GX_TF_C4 && format != GX_TF_C8 &&
        format != GX_TF_C14X2 && format != GX_TF_CMPR) return false;
    const auto bytes = TextureBytes(format, width, height);
    const unsigned shift = sampleStep == 4 ? 2 : sampleStep == 2 ? 1 : 0;
    const unsigned mask = sampleStep - 1;
    if (!bytes || source.size() < bytes || stride < ((width + mask) >> shift) ||
        output.size() / stride < ((height + mask) >> shift))
        return false;
    const bool indexed = format == GX_TF_C4 || format == GX_TF_C8 || format == GX_TF_C14X2;
    if (indexed && (palette.empty() || paletteFormat >= GX_MAX_TLUTFMT)) return false;
    const auto tile = Layout(format);
    const auto* input = source.data();
    for (unsigned y = 0; y < height; y += tile.height) {
        for (unsigned x = 0; x < width; x += tile.width, input += tile.bytes) {
            if (format == GX_TF_CMPR) {
                for (unsigned block = 0; block < 4; ++block) {
                    const auto* data = input + block * 8;
                    const auto colors = CmprColors(data);
                    const unsigned bx = x + (block & 1) * 4;
                    const unsigned by = y + (block >> 1) * 4;
                    for (unsigned dy = 0; dy < 4 && by + dy < height; dy += sampleStep)
                        for (unsigned dx = 0; dx < 4 && bx + dx < width; dx += sampleStep)
                            output[((by + dy) >> shift) * stride + ((bx + dx) >> shift)] =
                                    colors[(data[4 + dy] >> (6 - 2*dx)) & 3];
                }
            } else {
                for (unsigned dy = 0; dy < tile.height && y + dy < height; dy += sampleStep)
                    for (unsigned dx = 0; dx < tile.width && x + dx < width; dx += sampleStep) {
                        const unsigned i = dy * tile.width + dx;
                        uint32_t color;
                        if (indexed) {
                            unsigned index = input[i / 2] >> ((i & 1) ? 0 : 4) & 15;
                            if (format == GX_TF_C8) index = input[i];
                            if (format == GX_TF_C14X2) index = Word(input + i * 2) & 0x3fff;
                            if (index >= palette.size() / 2) return false;
                            const auto* entry = palette.data() + index * 2;
                            switch (paletteFormat) {
                            case GX_TL_IA8: color = Gray(entry[1], entry[0]); break;
                            case GX_TL_RGB565: color = RGB565(Word(entry)); break;
                            case GX_TL_RGB5A3: color = RGB5A3(Word(entry)); break;
                            default: return false;
                            }
                        } else {
                            color = Texel(format, input, i);
                        }
                        output[((y + dy) >> shift) * stride + ((x + dx) >> shift)] = color;
                    }
            }
        }
    }
    return true;
}
}
