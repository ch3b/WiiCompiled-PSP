#include "race-entry.h"
#include "native-boot.h"

#include "guest_abi/guest_abi.h"

#include <pspkernel.h>

#include <array>
#include <cstdio>

namespace {
constexpr uint32_t kSectionManager = 0x809c1e38;
constexpr uint32_t kRaceData = 0x809bd728;
constexpr uint32_t kSaveManager = 0x809bd748;
constexpr uint32_t kPadManager = 0x809bd70c;
constexpr uint32_t kLicenceMagic = 0x524b5044;
constexpr uint32_t kRaceSetup = 0xc10;
constexpr uint32_t kCourse = 0x1758;
constexpr uint32_t kEngine = 0x175c;
constexpr uint32_t kMode = 0x1760;
constexpr uint32_t kCpuClass = 0x176c;
constexpr uint32_t kItems = 0x1770;
constexpr uint32_t kCup = 0x1778;
constexpr uint32_t kModeFlags = 0x1780;
constexpr uint32_t kPlayerVehicle = 0xc20;
constexpr uint32_t kPlayerDriver = 0xc24;
constexpr uint32_t kPlayerType = 0xc28;
constexpr uint32_t kPlayerStride = 0xf0;
constexpr unsigned kGrandPrixPlayerCount = 12;
constexpr uint32_t kLocalPlayer = 0, kCpuPlayer = 1;
constexpr uint32_t kEmptyPlayer = 5;
constexpr uint32_t kSlotVehicle = 0x13c;
constexpr uint32_t kSlotDriver = 0x12c;
constexpr uint32_t kSlotCourse = 0x14c;
constexpr uint32_t kSlotEngine = 0x74;

// Stock PAL Grand Prix course table at 0x808ad320. Each cup starts on its
// first course. The race runtime advances this table for subsequent rounds.
constexpr std::array<uint32_t, 8> kFirstCourse = {8, 0, 9, 14, 16, 27, 21, 24};

uint32_t Read(uint32_t address)
{
    uint32_t value = 0;
    if (Memory::TryRead32(address, value)) return value;
    return 0;
}

bool TraceEnabled()
{
    static const bool enabled = [] {
        if (auto* file = std::fopen("qa-direct-race-trace", "rb")) {
            std::fclose(file);
            return true;
        }
        return false;
    }();
    return enabled;
}

void Trace(const char* event, uint32_t manager, uint32_t params, uint32_t race)
{
    if (!TraceEnabled() || !manager || !params || !race) return;
    if (auto* log = std::fopen("native-race-entry.log", "a")) {
        std::fprintf(log,
            "%s us=%u section=%02x next=%02x phase=%u course=%u engine=%u mode=%u cpu=%u "
            "cup=%u flags=%08x driver=%u vehicle=%u player=%u setup=%08x "
            "p-engine=%u p-driver=%u p-vehicle=%u p-course=%u p-drift=%u\n",
            event, unsigned(sceKernelGetSystemTimeLow()), Read(Read(manager)), Read(manager + 0xc),
            Read(manager + 0x30), Read(race + kCourse), Read(race + kEngine), Read(race + kMode),
            Read(race + kCpuClass), Read(race + kCup), Read(race + kModeFlags),
            Read(race + kPlayerDriver), Read(race + kPlayerVehicle), Read(race + kPlayerType),
            Read(race + kRaceSetup), Read(params + kSlotEngine), Read(params + kSlotDriver),
            Read(params + kSlotVehicle), Read(params + kSlotCourse), Read(params + 0x164));
        std::fclose(log);
    }
}

template <uint32_t Address>
void Call(CpuContext& call, uint32_t first, uint32_t second = 0,
          uint32_t third = 0, uint32_t fourth = 0)
{
    call.gpr[3] = first;
    call.gpr[4] = second;
    call.gpr[5] = third;
    call.gpr[6] = fourth;
    InvokeDirectCpu<Address>(&call);
}
} // namespace

void PspTraceMenuRaceSetup()
{
    if (!TraceEnabled()) return;
    const auto manager = Read(kSectionManager);
    Trace("menu-reference", manager, Read(manager + 0x98), Read(kRaceData));
}

