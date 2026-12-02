#include "boot_race.h"

#include "abi_bridge.h"
#include "guest_abi/guest_region.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "runtime_log.h"

#include <array>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

constexpr std::string_view kOption = "--race";
constexpr uint32_t kLuigiCircuit = 0x08;
constexpr uint32_t kLastRaceCourse = 0x1F;

// Racedata (menu scenario, copied into the race scenario by Racedata::InitRace)
constexpr uint32_t kMenuScenarioOffset = 0xC10;
constexpr uint32_t kPlayersOffset = 0x8;
constexpr uint32_t kPlayerSize = 0xF0;
constexpr uint32_t kPlayerKartOffset = 0x8;
constexpr uint32_t kPlayerCharacterOffset = 0xC;
constexpr uint32_t kPlayerTypeOffset = 0x10;
constexpr uint32_t kPlayerControllerChannelOffset = 0x6;
constexpr uint32_t kPlayerCount = 12;
constexpr uint32_t kSettingsOffset = 0xB48;

constexpr uint32_t kSectionPadOffset = 0x34;
constexpr uint32_t kFirstGcnControllerId = 0x124;
constexpr uint32_t kSectionP1Vs = 0x20;

enum : uint32_t { kPlayerRealLocal = 0, kPlayerCpu = 1 };
enum : uint32_t { kGameModeVs = 1, kCc150 = 2, kCpuHard = 2, kItemsBalanced = 0 };

struct Racer {
    uint32_t character;
    uint32_t kart;
};

// Standard kart matching each character's weight class.
constexpr std::array<Racer, 12> kRacers{{
    {0x00, 0x01}, // Mario
    {0x07, 0x01}, // Luigi
    {0x10, 0x01}, // Peach
    {0x0A, 0x01}, // Yoshi
    {0x0F, 0x01}, // Daisy
    {0x08, 0x00}, // Toad
    {0x06, 0x00}, // Baby Mario
    {0x0E, 0x00}, // Koopa Troopa
    {0x03, 0x02}, // Bowser
    {0x09, 0x02}, // Donkey Kong
    {0x0B, 0x02}, // Wario
    {0x16, 0x02}, // Funky Kong
}};

std::optional<uint32_t> g_course;
bool g_cpuDriven = false;
bool g_traceCpuInputs = false;

struct CpuInputTrace {
    struct RacerTrace {
        uint32_t controller = 0;
        unsigned tick = 0;
    };
    // Allow three minutes per racer and keep the capture independent of the renderer.
    static constexpr unsigned kMaxTicks = 60 * 180;
    std::array<RacerTrace, kPlayerCount> racers{};
    std::FILE* file = nullptr;
    std::FILE* statsFile = nullptr;
    std::FILE* itemRngFile = nullptr;
    unsigned statsCount = 0;
    unsigned itemRngSequence = 0;

    ~CpuInputTrace() {
        if (file) std::fclose(file);
        if (statsFile) std::fclose(statsFile);
        if (itemRngFile) std::fclose(itemRngFile);
    }

    void Record(uint32_t controller, uint32_t input) {
        for (unsigned slot = 0; slot < racers.size(); ++slot) {
            auto& racer = racers[slot];
            if (racer.controller && racer.controller != controller) continue;
            racer.controller = controller;
            if (racer.tick >= kMaxTicks) return;
            std::fprintf(file, "%u,%u,%u,%u,%.9g,%.9g,%u,%u,%u,%u,%u\n", slot, racer.tick++,
                         unsigned(Memory::Read16(input + 4)), unsigned(Memory::Read16(input + 6)),
                         std::bit_cast<float>(Memory::Read32(input + 8)),
                         std::bit_cast<float>(Memory::Read32(input + 12)),
                         unsigned(Memory::Read8(input + 16)), unsigned(Memory::Read8(input + 17)),
                         unsigned(Memory::Read8(input + 18)), unsigned(Memory::Read8(input + 19)),
                         unsigned(Memory::Read8(input + 20)));
            if (racer.tick % 60 == 0) std::fflush(file);
            return;
        }
    }

