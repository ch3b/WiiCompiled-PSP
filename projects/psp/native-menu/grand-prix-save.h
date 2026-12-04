#pragma once

#include "licence-save-file.h"
#include "native-boot.h"

namespace PspLicenceSave {

class GrandPrixSave {
public:
    void Begin(unsigned slot, const std::array<uint8_t, 8>& miiId, const PspRaceRequest& race)
    {
        End();
        if (slot >= kSlots || race.engine >= kEngineClasses || race.cup >= kCups ||
            std::all_of(miiId.begin(), miiId.end(), [](uint8_t byte) { return byte == 0; }))
            return;
        slot_ = slot;
        miiId_ = miiId;
        engine_ = race.engine;
        cup_ = race.cup;
    }

    void End() { slot_ = kSlots; }

    PspGrandPrixSaveResult Complete(const PspGrandPrixResult& result)
    {
        // Final place by itself is insufficient. Only four completed rounds
        // of the correct cup and class may consume the active Licence binding.
        if (slot_ >= kSlots || result.roundsFinished != 4 || result.engine != engine_ ||
            result.cup != cup_ || result.trophy > 3 || result.rank > 7)
            return PspGrandPrixSaveResult::Ineligible;
        const CupAward award{result.trophy, result.rank, true};
        const auto saved = UpdateSave([&](std::span<uint8_t> core) {
            if (!ValidCore(core)) return EditResult::Invalid;
            const auto licence = core.subspan(slot_ * kLicenceStride);
            // The slot can have been replaced since it was selected. Do not
            // apply a result to a different Licence occupying that index.
            constexpr unsigned miiIdOffset = 48;
            if (!std::equal(miiId_.begin(), miiId_.end(), licence.begin() + miiIdOffset))
                return EditResult::Invalid;
            return SetCupAward(core, slot_, engine_, cup_, award);
        });
        if (saved == SaveResult::Failed) return PspGrandPrixSaveResult::Failed;
        End();
        return saved == SaveResult::Written ? PspGrandPrixSaveResult::Written : PspGrandPrixSaveResult::Unchanged;
    }

private:
    std::array<uint8_t, 8> miiId_{};
    unsigned slot_ = kSlots, engine_ = 0, cup_ = 0;
};

} // namespace PspLicenceSave