bool PspTryEnterGrandPrixRace(CpuContext& ctx, const PspRaceRequest& request)
{
#if !MKW_PSP_DIRECT_RACE
    return false;
#else
    const auto manager = Read(kSectionManager);
    const auto sectionId = Read(ctx.gpr[3]);
    const auto params = Read(manager + 0x98);
    const auto race = Read(kRaceData);
    const auto save = Read(kSaveManager);
    const auto records = Read(save + 0x14);
    const auto pad = Read(kPadManager);
    if (!manager || Read(manager) != ctx.gpr[3] || !params || !race || !save || !records ||
        !pad || Read(records + 8) != kLicenceMagic || Read(manager + 0x30) != 0 ||
        request.cup >= kFirstCourse.size() || request.engine > 3 || request.driver >= 24 ||
        request.vehicle >= 36 || request.drift > 1) return false;
    if (sectionId < 0x3f || (sectionId > 0x43 && sectionId != 0x48)) return false;

    Trace("direct-before", manager, params, race);
    CpuContext call = ctx;
    CpuContextScope scope(&call);
    Call<0x80544cd8>(call, save, 0);  // RKSYS::LicenseMgr::SetCurLicense
    Call<0x805e40a8>(call, params);   // SectionParams::ResetLicenseParams
    Memory::Write8(params + 0x4e8, 0);
    Memory::Write32(params + 0x124, 1); // Local player count.
    Memory::Write32(race + kPlayerType, kLocalPlayer);
    for (unsigned player = 1; player < kGrandPrixPlayerCount; ++player) {
        Memory::Write32(race + kPlayerType + player * kPlayerStride,
                        MKW_PSP_ORIGINAL_RACE_SOLO ? kEmptyPlayer : kCpuPlayer);
    }
    for (unsigned padIndex = 1; padIndex < 4; ++padIndex) {
        Call<0x8061b7c4>(call, manager + 0x34, padIndex); // SectionPad::ResetPad
    }

    const auto course = kFirstCourse[request.cup];
    const auto storedEngine = MKW_PSP_ORIGINAL_RACE_SOLO || request.engine == 3 ? 2 : request.engine;
    Memory::Write32(params + kSlotEngine, storedEngine);
    Memory::Write32(params + kSlotDriver, request.driver);
    Memory::Write32(params + kSlotVehicle, request.vehicle);
    Memory::Write32(params + kSlotCourse, course);

    Memory::Write32(race + kPlayerDriver, request.driver);
    Memory::Write32(race + kPlayerVehicle, request.vehicle);
    Memory::Write32(race + kCourse, course);
    Memory::Write32(race + kEngine, storedEngine);
    Memory::Write32(race + kCpuClass, MKW_PSP_ORIGINAL_RACE_SOLO ? 3 : storedEngine);
    if (MKW_PSP_ORIGINAL_RACE_SOLO) Memory::Write32(race + kItems, 3);
    Memory::Write32(race + kCup, request.cup);
    Memory::Write32(race + kMode, MKW_PSP_ORIGINAL_RACE_SOLO ? 2 : 0);
    const auto flags = Read(race + kModeFlags);
    Memory::Write32(race + kModeFlags, request.engine == 3 ? flags | 1u : flags & ~1u);

    // Match the normal wired controller and drift setup for HUD player zero.
    Memory::Write8(manager + 0x3a, 1);
    Memory::Write8(manager + 0x3b, 0x24);
    Call<0x80524438>(call, pad, 0, 3, 0);
    Call<0x8061b420>(call, manager + 0x34, 0, request.drift == 0);
    Call<0x805e39d8>(call, params);   // SectionParams::CopyMiisToRacedata

    Call<0x80635a3c>(call, manager, kDirectRaceSection, 0);
    if (Read(manager + 0xc) != kDirectRaceSection) {
        Trace("direct-section-refused", manager, params, race);
        return false;
    }
    Call<0x80635ac8>(call, manager, 0, 0xff);
    Trace("direct-queued", manager, params, race);
    return true;
#endif
}
