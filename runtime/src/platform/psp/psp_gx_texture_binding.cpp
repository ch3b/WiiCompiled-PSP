#include "psp_menu_timing.h"
#include "psp_gx_target.h"
#include "psp_gx_texture.h"

#include <dolphin/gx/GXTexture.h>
#if defined(MKW_PSP_RUNTIME)
#include <psputils.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <new>
#include <stdexcept>
#include <vector>

#if defined(MKW_PSP_QA_PERF)
#include "memory.h"
#include "psp_menu_atlas_samples.h"
#include <cstdio>
#endif
extern "C" int g_gxFrameCount;

namespace {
struct Texture {
    const uint8_t* source;
    unsigned width, height, format;
    GXTexWrapMode wrapS, wrapT;
    GXTexFilter mag;
    unsigned palette;
    void* userData = nullptr;

    bool operator==(const Texture&) const = default;
};

struct Palette {
    const uint8_t* source;
    GXTlutFmt format;
    unsigned count;
};

struct DecodedKey {
    const uint8_t* source = nullptr;
    unsigned width = 0, height = 0, format = 0;
    unsigned paletteIndex = 0;
    const uint8_t* paletteSource = nullptr;
    unsigned paletteFormat = 0, paletteCount = 0;
    uint32_t rgbThreshold = PspGx::kNoTextureThreshold;
    unsigned sampleStep = 1;
};

struct DecodedTexture {
    DecodedKey key{};
    std::vector<uint32_t> pixels;
    unsigned width = 0, height = 0, stride = 0, rows = 0, sampleStep = 1;
    uint64_t lastUse = 0;
    bool valid = false;
#if defined(MKW_PSP_QA_PERF)
    std::vector<uint8_t> encoded;
    bool mayRevalidate = false;
    bool compactSnapshot = false;
#endif
};

static_assert(sizeof(Texture) <= sizeof(GXTexObj));
static_assert(sizeof(Palette) <= sizeof(GXTlutObj));

std::array<Palette, 20> palettes{};
std::vector<uint32_t> pixels;
std::array<Texture, 8> bound{};
std::array<DecodedTexture, 16> decodedTextures{};
constexpr size_t kDecodedTextureBudget = 256 * 1024;

size_t DecodedTextureBudget()
{
#if defined(MKW_PSP_QA_PERF)
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-menu-atlas-cache", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    if (enabled) {
        static int checkedFrame = -1;
        static bool classSection;
        if (checkedFrame != g_gxFrameCount) {
            checkedFrame = g_gxFrameCount;
            uint32_t manager, section, sectionId;
            classSection = Memory::TryRead32(0x809c1e38u, manager) && manager &&
                Memory::TryRead32(manager, section) && section &&
                Memory::TryRead32(section, sectionId) && sectionId == 0x48;
        }
        if (classSection) return 768 * 1024;
    }
#endif
    return kDecodedTextureBudget;
}

#if defined(MKW_PSP_QA_PERF)
size_t EncodedSnapshotBudget()
{
    static const size_t budget = [] {
        unsigned kib = 192;
        if (auto* marker = std::fopen("qa-menu-atlas-raw-budget", "rb")) {
            if (std::fscanf(marker, "%u", &kib) != 1) kib = 192;
            std::fclose(marker);
        }
        return std::clamp(kib, 192u, 768u) * size_t{1024};
    }();
    return budget;
}
size_t encodedSnapshotBytes = 0;

bool ValidateMenuAtlas()
{
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-validate-menu-atlas", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    return enabled && DecodedTextureBudget() > kDecodedTextureBudget;
}

void ClearEncodedSnapshot(DecodedTexture& entry)
{
    encodedSnapshotBytes -= entry.encoded.capacity();
    std::vector<uint8_t>().swap(entry.encoded);
    entry.mayRevalidate = false;
    entry.compactSnapshot = false;
    PspMenuTiming::encodedAtlasBytes = encodedSnapshotBytes;
}

