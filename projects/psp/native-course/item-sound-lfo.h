#pragma once

#include <algorithm>
#include <array>

namespace ItemSound {

struct LfoParameters {
    float depth = 0.f, speed = 6.25f;
    unsigned delay = 0, range = 1, target = 0;
};

class Lfo {
public:
    void Tick(const LfoParameters& param)
    {
        // Wii 80095B90 advances each channel by 3 ms and wraps phase at one turn.
        constexpr unsigned Elapsed = 3;
        const unsigned waiting = std::min(param.delay - std::min(age_, param.delay), Elapsed);
        age_ += waiting;
        phase_ += param.speed * float(Elapsed - waiting) / 1000.f;
        phase_ -= int(phase_);
    }

    float Value(const LfoParameters& param) const
    {
        if (age_ < param.delay || param.depth == 0.f) return 0.f;
        // Wii 80095C30 folds the phase into the quarter-wave at 80249320.
        constexpr std::array<int, 33> Quarter{
            0, 6, 12, 19, 25, 31, 37, 43, 49, 54, 60, 65, 71, 76, 81, 85, 90,
            94, 98, 102, 106, 109, 112, 115, 117, 120, 122, 123, 125, 126, 126, 127, 127
        };
        const unsigned step = unsigned(phase_ * 128.f);
        const unsigned half = step & 63;
        const int sample = Quarter[std::min(half, 64 - half)];
        const float wave = float(step < 64 ? sample : -sample) / 127.f;
        return wave * param.depth * float(param.range);
    }

private:
    float phase_ = 0.f;
    unsigned age_ = 0;
};

inline float LfoVolumeBoost(float level)
{
    // Positive part of the Wii decibel lookup used by Channel (800ACDA0).
    constexpr std::array<float, 60> Gain{
        1.01157951f, 1.02329302f, 1.03514218f, 1.04712856f, 1.05925369f, 1.07151926f,
        1.08392692f, 1.09647822f, 1.10917485f, 1.12201846f, 1.13501084f, 1.14815366f,
        1.1614486f, 1.17489755f, 1.18850219f, 1.20226443f, 1.21618605f, 1.23026872f,
        1.24451458f, 1.25892544f, 1.27350307f, 1.28824949f, 1.30316675f, 1.31825674f,
        1.33352149f, 1.3489629f, 1.36458313f, 1.38038421f, 1.39636838f, 1.41253757f,
        1.42889392f, 1.44543982f, 1.46217716f, 1.47910833f, 1.49623561f, 1.51356125f,
        1.53108752f, 1.54881656f, 1.56675112f, 1.58489323f, 1.60324538f, 1.62181008f,
        1.64058971f, 1.65958691f, 1.67880404f, 1.69824362f, 1.71790838f, 1.73780084f,
        1.7579236f, 1.77827942f, 1.79887092f, 1.81970084f, 1.84077203f, 1.86208713f,
        1.88364911f, 1.90546072f, 1.92752492f, 1.9498446f, 1.97242272f, 1.99526227f,
    };
    const int tenth = int(std::clamp(level, 0.f, 6.f) * 10.f);
    return tenth ? Gain[tenth - 1] : 1.f;
}

}
