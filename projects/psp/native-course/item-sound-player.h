#pragma once

#include "item-sound-sequence.h"
#include "item-sound-lfo.h"
#include "item-sound-voice.h"

#include <bit>

namespace ItemSound {

class Player {
public:
    bool Start(Cue cue, Bytes instruments, Bytes waves, const EnvelopeTable& envelopes, unsigned rate,
               float ambientPan = 0.f, WaveSource waveSource = {})
    {
        if (cue.sequence.empty() || !envelopes.Valid() || !rate) return false;
        *this = {};
        cue_ = cue;
        instruments_ = instruments;
        waves_ = waves;
        waveSource_ = waveSource;
        envelopes_ = &envelopes;
        rate_ = rate;
        ambientPan_ = ambientPan;
        tracks_[0].track.Start(cue);
        TickSequence();
        return !failed_;
    }

    unsigned SequenceTick() const { return sequenceTick_; }

    void Render(std::span<int16_t> output)
    {
        for (auto& sample : output) {
            const auto frame = NextFrame();
            sample = Clip((frame.left + frame.right) / 2);
        }
    }

    void RenderStereo(std::span<int16_t> output)
    {
        for (unsigned i = 0; i + 1 < output.size(); i += 2) {
            const auto frame = NextFrame();
            output[i] = Clip(frame.left);
            output[i + 1] = Clip(frame.right);
        }
    }

    void SetAmbientPan(float pan)
    {
        if (pan == ambientPan_) return;
        ambientPan_ = pan;
        for (auto& part : tracks_) {
            Sink sink{*this, part};
            sink.UpdateGains();
        }
    }

    void Release()
    {
        for (auto& part : tracks_) part.track = {};
        for (auto& voice : voices_) voice.synth.Release();
    }

    bool Active() const
    {
        return std::any_of(tracks_.begin(), tracks_.end(), [](const auto& part) { return part.track.Active(); }) ||
               std::any_of(voices_.begin(), voices_.end(), [](const auto& voice) { return voice.synth.Active(); });
    }

    bool Failed() const { return failed_; }
    unsigned UnsupportedCommand() const { return unsupported_; }

private:
    struct StereoFrame { int left = 0, right = 0; };

    static int16_t Clip(int sample) { return int16_t(std::clamp(sample, -32768, 32767)); }

    StereoFrame NextFrame()
    {
        StereoFrame mix;
        if (!rate_) return mix;
        for (unsigned live = activeVoices_; live; live &= live - 1) {
            auto& voice = voices_[std::countr_zero(live)];
            const float sample = float(voice.synth.Read());
            mix.left += int(sample * voice.gainLeft);
            mix.right += int(sample * voice.gainRight);
        }
        envelopeClock_ += 1000;
        if (envelopeClock_ >= rate_ * 3) {
            envelopeClock_ -= rate_ * 3;
            for (unsigned live = activeVoices_; live; live &= live - 1) {
                const unsigned index = std::countr_zero(live);
                auto& voice = voices_[index];
                voice.synth.Tick();
                if (!voice.synth.Active()) activeVoices_ &= ~(1u << index);
                auto& part = tracks_[voice.part];
                voice.lfo.Tick(part.lfo);
                if (voice.sweepMs) voice.AdvanceSweep(3);
                if (part.lfo.depth != 0.f || voice.sweepMs) {
                    Sink sink{*this, part};
                    sink.UpdateGain(voice);
                    sink.UpdatePitch(voice);
                }
            }
        }
        sequenceClock_ += 120 * 48;
        if (sequenceClock_ >= rate_ * 60) {
            sequenceClock_ -= rate_ * 60;
            ++sequenceTick_;
            TickSequence();
        }
        return mix;
    }

    struct Part {
        Track track;
        std::array<int, 5> envelope{-1, -1, -1, -1, -1};
        struct Volume {
            int start = 127, target = 127, duration = 0, elapsed = 0;

            int Value() const
            {
                return elapsed >= duration ? target : start + elapsed * (target - start) / duration;
            }

