#pragma once

#include <cstdint>

// Stock PAL IDs. An unset guest Mii means the first licence already exists.
struct PspRaceRequest {
    unsigned engine = 0;
    unsigned driver = 0;
    unsigned vehicle = 0;
    unsigned drift = 0;
    unsigned cup = 0;
    int guestMii = -1;
    bool mixedVehicles = false;
};

const PspRaceRequest* PspPendingRace();
void PspFinishRaceHandoff();

#if MKW_PSP_NATIVE_DRIVE
bool PspHomeExitRequested();
#endif
