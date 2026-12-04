#pragma once

#include "course-bank.h"

#include <bit>
#include <cmath>
#include <tuple>
#include <vector>

namespace PspCourseBank::Indexed {

struct IndexHeader {
    char magic[8];
    uint32_t partCount, chunkCount, chunkAt, tablesAt;
};
struct IndexedPart {
    uint8_t driver, vehicle;
    uint16_t reserved;
    uint32_t tableAt, bytes, unused;
};
struct Chunk { uint32_t source, offset, bytes; };

struct Workspace {
    std::vector<IndexedPart> parts;
    std::vector<Chunk> chunks;
    std::vector<uint32_t> destinations, reads;
};

static_assert(sizeof(IndexHeader) == 24 && sizeof(IndexedPart) == 16 && sizeof(Chunk) == 12);
using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;

constexpr uint32_t RoadTexture = 1u << 8;
constexpr uint32_t TextureScroll = 1u << 9;
constexpr uint32_t TextureSpecular = 1u << 10;
constexpr uint32_t MaxScrollFrames = 4096;
constexpr unsigned VertexBytes = 24;
constexpr unsigned NormalBytes = 3 * sizeof(float);
constexpr unsigned ProjectionBytes = 5 * sizeof(float);

inline bool IsUnitVector(const float* vector)
{
    const float length = vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2];
    return length >= .999f && length <= 1.001f;
}

inline unsigned TextureStorageBytes(const CourseTexture& texture)
{
    const unsigned width = texture.width, height = texture.height;
    const unsigned mips = (texture.flags >> 1) & 3u;
    if (!std::has_single_bit(width) || !std::has_single_bit(height) ||
        std::max(width, height) > 512 || (std::min(width, height) >> mips) < 8 ||
        (texture.flags & ~(TextureSpecular | TextureScroll | RoadTexture | 7u))) return 0;
    unsigned bytes = 0;
    for (unsigned level = 0; level <= mips; ++level)
        bytes += (width >> level) * (height >> level) * 2;
    return bytes;
}

inline bool FileSize(std::FILE* file, uint32_t& size)
{
    if (!file || std::fseek(file, 0, SEEK_END)) return false;
    const auto bytes = std::ftell(file);
    if (bytes < 0 || uint64_t(bytes) > UINT32_MAX) return false;
    size = uint32_t(bytes);
    return true;
}

struct SelectedPart {
    CourseHeader header{};
    uint32_t tablesAt = 0;
};

inline bool ReadPart(std::FILE* file, const IndexedPart& entry, uint32_t tablesAt,
                     uint32_t fileSize, SelectedPart& part)
{
    if (entry.reserved || entry.unused || entry.tableAt < tablesAt || entry.tableAt > fileSize ||
        entry.bytes < sizeof(CourseHeader) || entry.bytes > fileSize - entry.tableAt ||
        !Read(file, entry.tableAt, &part.header, sizeof(part.header)))
        return false;
    const auto& header = part.header;
    if (std::memcmp(header.version, "WCTRACK5", 8) || header.reserved ||
        !header.textureCount || header.textureCount > MaxTextures ||
        !header.batchCount || header.batchCount > MaxBatches ||
        entry.bytes != sizeof(header) + header.textureCount * sizeof(CourseTexture) +
                       header.batchCount * sizeof(CourseBatch))
        return false;
    part.tablesAt = entry.tableAt + sizeof(header);
    return true;
}