    void RecordStats(uint32_t vehicle, uint32_t driver, uint32_t stats) {
        if (statsCount >= 256) return;
        constexpr unsigned kStatsBytes = 396;
        for (unsigned offset = 0; offset < kStatsBytes; offset += 4) {
            std::fprintf(statsFile, "%u,%u,%u,%u,%08x\n", statsCount, vehicle, driver,
                         offset, Memory::Read32(stats + offset));
        }
        ++statsCount;
        std::fflush(statsFile);
    }

    void RecordItemRng(const char* event, unsigned sequence, uint32_t tick,
                       const std::array<uint32_t, 6>& args, uint32_t caller, uint32_t result,
                       uint32_t streamA, uint32_t hiA, uint32_t loA,
                       uint32_t streamB, uint32_t hiB, uint32_t loB, unsigned selected) {
        std::fprintf(itemRngFile, "%s,%u,%u,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,"
                     "%08x,%08x,%08x,%08x,%08x,%08x,%u\n",
                     event, sequence, tick, args[0], args[1], args[2], args[3],
                     args[4], args[5], caller, result, streamA, hiA, loA,
                     streamB, hiB, loB, selected);
    }
};
CpuInputTrace g_cpuInputTrace;

#if !defined(MKW_PSP_RUNTIME)
struct RaceRandomState {
    uint32_t address = 0;
    uint32_t high = 0;
    uint32_t low = 0;
};

struct RaceRandomSnapshot {
    RaceRandomState a, b;
    uint32_t tick = 0;
    unsigned selected = 0;
};

RaceRandomState ReadRaceRandom(uint32_t raceinfo, unsigned slot) {
    RaceRandomState state;
    if (raceinfo && Memory::TryRead32(raceinfo + slot, state.address) && state.address) {
        Memory::TryRead32(state.address + 8, state.high);
        Memory::TryRead32(state.address + 12, state.low);
    }
    return state;
}

RaceRandomSnapshot TakeRaceRandomSnapshot(uint32_t raceinfo) {
    RaceRandomSnapshot snapshot;
    snapshot.a = ReadRaceRandom(raceinfo, 4);
    snapshot.b = ReadRaceRandom(raceinfo, 8);
    if (raceinfo) {
        Memory::TryRead32(raceinfo + 32, snapshot.tick);
        // DriverMgr::GetRaceinfoRandom, PAL 807BD718. Inspect its two
        // mode bytes rather than making an extra guest call.
        snapshot.selected = (Memory::Read8(0x809C38B9u) || Memory::Read8(0x809C38BCu)) ? 8 : 4;
    }
    return snapshot;
}

uint32_t CurrentRaceinfo() {
    uint32_t raceinfo = 0;
    Memory::TryRead32(0x809BD730u, raceinfo);
    return raceinfo;
}

void RecordItemSnapshot(const char* event, unsigned sequence,
                        const std::array<uint32_t, 6>& args, uint32_t caller,
                        uint32_t result, const RaceRandomSnapshot& snap) {
    g_cpuInputTrace.RecordItemRng(event, sequence, snap.tick, args, caller, result,
                                 snap.a.address, snap.a.high, snap.a.low,
                                 snap.b.address, snap.b.high, snap.b.low, snap.selected);
}

void TraceItemDecision(const char* begin, const char* end, GuestFunctions::Entry original, CpuContext* ctx) {
    if (!g_cpuInputTrace.itemRngFile) {
        original(ctx);
        return;
    }
    const std::array<uint32_t, 6> args{
        ctx->gpr[3], ctx->gpr[4], ctx->gpr[5], ctx->gpr[6], ctx->gpr[7], ctx->gpr[8]
    };
    const uint32_t caller = ctx->lr;
    const unsigned sequence = ++g_cpuInputTrace.itemRngSequence;
    const uint32_t raceinfo = CurrentRaceinfo();
    const auto before = TakeRaceRandomSnapshot(raceinfo);
    original(ctx);
    const auto after = TakeRaceRandomSnapshot(raceinfo);
    RecordItemSnapshot(begin, sequence, args, caller, 0, before);
    RecordItemSnapshot(end, sequence, args, caller, ctx->gpr[3], after);
}

RaceRandomSnapshot TakeScenarioSeeds(uint32_t scenario) {
    RaceRandomSnapshot snapshot;
    snapshot.a.low = Memory::Read32(scenario + kSettingsOffset + 44);
    snapshot.b.low = Memory::Read32(scenario + kSettingsOffset + 48);
    return snapshot;
}

