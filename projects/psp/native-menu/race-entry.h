#pragma once

struct CpuContext;
struct PspRaceRequest;

inline constexpr unsigned kGrandPrixRaceSection = 0x19; // Course intro.
inline constexpr unsigned kGrandPrixDriveSection = 0x1e;
inline constexpr unsigned kTimeTrialDriveSection = 0x1f;
inline constexpr unsigned kDirectRaceSection =
#if MKW_PSP_ORIGINAL_RACE_SOLO
    kTimeTrialDriveSection;
#else
    kGrandPrixRaceSection;
#endif

bool PspTryEnterGrandPrixRace(CpuContext& ctx, const PspRaceRequest& request);
void PspTraceMenuRaceSetup();
