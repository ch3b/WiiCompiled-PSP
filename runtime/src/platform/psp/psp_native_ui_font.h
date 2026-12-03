#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <span>

namespace PspNativeMenu {

class UiFont {
public:
    struct Glyph {
        int left;
        unsigned width, advance;
        long dataOffset;
    };

    explicit UiFont(std::FILE& file) : file_(file)
    {
        std::array<uint8_t, kHeader> header;
        if (std::fseek(&file_, 0, SEEK_SET) || !Read(header) ||
            std::memcmp(header.data(), "WCUIFT01", 8)) return;
        width_ = Word(header.data(), 8);
        height_ = Word(header.data(), 10);
        const unsigned glyphs = Dword(header.data(), 12), entries = Dword(header.data(), 16);
        const unsigned fallback = Dword(header.data(), 20);
        if (!width_ || width_ > 64 || !height_ || height_ > 64 ||
            !glyphs || glyphs > 65535 || !entries || entries > 65536 || fallback >= glyphs) return;
        const auto map = glyphs * kGlyphStride;
        const auto tableSize = map + entries * kEntryStride;
        const auto payload = kHeader + tableSize;
        if (std::fseek(&file_, 0, SEEK_END)) return;
        const auto fileSize = std::ftell(&file_);
        if (fileSize < 0 || static_cast<unsigned long>(fileSize) < payload ||
            std::fseek(&file_, kHeader, SEEK_SET)) return;
        const auto bytes = static_cast<unsigned long>(fileSize);
        table_.reset(new (std::nothrow) uint8_t[tableSize]);
        if (!table_ || !Read({table_.get(), tableSize})) return;
        unsigned previous = 0;
        for (unsigned i = 0; i < entries; ++i) {
            const auto at = map + i * kEntryStride;
            const auto code = Word(table_.get(), at);
            if ((i && code <= previous) || Word(table_.get(), at + 2) >= glyphs) return;
            previous = code;
        }
        for (unsigned i = 0; i < glyphs; ++i) {
            const auto at = i * kGlyphStride;
            const auto span = table_[at + 1];
            const auto offset = Dword(table_.get(), at + 4);
            if (span > width_ || offset < payload || offset > bytes || span * height_ > bytes - offset)
                return;
        }
        map_ = map;
        entries_ = entries;
        fallback_ = fallback;
    }

    explicit operator bool() const { return entries_ != 0; }
    unsigned CellWidth() const { return width_; }
    unsigned CellHeight() const { return height_; }

    Glyph Find(char16_t code) const
    {
        if (!entries_) return {};
        unsigned first = 0, last = entries_;
        while (first < last) {
            const unsigned mid = first + (last - first) / 2;
            if (Word(table_.get(), map_ + mid * kEntryStride) < code)
                first = mid + 1;
            else
                last = mid;
        }
        const auto entry = map_ + first * kEntryStride;
        const auto index = first < entries_ && Word(table_.get(), entry) == code
            ? Word(table_.get(), entry + 2) : fallback_;
        const auto at = index * kGlyphStride;
        return {int8_t(table_[at]), table_[at + 1], table_[at + 2], long(Dword(table_.get(), at + 4))};
    }

    bool Pixels(const Glyph& glyph, std::span<uint8_t> result)
    {
        const auto bytes = glyph.width * height_;
        return !bytes || (bytes <= result.size() && !std::fseek(&file_, glyph.dataOffset, SEEK_SET) &&
                          Read(result.first(bytes)));
    }

private:
    bool Read(std::span<uint8_t> result)
    {
        return std::fread(result.data(), 1, result.size(), &file_) == result.size();
    }

    static unsigned Word(const uint8_t* data, size_t at)
    {
        return data[at] | unsigned(data[at + 1]) << 8;
    }

    static uint32_t Dword(const uint8_t* data, size_t at)
    {
        return Word(data, at) | uint32_t(Word(data, at + 2)) << 16;
    }

    static constexpr unsigned kHeader = 64, kGlyphStride = 8, kEntryStride = 4;
    std::FILE& file_;
    std::unique_ptr<uint8_t[]> table_;
    unsigned width_ = 0, height_ = 0, entries_ = 0, fallback_ = 0, map_ = 0;
};

} // namespace PspNativeMenu
