#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

class RaceOrder {
public:
    static constexpr unsigned MaxRacers = 12;

    void Reset(unsigned count)
    {
        count_ = count;
        for (unsigned slot = 0; slot < count_; ++slot) {
            slots_[slot] = static_cast<uint8_t>(slot);
        }
    }

    // 805336D8 reads these two score constants at 80890160 and 80890168.
    static constexpr double FinishScore(unsigned slot, unsigned minutes, unsigned seconds,
            unsigned milliseconds)
    {
        constexpr double FinishedBase = 6000099.0;
        constexpr double SlotFraction = static_cast<double>(0.01f);
        if (minutes > 99) {
            minutes = 99;
            seconds = 59;
            milliseconds = 999;
        }
        const unsigned elapsed = ((minutes * 60u) + seconds) * 1000u + milliseconds;
        return SlotFraction * slot + (FinishedBase - static_cast<double>(elapsed));
    }

    void Update(std::span<const double> scores)
    {
        // Insertion sort in prior place order. Equal scores retain their places.
        for (unsigned i = 1; i < count_; ++i) {
            const auto slot = slots_[i];
            unsigned place = i;
            while (place > 0 && scores[slots_[place - 1]] < scores[slot]) {
                slots_[place] = slots_[place - 1];
                --place;
            }
            slots_[place] = slot;
        }
    }

    static unsigned ProjectFinishMs(unsigned clockMs, float completion, unsigned laps)
    {
        // Wii 805342E8's projection starts counting progress at 1 on lap one.
        constexpr float MinuteMs = 60000.0f;
        constexpr unsigned MaxTime = 59999999u;
        const float finish = static_cast<float>(laps) + 1.0f;
        const float clock = static_cast<float>(clockMs);
        const float projected = completion > 1.0f
            ? clock * std::max(1.0f, finish / completion)
            : clock + std::clamp(2.0f - completion, 1.0f, 100.0f) * (100.0f * MinuteMs);
        return projected >= static_cast<float>(MaxTime - 17)
            ? MaxTime : static_cast<unsigned>(projected) + 17;
    }

    template<class Random>
    static bool CompleteGrandPrix(std::span<unsigned> times, std::span<const float> completion,
            unsigned laps, unsigned clockMs, Random& random)
    {
        if (times.size() < 2 || completion.size() != times.size() || !laps || !clockMs)
            return false;
        const auto missing = std::count(times.begin(), times.end(), 0u);
        const bool localFinished = times.front() != 0;
        if (!localFinished && missing > 1) return false;
        constexpr unsigned MaxTime = 59999999u;
        for (unsigned slot = 0; slot < times.size(); ++slot) {
            if (times[slot]) continue;
            // Reserve the original forced-clock branch for the lone racer.
            times[slot] = localFinished
                ? ProjectFinishMs(clockMs, completion[slot], laps)
                : std::min(MaxTime, clockMs + unsigned(random.getU32(16)));
        }
        return true;
    }

    [[nodiscard]] std::span<const uint8_t> Slots() const
    {
        return std::span(slots_).first(count_);
    }

    [[nodiscard]] unsigned Place(unsigned slot) const
    {
        for (unsigned i = 0; i < count_; ++i) {
            if (slots_[i] == slot) return i + 1;
        }
        return 0;
    }

private:
    std::array<uint8_t, MaxRacers> slots_{};
    unsigned count_ = 0;
};
