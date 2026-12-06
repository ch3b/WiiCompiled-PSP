#pragma once

#include "item-sound-player.h"

#include <array>
#include <atomic>
#include <pspaudio.h>
#include <pspkernel.h>

namespace ItemSound {

class Device {
public:
    static constexpr unsigned BoxCue = 244, BoxCount = 64;
    static constexpr unsigned VehicleDashCue = 412, RenderedCueCapacity = VehicleDashCue + 1;

    struct Bank {
        unsigned id;
        Bytes instruments, waves;
        WaveSource waveSource{};
    };

    Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    ~Device() { Stop(); }

    // Bank storage belongs to the race and must outlive the output worker.
    bool Start(Bytes sequences, std::span<const Bank> banks, const EnvelopeTable& envelopes)
    {
        if (thread_ >= 0 || sequences.empty() || banks.empty() || !envelopes.Valid())
            return false;
        sequences_ = sequences;
        banks_ = banks;
        envelopes_ = &envelopes;
        read_.store(0, std::memory_order_relaxed);
        write_.store(0, std::memory_order_relaxed);
        age_ = 0;
        peak_.store(0, std::memory_order_relaxed);
        dropped_.store(0, std::memory_order_relaxed);
        deferredHolds_.store(0, std::memory_order_relaxed);
        outputError_.store(0, std::memory_order_relaxed);
        for (auto& player : players_) player = {};
        for (auto& word : boxMask_) word.store(0, std::memory_order_relaxed);
        boxUpdates_.store(0, std::memory_order_relaxed);
        for (auto& cue : rendered_) cue.store(0, std::memory_order_relaxed);
        channel_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, Frames, PSP_AUDIO_FORMAT_STEREO);
        if (channel_ < 0) return false;
        wake_ = sceKernelCreateSema("item audio events", 0, 0, 1, nullptr);
        if (wake_ < 0) {
            sceAudioChRelease(channel_);
            channel_ = -1;
            return false;
        }
        sleeping_.store(false, std::memory_order_relaxed);
        SceKernelThreadInfo caller{};
        caller.size = sizeof(caller);
        const int audioPriority = sceKernelReferThreadStatus(sceKernelGetThreadId(), &caller) >= 0
            ? std::clamp(caller.currentPriority, 0x18, 0x24) : 0x20;
        thread_ = sceKernelCreateThread("item audio", ThreadMain, audioPriority - 1, 0x8000,
                                        PSP_THREAD_ATTR_USER, nullptr);
        if (thread_ < 0) {
            DeleteWake();
            sceAudioChRelease(channel_);
            channel_ = -1;
            return false;
        }
        running_.store(true, std::memory_order_release);
        auto* self = this;
        if (sceKernelStartThread(thread_, sizeof(self), &self) < 0) {
            running_.store(false, std::memory_order_release);
            sceKernelDeleteThread(thread_);
            DeleteWake();
            sceAudioChRelease(channel_);
            thread_ = channel_ = -1;
            return false;
        }
        return true;
    }

    // A single producer submits original RSAR sound IDs from race events.
    bool Play(unsigned cue, float gain = 1.f, float pan = 0.f)
    {
        return Queue({cue, NoOwner, gain, pan, Operation::Play});
    }

    bool PlayNew(unsigned cue, unsigned owner, float gain, float pan)
    {
        return Queue({cue, owner, gain, pan, Operation::PlayNew});
    }

    bool UpdateBox(unsigned box, float gain, float pan)
    {
        return Queue({BoxCue, box, gain, pan, Operation::Update});
    }

    std::array<uint32_t, 2> ActiveBoxes() const
    {
        return {boxMask_[0].load(std::memory_order_relaxed),
                boxMask_[1].load(std::memory_order_relaxed)};
    }

    unsigned BoxMixUpdates() const { return boxUpdates_.load(std::memory_order_relaxed); }

    bool Hold(unsigned cue, unsigned owner, float gain, float pan)
    {
        return Queue({cue, owner, gain, pan, Operation::Hold});
    }

    bool Release(unsigned cue, unsigned owner)
    {
        return Queue({cue, owner, 0.f, 0.f, Operation::Release});
    }

    unsigned RenderedCues(unsigned cue) const
    {
        return cue < rendered_.size() ? rendered_[cue].load(std::memory_order_relaxed) : 0;
    }

    unsigned OutputPeak() const { return peak_.load(std::memory_order_relaxed); }
    unsigned DroppedEvents() const { return dropped_.load(std::memory_order_relaxed); }
    unsigned DeferredHolds() const { return deferredHolds_.load(std::memory_order_relaxed); }
    int OutputError() const { return outputError_.load(std::memory_order_relaxed); }

