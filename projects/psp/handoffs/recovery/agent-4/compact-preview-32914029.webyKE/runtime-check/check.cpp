#include "course-bank-index.h"
#include "native-boot.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace PspCourseBank;

struct Storage {
    std::vector<uint8_t> bytes;
    uint8_t* Reserve(size_t count)
    {
        if (bytes.size() < count) bytes.resize(count);
        return bytes.data();
    }
};

template<class Row>
auto At(const uint8_t* source, size_t offset)
{
    return reinterpret_cast<const Row*>(source + offset);
}

size_t TextureBytes(const uint8_t* parcel, const CourseTexture& texture)
{
    auto bytes = Indexed::TextureStorageBytes(texture);
    if (texture.flags & Indexed::TextureSpecular) bytes += Indexed::ProjectionBytes;
    if (texture.flags & Indexed::TextureScroll) {
        uint32_t count;
        std::memcpy(&count, parcel + texture.offset + bytes, sizeof(count));
        bytes += sizeof(count) + 8 * count;
    }
    return bytes;
}

size_t Compare(const std::array<const uint8_t*, 13>& source, const Loaded& result, const auto& originalBatch)
{
    const auto* header = At<CourseHeader>(result.payload, 0);
    const auto* textures = At<CourseTexture>(result.payload, sizeof(*header));
    const auto* batches = At<CourseBatch>(result.payload, sizeof(*header) + header->textureCount * sizeof(*textures));
    const auto* roster = result.payload + header->reserved;
    assert(roster[0] == source.size() - 1);
    const auto* slot = roster + 1 + 2 * roster[0];
    std::array<unsigned, 13> textureBase{};
    std::array<unsigned, 13> batchesCompared{};
    unsigned nextTexture = 0;
    size_t total = 0;
    for (unsigned owner = 0; owner < source.size(); ++owner) {
        textureBase[owner] = nextTexture;
        const auto* parcel = source[owner];
        const auto* part = At<CourseHeader>(parcel, 0);
        const auto* original = At<CourseTexture>(parcel, sizeof(*part));
        for (unsigned i = 0; i < part->textureCount; ++i, ++nextTexture) {
            const auto& a = original[i];
            const auto& b = textures[nextTexture];
            assert(!std::memcmp(&a.width, &b.width, sizeof(a) - sizeof(a.offset)));
            assert(TextureBytes(parcel, a) == TextureBytes(result.payload, b));
            const auto size = TextureBytes(parcel, a);
            assert(!std::memcmp(parcel + a.offset, result.payload + b.offset, size));
            total += size;
        }
    }
    assert(nextTexture == header->textureCount);
    for (unsigned i = 0; i < header->batchCount; ++i) {
        assert(slot[i] < source.size());
        const auto* parcel = source[slot[i]];
        const auto* part = At<CourseHeader>(parcel, 0);
        const auto* original = At<CourseBatch>(parcel, sizeof(*part) + part->textureCount * sizeof(*textures));
        const unsigned originalIndex = slot[i] ? originalBatch[i] : batchesCompared[0];
        assert(originalIndex < part->batchCount);
        const auto& a = original[originalIndex];
        const auto& b = batches[i];
        assert(a.count == b.count && a.material + textureBase[slot[i]] == b.material);
        assert(!std::memcmp(&a.center, &b.center, sizeof(a.center) + sizeof(a.radius)));
        const size_t indexBytes = sizeof(uint16_t) * a.count;
        assert(!std::memcmp(parcel + a.indices, result.payload + b.indices, indexBytes));
        const auto indices = At<uint16_t>(parcel, a.indices);
        const size_t vertices = 1 + *std::max_element(indices, indices + a.count);
        const bool specular = textures[b.material & 0xffff].flags & Indexed::TextureSpecular;
        const size_t vertexBytes = vertices * (Indexed::VertexBytes + (specular ? Indexed::NormalBytes : 0));
        assert(!std::memcmp(parcel + a.vertices, result.payload + b.vertices, vertexBytes));
        total += indexBytes + vertexBytes;
        ++batchesCompared[slot[i]];
    }
    for (unsigned owner = 0; owner < source.size(); ++owner)
        assert(batchesCompared[owner] == At<CourseHeader>(source[owner], 0)->batchCount);
    return total;
}

std::vector<uint8_t> ReadAll(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    assert(input);
    std::vector<uint8_t> bytes(input.tellg());
    assert(input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), bytes.size()));
    return bytes;
}

int main(int argc, char** argv)
{
    assert(argc == 4);
    const auto bank = ReadAll(argv[1]);
    const auto course = ReadAll(argv[2]);
    const auto* entries = At<PspKartBank::Entry>(bank.data(), 12);
    std::array<std::vector<unsigned>, 3> byWeight;
    std::array<std::vector<const PspKartBank::Entry*>, 24> byDriver;
    for (unsigned d = 0; d < byDriver.size(); ++d) byWeight[PspRaceDriverWeights[d]].push_back(d);
    for (unsigned i = 0; i < PspKartBank::MaxEntries; ++i) byDriver[entries[i].driver].push_back(entries + i);
    std::array<RacerPair, 12> field;
    std::array<const uint8_t*, 13> original{};
    std::array<std::vector<uint8_t>, 12> alignedParcels;
    std::array<uint16_t, MaxBatches> originalBatch{};
    std::array<unsigned, PspKartBank::MaxEntries> visits{};
    original[0] = course.data();
    Storage storage;
    uint32_t largest = 0;
    size_t bytes = 0;
    for (unsigned half = 0; half < 2; ++half) {
        for (unsigned round = 0; round < 12; ++round) {
            for (unsigned index = 0; index < 12; ++index) {
                const auto driver = byWeight[index / 4][half * 4 + index % 4];
                const auto* entry = byDriver[driver][(round + driver) % 12];
                const auto slot = (index + round) % 12;
                field[slot] = {entry->driver, entry->vehicle};
                auto& parcel = alignedParcels[slot];
                parcel.assign(bank.data() + entry->offset, bank.data() + entry->offset + entry->bytes);
                original[slot + 1] = parcel.data();
                ++visits[entry - entries];
            }
            const auto loaded = Indexed::Load(storage, field, 10876425, argv[3], argv[2], argv[1], originalBatch);
            assert(loaded.payload);
            const auto* roster = loaded.payload + At<CourseHeader>(loaded.payload, 0)->reserved;
            assert(!std::memcmp(roster + 1, field.data(), field.size() * sizeof(field[0])));
            bytes += Compare(original, loaded, originalBatch);
            largest = std::max(largest, loaded.size);
        }
    }
    assert(std::all_of(visits.begin(), visits.end(), [](unsigned count) { return count == 1; }));
    std::printf("24 assembled fields, all %zu ordered source pairs, largest %u bytes, %zu bytes compared\n",
                visits.size(), largest, bytes);
}