template <class Storage>
Loaded Load(Storage& storage, std::span<const RacerPair> field, size_t capacity,
            const char* indexPath, const char* coursePath, const char* bankPath,
            std::span<uint16_t> parcelBatches = {})
{
    if (field.empty() || field.size() > MaxRacers) return {};
    const File input(std::fopen(indexPath, "rb"), &std::fclose);
    const File course(std::fopen(coursePath, "rb"), &std::fclose);
    const File bank(std::fopen(bankPath, "rb"), &std::fclose);
    std::FILE* files[] = {course.get(), bank.get()};
    uint32_t indexBytes = 0, sourceBytes[2]{};
    IndexHeader idx{};
    if (!FileSize(input.get(), indexBytes) || !FileSize(files[0], sourceBytes[0]) ||
        !FileSize(files[1], sourceBytes[1]) || !Read(input.get(), 0, &idx, sizeof(idx)) ||
        std::memcmp(idx.magic, "WCFIELD1", 8) || !idx.partCount ||
        idx.partCount > 1 + PspKartBank::MaxEntries || !idx.chunkCount ||
        idx.chunkCount > 8192 || idx.chunkAt != sizeof(idx) + idx.partCount * sizeof(IndexedPart) ||
        idx.tablesAt != idx.chunkAt + idx.chunkCount * sizeof(Chunk) || idx.tablesAt >= indexBytes)
        return {};
    if (!capacity || capacity > MaxBytes) return {};
    Workspace workspace;
    auto& [parts, chunks, destinations, reads] = workspace;
    parts.resize(idx.partCount);
    chunks.resize(idx.chunkCount);
    if (!Read(input.get(), sizeof(idx), parts.data(), parts.size() * sizeof(IndexedPart)) ||
        !Read(input.get(), idx.chunkAt, chunks.data(), chunks.size() * sizeof(Chunk)))
        return {};

    // Read the selected headers first so the tables can go straight into
    // the renderer's retained allocation.
    std::array<SelectedPart, MaxRacers + 1> partStorage{};
    const auto selected = std::span(partStorage).first(1 + field.size());
    uint32_t textureCount = 0, batchCount = 0, triangles = 0;
    for (size_t slot = 0; slot < selected.size(); ++slot) {
        const auto racer = slot ? field[slot - 1] : RacerPair{255, 255};
        const auto entry = std::find_if(parts.begin(), parts.end(), [&](const auto& member) {
            return member.driver == racer.driver && member.vehicle == racer.vehicle;
        });
        auto& part = selected[slot];
        if (entry == parts.end() || !ReadPart(input.get(), *entry, idx.tablesAt, indexBytes, part))
            return {};
        textureCount += part.header.textureCount;
        batchCount += part.header.batchCount;
        triangles += part.header.triangles;
    }
    CourseHeader sourceHeader{};
    if (!Read(course.get(), 0, &sourceHeader, sizeof(sourceHeader)) ||
        sourceHeader.bytes != sourceBytes[0] ||
        std::memcmp(&sourceHeader, &selected.front().header, sizeof(sourceHeader)))
        return {};
    if (textureCount > MaxTextures || batchCount > MaxBatches ||
        (!parcelBatches.empty() && parcelBatches.size() < batchCount)) return {};
    if (!parcelBatches.empty()) parcelBatches = parcelBatches.first(batchCount);
    const uint32_t texturesAt = sizeof(CourseHeader);
    const uint32_t batchesAt = texturesAt + textureCount * sizeof(CourseTexture);
    const uint32_t rosterAt = batchesAt + batchCount * sizeof(CourseBatch);
    const uint32_t slotsAt = rosterAt + 1 + 2 * field.size();
    uint32_t used = slotsAt + batchCount;
    if (capacity < used) return {};

    std::vector<CourseTexture> stagedTextures(textureCount);
    std::vector<CourseBatch> stagedBatches(batchCount);
    auto textures = std::span(stagedTextures);
    auto batches = std::span(stagedBatches);
    const auto sceneCount = selected.front().header.batchCount;
    std::array<uint32_t, MaxRacers> textureEnds{}, batchEnds{};
    uint32_t textureBase = 0, batchBase = 0;
    reads.clear();
    destinations.assign(chunks.size(), UINT32_MAX);
    for (size_t slot = 0; slot < selected.size(); ++slot) {
        const auto& part = selected[slot];
        const auto partTextures = textures.subspan(textureBase, part.header.textureCount);
        const auto partBatches = batches.subspan(batchBase, part.header.batchCount);
        if (!Read(input.get(), part.tablesAt, partTextures.data(), partTextures.size_bytes()) ||
            !Read(input.get(), part.tablesAt + partTextures.size_bytes(),
                  partBatches.data(), partBatches.size_bytes())) return {};
        for (const auto& texture : partTextures) {
            const auto bytes = TextureStorageBytes(texture);
            if (!bytes || texture.offset >= chunks.size()) return {};
            const auto extent = chunks[texture.offset].bytes;
            if (texture.flags & TextureSpecular) {
                if ((texture.flags & (TextureScroll | RoadTexture)) || extent != bytes + ProjectionBytes) return {};
            } else if (texture.flags & TextureScroll) {
                if (extent < bytes + sizeof(uint32_t) + 2 * sizeof(float) ||
                    extent > bytes + sizeof(uint32_t) + 2 * sizeof(float) * MaxScrollFrames) return {};
            } else if (extent != bytes) {
                return {};
            }
            destinations[texture.offset] = 0;
        }
        for (auto& batch : partBatches) {
            const bool strip = CourseIsKartStrip(batch.material);
            if (batch.vertices >= chunks.size() || batch.indices >= chunks.size() ||
                (batch.material & 0xffff) >= partTextures.size() ||
                bool(batch.material & Kart) != bool(slot) ||
                batch.count < 3 || batch.count > UINT16_MAX || (!strip && batch.count % 3) ||
                (strip && (!slot || (batch.material & Blend))) ||
                chunks[batch.indices].bytes != sizeof(uint16_t) * batch.count)
                return {};
            const auto vertexBytes = chunks[batch.vertices].bytes;
            const bool projected = partTextures[batch.material & 0xffff].flags & TextureSpecular;
            const auto stride = VertexBytes + (projected ? NormalBytes : 0);
            if (!vertexBytes || vertexBytes % stride || vertexBytes / stride > UINT16_MAX + 1u) return {};
            destinations[batch.vertices] = destinations[batch.indices] = 0;
            batch.material += textureBase;
        }
        textureBase += partTextures.size();
        batchBase += partBatches.size();
        if (slot) {
            textureEnds[slot - 1] = textureBase;
            batchEnds[slot - 1] = batchBase - sceneCount;
        }
    }
    for (uint32_t i = 0; i < destinations.size(); ++i)
        if (!destinations[i]) reads.push_back(i);
    std::sort(reads.begin(), reads.end(), [&](auto a, auto b) {
        return std::tie(chunks[a].source, chunks[a].offset) < std::tie(chunks[b].source, chunks[b].offset);
    });
    for (auto id : reads) {
        const auto& chunk = chunks[id];
        if (chunk.source >= 2 || chunk.offset > sourceBytes[chunk.source] ||
            !chunk.bytes || chunk.bytes > sourceBytes[chunk.source] - chunk.offset) return {};
        used = Align16(used);
        if (used > capacity || chunk.bytes > capacity - used) return {};
        destinations[id] = used;
        used += chunk.bytes;
    }

    // The compact layout is now validated and sized for this exact field.
    // Copy validated metadata into the final allocation and release its scratch.
    auto* output = storage.Reserve(used);
    if (!output) return {};
    std::memcpy(output + texturesAt, textures.data(), textures.size_bytes());
    std::memcpy(output + batchesAt, batches.data(), batches.size_bytes());
    textures = {reinterpret_cast<CourseTexture*>(output + texturesAt), textureCount};
    batches = {reinterpret_cast<CourseBatch*>(output + batchesAt), batchCount};
    std::vector<CourseTexture>{}.swap(stagedTextures);
    std::vector<CourseBatch>{}.swap(stagedBatches);

    // Clear alignment bytes skipped by coalesced source reads.
    uint32_t previousEnd = slotsAt + batchCount;
    for (auto id : reads) {
        std::fill(output + previousEnd, output + destinations[id], uint8_t{0});
        previousEnd = destinations[id] + chunks[id].bytes;
    }
    for (size_t i = 0; i < reads.size();) {
        const auto first = reads[i++];
        const auto& from = chunks[first];
        const auto dst = destinations[first];
        uint32_t extent = from.bytes;
        // Extend only across adjacent source and destination ranges whose
        // intervening bytes are alignment padding in both layouts.
        while (i < reads.size()) {
            const auto next = reads[i];
            const auto& then = chunks[next];
            const auto delta = destinations[next] - dst;
            if (then.source != from.source || then.offset < from.offset ||
                then.offset - from.offset != delta || delta < extent || delta - extent > 15) break;
            extent = delta + then.bytes;
            ++i;
        }
        if (!Read(files[from.source], from.offset, output + dst, extent)) return {};
    }
    for (auto& texture : textures) {
        const auto extent = chunks[texture.offset].bytes;
        texture.offset = destinations[texture.offset];
        if (texture.flags & TextureSpecular) {
            std::array<float, 5> projection;
            std::memcpy(projection.data(), output + texture.offset + TextureStorageBytes(texture), ProjectionBytes);
            if (!IsUnitVector(projection.data()) || !std::isfinite(projection[3]) || !std::isfinite(projection[4]))
                return {};
        }
        if (!(texture.flags & TextureScroll)) continue;
        const auto pixels = TextureStorageBytes(texture);
        const auto* scroll = output + texture.offset + pixels;
        uint32_t count;
        std::memcpy(&count, scroll, sizeof(count));
        if (!count || count > MaxScrollFrames || extent != pixels + sizeof(count) + 2 * sizeof(float) * count)
            return {};
        for (uint32_t i = 0; i < 2 * count; ++i) {
            float coordinate;
            std::memcpy(&coordinate, scroll + sizeof(count) + i * sizeof(coordinate), sizeof(coordinate));
            if (!std::isfinite(coordinate)) return {};
        }
    }
    for (auto& batch : batches) {
        const bool projected = textures[batch.material & 0xffff].flags & TextureSpecular;
        const auto stride = VertexBytes + (projected ? NormalBytes : 0);
        const auto count = chunks[batch.vertices].bytes / stride;
        const auto* begin = reinterpret_cast<const uint16_t*>(output + destinations[batch.indices]);
        if (std::any_of(begin, begin + batch.count, [count](uint16_t index) { return index >= count; }))
            return {};
        if (projected) {
            if (unsigned(*std::max_element(begin, begin + batch.count)) + 1 != count) return {};
            const auto* normals = output + destinations[batch.vertices] + count * VertexBytes;
            for (unsigned i = 0; i < count; ++i) {
                std::array<float, 3> normal;
                std::memcpy(normal.data(), normals + i * NormalBytes, NormalBytes);
                if (!IsUnitVector(normal.data())) return {};
            }
        }
        batch.vertices = destinations[batch.vertices];
        batch.indices = destinations[batch.indices];
    }

    const auto scenery = batches.first(sceneCount);
    const auto models = batches.subspan(sceneCount);
    const auto modelStart = std::find_if(scenery.begin(), scenery.end(), [](const auto& row) {
        return (row.material & (Blend | Sky)) == Blend;
    });
    if (parcelBatches.empty()) {
        std::sort(models.begin(), models.end(), [](const auto& a, const auto& b) {
            return CourseDrawMaterial(a.material) < CourseDrawMaterial(b.material);
        });
    } else {
        std::fill_n(parcelBatches.begin(), sceneCount, NoParcelBatch);
        const auto sources = parcelBatches.subspan(sceneCount);
        SortModelBatches(models, sources);
        for (auto& source : sources) {
            const auto owner = std::upper_bound(batchEnds.begin(), batchEnds.begin() + field.size(), source);
            if (owner != batchEnds.begin()) source -= owner[-1];
        }
        std::rotate(parcelBatches.begin() + (modelStart - scenery.begin()),
                    parcelBatches.begin() + sceneCount, parcelBatches.end());
    }
    std::rotate(modelStart, models.begin(), batches.end());

    output[rosterAt] = uint8_t(field.size());
    for (size_t i = 0; i < field.size(); ++i) {
        output[rosterAt + 1 + 2 * i] = field[i].driver;
        output[rosterAt + 2 + 2 * i] = field[i].vehicle;
    }
    auto* slots = output + slotsAt;
    std::fill_n(slots, batchCount, uint8_t{0});
    for (auto batch = modelStart; batch < modelStart + models.size(); ++batch) {
        const auto owner = std::upper_bound(textureEnds.begin(), textureEnds.begin() + field.size(),
                                            batch->material & 0xffff);
        slots[batch - batches.begin()] = uint8_t(owner - textureEnds.begin() + 1);
    }
    auto header = selected.front().header;
    std::memcpy(header.version, "WCTRACK6", 8);
    header.bytes = used;
    header.textureCount = textureCount;
    header.batchCount = batchCount;
    header.triangles = triangles;
    header.reserved = rosterAt;
    std::memcpy(output, &header, sizeof(header));
    return {output, used};
}
} // namespace PspCourseBank::Indexed
