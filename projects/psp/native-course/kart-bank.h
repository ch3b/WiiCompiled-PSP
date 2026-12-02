#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>

namespace PspKartBank {

inline constexpr unsigned DriverCount = 24;
inline constexpr unsigned VehicleCount = 36;
inline constexpr unsigned MaxEntries = DriverCount * 12;

struct Entry {
    uint8_t driver, vehicle;
    uint16_t reserved;
    uint32_t offset, bytes;
};
static_assert(sizeof(Entry) == 12);

class Bank {
public:
    bool Load()
    {
        count_ = 0;
        largest_ = 0;
        file_.reset(std::fopen("karts.psp", "rb"));
        if (!file_ || std::fseek(file_.get(), 0, SEEK_END)) return false;
        const auto size = std::ftell(file_.get());
        if (size < 12 || uint64_t(size) > UINT32_MAX ||
            std::fseek(file_.get(), 0, SEEK_SET))
            return false;
        char magic[8];
        uint32_t count;
        if (std::fread(magic, sizeof(magic), 1, file_.get()) != 1 ||
            std::memcmp(magic, "WCKART01", sizeof(magic)) != 0 ||
            std::fread(&count, sizeof(count), 1, file_.get()) != 1 ||
            count < 2 || count > entries_.size() ||
            std::fread(entries_.data(), sizeof(Entry), count, file_.get()) != count)
            return false;

        std::array<uint64_t, DriverCount> seen{};
        uint32_t next = 12 + count * sizeof(Entry);
        for (const auto& entry : std::span(entries_.data(), count)) {
            if (entry.driver >= DriverCount || entry.vehicle >= VehicleCount || entry.reserved ||
                entry.offset != next || next > uint32_t(size) ||
                entry.bytes < 44 || entry.bytes > uint32_t(size) - next)
                return false;
            const auto bit = uint64_t{1} << entry.vehicle;
            auto& mask = seen[entry.driver];
            if (mask & bit) return false;
            mask |= bit;
            next += entry.bytes;
            if (entry.bytes > largest_) largest_ = entry.bytes;
        }
        // The native two-racer grid always needs Mario and Luigi's standard karts.
        if (next != uint32_t(size) || !(seen[0] & 2) || !(seen[7] & 2)) return false;
        count_ = count;
        return true;
    }

    std::span<const Entry> Entries() const { return {entries_.data(), count_}; }
    size_t Largest() const { return largest_; }

    const Entry* Find(unsigned driver, unsigned vehicle) const
    {
        for (const auto& entry : Entries())
            if (entry.driver == driver && entry.vehicle == vehicle) return &entry;
        return nullptr;
    }

    std::FILE* File() const { return file_.get(); }

private:
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file_{nullptr, &std::fclose};
    std::array<Entry, MaxEntries> entries_{};
    unsigned count_ = 0;
    size_t largest_ = 0;
};

} // namespace PspKartBank
