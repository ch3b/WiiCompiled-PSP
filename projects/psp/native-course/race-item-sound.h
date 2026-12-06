#pragma once

#include "item-sound-device.h"
#include "item-sound-spatial.h"
#include "item-sound-stream.h"
#include "item-actors/banana-flight.h"
#include "race-log.h"

#include <bit>
#include <cstdio>
#include <utility>
#include <vector>

namespace ItemSound {

class RaceAudio {
public:
    bool Load()
    {
        if (!Read("audio-item-sequences.psp", sequences_) || !Read("audio-item-envelopes.psp", envelope_) ||
            !Read("audio-item-instruments.psp", instruments_) || !Read("audio-item-waves.psp", waves_, 648 * 1024) ||
            !Read("audio-roulette-instruments.psp", rouletteInstruments_) ||
            !Read("audio-roulette-waves.psp", rouletteWaves_) ||
            !Read("audio-item-spatial.psp", spatial_) || !ValidSpatialSize(spatial_.size()) ||
            !streamedWaves_.Open("audio-item-stream.psp") || !table_.Bind(envelope_)) {
            RaceLog("item-audio unavailable: resource missing or invalid\n");
            return false;
        }
        banks_[0] = {0x59, instruments_, waves_, streamedWaves_.Source()};
        banks_[1] = {0x2b0, rouletteInstruments_, rouletteWaves_};
        unsigned bankCount = 2;
        const auto dash = FindCue(sequences_, Device::VehicleDashCue);
        if (!dash.sequence.empty() && dash.bank == VehicleDashBank &&
            spatial_.size() == Device::RenderedCueCapacity * SpatialFields &&
            Read("audio-vehicle-dash-instruments.psp", dashInstruments_) &&
            Tagged(dashInstruments_, "WCITBNK1", 16) &&
            Read("audio-vehicle-dash-waves.psp", dashWaves_) &&
            Tagged(dashWaves_, "WCITEMS1", 12)) {
            banks_[bankCount++] = {VehicleDashBank, dashInstruments_, dashWaves_};
        }
        const bool ready = device_.Start(sequences_, std::span(banks_).first(bankCount), table_);
        dashAvailable_ = ready && bankCount == 3;
        RaceLog("item-audio-dash-bank ready=%u\n", unsigned(dashAvailable_));

        if (!ready) RaceLog("item-audio unavailable: output worker failed to start\n");
        return ready;
    }

    void SetListener(ScePspFVector3 eye, ScePspFVector3 right, ScePspFVector3 forward)
    {
        listener_ = {eye.x * 100.f, eye.y * 100.f, eye.z * 100.f};
        right_ = right;
        forward_ = forward;
        listenerReady_ = true;
        const auto active = device_.ActiveBoxes();
        for (unsigned word = 0; word < active.size(); ++word) {
            for (uint32_t mask = active[word]; mask; mask &= mask - 1) {
                const unsigned box = 32 * word + std::countr_zero(mask);
                const auto [gain, pan] = MixSettings(Device::BoxCue, &boxPositions_[box]);
                device_.UpdateBox(box, gain, pan);
            }
        }
    }

    static void Play(void* context, unsigned cue, unsigned racer, const Banana::Vector* position)
    {
        if (cue == Device::VehicleDashCue) {
            PlayVehicleDash(context, racer, position);
            return;
        }
        auto& audio = *static_cast<RaceAudio*>(context);
        const auto [gain, pan] = audio.MixSettings(cue, position);
        // The item collision cue uses KartActor::StartNewSoundLimited.
        const bool queued = (cue == 271 || cue == 272) ? audio.device_.PlayNew(cue, racer, gain, pan) :
                                         audio.device_.Play(cue, gain, pan);
        if (queued) RaceLog("item-audio-queued id=%u racer=%u\n", cue, racer);
    }

    static void PlayVehicleDash(void* context, unsigned racer, const Banana::Vector* position)
    {
        auto& audio = *static_cast<RaceAudio*>(context);
        if (!audio.dashAvailable_) return;
        constexpr unsigned cue = Device::VehicleDashCue;
        const auto [gain, pan] = audio.MixSettings(cue, position);
        if (audio.device_.PlayNew(cue, racer, gain, pan))
            RaceLog("item-audio-queued id=%u racer=%u\n", cue, racer);
    }

    static void PlayBox(void* context, unsigned box, unsigned racer, const Banana::Vector& source)
    {
        auto& audio = *static_cast<RaceAudio*>(context);
        constexpr unsigned Cue = Device::BoxCue;
        if (box >= Device::BoxCount) return;
        audio.boxPositions_[box] = source;
        const auto [gain, pan] = audio.MixSettings(Cue, &source);
        // Object::StartSoundLimited limits repeated cues on the same actor.
        if (audio.device_.PlayNew(Cue, box, gain, pan))
            RaceLog("item-audio-queued id=%u racer=%u box=%u\n", Cue, racer, box);
    }