    void Stop()
    {
        if (thread_ < 0) return;
        running_.store(false, std::memory_order_release);
        sceKernelSignalSema(wake_, 1);
        sceKernelWaitThreadEnd(thread_, nullptr);
        DeleteWake();
        sceKernelDeleteThread(thread_);
        sceAudioChRelease(channel_);
        thread_ = channel_ = -1;
    }

private:
    void DeleteWake()
    {
        sceKernelDeleteSema(wake_);
        wake_ = -1;
    }

    static constexpr unsigned NoOwner = 0xffffffffu;
    enum class Operation { Play, PlayNew, Hold, Release, Update };
    struct Event { unsigned cue, owner; float gain, pan; Operation operation; };

    bool Queue(Event event)
    {
        if (!running_.load(std::memory_order_acquire) || thread_ < 0) return false;
        const auto write = write_.load(std::memory_order_relaxed);
        const auto read = read_.load(std::memory_order_acquire);
        // A held cue retries its gain/pan update next tick. Leave room for
        // one-shots and release events, which have no automatic retry.
        constexpr unsigned ReservedEvents = 32;
        if ((event.operation == Operation::Hold || event.operation == Operation::Update) &&
            write - read >= pending_.size() - ReservedEvents) {
            deferredHolds_.store(deferredHolds_.load(std::memory_order_relaxed) + 1,
                                 std::memory_order_relaxed);
            return false;
        }
        if (write - read >= pending_.size()) {
            // Queue has one writer. Publish the total for race diagnostics.
            dropped_.store(dropped_.load(std::memory_order_relaxed) + 1,
                           std::memory_order_relaxed);
            return false;
        }
        pending_[write % pending_.size()] = event;
        write_.store(write + 1, std::memory_order_release);
        if (sleeping_.exchange(false, std::memory_order_acq_rel))
            sceKernelSignalSema(wake_, 1);
        return true;
    }

