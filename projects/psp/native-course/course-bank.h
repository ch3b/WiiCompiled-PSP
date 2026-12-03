#pragma once

#include "course-format.h"
#include "kart-bank.h"

#include <algorithm>
#include <array>
#include <numeric>

namespace PspCourseBank {

inline constexpr uint32_t MaxBytes = 12 * 1024 * 1024;
inline constexpr uint32_t MaxTextures = 128;
inline constexpr uint32_t MaxBatches = 4096;
inline constexpr unsigned MaxRacers = 12;
inline constexpr uint16_t NoParcelBatch = UINT16_MAX;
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

struct RacerPair {
    uint8_t driver, vehicle;
};

// Apply the same material ordering while retaining the original index for
// each model batch. Use the caller's output as the permutation scratch space.
inline void SortModelBatches(std::span<CourseBatch> models, std::span<uint16_t> order)
{
    std::iota(order.begin(), order.end(), uint16_t{0});
    std::sort(order.begin(), order.end(), [&](auto a, auto b) {
        return (models[a].material & ~CourseBatchKartStrip) <
               (models[b].material & ~CourseBatchKartStrip);
    });
    constexpr uint16_t Visited = 0x8000;
    static_assert(MaxBatches < Visited);
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] & Visited) continue;
        const auto first = models[i];
        auto at = i;
        while (order[at] != i) {
            const auto next = order[at];
            models[at] = models[next];
            order[at] |= Visited;
            at = next;
        }
        models[at] = first;
        order[at] |= Visited;
    }
    for (auto& value : order) value &= uint16_t(~Visited);
}