            // Wii 80096A14 uses the current interpolated value when retargeting.
            void Set(int level, int ticks = 0) { *this = {Value(), level, ticks, 0}; }
        } volume;
        int transpose = 0, bend = 0;
        unsigned bendRange = 2;
        unsigned portamentoKey = 60, portamentoTime = 0;
        float sweepPitch = 0.f;
        bool portamento = false;
        int pan = 0;
        LfoParameters lfo;
        bool condition = true, tied = false;
    };

    struct Channel {
        EnvelopedVoice synth;
        Lfo lfo;
        unsigned ticks = 0, part = 0, sourceKey = 0, key = 0;
        int velocity = 0;
        float gainLeft = 0.f, gainRight = 0.f;
        float sweepPitch = 0.f;
        unsigned sweepDuration = 0, sweepElapsed = 0;
        bool sweepMs = false;

        void AdvanceSweep(unsigned ticks)
        {
            sweepElapsed = std::min(sweepDuration, sweepElapsed + ticks);
        }

        float Sweep() const
        {
            if (sweepElapsed >= sweepDuration) return 0.f;
            return sweepPitch * (float(sweepDuration - sweepElapsed) / float(sweepDuration));
        }
    };

    struct Sink {
        Player& player;
        Part& part;

        bool Condition() const { return part.condition; }
        bool OpenTrack(unsigned track, unsigned address)
        {
            if (track >= player.tracks_.size() || address >= player.cue_.sequence.size()) return false;
            player.tracks_[track] = {};
            player.tracks_[track].track.Start({player.cue_.sequence, address, player.cue_.bank});
            return true;
        }

        int Random(int low, int high)
        {
            if (high < low) std::swap(low, high);
            player.random_ = player.random_ * 1664525u + 1013904223u; // 800AD050
            return low + int(((player.random_ >> 16) * unsigned(high - low + 1)) >> 16);
        }

        bool VariableCommand(Bytes arguments)
        {
            const auto variable = arguments[1];
            if (variable >= player.variables_.size()) return false;
            auto& value = player.variables_[variable];
            const uint16_t bits = uint16_t(unsigned(arguments[2]) << 8 | arguments[3]);
            const int operand = std::bit_cast<int16_t>(bits);
            int result = 0;
            switch (arguments[0]) {
            case 0x80: result = operand; break;
            case 0x81: result = value + operand; break;
            case 0x82: result = value - operand; break;
            case 0x86:
                result = Random(0, std::abs(operand));
                if (operand < 0) result = -result;
                break;
            case 0x90: part.condition = value == operand; return true;
            default: return false;
            }
            value = std::bit_cast<int16_t>(uint16_t(result));
            return true;
        }

        bool Parameter(Command command)
        {
            switch (command.opcode) {
            case 0xc0: {
                part.pan = int(std::min<unsigned>(command.arguments[0], 127)) - 64;
                UpdateGains();
                return true;
            }
            case 0xc1:
                part.volume.Set(command.arguments[0]);
                UpdateGains();
                return true;
            case 0xc3: part.transpose = std::bit_cast<int8_t>(command.arguments[0]); return true;
            case 0xc4:
                part.bend = std::bit_cast<int8_t>(command.arguments[0]);
                UpdateBend();
                return true;
            case 0xc5:
                part.bendRange = command.arguments[0];
                UpdateBend();
                return true;
            case 0xc8:
                if (part.tied && !command.arguments[0]) ReleaseTrack();
                part.tied = command.arguments[0] != 0;
                return true;
            case 0xc9:
                part.portamentoKey = uint8_t(command.arguments[0] + part.transpose);
                part.portamento = true;
                return true;
            // Wii SeqTrack 80096B6C through 80096BCC.
            case 0xca: part.lfo.depth = float(command.arguments[0]) / 128.f; return true;
            case 0xcb: part.lfo.speed = float(command.arguments[0]) * (25.f / 64.f); return true;
            case 0xcc: part.lfo.target = command.arguments[0]; return true;
            case 0xcd: part.lfo.range = command.arguments[0]; return true;
            case 0xce: part.portamento = command.arguments[0] != 0; return true;
            case 0xcf: part.portamentoTime = command.arguments[0]; return true;
            case 0xe0:
                part.lfo.delay = (unsigned(command.arguments[0]) << 8 | command.arguments[1]) * 5;
                return true;
            case 0xe3:
                part.sweepPitch = float(std::bit_cast<int16_t>(uint16_t(
                    unsigned(command.arguments[0]) << 8 | command.arguments[1]))) / 64.f;
                return true;
            case 0xa3:
                if (command.arguments[0] == 0xc1) {
                    const auto duration = uint16_t(unsigned(command.arguments[2]) << 8 |
                                                   command.arguments[3]);
                    part.volume.Set(command.arguments[1], std::bit_cast<int16_t>(duration));
                    UpdateGains();
                    return true;
                }
                player.unsupported_ = unsigned(command.opcode) << 8 | command.arguments[0];
                return false;
            case 0xa1: {
                const auto variable = command.arguments[1];
                if (variable >= player.variables_.size()) return false;
                const int value = player.variables_[variable];
                if (command.arguments[0] == 0xcb) {
                    part.lfo.speed = float(uint8_t(value)) * (25.f / 64.f);
                    return true;
                }
                if (command.arguments[0] == 0xc1) {
                    part.volume.Set(uint8_t(value));
                    UpdateGains();
                    return true;
                }
                if (command.arguments[0] == 0xc3) {
                    part.transpose = std::bit_cast<int8_t>(uint8_t(value));
                    return true;
                }
                player.unsupported_ = unsigned(command.opcode) << 8 | command.arguments[0];
                return false;
            }
            case 0xf0:
                return VariableCommand(command.arguments);
            case 0xd0: part.envelope[0] = command.arguments[0]; return true;
            case 0xd1: part.envelope[1] = command.arguments[0]; return true;
            case 0xd2: part.envelope[2] = command.arguments[0]; return true;
            case 0xd3: part.envelope[3] = command.arguments[0]; return true;
            case 0xfe: return true;
            default: player.unsupported_ = command.opcode; return false;
            }
        }

