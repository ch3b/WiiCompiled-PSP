#pragma once

#include "item-sound-envelope.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ItemSound {

class Voice {
public:
    bool Start(Wave wave, Instrument instrument, unsigned key, unsigned outputRate)
    {
        *this = {};
        if (!wave.Frames() || !wave.rate || !outputRate || instrument.properties.size() != 12)
            return false;
        const auto rootKey = instrument.properties[8];
        const float pitch = std::exp2((float(key) - float(rootKey)) / 12.f) * instrument.tuning;
        const double step = double(pitch) * double(wave.rate) / double(outputRate) * FractionUnit;
        if (!(step >= 1.0) || step >= double(std::numeric_limits<uint32_t>::max())) return false;
        baseStep_ = step_ = uint32_t(step);
        wave_ = wave;
        active_ = true;
        return true;
    }

    void SetPitchBend(float semitones)
    {
        if (!active_) return;
        const double step = double(baseStep_) * std::exp2(semitones / 12.f);
        step_ = uint32_t(std::clamp(step, 1.0, double(std::numeric_limits<uint32_t>::max())));
    }

    bool Active() const { return active_; }

    int Read()
    {
        if (!active_) return 0;
        const unsigned length = wave_.Frames();
        const unsigned frame = unsigned(position_ >> FractionBits);
        const bool final = frame + 1 == length;
        const bool looped = wave_.loopStart < length;
        const unsigned next = final ? (looped ? wave_.loopStart : frame) : frame + 1;
        const int from = Sample(frame);
        const int to = Sample(next);
        const int64_t fraction = int64_t(position_ & (FractionUnit - 1));
        const int result = from + int((int64_t(to - from) * fraction) >> FractionBits);
        position_ += step_;
        const uint64_t end = uint64_t(length) << FractionBits;
        if (position_ >= end) {
            if (!looped) active_ = false;
            else {
                const uint64_t start = uint64_t(wave_.loopStart) << FractionBits;
                position_ = start + (position_ - end) % (end - start);
            }
        }
        return result;
    }

private:
    int Sample(unsigned frame) const
    {
        if (wave_.readSample) return wave_.readSample(wave_.sampleContext, wave_.sampleIndex, frame);
        return std::bit_cast<int16_t>(uint16_t(Half(wave_.pcm, frame * 2)));
    }

    static constexpr unsigned FractionBits = 16;
    static constexpr unsigned FractionUnit = 1u << FractionBits;
    Wave wave_{};
    uint64_t position_ = 0;
    unsigned step_ = 0, baseStep_ = 0;
    bool active_ = false;
};

inline void MixMono(std::span<Voice> voices, std::span<int16_t> output)
{
    for (auto& sample : output) {
        int sum = 0;
        for (auto& voice : voices) sum += voice.Read();
        sample = int16_t(std::clamp(sum, -32768, 32767));
    }
}

class EnvelopedVoice {
public:
    struct Shape { unsigned attack, hold, decay, sustain, release; };

    bool Start(Wave wave, Instrument instrument, unsigned key, unsigned outputRate,
               const EnvelopeTable& table, Shape shape)
    {
        active_ = voice_.Start(wave, instrument, key, outputRate) &&
                  envelope_.Start(table, shape.attack, shape.hold, shape.decay, shape.sustain, shape.release);
        table_ = &table;
        releasing_ = false;
        gain_ = 0.f;
        return active_;
    }

    void Release()
    {
        if (!active_) return;
        releasing_ = true;
        envelope_.Release();
    }

    // Channel::Update advances the Wii envelope three milliseconds per callback.
    void Tick()
    {
        if (!active_) return;
        envelope_.Advance(3);
        gain_ = table_->Gain(envelope_.Level());
        if ((!gain_ && releasing_) || !voice_.Active()) active_ = false;
    }

    void SetPitchBend(float semitones) { voice_.SetPitchBend(semitones); }
    int Read() { return active_ ? int(float(voice_.Read()) * gain_) : 0; }
    bool Active() const { return active_; }
    bool Releasing() const { return releasing_; }

private:
    Voice voice_;
    Envelope envelope_;
    const EnvelopeTable* table_ = nullptr;
    float gain_ = 0.f;
    bool active_ = false, releasing_ = false;
};

}