// Link the scenario field into WCTRACK6. Slot zero is scenery, and each model
// slot is its scenario index plus one. Copy the parcels directly into the
// retained renderer buffer. Optional parcelBatches follows the assembled draw
// order and identifies the batch's original index in its model parcel.
template <class Storage>
Loaded Load(Storage& storage, std::span<const RacerPair> field, const char* coursePath = "course.psp",
            std::span<uint16_t> parcelBatches = {})
{
    if (field.empty() || field.size() > MaxRacers) return {};
    PspKartBank::Bank bank;
    if (!bank.Load()) return {};
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> course(std::fopen(coursePath, "rb"), &std::fclose);
    if (!course || std::fseek(course.get(), 0, SEEK_END)) return {};
    const auto size = std::ftell(course.get());
    if (size <= 0 || size > long(MaxBytes)) return {};
    std::array<Part, MaxRacers + 1> partStorage{};
    const auto parts = std::span(partStorage).first(field.size() + 1);
    parts.front() = {course.get(), 0, uint32_t(size)};
    for (unsigned i = 0; i < field.size(); ++i) {
        const auto* entry = bank.Find(field[i].driver, field[i].vehicle);
        if (!entry) return {};
        parts[i + 1] = {bank.File(), entry->offset, entry->bytes};
    }

    uint32_t textureCount = 0, batchCount = 0, triangles = 0;
    for (auto& part : parts) {
        if (!part.ReadHeader()) return {};
        textureCount += part.header.textureCount;
        batchCount += part.header.batchCount;
        triangles += part.header.triangles;
    }
    if (textureCount > MaxTextures || batchCount > MaxBatches ||
        (!parcelBatches.empty() && parcelBatches.size() < batchCount)) return {};
    if (!parcelBatches.empty()) parcelBatches = parcelBatches.first(batchCount);
    const uint32_t batchesAt = sizeof(CourseHeader) + textureCount * sizeof(CourseTexture);
    const uint32_t rosterAt = batchesAt + batchCount * sizeof(CourseBatch);
    const uint32_t slotsAt = rosterAt + 1 + 2 * field.size();
    const uint32_t dataAt = Align16(slotsAt + batchCount);
    // Allow the largest parcel in every slot without growing the aligned
    // allocation after the physics arena and menu have used the heap.
    const auto alignmentBudget = std::max<size_t>(64, 32 + 16 * field.size());
    const auto reserve = uint64_t(size) + field.size() * uint64_t(bank.Largest()) +
                         MaxBatches + alignmentBudget;
    if (reserve > MaxBytes) return {};
    auto* payload = storage.Reserve(size_t(reserve));
    if (!payload) return {};
    auto* textures = reinterpret_cast<CourseTexture*>(payload + sizeof(CourseHeader));
    auto* batches = reinterpret_cast<CourseBatch*>(payload + batchesAt);
    uint32_t dataDst = dataAt, textureBase = 0, batchBase = 0;
    std::array<uint32_t, MaxRacers> modelTextureEnds{};
    std::array<uint32_t, MaxRacers> modelBatchEnds{};
    const auto sceneryCount = parts[0].header.batchCount;
    for (unsigned i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        dataDst = Align16(dataDst);
        if (dataDst + part.bytes - part.dataAt > reserve ||
            !part.Copy(payload, dataDst, textures + textureBase, batches + batchBase, textureBase, i != 0))
            return {};
        dataDst += part.bytes - part.dataAt;
        textureBase += part.header.textureCount;
        batchBase += part.header.batchCount;
        if (i) {
            modelTextureEnds[i - 1] = textureBase;
            modelBatchEnds[i - 1] = batchBase - sceneryCount;
        }
    }

    // Match the cooker: model materials follow the opaque scenery and sit
    // ahead of the trailing blended terrain batches.
    auto* sceneryEnd = batches + sceneryCount;
    auto* modelsAt = std::find_if(batches, sceneryEnd, [](auto& batch) { return (batch.material & (Blend | Sky)) == Blend; });
    const auto modelCount = batchCount - sceneryCount;
    if (parcelBatches.empty()) {
        std::sort(sceneryEnd, batches + batchCount, [](const auto& a, const auto& b) {
            return (a.material & ~CourseBatchKartStrip) < (b.material & ~CourseBatchKartStrip);
        });
    } else {
        std::fill_n(parcelBatches.begin(), sceneryCount, NoParcelBatch);
        const auto sources = parcelBatches.subspan(sceneryCount);
        SortModelBatches(std::span(sceneryEnd, modelCount), sources);
        for (auto& source : sources) {
            const auto owner = std::upper_bound(modelBatchEnds.begin(), modelBatchEnds.begin() + field.size(), source);
            if (owner != modelBatchEnds.begin()) source -= owner[-1];
        }
        std::rotate(parcelBatches.begin() + (modelsAt - batches),
                    parcelBatches.begin() + sceneryCount, parcelBatches.end());
    }
    std::rotate(modelsAt, sceneryEnd, batches + batchCount);

    auto* roster = payload + rosterAt;
    roster[0] = uint8_t(field.size());
    for (unsigned i = 0; i < field.size(); ++i) {
        roster[1 + 2 * i] = field[i].driver;
        roster[2 + 2 * i] = field[i].vehicle;
    }
    auto* slots = payload + slotsAt;
    std::fill_n(slots, batchCount, uint8_t{0});
    for (auto* batch = modelsAt; batch < modelsAt + modelCount; ++batch) {
        const auto owner = std::upper_bound(modelTextureEnds.begin(), modelTextureEnds.begin() + field.size(),
                                            batch->material & 0xffff);
        slots[batch - batches] = uint8_t(owner - modelTextureEnds.begin() + 1);
    }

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

template <class Storage>
Loaded Load(Storage& storage, unsigned driver, unsigned vehicle, const char* coursePath = "course.psp",
            std::span<uint16_t> parcelBatches = {})
{
    if (driver >= PspKartBank::DriverCount || vehicle >= PspKartBank::VehicleCount) return {};
    const RacerPair field[] = {
        {uint8_t(driver), uint8_t(vehicle)},
        {uint8_t(driver == 0 ? 7 : 0), 1},
    };
    return Load(storage, std::span<const RacerPair>(field), coursePath, parcelBatches);
}

} // namespace PspCourseBank
