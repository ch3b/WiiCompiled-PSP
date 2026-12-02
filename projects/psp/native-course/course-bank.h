#pragma once

#include "course-format.h"
#include "kart-bank.h"

#include <algorithm>
#include <array>

namespace PspCourseBank {

inline constexpr uint32_t MaxBytes = 12 * 1024 * 1024;
inline constexpr uint32_t MaxTextures = 128;
inline constexpr uint32_t MaxBatches = 4096;
inline constexpr uint32_t Kart = 1u << 20; // Batch material bit 16 + KART.
inline constexpr uint32_t Sky = 1u << 16;
inline constexpr uint32_t Blend = 1u << 18;

constexpr uint32_t Align16(uint32_t offset) { return (offset + 15) & ~15u; }

[[nodiscard]] inline bool Read(std::FILE* file, uint32_t offset, void* output, size_t bytes)
{
    return !std::fseek(file, long(offset), SEEK_SET) && std::fread(output, 1, bytes, file) == bytes;
}

struct Part {
    std::FILE* file;
    uint32_t offset, bytes;
    CourseHeader header{};
    uint32_t dataAt = 0;

    bool ReadHeader()
    {
        if (bytes < sizeof(header) || bytes > MaxBytes ||
            !Read(file, offset, &header, sizeof(header)) ||
            std::memcmp(header.version, "WCTRACK5", 8) || header.reserved || header.bytes != bytes ||
            !header.textureCount || header.textureCount > MaxTextures ||
            !header.batchCount || header.batchCount > MaxBatches)
            return false;
        dataAt = Align16(sizeof(header) + header.textureCount * sizeof(CourseTexture) +
                         header.batchCount * sizeof(CourseBatch));
        return dataAt < bytes;
    }

    bool Copy(uint8_t* payload, uint32_t dataDst, CourseTexture* textures, CourseBatch* batches,
              uint32_t textureBase, bool kart) const
    {
        const auto textureAt = offset + sizeof(header);
        const auto textureBytes = header.textureCount * sizeof(*textures);
        if (!Read(file, textureAt, textures, textureBytes) ||
            !Read(file, textureAt + textureBytes, batches, header.batchCount * sizeof(*batches)) ||
            !Read(file, offset + dataAt, payload + dataDst, bytes - dataAt))
            return false;

        for (auto& texture : std::span(textures, header.textureCount)) {
            if (texture.offset < dataAt || texture.offset >= bytes) return false;
            texture.offset = dataDst + (texture.offset - dataAt);
        }
        for (auto& batch : std::span(batches, header.batchCount)) {
            if (bool(batch.material & Kart) != kart || (batch.material & 0xffff) >= header.textureCount ||
                batch.vertices < dataAt || batch.vertices >= bytes ||
                batch.indices < dataAt || batch.indices >= bytes)
                return false;
            batch.vertices = dataDst + (batch.vertices - dataAt);
            batch.indices = dataDst + (batch.indices - dataAt);
            batch.material += textureBase;
        }
        return true;
    }
};

struct Loaded {
    uint8_t* payload = nullptr;
    uint32_t size = 0;
};

// Link just the selected driver and rival into the renderer's existing WCTRACK6
// layout. The source parcels and scenery never need separate RAM copies.
template <class Storage>
Loaded Load(Storage& storage, unsigned driver, unsigned vehicle)
{
    PspKartBank::Bank bank;
    if (!bank.Load()) return {};
    const unsigned rival = driver == 0 ? 7 : 0;
    const auto* playerEntry = bank.Find(driver, vehicle);
    const auto* rivalEntry = bank.Find(rival, 1);
    if (!playerEntry || !rivalEntry) return {};
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> course(std::fopen("course.psp", "rb"), &std::fclose);
    if (!course || std::fseek(course.get(), 0, SEEK_END)) return {};
    const auto size = std::ftell(course.get());
    if (size <= 0 || size > long(MaxBytes)) return {};
    std::array<Part, 3> parts{{
        {course.get(), 0, uint32_t(size)},
        {bank.File(), playerEntry->offset, playerEntry->bytes},
        {bank.File(), rivalEntry->offset, rivalEntry->bytes},
    }};
    uint32_t textureCount = 0, batchCount = 0, triangles = 0;
    for (auto& part : parts) {
        if (!part.ReadHeader()) return {};
        textureCount += part.header.textureCount;
        batchCount += part.header.batchCount;
        triangles += part.header.triangles;
    }
    if (textureCount > MaxTextures || batchCount > MaxBatches) return {};
    const uint32_t batchesAt = sizeof(CourseHeader) + textureCount * sizeof(CourseTexture);
    const uint32_t rosterAt = batchesAt + batchCount * sizeof(CourseBatch);
    const uint32_t dataAt = Align16(rosterAt + 5 + batchCount);
    // Reserve for the largest two parcels on first launch so even a switch to
    // a larger pair cannot require a contiguous allocation after a menu visit.
    const auto reserve = size + 2 * bank.Largest() + MaxBatches + 64;
    if (reserve > MaxBytes) return {};
    auto* payload = storage.Reserve(reserve);
    if (!payload) return {};
    auto* textures = reinterpret_cast<CourseTexture*>(payload + sizeof(CourseHeader));
    auto* batches = reinterpret_cast<CourseBatch*>(payload + batchesAt);
    uint32_t dataDst = dataAt, textureBase = 0, batchBase = 0;
    for (unsigned i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        dataDst = Align16(dataDst);
        if (dataDst + part.bytes - part.dataAt > reserve ||
            !part.Copy(payload, dataDst, textures + textureBase, batches + batchBase, textureBase, i != 0))
            return {};
        dataDst += part.bytes - part.dataAt;
        textureBase += part.header.textureCount;
        batchBase += part.header.batchCount;
    }

    // Match the cooker: model materials follow the opaque scenery and sit
    // ahead of the trailing blended terrain batches.
    auto* sceneryEnd = batches + parts[0].header.batchCount;
    auto* modelsAt = std::find_if(batches, sceneryEnd, [](auto& batch) { return (batch.material & (Blend | Sky)) == Blend; });
    const auto modelCount = batchCount - parts[0].header.batchCount;
    std::sort(sceneryEnd, batches + batchCount, [](const auto& a, const auto& b) {
        return a.material < b.material;
    });
    std::rotate(modelsAt, sceneryEnd, batches + batchCount);

    auto* roster = payload + rosterAt;
    roster[0] = 2;
    roster[1] = uint8_t(driver);
    roster[2] = uint8_t(vehicle);
    roster[3] = uint8_t(rival);
    roster[4] = 1;
    std::fill_n(roster + 5, batchCount, uint8_t{0});
    const auto rivalTexture = parts[0].header.textureCount + parts[1].header.textureCount;
    for (auto* batch = modelsAt; batch < modelsAt + modelCount; ++batch)
        roster[5 + (batch - batches)] = (batch->material & 0xffff) < rivalTexture ? 1 : 2;

    auto header = parts[0].header;
    std::memcpy(header.version, "WCTRACK6", 8);
    header.bytes = dataDst;
    header.textureCount = textureCount;
    header.batchCount = batchCount;
    header.triangles = triangles;
    header.reserved = rosterAt;
    std::memcpy(payload, &header, sizeof(header));
    return {payload, dataDst};
}

} // namespace PspCourseBank
