#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ItemBoxVisual {

class BoxIndex {
public:
    static constexpr unsigned Capacity = 64;

    struct Mask {
        std::array<uint32_t,2> words{};

        explicit operator bool() const { return words[0] || words[1]; }

        unsigned Pop()
        {
            const unsigned word = words[0] ? 0 : 1;
            const unsigned index = std::countr_zero(words[word]);
            words[word] &= words[word] - 1;
            return 32 * word + index;
        }

        void Add(unsigned index) { words[index / 32] |= 1u << (index % 32); }
    };

    template<class ReadBox>
    void Build(unsigned count, ReadBox readBox)
    {
        *this = {};
        std::array<float,2> lo{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
        std::array<float,2> hi{-lo[0], -lo[1]};
        for (unsigned i = 0; i < count; ++i) all_.Add(i);
        for (unsigned i = 0; i < count; ++i) {
            const auto box = readBox(i);
            for (unsigned j = 0; j < 2; ++j) {
                if (!std::isfinite(box[j])) return;
                lo[j] = std::min(lo[j], box[j]);
                hi[j] = std::max(hi[j], box[j]);
            }
            if (!std::isfinite(box[2]) || box[2] < 0.f) return;
            largestRadius_ = std::max(largestRadius_, box[2]);
        }

        axis_ = hi[1] - lo[1] > hi[0] - lo[0] ? 1 : 0;
        struct Entry { float center; unsigned index; };
        std::array<Entry,Capacity> sorted;
        for (unsigned i = 0; i < count; ++i) sorted[i] = {readBox(i)[axis_], i};
        std::sort(sorted.begin(), sorted.begin() + count,
                  [](const Entry& a, const Entry& b) { return a.center < b.center; });
        for (unsigned i = 0; i < count; ++i) {
            centers_[i] = sorted[i].center;
            prefixes_[i + 1] = prefixes_[i];
            prefixes_[i + 1].Add(sorted[i].index);
        }
        count_ = count;
    }

    Mask Candidates(std::array<float,2> min, std::array<float,2> max, float kartRadius) const
    {
        if (!count_) return all_;
        const float reach = kartRadius + largestRadius_;
        const float lo = min[axis_] - reach;
        const float hi = max[axis_] + reach;
        if (lo > hi) return {};
        if (std::isnan(lo) || std::isnan(hi)) return all_;
        const auto end = centers_.begin() + count_;
        const auto first = std::lower_bound(centers_.begin(), end, lo);
        const auto last = std::upper_bound(first, end, hi);
        const auto& a = prefixes_[first - centers_.begin()];
        const auto& b = prefixes_[last - centers_.begin()];
        // Prefix masks recover the range in the original course order.
        return {{a.words[0] ^ b.words[0], a.words[1] ^ b.words[1]}};
    }

private:
    std::array<float,Capacity> centers_{};
    std::array<Mask,Capacity + 1> prefixes_{};
    Mask all_{};
    unsigned count_ = 0, axis_ = 0;
    float largestRadius_ = 0;
};

}
