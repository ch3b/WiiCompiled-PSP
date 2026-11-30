#pragma once
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <span>
#include <utility>
#include <vector>

namespace PalDol {
struct Section { uint32_t offset, address, size; bool text; };
struct Layout {
    std::vector<Section> sections;
    uint32_t bss, bssSize, entry;
};

inline Layout ParseHeader(std::span<const uint8_t> bytes, uint32_t length)
{
    if (bytes.size() < 0x100 || length < 0x100 || length > 16 * 1024 * 1024) throw std::runtime_error("Invalid DOL file size");
    auto word = [=](size_t offset) {
        return (uint32_t(bytes[offset]) << 24) | (uint32_t(bytes[offset+1]) << 16) |
            (uint32_t(bytes[offset+2]) << 8) | bytes[offset+3];
    };
    std::vector<Section> sections;
    auto validRam = [](uint32_t address, uint32_t size) {
        return address >= 0x80004000u && uint64_t(address) + size <= 0x81800000ull;
    };
    for (size_t i = 0; i < 18; ++i) {
        bool text = i < 7;
        size_t index = text ? i : i - 7;
        Section s{word((text ? 0 : 0x1c) + index*4), word((text ? 0x48 : 0x64) + index*4), word((text ? 0x90 : 0xac) + index*4), text};
        if (!s.size) continue;
        if (s.offset < 0x100 || uint64_t(s.offset)+s.size > length || !validRam(s.address,s.size))
            throw std::runtime_error("DOL section is outside the file or Wii MEM1");
        for (const auto& previous : sections)
            if (uint64_t(s.address) < uint64_t(previous.address)+previous.size && uint64_t(previous.address) < uint64_t(s.address)+s.size)
                throw std::runtime_error("DOL sections overlap");
        sections.push_back(s);
    }
    uint32_t bss = word(0xd8), bssSize = word(0xdc), entry = word(0xe0);
    if (sections.empty() || entry != 0x800060a4u || (bssSize && !validRam(bss,bssSize)))
        throw std::runtime_error("DOL does not have the supported PAL entry point or BSS");
    bool entryInText = false;
    for (const auto& s : sections) {
        if (s.text && entry >= s.address && uint64_t(entry)+4 <= uint64_t(s.address)+s.size) entryInText = true;
        if (s.text && bssSize && uint64_t(bss) < uint64_t(s.address)+s.size && uint64_t(s.address) < uint64_t(bss)+bssSize)
            throw std::runtime_error("DOL BSS overlaps executable text");
    }
    if (!entryInText) throw std::runtime_error("DOL entry point is not in a text section");
    return {std::move(sections), bss, bssSize, entry};
}
inline Layout Parse(const uint8_t* bytes, uint32_t length)
{
    if (!bytes) throw std::runtime_error("Missing DOL data");
    return ParseHeader({bytes, length}, length);
}
}