    static void Hold(void* context, unsigned cue, unsigned racer, const Banana::Vector* position)
    {
        auto& audio = *static_cast<RaceAudio*>(context);
        if (!position) {
            audio.device_.Release(cue, racer);
            return;
        }
        // ItemAlterationMgr routes the local Star and Mega state to the item player.
        // Other karts use their positional KartActor for the same cues.
        const bool localItemMusic = racer == 0 && (cue == 270 || cue == 274);
        const auto [gain, pan] = audio.MixSettings(cue, localItemMusic ? nullptr : position);
        audio.device_.Hold(cue, racer, gain, pan);
    }

    void ReportRendered()
    {
        const unsigned boxUpdates = device_.BoxMixUpdates();
        if (boxUpdates && !reportedBoxUpdate_) {
            RaceLog("item-audio box-spatial-update=%u\n", boxUpdates);
            reportedBoxUpdate_ = true;
        }
        const unsigned held = device_.DeferredHolds();
        if (held != reportedDeferredHolds_) {
            RaceLog("item-audio hold-deferred=%u\n", held);
            reportedDeferredHolds_ = held;
        }
        const unsigned dropped = device_.DroppedEvents();
        if (dropped != reportedDropped_) {
            RaceLog("item-audio queue-dropped=%u\n", dropped);
            reportedDropped_ = dropped;
        }
        const unsigned peak = device_.OutputPeak();
        if (peak > reportedPeak_) {
            reportedPeak_ = peak;
            RaceLog("item-audio pcm-peak=%u full-scale=32768\n", peak);
        }
        if (const int error = device_.OutputError(); error && !reportedOutputError_) {
            reportedOutputError_ = true;
            RaceLog("item-audio output-error=%08x\n", unsigned(error));
        }
        for (const unsigned cue : {226u, 227u, 244u, 247u, 248u, 249u, 250u, 251u, 256u, 257u, 259u, 260u, 261u, 263u, 265u, 266u,
                                   268u, 269u, 270u, 271u, 272u, 273u, 274u, 275u, 276u, 278u, 279u, 282u, 283u, 284u, 285u, 286u, 287u, 288u, 289u, 290u, 291u, 292u, 293u, 294u, 295u, Device::VehicleDashCue}) {
            const auto count = device_.RenderedCues(cue);
            if (count == reported_[cue]) continue;
            reported_[cue] = count;
            RaceLog("item-audio-output id=%u count=%u\n", cue, count);
        }
    }

private:
    static constexpr unsigned LegacySpatialCues = 296, VehicleDashBank = 0x1b3;
    static constexpr unsigned SpatialFields = 3;

    static constexpr bool ValidSpatialSize(size_t size)
    {
        return size == LegacySpatialCues * SpatialFields ||
               size == Device::RenderedCueCapacity * SpatialFields;
    }

    std::pair<float, float> MixSettings(unsigned cue, const Banana::Vector* position) const
    {
        float gain = 1.f, pan = 0.f;
        if (position && listenerReady_ && cue != 226 && cue < spatial_.size() / SpatialFields) {
            const float dx = position->x - listener_.x;
            const float dy = position->y - listener_.y;
            const float dz = position->z - listener_.z;
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            // Audio::Manager initializes these from StaticR at 808A1F68.
            const auto* settings = spatial_.data() + cue * SpatialFields;
            if (!(settings[2] & 1))
                gain = DistanceGain(distance, {1000.f, 2000.f, settings[0], settings[1]});
            if (!(settings[2] & 2)) {
                const auto dot = [&](ScePspFVector3 axis) { return dx * axis.x + dy * axis.y + dz * axis.z; };
                pan = ListenerPan(dot(right_), dot(forward_), distance, 500.f);
            }
        }
        return {gain, pan};
    }

    static bool Read(const char* path, std::vector<uint8_t>& result, long limit = 512 * 1024)
    {
        auto* file = std::fopen(path, "rb");
        if (!file) return false;
        std::fseek(file, 0, SEEK_END);
        const long length = std::ftell(file);
        const bool sized = length > 0 && length <= limit && !std::fseek(file, 0, SEEK_SET);
        if (sized) result.resize(unsigned(length));
        const bool loaded = sized && std::fread(result.data(), result.size(), 1, file) == 1;
        std::fclose(file);
        return loaded;
    }

    std::vector<uint8_t> sequences_, envelope_, instruments_, waves_, rouletteInstruments_, rouletteWaves_, spatial_;
    std::vector<uint8_t> dashInstruments_, dashWaves_;
    std::array<Banana::Vector, Device::BoxCount> boxPositions_{};
    Banana::Vector listener_{};
    ScePspFVector3 right_{}, forward_{};
    bool listenerReady_ = false, dashAvailable_ = false;
    EnvelopeTable table_;
    std::array<Device::Bank, 3> banks_{};
    std::array<unsigned, Device::RenderedCueCapacity> reported_{};
    unsigned reportedPeak_ = 0, reportedDropped_ = 0, reportedDeferredHolds_ = 0;
    bool reportedOutputError_ = false, reportedBoxUpdate_ = false;
    StreamedWaves streamedWaves_;
    Device device_;
};

}