void RecordItemSeeds(const char* event, unsigned sequence, uint32_t scenario, uint32_t caller,
                     const RaceRandomSnapshot& snapshot) {
    const uint32_t settings = scenario + kSettingsOffset;
    // Seed rows have the scenario, course, main mode, auxiliary mode, and
    // flags in r3..r7. The two configured seeds occupy the low-word columns.
    const std::array<uint32_t, 6> args{scenario, Memory::Read32(settings), Memory::Read32(settings + 8),
                                       Memory::Read32(settings + 12), Memory::Read32(settings + 40), 0};
    RecordItemSnapshot(event, sequence, args, caller, 0, snapshot);
}
#endif

uint32_t ParseCourse(std::string_view text) {
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    uint32_t course = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), course, base);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size() || course > kLastRaceCourse) {
        throw std::invalid_argument("--race expects a race course id from 0 to 0x1F");
    }
    return course;
}

void SetUpMenuScenario(uint32_t course) {
    const uint32_t racedata = Memory::Read32(MKW_GADDR(809BD728));
    if (racedata == 0) {
        throw std::runtime_error("--race: Racedata does not exist yet at SectionMgr::Init");
    }
    const uint32_t scenario = racedata + kMenuScenarioOffset;
    for (uint32_t i = 0; i < kRacers.size(); ++i) {
        const uint32_t player = scenario + kPlayersOffset + i * kPlayerSize;
        Memory::Write32(player + kPlayerKartOffset, kRacers[i].kart);
        Memory::Write32(player + kPlayerCharacterOffset, kRacers[i].character);
        Memory::Write32(player + kPlayerTypeOffset, i == 0 ? kPlayerRealLocal : kPlayerCpu);
    }
    const uint32_t settings = scenario + kSettingsOffset;
    Memory::Write32(settings + 0x00, course);
    Memory::Write32(settings + 0x04, kCc150);
    Memory::Write32(settings + 0x08, kGameModeVs);
    Memory::Write32(settings + 0x0C, 0);
    Memory::Write32(settings + 0x14, kCpuHard);
    Memory::Write32(settings + 0x18, kItemsBalanced);
    Memory::Write8(settings + 0x24, 0);
    Memory::Write8(settings + 0x25, 3);
    Memory::Write32(settings + 0x28, 0);
}

} // namespace

namespace BootRace {

bool ParseArgument(std::string_view arg) {
    if ((arg == "--race-cpu-trace" || arg == "--trace-gameplay") && !g_traceCpuInputs) {
        g_cpuInputTrace.file = std::fopen("wii-cpu-input.csv", "w");
        g_cpuInputTrace.statsFile = std::fopen("wii-kart-stats.csv", "w");
        if (!g_cpuInputTrace.file || !g_cpuInputTrace.statsFile) {
            throw std::runtime_error("Cannot open WiiCompiled race trace CSV files");
        }
        std::fputs("controller,tick,buttons,buttons_raw,stick_x,stick_y,raw_x,raw_y,trick,trick_raw,flags\n",
                   g_cpuInputTrace.file);
        std::fputs("sample,vehicle,driver,byte_offset,word_hex\n", g_cpuInputTrace.statsFile);
        std::fflush(g_cpuInputTrace.file);
        std::fflush(g_cpuInputTrace.statsFile);
#if !defined(MKW_PSP_RUNTIME)
        if (GuestRegion::Current() == GuestRegion::Id::Pal) {
            g_cpuInputTrace.itemRngFile = std::fopen("wii-item-rng.csv", "w");
            if (!g_cpuInputTrace.itemRngFile)
                throw std::runtime_error("Cannot open WiiCompiled item RNG trace CSV file");
            std::setvbuf(g_cpuInputTrace.itemRngFile, nullptr, _IOFBF, 64 * 1024);
            std::fputs("event,sequence,race_tick,r3,r4,r5,r6,r7,r8,caller,result,"
                       "stream_a,state_a_hi,state_a_lo,stream_b,state_b_hi,state_b_lo,selected_slot\n",
                       g_cpuInputTrace.itemRngFile);
        }
#endif
        g_traceCpuInputs = true;
    }
    if (arg == "--trace-gameplay") return true;
    if (arg == "--race-cpu" || arg == "--race-cpu-trace") {
        g_cpuDriven = true;
        if (!g_course) {
            g_course = kLuigiCircuit;
        }
        return true;
    }
    if (!arg.starts_with(kOption)) {
        return false;
    }
    const std::string_view rest = arg.substr(kOption.size());
    if (rest.empty()) {
        g_course = kLuigiCircuit;
    } else if (rest.front() == '=') {
        g_course = ParseCourse(rest.substr(1));
    } else {
        return false;
    }
    return true;
}

bool Requested() {
    return g_course.has_value();
}

} // namespace BootRace

