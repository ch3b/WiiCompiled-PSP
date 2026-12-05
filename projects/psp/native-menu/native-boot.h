#pragma once

#include <array>
#include <cstdint>

inline constexpr unsigned PspRaceDriverWeights[] = {
    1, 0, 2, 2, 0, 0, 0, 1, 0, 2, 1, 2, 0, 0, 0, 1, 1, 1, 1, 2, 1, 2, 2, 2,
};

// Stock PAL IDs. An unset guest Mii means the first licence already exists.
struct PspRaceRequest {
    unsigned engine = 0;
    unsigned driver = 0;
    unsigned vehicle = 0;
    unsigned drift = 0;
    unsigned cup = 0;
    int guestMii = -1;
    bool mixedVehicles = false;
    std::array<char16_t, 11> localMiiName{};
    bool localMiiDefault = false;
    uint32_t unlockedDrivers = 0;
    uint64_t eligibleOpponentVehicles = 0;
};

const PspRaceRequest* PspPendingRace();
void PspFinishRaceHandoff();

#if MKW_PSP_NATIVE_DRIVE
bool PspHomeExitRequested();
#endif

struct PspGrandPrixResult {
    unsigned engine, cup, roundsFinished;
    uint8_t trophy, rank;
};

enum class PspGrandPrixSaveResult : uint8_t { Ineligible, Failed, Unchanged, Written };

// Call at native cup completion with the result's calculated trophy and rank.
PspGrandPrixSaveResult PspSaveCompletedGrandPrix(const PspGrandPrixResult& result);
