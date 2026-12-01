#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <memory>
#include <utility>

namespace PspCode {

inline constexpr size_t kMaxBanks = 256;
class Banks {
public:
    using ResolveAddress = uint32_t (*)(uint32_t linkedAddress, void* context);

    explicit Banks(const char* path);
    ~Banks();
    Banks(const Banks&) = delete;
    Banks& operator=(const Banks&) = delete;

    size_t FindBank(uint32_t linkedEntry) const;
    size_t Count() const { return count_; }
    size_t Size(size_t index) const;
    uint32_t Address(size_t index) const;
    void Load(size_t index, std::span<uint32_t> buffer, uint32_t address,
              uint32_t globalPointerDelta, uint32_t residentBase,
              ResolveAddress resolve, void* context);

private:
    struct Bank {
        // V2 packs the compact jump count into recordCount’s high 16 bits.
        uint32_t address, size, offset, recordCount, recordOffset;
    };
    std::FILE* file_;
#if defined(MKW_PSP_RUNTIME)
    int codeFile_ = -1;
#endif
    std::array<Bank, kMaxBanks> banks_{};
    size_t count_ = 0;
    bool compactJumps_ = false;
    mutable size_t lastFoundBank_ = SIZE_MAX;
};

class BankCache {
public:
    // A lease must be released only after the call has returned, including
    // any time it spends suspended in a guest fiber.
    class Lease {
    public:
        Lease(Lease&& other) noexcept;
        ~Lease();
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        uint32_t Entry() const { return entry_; }

    private:
        friend class BankCache;
        Lease(BankCache& cache, size_t slot, uint32_t entry, uint64_t profileStart, uint8_t profileKind)
            : cache_(&cache), slot_(slot), entry_(entry), profileStart_(profileStart),
              profileKind_(profileKind) {}
        BankCache* cache_;
        size_t slot_;
        uint32_t entry_;
        uint64_t profileStart_ = 0;
        uint8_t profileKind_ = 0;
    };

    BankCache(Banks& banks, std::span<uint32_t> memory, uint32_t base,
              size_t slotCount, uint32_t globalPointerDelta, uint32_t residentBase,
              Banks::ResolveAddress resolve, void* context);
    BankCache(Banks& banks, size_t preferredSlots, size_t slotCount, uint32_t globalPointerDelta,
              uint32_t residentBase, Banks::ResolveAddress resolve, void* context);
    BankCache(const BankCache&) = delete;
    BankCache& operator=(const BankCache&) = delete;
    Lease Acquire(uint32_t linkedEntry);
    bool ReleaseOldestIdleAllocation() noexcept;
    size_t ReleaseAllIdleAllocations(size_t& releasedBytes) noexcept;
    void SetSlotLimit(size_t slotLimit) noexcept;
    void SetPreferredSlots(size_t preferredSlots) noexcept {
        if (preferredSlots && preferredSlots <= slotCount_)
            preferredSlots_ = preferredSlots < slotLimit_ ? preferredSlots : slotLimit_;
    }
    size_t AllocatedBytes() const noexcept {
        size_t bytes = 0;
        for (const auto& slot : std::span(slots_).first(slotCount_))
            bytes += slot.allocatedWords * sizeof(uint32_t);
        return bytes;
    }
    size_t ActiveSlots() const noexcept {
        size_t active = 0;
        for (const auto& slot : std::span(slots_).first(slotCount_))
            if (slot.users) ++active;
        return active;
    }
    void LogActiveCodeBanks() const noexcept;

#if defined(MKW_PSP_QA_BANK_CANARY)
    struct ReturnSite {
        uintptr_t address = 0;
        size_t slot = SIZE_MAX;
        size_t bank = SIZE_MAX;
        std::array<uint32_t, 4> words{};
    };
    ReturnSite CaptureReturnSite(uintptr_t address) const noexcept;
    void VerifyReturnSite(const ReturnSite& site) const noexcept;
#endif

private:
    struct DeleteBuffer {
        int partitionBlock = -1;
        void operator()(uint32_t* buffer) const noexcept;
    };
    struct Slot {
        size_t bank = SIZE_MAX;
        size_t users = 0;
        uint64_t lastUse = 0;
        std::unique_ptr<uint32_t[], DeleteBuffer> allocation{nullptr, DeleteBuffer{}};
        size_t allocatedWords = 0;
        uint32_t address = 0;
    };
    void ReleaseSlot(size_t index) noexcept;
    Banks& banks_;
    std::span<uint32_t> memory_;
    uint32_t base_ = 0;
    size_t slotCount_, slotLimit_, slotWords_ = 0;
    size_t preferredSlots_;
    uint32_t gpDelta_;
    uint32_t residentBase_;
    Banks::ResolveAddress resolve_;
    void* context_;
    uint64_t clock_ = 0;
    std::bitset<kMaxBanks> loadedBanks_;
    // Zero means absent; otherwise this stores slot index + 1 for O(1) hits.
    std::array<uint8_t, kMaxBanks> bankSlots_{};
    std::array<Slot, 32> slots_{};
};

void SetActiveBankCache(BankCache& cache);
extern "C" bool PspReleaseIdleCodeBank() noexcept;
extern "C" size_t PspReleaseIdleCodeBanks(size_t* releasedBytes) noexcept;
extern "C" void PspSetPreferredCodeBankSlots(size_t preferredSlots) noexcept;
extern "C" void PspSetCodeBankSlotLimit(size_t slotLimit) noexcept;
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_QA_PERF)
void StartRaceBankProfile() noexcept;
#endif
void LogActiveCodeBanks() noexcept;
BankCache::Lease AcquireBankEntry(uint32_t linkedAddress);

#if defined(MKW_PSP_QA_BANK_CANARY)
class BankReturnGuard {
public:
    explicit BankReturnGuard(void* address) noexcept;
    ~BankReturnGuard() { Verify(); }
    void Verify() const noexcept;
private:
    BankCache::ReturnSite site_;
};

template <typename Function, typename... Args>
decltype(auto) InvokeCheckedBankEntry(void* caller, uint32_t linkedAddress, Args&&... args)
{
    BankReturnGuard callerGuard(caller);
    const auto lease = AcquireBankEntry(linkedAddress);
    callerGuard.Verify();
    const auto function = reinterpret_cast<Function>(static_cast<uintptr_t>(lease.Entry()));
    return function(std::forward<Args>(args)...);
}
#endif

template <typename Function, typename... Args>
decltype(auto) InvokeBankEntry(uint32_t linkedAddress, Args&&... args)
{
    const auto lease = AcquireBankEntry(linkedAddress);
    const auto function = reinterpret_cast<Function>(static_cast<uintptr_t>(lease.Entry()));
    return function(std::forward<Args>(args)...);
}
}