// ArgumentParser::parse, picks the boot section in SectionMgr::Init.
extern "C" void ArgumentParser_Parse_805b9344(CpuContext* ctx) {
    static bool consumed = false;
    if (!g_course || consumed) {
        MKW_GUEST_FUNC(805B9344)(ctx);
        return;
    }
    consumed = true;
    SetUpMenuScenario(*g_course);

    if (!g_cpuDriven) {
        const uint32_t sectionMgr = Memory::Read32(MKW_GADDR(809C1E38));
        if (sectionMgr == 0) {
            throw std::runtime_error("--race: SectionMgr instance is not set at SectionMgr::Init");
        }
        ctx->gpr[3] = sectionMgr + kSectionPadOffset;
        ctx->gpr[4] = 0;
        ctx->gpr[5] = kFirstGcnControllerId;
        MKW_GUEST_FUNC(8061B490)(ctx);
    }

    RT_LOGF("boot-race", "booting into 1P VS on course 0x%02X%s\n", *g_course, g_cpuDriven ? " (CPU driven)" : "");
    ctx->gpr[3] = kSectionP1Vs;
}
REGISTER_NATIVE_FUNCTION_AS(0x805B9344, ArgumentParser_Parse_805b9344, "ArgumentParser_Parse_805b9344");

// --race-cpu hands the local racer to the CPU driver while it keeps its camera and HUD.

// Trace the original AI output where the port hands it to the controller holder.
extern "C" void AIControllerHolder_CopyCPUInputs_805219ac(CpuContext* ctx) {
    if (g_traceCpuInputs && ctx->gpr[3] && ctx->gpr[4]) {
        g_cpuInputTrace.Record(ctx->gpr[3], ctx->gpr[4]);
    }
    MKW_GUEST_NEXT(805219AC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x805219AC, AIControllerHolder_CopyCPUInputs_805219ac,
                           "AIControllerHolder_CopyCPUInputs_805219ac");

extern "C" void Kart_ComputeStats_80591fa4(CpuContext* ctx) {
    const uint32_t vehicle = ctx->gpr[3];
    const uint32_t driver = ctx->gpr[4];
    MKW_GUEST_NEXT(80591FA4)(ctx);
    if (g_traceCpuInputs && ctx->gpr[3]) g_cpuInputTrace.RecordStats(vehicle, driver, ctx->gpr[3]);
}
REGISTER_NATIVE_WRAPPER_AS(0x80591FA4, Kart_ComputeStats_80591fa4, "Kart_ComputeStats_80591fa4");

// RacedataScenario::InitScreens; local racers keep no real controller channel.
extern "C" void RacedataScenario_InitScreens_8052f4e8(CpuContext* ctx) {
    if (!g_cpuDriven) {
        MKW_GUEST_NEXT(8052F4E8)(ctx);
        return;
    }
    const uint32_t players = ctx->gpr[3] + kPlayersOffset;
    std::array<uint8_t, kPlayerCount> channels{};
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        channels[i] = Memory::Read8(players + i * kPlayerSize + kPlayerControllerChannelOffset);
    }
    MKW_GUEST_NEXT(8052F4E8)(ctx);
    for (uint32_t i = 0; i < kPlayerCount; ++i) {
        const uint32_t player = players + i * kPlayerSize;
        if (Memory::Read32(player + kPlayerTypeOffset) == kPlayerRealLocal) {
            Memory::Write8(player + kPlayerControllerChannelOffset, channels[i]);
        }
    }
}
REGISTER_NATIVE_WRAPPER_AS(0x8052F4E8, RacedataScenario_InitScreens_8052f4e8, "RacedataScenario_InitScreens_8052f4e8");