        float BendSemitones() const { return float(part.bend) * float(part.bendRange) / 128.f; }

        void UpdateGain(Channel& voice) const
        {
            float gain = float(voice.velocity * voice.velocity * part.volume.Value()) / float(127 * 127 * 127);
            const float modulation = voice.lfo.Value(part.lfo);
            if (part.lfo.target == 1) {
                const float level = modulation * 6.f;
                gain *= level >= 0.f ? LfoVolumeBoost(level) : player.envelopes_->Gain(level * 10.f);
            }
            const float pan = std::clamp(float(part.pan) / 64.f + player.ambientPan_ +
                                         (part.lfo.target == 2 ? modulation : 0.f), -1.f, 1.f);
            const unsigned index = unsigned((pan + 1.f) * 128.f + .5f);
            voice.gainLeft = gain * player.envelopes_->PanGain(index);
            voice.gainRight = gain * player.envelopes_->PanGain(256 - index);
        }

        void UpdateGains() const
        {
            const auto track = unsigned(&part - player.tracks_.data());
            for (auto& voice : player.voices_)
                if (voice.part == track && voice.synth.Active()) UpdateGain(voice);
        }

        void UpdatePitch(Channel& voice) const
        {
            const float pitch = float(int(voice.key) - int(voice.sourceKey)) + BendSemitones() + voice.Sweep() +
                                (part.lfo.target == 0 ? voice.lfo.Value(part.lfo) : 0.f);
            voice.synth.SetPitchBend(float(int(pitch * 256.f)) / 256.f);
        }

        void UpdateBend()
        {
            const auto track = unsigned(&part - player.tracks_.data());
            for (auto& voice : player.voices_)
                if (voice.part == track)
                    UpdatePitch(voice);
        }

        void ReleaseTrack()
        {
            const auto track = unsigned(&part - player.tracks_.data());
            for (auto& voice : player.voices_)
                if (voice.part == track) voice.synth.Release();
        }

        bool HasSoundingChannel() const
        {
            const auto track = unsigned(&part - player.tracks_.data());
            return std::any_of(player.voices_.begin(), player.voices_.end(), [&](const auto& voice) {
                return voice.part == track && voice.synth.Active();
            });
        }

