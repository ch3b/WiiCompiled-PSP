#pragma once

#include "item-sound-bank.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <memory>
#include <new>

namespace ItemSound {

// The race audio worker owns playback after Open. Two pages per sample serve all
// voices using a streamed sample, including interpolation across loop seams.
class StreamedWaves {
public:
    StreamedWaves() = default;
    StreamedWaves(const StreamedWaves&) = delete;
    StreamedWaves& operator=(const StreamedWaves&) = delete;
    ~StreamedWaves() { if (file_) std::fclose(file_); }

    bool Open(const char* path)
    {
        if (file_) return false;
        file_ = std::fopen(path, "rb");
        if (!file_) return false;
        std::array<uint8_t, 12> header{};
        if (std::fseek(file_, 0, SEEK_END)) return false;
        const long size = std::ftell(file_);
        if (size < long(header.size()) || std::fseek(file_, 0, SEEK_SET) ||
            std::fread(header.data(), header.size(), 1, file_) != 1 ||
            !Tagged(header, "WCITEMS1", header.size())) return false;
        const unsigned count = Word(header, 8);
        constexpr unsigned RowBytes = 16;
        if (count > (size - long(header.size())) / RowBytes) return false;
        const unsigned dataStart = unsigned(header.size()) + count * RowBytes;
        for (unsigned index = 0; index < SampleIds.size(); ++index) {
            std::array<uint8_t, RowBytes> row{};
            const unsigned sample = SampleIds[index];
            if (sample >= count || std::fseek(file_, long(header.size() + sample * RowBytes), SEEK_SET) ||
                std::fread(row.data(), row.size(), 1, file_) != 1) return false;
            auto& entry = entries_[index];
            entry = {Word(row, 0), Word(row, 4), Word(row, 8), Word(row, 12)};
            if (!entry.rate || !entry.frames || entry.offset < dataStart || entry.offset > unsigned(size) ||
                entry.frames > (unsigned(size) - entry.offset) / 2 ||
                (entry.loop != 0xffffffffu && entry.loop >= entry.frames)) return false;
        }
        pages_.reset(new (std::nothrow) SamplePages[SampleIds.size()]);
        if (!pages_) return false;
        ready_ = true;
        return true;
    }

    WaveSource Source() { return {this, Find}; }

private:
    static constexpr std::array<unsigned, 3> SampleIds{5, 15, 19};
    static constexpr unsigned PageFrames = 2048;
    static constexpr unsigned InvalidPage = std::numeric_limits<unsigned>::max();

    struct Page {
        std::array<uint8_t, PageFrames * 2> pcm{};
        unsigned index = InvalidPage;
    };
    using SamplePages = std::array<Page, 2>;

    struct Entry {
        unsigned rate = 0, loop = 0, offset = 0, frames = 0;
        unsigned replacement = 0;
    };

    static Wave Find(void* context, unsigned sample)
    {
        auto& stream = *static_cast<StreamedWaves*>(context);
        if (!stream.ready_) return {};
        for (unsigned index = 0; index < SampleIds.size(); ++index) {
            const auto& entry = stream.entries_[index];
            if (SampleIds[index] == sample)
                return {{}, entry.rate, entry.loop, context, Read, index, entry.frames};
        }
        return {};
    }

    static int16_t Read(void* context, unsigned index, unsigned frame)
    {
        auto& stream = *static_cast<StreamedWaves*>(context);
        if (!stream.ready_) return 0;
        auto& entry = stream.entries_[index];
        const unsigned pageIndex = frame / PageFrames;
        auto& pages = stream.pages_[index];
        for (const auto& page : pages) {
            if (page.index == pageIndex)
                return std::bit_cast<int16_t>(uint16_t(Half(page.pcm, (frame % PageFrames) * 2)));
        }
        const unsigned firstFrame = pageIndex * PageFrames;
        const unsigned frames = std::min(PageFrames, entry.frames - firstFrame);
        auto& page = pages[entry.replacement];
        entry.replacement ^= 1u;
        page.index = InvalidPage;
        if (std::fseek(stream.file_, long(entry.offset + firstFrame * 2), SEEK_SET) ||
            std::fread(page.pcm.data(), 2, frames, stream.file_) != frames) {
            stream.ready_ = false;
            return 0;
        }
        page.index = pageIndex;
        return std::bit_cast<int16_t>(uint16_t(Half(page.pcm, (frame % PageFrames) * 2)));
    }

    std::FILE* file_ = nullptr;
    std::array<Entry, SampleIds.size()> entries_{};
    std::unique_ptr<SamplePages[]> pages_;
    bool ready_ = false;
};

}
