#pragma once

#include "item-sound-bank.h"

#include <algorithm>

namespace ItemSound {

class EnvelopeTable {
public:
    bool Bind(Bytes bytes)
    {
        if (bytes.size() != 8 + 128 * (2 + 4) + (905 + 257) * 4 || !Tagged(bytes, "WCITENV3", 8)) return false;
        bytes_ = bytes;
        return true;
    }

    bool Valid() const { return !bytes_.empty(); }
    float Attack(unsigned value) const
    {
        return std::bit_cast<float>(Word(bytes_, 264 + std::min(value, 127u) * 4));
    }
    float Sustain(unsigned value) const
    {
        return float(std::bit_cast<int16_t>(uint16_t(Half(bytes_, 8 + std::min(value, 127u) * 2))));
    }

    float Gain(float level) const
    {
        const unsigned index = unsigned(int(std::clamp(level, -904.f, 0.f)) + 904);
        return std::bit_cast<float>(Word(bytes_, 776 + index * 4));
    }

    float PanGain(unsigned index) const
    {
        return std::bit_cast<float>(Word(bytes_, 4396 + std::min(index, 256u) * 4));
    }

private:
    Bytes bytes_;
};

class Envelope {
public:
    bool Start(const EnvelopeTable& table, unsigned attack, unsigned hold,
               unsigned decay, unsigned sustain, unsigned release)
    {
        if (!table.Valid()) return false;
        *this = {};
        attack_ = table.Attack(attack);
        sustain_ = table.Sustain(sustain);
        decay_ = FallRate(decay);
        release_ = FallRate(release);
        hold = std::min(hold, 127u) + 1;
        hold_ = (hold * hold) / 4;
        phase_ = Phase::Attack;
        level_ = -90.4f * 10.f;
        return true;
    }

    void Release() { phase_ = Phase::Release; }

    // EnvGenerator::Update at 800917A0 operates in tenths of a decibel.
    void Advance(unsigned ticks)
    {
        if (phase_ == Phase::Attack) {
            while (ticks--) {
                level_ *= attack_;
                if (level_ > -.03125f) {
                    level_ = 0.f;
                    phase_ = Phase::Hold;
                    break;
                }
            }
            return;
        }
        if (phase_ == Phase::Hold) {
            if (ticks < hold_) {
                hold_ -= ticks;
                return;
            }
            ticks -= hold_;
            hold_ = 0;
            phase_ = Phase::Decay;
        }
        if (phase_ == Phase::Decay) {
            level_ -= decay_ * float(ticks);
            if (level_ < sustain_) {
                level_ = sustain_;
                phase_ = Phase::Sustain;
            }
        } else if (phase_ == Phase::Release) {
            level_ -= release_ * float(ticks);
        }
    }

    float Level() const { return level_; }

private:
    static float FallRate(unsigned value)
    {
        value = std::min(value, 127u);
        if (value == 127) return 65535.f;
        if (value == 126) return 24.f;
        if (value < 50) return float(2 * value + 1) * .0078125f / 5.f;
        return (60.f / float(126 - value)) / 5.f;
    }

    enum class Phase { Attack, Hold, Decay, Sustain, Release };
    Phase phase_ = Phase::Attack;
    unsigned hold_ = 0;
    float attack_ = 0.f, sustain_ = 0.f, decay_ = 0.f, release_ = 0.f, level_ = 0.f;
};

}