        void SetSweep(Channel& voice, unsigned key, unsigned duration)
        {
            // Wii 8009C12C: zero sweep time follows note ticks, otherwise
            // use milliseconds proportional to squared time and pitch span.
            voice.sweepPitch = part.sweepPitch;
            if (part.portamento) voice.sweepPitch += float(int(part.portamentoKey) - int(key));
            voice.sweepMs = part.portamentoTime != 0;
            voice.sweepDuration = voice.sweepMs
                ? 5 * (unsigned(float(part.portamentoTime * part.portamentoTime) *
                                 std::abs(voice.sweepPitch)) >> 5)
                : duration;
            voice.sweepElapsed = 0;
            part.portamentoKey = key;
        }

        void NoteOn(Note note)
        {
            const unsigned key = unsigned(std::clamp(int(note.key) + part.transpose, 0, 127));
            const auto track = unsigned(&part - player.tracks_.data());
            if (part.tied) {
                const auto live = std::find_if(player.voices_.rbegin(), player.voices_.rend(), [&](const auto& voice) {
                    return voice.part == track && voice.synth.Active() && !voice.synth.Releasing();
                });
                if (live != player.voices_.rend()) {
                    // SeqTrack::NoteOn (8009BF6C) updates the sounding channel
                    // directly instead of restarting its waveform or envelope.
                    live->key = key;
                    live->ticks = note.duration;
                    live->velocity = int(std::min(note.velocity, 127u));
                    SetSweep(*live, key, note.duration);
                    UpdateGain(*live);
                    UpdatePitch(*live);
                    return;
                }
            }
            const auto inst = FindInstrument(player.instruments_, note.program, key);
            if (inst.properties.empty()) {
                player.failed_ = true;
                return;
            }
            auto wave = FindWave(player.waves_, inst.sample);
            if (!wave.Frames() && player.waveSource_.find)
                wave = player.waveSource_.find(player.waveSource_.context, inst.sample);
            const auto channel = std::find_if(player.voices_.begin(), player.voices_.end(),
                                             [](const auto& voice) { return !voice.synth.Active(); });
            if (channel == player.voices_.end()) return;
            const auto field = [&](unsigned i) {
                return part.envelope[i] < 0 ? unsigned(inst.properties[i]) : unsigned(part.envelope[i]);
            };
            if (!channel->synth.Start(wave, inst, key, player.rate_, *player.envelopes_,
                                      {field(0), field(4), field(1), field(2), field(3)})) {
                player.failed_ = true;
                return;
            }
            channel->lfo = {};
            channel->ticks = note.duration;
            channel->part = track;
            channel->sourceKey = channel->key = key;
            channel->velocity = int(std::min(note.velocity, 127u));
            SetSweep(*channel, key, note.duration);
            UpdateGain(*channel);
            UpdatePitch(*channel);
            channel->synth.Tick();
            if (channel->synth.Active())
                player.activeVoices_ |= 1u << unsigned(channel - player.voices_.begin());
        }
    };

    void TickSequence()
    {
        for (auto& voice : voices_) {
            if (!voice.synth.Active()) continue;
            auto& part = tracks_[voice.part];
            if (!voice.sweepMs && voice.sweepElapsed < voice.sweepDuration) {
                voice.AdvanceSweep(1);
                Sink{*this, part}.UpdatePitch(voice);
            }
            if (voice.ticks && !--voice.ticks && !part.tied) voice.synth.Release();
        }
        for (auto& part : tracks_) {
            if (!part.track.Active()) continue;
            Sink sink{*this, part};
            // Wii 8009B368 advances the volume ramp before parsing that tick.
            if (part.volume.elapsed < part.volume.duration) {
                ++part.volume.elapsed;
                sink.UpdateGains();
            }
            if (!part.track.Tick(sink)) failed_ = true;
            if (!part.track.Active() && part.tied) sink.ReleaseTrack();
        }
    }

    Cue cue_;
    Bytes instruments_, waves_;
    WaveSource waveSource_;
    const EnvelopeTable* envelopes_ = nullptr;
    std::array<Part, 16> tracks_{};
    std::array<Channel, 16> voices_{};
    std::array<int16_t, 16> variables_{};
    uint32_t random_ = 0;
    unsigned activeVoices_ = 0;
    float ambientPan_ = 0.f;
    unsigned sequenceTick_ = 0;
    unsigned rate_ = 0, sequenceClock_ = 0, envelopeClock_ = 0, unsupported_ = 0;
    bool failed_ = false;
};

}
