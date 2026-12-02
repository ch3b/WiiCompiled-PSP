#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <span>

#include <pspgu.h>
#include <psputils.h>

// The caller keeps each sublist and its vertex and texture storage alive until
// the enclosing GE list finishes. Start a new generation after retiring that
// list. Emit requires a currently open GU_DIRECT list and normal call mode.
class PspGeCallRuns {
public:
    static constexpr unsigned MaxCalls = 48;

    bool Emit(std::span<const uint32_t* const> sublists, unsigned generation)
    {
        if (sublists.empty()) return true;
        if (sublists.size() > MaxCalls) return EmitIndividually(sublists);
        if (sublists.size() == 1) return sceGuCallList(sublists.front()) >= 0;

        uint32_t index = sublists.size();
        for (const auto* list : sublists)
            index = (index << 3) ^ (index >> 29) ^ (uintptr_t(list) >> 6);
        auto& run = runs_[index % runs_.size()];
        const auto bytes = sublists.size_bytes();
        if (run.count != sublists.size() || std::memcmp(run.sublists.data(), sublists.data(), bytes)) {
            if (run.generation == generation) return EmitIndividually(sublists);
            sceKernelDcacheWritebackInvalidateRange(run.commands.data(), sizeof(run.commands));
            if (sceGuStart(GU_CALL, run.commands.data()) < 0) return false;
            const bool encoded = EmitIndividually(sublists);
            const int used = sceGuFinish();
            if (!encoded || used < 0 || unsigned(used) > sizeof(run.commands)) return false;

            std::memcpy(run.sublists.data(), sublists.data(), bytes);
            run.count = sublists.size();
        }
        run.generation = generation;
        if (sceGuCallList(run.commands.data()) < 0) return false;
        ++submittedRuns_;
        return true;
    }

    unsigned SubmittedRuns() const noexcept { return submittedRuns_; }

private:
    static bool EmitIndividually(std::span<const uint32_t* const> sublists)
    {
        for (const auto* list : sublists)
            if (sceGuCallList(list) < 0) return false;
        return true;
    }

    struct Run {
        // Two GE words per GU_CALL_NORMAL plus its terminating RET.
        alignas(64) std::array<uint32_t, 128> commands{};
        std::array<const uint32_t*, MaxCalls> sublists{};
        unsigned count = 0;
        unsigned generation = 0;
    };

    std::array<Run, 16> runs_{};
    unsigned submittedRuns_ = 0;
};
