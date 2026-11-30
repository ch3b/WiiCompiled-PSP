#pragma once
#include <dolphin/gx/GXEnum.h>
#include <cstddef>
#include <cstdint>
#include <span>

namespace PspGx {
std::size_t TextureBytes(unsigned format, unsigned width, unsigned height);
bool DecodeTexture(unsigned format, unsigned width, unsigned height,
                   std::span<const uint8_t> source, std::span<uint32_t> output,
                   unsigned stride, std::span<const uint8_t> palette = {},
                   GXTlutFmt paletteFormat = GX_TL_IA8, unsigned sampleStep = 1);
}