    void Apply(Event event)
    {
        Slot* restart = nullptr;
        if (event.operation != Operation::Play) {
            for (auto& slot : players_) {
                if (!slot.active || slot.owner != event.owner || slot.cue != event.cue) continue;
                if (event.operation == Operation::PlayNew) {
                    // KartActor::PlayBoostSound restarts a matching dash through sequence tick 48.
                    if (event.cue != VehicleDashCue || slot.player.SequenceTick() > 48) return;
                    restart = &slot;
                    break;
                }
                if (event.operation == Operation::Update) {
                    slot.gain = event.gain;
                    slot.player.SetAmbientPan(event.pan);
                    boxUpdates_.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                if (!slot.held) continue;
                if (event.operation == Operation::Release) {
                    slot.player.Release();
                    slot.owner = NoOwner;
                    slot.held = false;
                } else {
                    slot.gain = event.gain;
                    slot.player.SetAmbientPan(event.pan);
                }
                return;
            }
            if (event.operation == Operation::Release || event.operation == Operation::Update) return;
        }

        const auto cue = FindCue(sequences_, event.cue);
        if (cue.sequence.empty()) return;
        for (const auto& bank : banks_) {
            if (cue.bank != bank.id) continue;
            Slot* target = restart;
            if (!target) for (auto& slot : players_) {
                if (!slot.active) {
                    target = &slot;
                    break;
                }
                if (!target || slot.priority < target->priority ||
                    (slot.priority == target->priority && slot.age < target->age))
                    target = &slot;
            }
            // NW4R SoundPlayer::detail_CanPlaySound permits replacement at
            // equal or greater priority. Equal held cues keep their slots
            // between periodic requests on the PSP's bounded mixer.
            if (target->active && (cue.priority < target->priority ||
                (cue.priority == target->priority && event.operation == Operation::Hold &&
                 target->held)))
                return;
            *target = {};
            if (target->player.Start(cue, bank.instruments, bank.waves, *envelopes_, 44100, event.pan, bank.waveSource)) {
                target->cue = event.cue;
                target->owner = event.owner;
                target->held = event.operation == Operation::Hold;
                target->gain = event.gain;
                target->priority = cue.priority;
                target->age = age_++;
                target->active = true;
                target->unreported = true;
            } else {
                *target = {};
            }
            return;
        }
    }

    static int ThreadMain(SceSize size, void* arguments)
    {
        if (size != sizeof(Device*)) return -1;
        Device* self;
        std::memcpy(&self, arguments, sizeof(self));
        return self->Output();
    }

    int Submit(int16_t* buffer)
    {
        const int result = sceAudioOutputBlocking(channel_, PSP_AUDIO_VOLUME_MAX, buffer);
        if (result < 0) {
            outputError_.store(result, std::memory_order_relaxed);
            running_.store(false, std::memory_order_release);
        }
        return result;
    }

    int Output()
    {
        alignas(64) std::array<std::array<int16_t, Frames * 2>, 2> buffers{};
        std::array<int16_t, Frames * 2> voice{};
        unsigned bufferIndex = 0, peak = 0;
        std::array<int, Frames * 2> sum{};
        while (running_.load(std::memory_order_acquire)) {
            auto read = read_.load(std::memory_order_relaxed);
            const auto write = write_.load(std::memory_order_acquire);
            while (read != write) {
                Apply(pending_[read % pending_.size()]);
                ++read;
            }
            read_.store(read, std::memory_order_release);
            std::array<uint32_t, 2> boxes{};
            for (const auto& slot : players_)
                if (slot.active && slot.cue == BoxCue && slot.owner < BoxCount)
                    boxes[slot.owner / 32] |= uint32_t{1} << (slot.owner % 32);
            for (unsigned i = 0; i < boxes.size(); ++i)
                if (boxMask_[i].load(std::memory_order_relaxed) != boxes[i])
                    boxMask_[i].store(boxes[i], std::memory_order_relaxed);
            if (std::none_of(players_.begin(), players_.end(),
                             [](const Slot& slot) { return slot.active; })) {
                // Recheck after publishing the wait to close the queue/wake race.
                sleeping_.exchange(true, std::memory_order_acq_rel);
                if (read == write_.load(std::memory_order_acquire) &&
                    running_.load(std::memory_order_acquire))
                    sceKernelWaitSema(wake_, 1, nullptr);
                sleeping_.store(false, std::memory_order_release);
                continue;
            }
            sum.fill(0);
            std::array<bool, PlayerCount> audible{};
            for (unsigned slot = 0; slot < players_.size(); ++slot) {
                auto& current = players_[slot];
                if (!current.active) continue;
                current.player.RenderStereo(voice);
                current.active = current.player.Active();
                for (unsigned i = 0; i < sum.size(); ++i) {
                    const int value = int(float(voice[i]) * current.gain);
                    sum[i] += value;
                    audible[slot] |= value != 0;
                }
            }
            // Keep the submitted buffer intact while the next block is mixed.
            auto& out = buffers[bufferIndex];
            unsigned blockPeak = 0;
            for (unsigned i = 0; i < out.size(); ++i) {
                const int sample = std::clamp(sum[i], -32768, 32767);
                out[i] = int16_t(sample);
                blockPeak = std::max(blockPeak, unsigned(std::abs(sample)));
            }
            sceKernelDcacheWritebackRange(out.data(), sizeof(out));
            if (const int result = Submit(out.data()); result < 0) return result;
            bufferIndex ^= 1;
            if (blockPeak > peak) {
                peak = blockPeak;
                peak_.store(peak, std::memory_order_relaxed);
            }
            for (unsigned slot = 0; slot < players_.size(); ++slot) {
                auto& current = players_[slot];
                if (!current.unreported || !audible[slot] || current.cue >= rendered_.size()) continue;
                current.unreported = false;
                rendered_[current.cue].fetch_add(1, std::memory_order_relaxed);
            }
        }
        return 0;
    }

    static constexpr unsigned Frames = 256, PlayerCount = 4;
    Bytes sequences_;
    std::span<const Bank> banks_;
    const EnvelopeTable* envelopes_ = nullptr;
    struct Slot {
        Player player;
        unsigned cue = 0, owner = NoOwner, priority = 0, age = 0;
        float gain = 0.f;
        bool active = false, unreported = false, held = false;
    };
    std::array<Slot, PlayerCount> players_{};
    std::array<std::atomic<unsigned>, RenderedCueCapacity> rendered_{};
    std::array<std::atomic<uint32_t>, 2> boxMask_{};
    std::atomic<unsigned> boxUpdates_{0};
    // A single rendered frame may run multiple 12-racer simulation ticks.
    std::array<Event, 128> pending_{};
    std::atomic<unsigned> read_{0}, write_{0}, peak_{0}, dropped_{0}, deferredHolds_{0};
    std::atomic<int> outputError_{0};
    std::atomic<bool> running_{false};
    unsigned age_ = 0;
    std::atomic<bool> sleeping_{false};
    int thread_ = -1, channel_ = -1, wake_ = -1;
};

}
