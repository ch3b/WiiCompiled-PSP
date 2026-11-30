#include "guest_flat_memory.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
#include <cstdio>

#if defined(MKW_PSP_RUNTIME)
#include <pspsysmem.h>
#endif

// The PSP has no guest-view page protections. Memory's checked read/write paths
// own deferred materialization and RecompMod's executable-write policy.
namespace GuestFlat {
namespace {
struct Store {
    Backing backing;
    uint32_t owner;
    std::vector<uint8_t> bytes;
    size_t requiredBytes = 0;
};
struct Mapping {
    uint32_t base;
    uint64_t size;
    size_t storeIndex;
    uint64_t offset;
};
std::vector<Store> stores;
std::vector<Mapping> mappings;
std::vector<RegionRequest> layout;
bool active = false;

uint64_t PhysicalOffset(const RegionRequest& r) {
    const uint64_t physical = r.base & 0x1fffffffu;
    switch (r.backing) {
    case Backing::Mem1:
        if (physical >= 0x10000000ull || r.size > 0x10000000ull - physical)
            throw std::runtime_error("Invalid MEM1 range");
        return physical;
    case Backing::Mem2:
        if (physical < 0x10000000ull || r.size > 0x20000000ull - physical)
            throw std::runtime_error("Invalid MEM2 range");
        return physical - 0x10000000ull;
    case Backing::Owned:
        return 0;
    }
    throw std::runtime_error("Invalid guest backing kind");
}
}

bool IsActive() { return active; }

void Initialize(const std::vector<RegionRequest>& regions) {
    if (active) {
        const bool same = layout.size() == regions.size() &&
            std::equal(layout.begin(), layout.end(), regions.begin(),
                [](const auto& a, const auto& b) {
                    return a.base == b.base && a.size == b.size && a.backing == b.backing;
                });
        if (!same) throw std::runtime_error("PSP guest layout cannot be remapped");
        return;
    }

    // Build locally so a rejected layout cannot leave partial global state.
    std::vector<Store> nextStores;
    std::vector<Mapping> nextMappings;
    auto nextLayout = regions;
#if defined(MKW_PSP_RUNTIME)
    // Initial PSP-2000 ceiling for guest backing, separate from executable,
    // platform heap, and graphics allocations. This is not a Wii RAM profile.
#if defined(MKW_PSP_MEM2_MIB)
    constexpr uint64_t budget = (25ull + MKW_PSP_MEM2_MIB) * 1024 * 1024
#if defined(MKW_PSP_MEM2_EXTRA_KIB)
        + MKW_PSP_MEM2_EXTRA_KIB * 1024ull
#endif
        ;
#else
    constexpr uint64_t budget = 32ull * 1024 * 1024;
#endif
    uint64_t backingBytes = 0;
#endif
    for (const auto& r : regions) {
        if (r.size == 0) continue;
        if (r.size > kGuestSpaceSize - r.base)
            throw std::runtime_error("Guest memory region exceeds address space");
        for (const auto& prior : nextMappings) {
            if (uint64_t(r.base) < uint64_t(prior.base) + prior.size &&
                uint64_t(prior.base) < uint64_t(r.base) + r.size)
                throw std::runtime_error("Overlapping guest memory regions");
        }
        const uint32_t owner = r.backing == Backing::Owned ? r.base : 0;
        const uint64_t offset = PhysicalOffset(r);
        auto it = std::find_if(nextStores.begin(), nextStores.end(),
            [&](const Store& s) { return s.backing == r.backing && s.owner == owner; });
        if (it == nextStores.end()) {
            nextStores.push_back({r.backing, owner, {}});
            it = nextStores.end() - 1;
        }
        const uint64_t required = offset + r.size;
        if (required > std::numeric_limits<size_t>::max() || required > it->bytes.max_size())
            throw std::runtime_error("Guest backing exceeds host allocation limits");
        if (required > it->requiredBytes) {
#if defined(MKW_PSP_RUNTIME)
            const uint64_t growth = required - it->requiredBytes;
            if (growth > budget - backingBytes)
                throw std::runtime_error("Guest backing exceeds the PSP RAM budget");
            backingBytes += growth;
#endif
            it->requiredBytes = static_cast<size_t>(required);
        }
        nextMappings.push_back({r.base, r.size, static_cast<size_t>(it - nextStores.begin()), offset});
    }
    for (auto& store : nextStores) {
#if defined(MKW_PSP_RUNTIME)
        std::fprintf(stderr,
                     "[PSP guest memory] backing=%u owner=0x%08x bytes=%lu free=%d max=%d\n",
                     static_cast<unsigned>(store.backing), store.owner,
                     static_cast<unsigned long>(store.requiredBytes),
                     sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize());
        std::fflush(stderr);
#endif
        try {
            store.bytes.resize(store.requiredBytes, 0);
        } catch (const std::bad_alloc&) {
#if defined(MKW_PSP_RUNTIME)
            std::fprintf(stderr,
                         "[PSP guest memory] allocation failed: bytes=%lu free=%d max=%d\n",
                         static_cast<unsigned long>(store.requiredBytes),
                         sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize());
            std::fflush(stderr);
#endif
            throw;
        }
    }
    stores = std::move(nextStores);
    mappings = std::move(nextMappings);
    layout = std::move(nextLayout);
    active = true;
}

uint8_t* HostPointer(uint32_t address) {
    for (const auto& m : mappings) {
        if (address >= m.base && uint64_t(address - m.base) < m.size)
            return stores[m.storeIndex].bytes.data() + static_cast<size_t>(m.offset + address - m.base);
    }
    return nullptr;
}

// No hardware protection is needed: every translated WASM access must use
// the checked Memory API. These hooks are for native guest-view protections.
void ProtectDeferredRange(uint32_t, size_t) {}
void UnprotectDeferredRange(uint32_t, size_t) {}
void RegisterExecutableRange(uint32_t, uint32_t) {}
FaultCounters Counters() { return {}; }
void LogFaultSummary() noexcept {}
// A WASM trap cannot be resumed as a native virtual-memory fault.
bool HandleAccessViolation(void*, bool) noexcept { return false; }
} // namespace GuestFlat