// KartAIController::IsCPU
extern "C" void KartAIController_IsCPU_8072624c(CpuContext* ctx) {
    MKW_GUEST_FUNC(8072624C)(ctx);
    if (g_cpuDriven) {
        ctx->gpr[3] = 1;
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8072624C, KartAIController_IsCPU_8072624c, "KartAIController_IsCPU_8072624c");

// Kart::Link::IsCPU; bit 0 marks a CPU racer, bit 1 the local one.
extern "C" void KartLink_IsCPU_80590664(CpuContext* ctx) {
    MKW_GUEST_FUNC(80590664)(ctx);
    if (g_cpuDriven) {
        ctx->gpr[3] = ctx->gpr[0] & 3;
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x80590664, KartLink_IsCPU_80590664, "KartLink_IsCPU_80590664");

// RacedataScenario::InitRNG; fixed seeds keep --race-cpu runs repeatable for benchmarking.
extern "C" void RacedataScenario_InitRng_8052f924(CpuContext* ctx) {
    const uint32_t scenario = ctx->gpr[3];
#if !defined(MKW_PSP_RUNTIME)
    const unsigned sequence = g_cpuInputTrace.itemRngFile ? ++g_cpuInputTrace.itemRngSequence : 0;
    const uint32_t caller = ctx->lr;
    const auto before = sequence ? TakeScenarioSeeds(scenario) : RaceRandomSnapshot{};
#endif
    MKW_GUEST_FUNC(8052F924)(ctx);
#if !defined(MKW_PSP_RUNTIME)
    if (sequence) {
        RecordItemSeeds("seed-before", sequence, scenario, caller, before);
        RecordItemSeeds("seed-stock", sequence, scenario, caller, TakeScenarioSeeds(scenario));
    }
#endif
    if (g_cpuDriven) {
        Memory::Write32(scenario + kSettingsOffset + 0x2C, 0x74A1B095u);
        Memory::Write32(scenario + kSettingsOffset + 0x30, 0x1234567u);
#if !defined(MKW_PSP_RUNTIME)
        if (sequence) RecordItemSeeds("seed-cpu-override", sequence, scenario, caller, TakeScenarioSeeds(scenario));
#endif
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8052F924, RacedataScenario_InitRng_8052f924, "RacedataScenario_InitRng_8052f924");

#if !defined(MKW_PSP_RUNTIME)
extern "C" void Raceinfo_Init_805327a0(CpuContext* ctx) {
    if (!g_cpuInputTrace.itemRngFile) {
        MKW_GUEST_NEXT(805327A0)(ctx);
        return;
    }
    const uint32_t raceinfo = ctx->gpr[3];
    const uint32_t caller = ctx->lr;
    const unsigned sequence = ++g_cpuInputTrace.itemRngSequence;
    MKW_GUEST_NEXT(805327A0)(ctx);
    RecordItemSnapshot("raceinfo-init", sequence, {raceinfo}, caller, 0, TakeRaceRandomSnapshot(raceinfo));
}
REGISTER_NATIVE_WRAPPER_AS(0x805327A0, Raceinfo_Init_805327a0, "Raceinfo_Init_805327a0");

extern "C" void SlotData_DecideItem_807bb42c(CpuContext* ctx) {
    TraceItemDecision("award-before", "award-after", &MKW_GUEST_NEXT(807BB42C), ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807BB42C, SlotData_DecideItem_807bb42c, "SlotData_DecideItem_807bb42c");

extern "C" void SlotData_DecideRouletteItem_807bb8d0(CpuContext* ctx) {
    TraceItemDecision("preview-before", "preview-after", &MKW_GUEST_NEXT(807BB8D0), ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x807BB8D0, SlotData_DecideRouletteItem_807bb8d0, "SlotData_DecideRouletteItem_807bb8d0");
#endif

// SectionPad::GetFirstDeactivatedPad; a CPU driven racer needs no controller.
extern "C" void SectionPad_GetFirstDeactivatedPad_8061b9bc(CpuContext* ctx) {
    MKW_GUEST_FUNC(8061B9BC)(ctx);
    if (g_cpuDriven) {
        ctx->gpr[3] = static_cast<uint32_t>(-1);
    }
}
REGISTER_NATIVE_FUNCTION_AS(0x8061B9BC, SectionPad_GetFirstDeactivatedPad_8061b9bc,
                            "SectionPad_GetFirstDeactivatedPad_8061b9bc");