void SaveEncodedSnapshot(DecodedTexture& entry, const uint8_t* source, size_t bytes,
                         const Palette& palette)
{
    if (!ValidateMenuAtlas()) return;
    static const bool compact = [] {
        auto* marker = std::fopen("qa-compact-menu-atlas", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    const auto& key = entry.key;
    const size_t sampled = compact && key.format == GX_TF_IA4
        ? PspGx::Ia4SampleSnapshotSize(key.width, key.height, entry.sampleStep) : 0;
    const size_t paletteBytes = palette.count * 2u;
    const size_t total = sampled ? sampled : bytes + paletteBytes;
    const auto budget = EncodedSnapshotBudget();
    if (total > budget - encodedSnapshotBytes) return;
    try {
        entry.encoded.resize(total);
    } catch (const std::bad_alloc&) {
        return;
    }
    encodedSnapshotBytes += entry.encoded.capacity();
    if (encodedSnapshotBytes > budget) {
        ClearEncodedSnapshot(entry);
        return;
    }
    entry.compactSnapshot = sampled != 0;
    if (entry.compactSnapshot) {
        PspGx::CaptureIa4Samples(source, entry.encoded);
    } else {
        std::memcpy(entry.encoded.data(), source, bytes);
        if (paletteBytes) std::memcpy(entry.encoded.data() + bytes, palette.source, paletteBytes);
    }
    PspMenuTiming::encodedAtlasBytes = encodedSnapshotBytes;
}

bool RevalidateEncodedSnapshot(DecodedTexture& entry, const uint8_t* source, size_t bytes,
                               const Palette& palette)
{
    if (!entry.mayRevalidate || !ValidateMenuAtlas()) return false;
    PSP_FINE_TIME_SCOPE(textureValidation);
    const size_t paletteBytes = palette.count * 2u;
    entry.mayRevalidate = false;
    if (entry.compactSnapshot) {
        entry.valid = PspGx::MatchIa4Samples(source, entry.encoded);
    } else {
        entry.valid = entry.encoded.size() == bytes + paletteBytes &&
            std::memcmp(entry.encoded.data(), source, bytes) == 0 &&
            (!paletteBytes || std::memcmp(entry.encoded.data() + bytes, palette.source, paletteBytes) == 0);
    }
    if (entry.valid) ++PspMenuTiming::textureRevalidated;
    return entry.valid;
}
#endif

size_t decodedTextureBytes = 0;
uint64_t decodedTextureClock = 0;
unsigned selectedMap = 0;
bool dirty = false;
uint32_t boundThreshold = PspGx::kNoTextureThreshold;
struct CopiedTexture {
    const uint8_t* source = nullptr;
    uint32_t size = 0;
};
std::array<CopiedTexture, 16> copiedTextures{};
int copiedFrame = -1;
size_t nextCopiedTexture = 0;

DecodedKey MakeDecodedKey(const Texture& texture, const Palette& palette)
{
    const bool indexed = texture.format == GX_TF_C4 || texture.format == GX_TF_C8 ||
                         texture.format == GX_TF_C14X2;
    return {texture.source, texture.width, texture.height, texture.format,
            indexed ? texture.palette : 0, indexed ? palette.source : nullptr,
            indexed ? static_cast<unsigned>(palette.format) : 0,
            indexed ? palette.count : 0};
}

bool SameKey(const DecodedKey& a, const DecodedKey& b)
{
    return a.source == b.source && a.width == b.width && a.height == b.height &&
           a.format == b.format && a.paletteIndex == b.paletteIndex &&
           a.paletteSource == b.paletteSource && a.paletteFormat == b.paletteFormat &&
           a.paletteCount == b.paletteCount && a.rgbThreshold == b.rgbThreshold &&
           a.sampleStep == b.sampleStep;
}

bool RangesOverlap(const uint8_t* a, size_t aBytes, const uint8_t* b, size_t bBytes)
{
    if (!a || !b || !aBytes || !bBytes) return false;
    const uintptr_t first = reinterpret_cast<uintptr_t>(a);
    const uintptr_t second = reinterpret_cast<uintptr_t>(b);
    return first <= second ? second - first < aBytes : first - second < bBytes;
}

void InvalidateDecodedTextures(const uint8_t* start, uint32_t size)
{
    if (!start || !size) return;
    for (auto& entry : decodedTextures) {
#if defined(MKW_PSP_QA_PERF)
        if (!entry.valid && !entry.mayRevalidate) continue;
#else
        if (!entry.valid) continue;
#endif
        const size_t textureBytes = PspGx::TextureBytes(entry.key.format,
                                                        entry.key.width, entry.key.height);
        const size_t paletteBytes = entry.key.paletteCount * 2u;
        if (RangesOverlap(start, size, entry.key.source, textureBytes) ||
            RangesOverlap(start, size, entry.key.paletteSource, paletteBytes)) {
#if defined(MKW_PSP_QA_PERF)
            entry.mayRevalidate = false;
#endif
            entry.valid = false;
        }
    }
}

void ClearDecodedTexture(DecodedTexture& entry)
{
    decodedTextureBytes -= entry.pixels.capacity() * sizeof(uint32_t);
    PSP_TEXTURE_CACHE_BYTES(decodedTextureBytes);
    std::vector<uint32_t>().swap(entry.pixels);
#if defined(MKW_PSP_QA_PERF)
    ClearEncodedSnapshot(entry);
#endif
    entry.valid = false;
    entry.lastUse = 0;
}

void ExtendTextureEdges(std::vector<uint32_t>& data, unsigned width, unsigned height,
                        unsigned stride, unsigned rows)
{
    for (unsigned y = 0; y < height; ++y) {
        auto* row = data.data() + y * stride;
        std::fill(row + width, row + stride, row[width - 1]);
    }
    for (unsigned y = height; y < rows; ++y)
        std::copy_n(data.data() + (height - 1) * stride, stride, data.data() + y * stride);
}

void BindDecodedTexture(const std::vector<uint32_t>& data, unsigned width, unsigned height,
                        unsigned stride, unsigned rows, unsigned sampleStep, const Texture& tex)
{
    PspGx::BindTexture({data.data(), width, height, stride, rows,
                        tex.wrapS == GX_CLAMP, tex.wrapT == GX_CLAMP,
                        tex.mag != GX_NEAR, sampleStep});
}

template<class T>
T ReadObject(const void* object)
{
    T result{};
    std::memcpy(&result, object, sizeof(result));
    return result;
}
}

extern "C" void GXInitTexObj(GXTexObj* object, const void* source, u16 width, u16 height,
                             GXTexFmt format, GXTexWrapMode s, GXTexWrapMode t, GXBool)
{
    const Texture texture{static_cast<const uint8_t*>(source), width, height,
                          static_cast<unsigned>(format), s, t, GX_LINEAR, 0};
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInitTexObjCI(GXTexObj* object, const void* source, u16 width, u16 height,
                               GXCITexFmt format, GXTexWrapMode s, GXTexWrapMode t, GXBool, u32 palette)
{
    const Texture texture{static_cast<const uint8_t*>(source), width, height,
                          static_cast<unsigned>(format), s, t, GX_LINEAR, palette};
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInitTexObjData(GXTexObj* object, const void* data)
{
    auto texture = ReadObject<Texture>(object);
    texture.source = static_cast<const uint8_t*>(data);
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInitTexObjTlut(GXTexObj* object, u32 palette)
{
    auto texture = ReadObject<Texture>(object);
    texture.palette = palette;
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInitTexObjLOD(GXTexObj* object, GXTexFilter, GXTexFilter mag,
                                f32, f32, f32, GXBool, GXBool, GXAnisotropy)
{
    auto texture = ReadObject<Texture>(object);
    texture.mag = mag;
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInitTlutObj(GXTlutObj* object, const void* data, GXTlutFmt format, u16 entries)
{
    const Palette palette{static_cast<const uint8_t*>(data), format, entries};
    std::memcpy(object, &palette, sizeof(palette));
}

extern "C" void GXLoadTlut(const GXTlutObj* object, u32 index)
{
    if (index >= palettes.size()) throw std::runtime_error("PSP GX palette slot is out of range");
    const auto next = ReadObject<Palette>(object);
    const auto previous = palettes[index];
    if (previous.source != next.source || previous.format != next.format || previous.count != next.count) {
        for (auto& entry : decodedTextures) {
            if (entry.key.paletteIndex != index) continue;
            entry.valid = false;
#if defined(MKW_PSP_QA_PERF)
            entry.mayRevalidate = false;
#endif
        }
    }
    palettes[index] = next;
    if (selectedMap < bound.size() && bound[selectedMap].palette == index) dirty = true;
}

extern "C" u32 GXGetTexBufferSize(u16 width, u16 height, u32 format, GXBool mips, u8 maxLod)
{
    size_t total = 0;
    const unsigned levels = mips ? unsigned(maxLod) + 1 : 1;
    for (unsigned level = 0; level < levels; ++level) {
        const auto bytes = PspGx::TextureBytes(format, width, height);
        if (!bytes) return 0;
        total += bytes;
        if (width == 1 && height == 1) break;
        width = std::max<u16>(1, width / 2);
        height = std::max<u16>(1, height / 2);
    }
    return static_cast<u32>(total);
}

extern "C" void GXInitTexObjUserData(GXTexObj* object, void* data)
{
    auto texture = ReadObject<Texture>(object);
    texture.userData = data;
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void* GXGetTexObjUserData(const GXTexObj* object)
{
    return ReadObject<Texture>(object).userData;
}

extern "C" void GXInitTexObjWrapMode(GXTexObj* object, GXTexWrapMode s, GXTexWrapMode t)
{
    auto texture = ReadObject<Texture>(object);
    texture.wrapS = s;
    texture.wrapT = t;
    std::memcpy(object, &texture, sizeof(texture));
}

extern "C" void GXInvalidateTexAll()
{
    dirty = true;
    for (auto& entry : decodedTextures) {
#if defined(MKW_PSP_QA_PERF)
        entry.mayRevalidate = (entry.valid || entry.mayRevalidate) && !entry.encoded.empty();
#endif
        entry.valid = false;
    }
}

void PspGx::InvalidateTextureRange(const uint8_t* start, uint32_t size)
{
    if (!size) return;
    InvalidateDecodedTextures(start, size);
    if (dirty || selectedMap >= bound.size()) return;
    const auto& tex = bound[selectedMap];
    dirty = RangesOverlap(start, size, tex.source, TextureBytes(tex.format, tex.width, tex.height));
    if (tex.palette < palettes.size() &&
        (tex.format == GX_TF_C4 || tex.format == GX_TF_C8 || tex.format == GX_TF_C14X2)) {
        const auto& palette = palettes[tex.palette];
        dirty |= RangesOverlap(start, size, palette.source, palette.count * 2u);
    }
}

extern "C" void GXLoadTexObj(GXTexObj* object, GXTexMapID map)
{
    if (static_cast<unsigned>(map) >= bound.size()) return;
    const auto texture = ReadObject<Texture>(object);
    if (map == selectedMap && texture != bound[map]) dirty = true;
    bound[map] = texture;
}

void PspGx::SelectTexture(unsigned map)
{
    if (selectedMap != map) {
        selectedMap = map;
        dirty = true;
    }
}

void PspGx::MarkCopiedTexture(const uint8_t* source, uint32_t size)
{
    if (copiedFrame != g_gxFrameCount) {
        copiedTextures = {};
        copiedFrame = g_gxFrameCount;
        nextCopiedTexture = 0;
    }
    copiedTextures[nextCopiedTexture++ % copiedTextures.size()] = {source, size};
}

void PspGx::RefreshTexture(uint32_t rgbThreshold)
{
    if (!dirty && boundThreshold == rgbThreshold) return;
    dirty = false;
    boundThreshold = rgbThreshold;
    PspGx::BindTexture({});
    if (selectedMap >= bound.size()) return;
    const auto& tex = bound[selectedMap];
    const auto bytes = PspGx::TextureBytes(tex.format, tex.width, tex.height);
#if defined(MKW_PSP_QA_PERF)
    const auto traceResult = [&](const char* result) {
        if (g_gxFrameCount != 590 || selectedMap != 0) return;
        char line[160];
        std::snprintf(line, sizeof(line),
                      "[psp race texture bind] map=%u format=%x source=%p size=%ux%u "
                      "encoded=%zu result=%s\n",
                      selectedMap, tex.format, static_cast<const void*>(tex.source), tex.width,
                      tex.height, bytes, result);
        std::fputs(line, stderr);
    };
    traceResult("refresh");
#endif
    if (!tex.source || !bytes) return;

    Palette palette{};
    if (tex.format == GX_TF_C4 || tex.format == GX_TF_C8 || tex.format == GX_TF_C14X2) {
        if (tex.palette >= palettes.size()) return;
        palette = palettes[tex.palette];
        if (!palette.source || !palette.count) return;
    }

    // GX font sheets can be 1024 pixels wide. Scale to a PSP texture
    // without allocating an intermediate full-resolution RGBA sheet.
    unsigned sampleStep = std::max(tex.width, tex.height) > 512 ? 4 : 1;
    if (copiedFrame == g_gxFrameCount &&
        std::any_of(copiedTextures.begin(), copiedTextures.end(), [&](const CopiedTexture& copy) {
            return copy.source == tex.source && copy.size >= bytes;
        })) {
        // The power-of-two padding for a scene copy can be larger than the
        // source itself. Fit transient captures into the normal texture budget.
        while (size_t(std::bit_ceil((tex.width + sampleStep - 1) / sampleStep)) *
               std::bit_ceil((tex.height + sampleStep - 1) / sampleStep) *
               sizeof(uint32_t) > kDecodedTextureBudget)
            sampleStep *= 2;
    }
    const unsigned width = (tex.width + sampleStep - 1) / sampleStep;
    const unsigned height = (tex.height + sampleStep - 1) / sampleStep;
    const unsigned stride = std::max(4u, std::bit_ceil(width));
    const unsigned rows = std::bit_ceil(height);
    const size_t outputWords = size_t(stride) * rows;
    const size_t outputBytes = outputWords * sizeof(uint32_t);
    auto key = MakeDecodedKey(tex, palette);
    key.rgbThreshold = rgbThreshold;
    key.sampleStep = sampleStep;
    const auto budget = DecodedTextureBudget();
    if (decodedTextureBytes > budget) {
#if defined(MKW_PSP_RUNTIME)
        PspGx::FlushDrawBatch();
#endif
        for (auto& entry : decodedTextures) ClearDecodedTexture(entry);
    }
    for (auto& entry : decodedTextures) {
        if (!SameKey(entry.key, key)) continue;
#if defined(MKW_PSP_QA_PERF)
        if (!entry.valid && entry.sampleStep == sampleStep)
            RevalidateEncodedSnapshot(entry, tex.source, bytes, palette);
#endif
        if (entry.valid) {
            entry.lastUse = ++decodedTextureClock;
            PSP_TEXTURE_CACHE_HIT();
            BindDecodedTexture(entry.pixels, entry.width, entry.height, entry.stride,
                               entry.rows, entry.sampleStep, tex);
            return;
        }
    }
    PSP_TEXTURE_CACHE_MISS();
#if defined(MKW_PSP_QA_PERF)
    static const bool traceMenuAtlas = [] {
        auto* marker = std::fopen("qa-trace-menu-atlas", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    if (traceMenuAtlas && ValidateMenuAtlas()) {
        static std::array<const uint8_t*, 64> reported{};
        const auto slot = std::find_if(reported.begin(), reported.end(), [&](const auto* source) {
            return !source || source == tex.source;
        });
        if (slot != reported.end() && !*slot) {
            *slot = tex.source;
            char line[224];
            std::snprintf(line, sizeof(line),
                "[psp menu atlas] frame=%d fmt=%x size=%ux%u step=%u raw=%zu decoded=%zu snapshots=%zu\n",
                g_gxFrameCount, tex.format, tex.width, tex.height, sampleStep,
                bytes + palette.count * 2u, outputBytes, encodedSnapshotBytes);
            std::fputs(line, stderr);
        }
    }
#endif
    // A queued draw can still reference an atlas entry or the scratch
    // buffer. Complete the list before replacing any decoded pixels.
#if defined(MKW_PSP_RUNTIME)
    PspGx::FlushDrawBatch();
#endif

    // Keep a small decoded-atlas working set. Larger textures use the
    // existing reusable scratch buffer so this cache stays within budget.
    DecodedTexture* cached = nullptr;
    if (outputBytes <= budget) {
        for (auto& entry : decodedTextures) {
            if (!entry.pixels.capacity()) { cached = &entry; break; }
            if (!cached || entry.lastUse < cached->lastUse) cached = &entry;
        }
    }
    std::vector<uint32_t>* destination = &pixels;
    if (cached) {
        ClearDecodedTexture(*cached);
        while (decodedTextureBytes + outputBytes > budget) {
            DecodedTexture* oldest = nullptr;
            for (auto& entry : decodedTextures)
                if (&entry != cached && entry.pixels.capacity() &&
                    (!oldest || entry.lastUse < oldest->lastUse)) oldest = &entry;
            if (!oldest) break;
            ClearDecodedTexture(*oldest);
        }
        if (decodedTextureBytes + outputBytes <= budget) {
            try {
                cached->pixels.resize(outputWords);
                const size_t capacityBytes = cached->pixels.capacity() * sizeof(uint32_t);
                if (decodedTextureBytes + capacityBytes <= budget) {
                    decodedTextureBytes += capacityBytes;
                    PSP_TEXTURE_CACHE_BYTES(decodedTextureBytes);
                    destination = &cached->pixels;
                } else {
                    std::vector<uint32_t>().swap(cached->pixels);
                    cached->valid = false;
                    cached->lastUse = 0;
                    cached = nullptr;
                }
            } catch (const std::bad_alloc&) {
                ClearDecodedTexture(*cached);
                cached = nullptr;
            }
        } else {
            cached = nullptr;
        }
    }
    try {
        destination->resize(outputWords);
    } catch (const std::bad_alloc&) {
#if defined(MKW_PSP_QA_PERF)
        static int lastFailureFrame = -1;
        if (lastFailureFrame != g_gxFrameCount) {
            lastFailureFrame = g_gxFrameCount;
            char line[192];
            std::snprintf(line, sizeof(line),
                          "[psp texture allocation] frame=%d map=%u format=%x size=%ux%u "
                          "step=%u bytes=%zu capacity=%zu\n",
                          g_gxFrameCount, selectedMap, tex.format, tex.width, tex.height,
                          sampleStep, outputBytes, destination->capacity() * sizeof(uint32_t));
            std::fputs(line, stderr);
        }
#endif
        if (cached) ClearDecodedTexture(*cached);
        PspGx::BindTexture({});
        return;
    }
    bool decoded = false;
    {
        PSP_TIME_SCOPE(decode);
        decoded = PspGx::DecodeTexture(tex.format, tex.width, tex.height, {tex.source, bytes},
                                       *destination, stride,
                                       {palette.source, palette.count * 2u}, palette.format,
                                       sampleStep);
    }
    if (!decoded) {
#if defined(MKW_PSP_QA_PERF)
        traceResult("decoder rejected texture");
#endif
        if (cached) ClearDecodedTexture(*cached);
        return;
    }
    if (rgbThreshold != kNoTextureThreshold) {
        const auto threshold = [rgbThreshold](uint32_t pixel, unsigned shift) {
            const int sample = (pixel >> shift) & 255u;
            const int cutoff = (rgbThreshold >> shift) & 255u;
            return uint32_t(std::clamp(2 * (sample - cutoff), 0, 255)) << shift;
        };
        for (unsigned y = 0; y < height; ++y) {
            auto* row = destination->data() + y * stride;
            for (unsigned x = 0; x < width; ++x) {
                const uint32_t pixel = row[x];
                row[x] = (pixel & 0xff000000u) | threshold(pixel, 0) |
                         threshold(pixel, 8) | threshold(pixel, 16);
            }
        }
    }
    ExtendTextureEdges(*destination, width, height, stride, rows);
    // Decoded entries are immutable until evicted or invalidated. Publish
    // freshly written pixels here so cache hits only need to bind the view.
#if defined(MKW_PSP_RUNTIME)
    sceKernelDcacheWritebackRange(destination->data(), outputBytes);
#endif
    if (cached) {
        cached->key = key;
        cached->width = width;
        cached->height = height;
        cached->stride = stride;
        cached->rows = rows;
        cached->sampleStep = sampleStep;
        cached->lastUse = ++decodedTextureClock;
        cached->valid = true;
#if defined(MKW_PSP_QA_PERF)
        SaveEncodedSnapshot(*cached, tex.source, bytes, palette);
#endif
    }
    BindDecodedTexture(*destination, width, height, stride, rows, sampleStep, tex);
}

bool PspGx::TrimDecodedTextureCache()
{
    if (!decodedTextureBytes && !pixels.capacity()) return false;
#if defined(MKW_PSP_RUNTIME)
    PspGx::FlushDrawBatch();
#endif
    PspGx::BindTexture({});
    for (auto& entry : decodedTextures) ClearDecodedTexture(entry);
    std::vector<uint32_t>().swap(pixels);
    dirty = true;
    PSP_TEXTURE_CACHE_BYTES(0);
    return true;
}

void PspGx::ClearDecodedTextureCache()
{
    TrimDecodedTextureCache();
    bound = {};
    selectedMap = 0;
    boundThreshold = kNoTextureThreshold;
    dirty = false;
}

extern "C" void GXDestroyTexObj(GXTexObj* object) { *object = {}; }
extern "C" void GXDestroyTlutObj(GXTlutObj* object) { *object = {}; }
