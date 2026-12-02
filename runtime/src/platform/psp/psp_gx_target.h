#pragma once
#include <cstdint>
#include <span>

namespace PspGx {
#if defined(MKW_PSP_QA_PERF)
bool ShouldTraceRaceFrame();
#endif
struct Vertex {
    uint32_t rgba;
    float x, y, z;
    float s = 0, t = 0;
};

enum class Primitive { Points, Lines, LineStrip, Triangles, TriangleStrip, TriangleFan };

// Positions are normalized device coordinates. GX transform and clipping
// belong to the command processor before submission.
bool Draw(Primitive primitive, std::span<const Vertex> vertices, bool textured = false);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
bool SkipQaMenuFrame();
#endif
struct TextureView {
    const uint32_t* pixels;
    unsigned width, height, stride, rows;
    bool clampS, clampT, linear;
    unsigned sampleStep = 1;
};
void BindTexture(TextureView texture);
void FlushDrawBatch();
constexpr uint32_t kNoTextureThreshold = 0xffffffffu;
void RefreshTexture(uint32_t rgbThreshold = kNoTextureThreshold);
void MarkCopiedTexture(const uint8_t* source, uint32_t size);
void ClearDecodedTextureCache();
bool TrimDecodedTextureCache();
void InvalidateTextureRange(const uint8_t* start, uint32_t size);
void SelectTexture(unsigned map);
void SetChannelColor(unsigned address, unsigned channel, uint32_t value);
void WriteXf(unsigned address, std::span<const uint8_t> words);
bool Clear(uint32_t rgba, unsigned depth = 65535);
bool ClearAfterDisplayCopy();
bool ClearAfterTextureCopy(unsigned left, unsigned top, unsigned width, unsigned height);
bool CopyTexture(uint32_t guestAddress, unsigned left, unsigned top,
                 unsigned sourceWidth, unsigned sourceHeight,
                 unsigned width, unsigned height, unsigned format);
bool CopyDisplay(uint32_t guestAddress, unsigned width, unsigned height);
}
