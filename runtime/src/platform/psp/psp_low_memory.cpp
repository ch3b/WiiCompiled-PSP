#include "system_bridge.h"
#include "recomp_mod_loader.h"
#include "runtime_product.h"
#include "runtime_log.h"
#include "timebase_contract.h"
#include <iostream>
#include <vector>

// MEM2 space reserved at startup for the runtime FST.
extern "C" uint32_t g_dvdFstReservedBase = 0;
extern "C" uint32_t g_dvdFstReservedSize = 0;

void SystemBridge::SeedLowMemDefaults(const Memory::Config& config) {

    const auto* mem1Region = FindRegionConfig(config, "MEM1");
    const auto* mem2Region = FindRegionConfig(config, "MEM2");
    const uint32_t mem1Size = mem1Region ? static_cast<uint32_t>(mem1Region->sizeBytes) : 0;
    const uint32_t mem2Size = mem2Region ? static_cast<uint32_t>(mem2Region->sizeBytes) : 0;

    struct SeedEntry {
        uint32_t address;
        uint32_t value;
        const char* label;
        bool force = false;
    };

    std::vector<SeedEntry> entries;
    constexpr uint32_t kMem1ArenaLoDefault = 0x80399180u;
    uint32_t mem1ArenaHiDefault = 0x817f0520u;
    constexpr uint32_t kBusClockHz =
        static_cast<uint32_t>(TimeBaseContract::kBusClockHz);
    constexpr uint32_t kCpuClockHz = kBusClockHz * 3u;
    // Mario Kart Wii boots under IOS36. These are the IOS kernel values that
    // Dolphin exposes in low memory for IOS36 (VersionInfo.cpp). SDK helpers
    // read them through the 0xC0000000 MEM1 alias.
    constexpr uint32_t kIos36Version = 0x00240E18u;
    constexpr uint32_t kIos36Date = 0x00030110u;

    constexpr uint32_t kMem2LoFloor = 0x90000800u;
    // Reserve enough guest memory for the runtime-built DVD FST.
#if defined(MKW_PSP_RUNTIME)
    // PSP publishes the original PAL disc table (64,224 bytes).
    constexpr uint32_t kDvdFstReserveSize = 0x10000u;
#else
    constexpr uint32_t kDvdFstReserveSize = 0x200000u;
#endif
    // IOS36 reserves 128 KiB for IPC immediately below a 128 KiB IOS-owned
    // block. Dolphin's RAM override preserves both sizes and moves them to the
    // top of the expanded MEM2 mapping.
    constexpr uint32_t kIPCArenaSize = 0x20000u;
    constexpr uint32_t kIosReservedSize = 0x20000u;

    // The boot code exposes the current disc ID in low memory before DVDInit.
    // Retro Rewind reads the region byte directly from here while building its
    // Retro-WFC payload URL, and OSGetAppGamename reads the app code mirrors
    // at 0x80003180/0x80003194 while building NAS auth fields.
    entries.push_back({0x80000000u, 0x524D4350u, "Disc game code"}); // RMCP
    entries.push_back({0x80000004u, 0x30310100u, "Disc maker/id"});  // 01 + disc 1
    entries.push_back({0x80003180u, 0x524D4350u, "OS app game code"}); // RMCP
    entries.push_back({0x80003194u, 0x524D4350u, "OS app gamename"});  // RMCP
    if (RuntimeProduct::IsRetroRewind()) {
        entries.push_back({0x800017D8u, 0x00000001u, "Retro Rewind recomp runtime marker", true});
    }

    for (const auto& reservation : RecompMod::MemoryReservations()) {
        if (reservation.start >= kMem1ArenaLoDefault &&
            reservation.start < mem1ArenaHiDefault &&
            reservation.end <= 0x81800000u) {
            mem1ArenaHiDefault = reservation.start;
            RT_LOG(RT_TAG_MOD) << "Reserved MEM1 range 0x" << std::hex << std::uppercase
                      << reservation.start << "-0x" << reservation.end
                      << " for " << reservation.name
                      << "; MEM1 arena hi now 0x" << mem1ArenaHiDefault
                      << std::dec << std::nouppercase << std::endl;
        }
    }

    // Seed OS clock values used by SDK timing helpers (OSBusClock/OSClock).
    entries.push_back({0x800000F8u, kBusClockHz, "__OSBusClock"});
    entries.push_back({0x800000FCu, kCpuClockHz, "__OSClock"});
    entries.push_back({0x80003140u, kIos36Version, "IOS36 version"});
    entries.push_back({0x80003144u, kIos36Date, "IOS36 date"});

    if (mem1Size != 0) {
        const uint32_t mem1End = Memory::kMem1CachedBase + mem1Size;
        entries.push_back({0x80000028u, mem1Size, "Legacy MEM1 size", true});
        entries.push_back({0x80000030u, kMem1ArenaLoDefault, "Legacy MEM1 arena lo", true});
        entries.push_back({0x80000034u, mem1ArenaHiDefault, "Legacy MEM1 arena hi", true});
        entries.push_back({0x800000F0u, mem1Size, "Legacy simulated MEM1 size", true});
        entries.push_back({0x80003100u, mem1Size, "Physical MEM1 size", true});
        entries.push_back({0x80003104u, mem1Size, "Simulated MEM1 size", true});
        entries.push_back({0x80003108u, mem1End, "MEM1 end", true});
        entries.push_back({0x8000310Cu, kMem1ArenaLoDefault, "MEM1 arena lo", true});
        entries.push_back({0x80003110u, mem1ArenaHiDefault, "MEM1 arena hi", true});
    }

    if (mem2Size != 0) {
        const uint32_t physicalMem2End = Memory::kMem2CachedBase + mem2Size;
        const uint32_t iosReservedLo = physicalMem2End - kIosReservedSize;
        const uint32_t mem2End = iosReservedLo;
        const uint32_t ipcBufHi = mem2End;
        const uint32_t ipcBufLo = ipcBufHi - kIPCArenaSize;
        // Reserve FST memory before guest code can use this part of the arena.
        g_dvdFstReservedSize = kDvdFstReserveSize;
        g_dvdFstReservedBase = ipcBufLo - kDvdFstReserveSize;
        const uint32_t mem2ArenaHi = g_dvdFstReservedBase;

        entries.push_back({0x80003118u, mem2Size, "Physical MEM2 size", true});
        entries.push_back({0x8000311Cu, mem2Size, "Simulated MEM2 size", true});
        entries.push_back({0x80003120u, mem2End, "MEM2 end", true});
        entries.push_back({0x80003124u, kMem2LoFloor, "MEM2 arena lo", true});
        entries.push_back({0x80003128u, mem2ArenaHi, "MEM2 arena hi", true});
        entries.push_back({0x80003130u, ipcBufLo, "IPC Buffer lo", true});
        entries.push_back({0x80003134u, ipcBufHi, "IPC Buffer hi", true});
        entries.push_back({0x80003138u, 0x00000002u, "Hollywood revision", true});
        entries.push_back({0x80003148u, iosReservedLo, "IOS reserved lo", true});
        entries.push_back({0x8000314Cu, physicalMem2End, "IOS reserved hi", true});
    }

    bool patchedAny = false;
    size_t seededCount = 0;
    for (const auto& entry : entries) {
        if (entry.value == 0) continue;

        // Only patch if the address is mapped
        if (!Memory::Contains(entry.address, sizeof(uint32_t))) continue;

        // Only patch if currently zero (don't overwrite if OS already initialized)
        if (!entry.force && Memory::Read32(entry.address) != 0) continue;

        Memory::Write32(entry.address, entry.value);
        patchedAny = true;
        ++seededCount;
    }

    if (seededCount != 0) {
        RT_LOG(RT_TAG_RUNTIME) << "Seeded " << seededCount << " low-memory default(s)" << std::endl;
    }

    if (patchedAny && mem2Size != 0) {
        const uint32_t patchedLo = Memory::Read32(0x80003124u);
        const uint32_t patchedHi = Memory::Read32(0x80003128u);
        const uint32_t patchedSize = Memory::Read32(0x8000311Cu);
        RT_LOG(RT_TAG_RUNTIME) << "MEM2 defaults active -> size=" << (patchedSize / (1024 * 1024))
                  << " MB, arena 0x" << std::hex << std::uppercase << patchedLo
                  << " - 0x" << patchedHi << std::dec << std::nouppercase << std::endl;
    }
}

const Memory::RegionConfig* SystemBridge::FindRegionConfig(const Memory::Config& config, std::string_view name) {
    for (const auto& region : config.regions) {
        if (region.name == name) {
            return &region;
        }
    }
    return nullptr;
}
