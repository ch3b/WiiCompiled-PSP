#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace PspLicenceSave {

// The RFL default records have six consecutive CreateIDs and a shared name.
inline constexpr std::array<uint8_t, 8> kFirstGuestId{0x80, 0, 0, 0, 0xec, 0xff, 0x82, 0xd2};
inline constexpr char16_t kGuestName[] = u"no name";
inline constexpr unsigned kGuestCount = 6;

// The serialized RKPD stride differs from the in-memory LicenceMgr stride.
inline constexpr unsigned kSlots = 4;
inline constexpr unsigned kLicenceStride = 36032;
inline constexpr unsigned kCoreBytes = 0x28000;
inline constexpr unsigned kChecksumOffset = kCoreBytes - sizeof(uint32_t);
inline constexpr unsigned kDriftOffset = 0xf2;

inline uint32_t ReadWord(const uint8_t* at)
{
    return (uint32_t(at[0]) << 24) | (uint32_t(at[1]) << 16) | (uint32_t(at[2]) << 8) | at[3];
}

inline void WriteWord(uint8_t* at, uint32_t value)
{
    for (unsigned i = 0; i < sizeof(value); ++i)
        at[i] = uint8_t(value >> ((sizeof(value) - 1 - i) * 8));
}

inline uint32_t CoreChecksum(std::span<const uint8_t> bytes)
{
    uint32_t crc = 0xffffffffu;
    for (const auto value : bytes) {
        crc ^= value;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

inline bool ValidCore(std::span<const uint8_t> core)
{
    return core.size() == kCoreBytes && !std::memcmp(core.data(), "RKSD0006", 8) &&
           CoreChecksum(core.first(kChecksumOffset)) == ReadWord(core.data() + kChecksumOffset);
}

inline void SetChecksum(std::span<uint8_t, kCoreBytes> core)
{
    WriteWord(core.data() + kChecksumOffset, CoreChecksum(core.first(kChecksumOffset)));
}

inline void ResetLicence(std::span<uint8_t, kLicenceStride> rkpd)
{
    std::fill(rkpd.begin(), rkpd.end(), 0);
    // RKSYS::ResetRKPD sets Manual Drift, 5000 VS/Battle ratings, and
    // the four mode defaults (player count has separate serialized bits).
    WriteWord(rkpd.data() + 0x80, 0x50081000);
    WriteWord(rkpd.data() + 0x84, 0x50081000);
    WriteWord(rkpd.data() + 0xb0, 0x13881388);
    rkpd[0xea] = 0x80;
}

inline void ResetCore(std::span<uint8_t, kCoreBytes> core)
{
    std::fill(core.begin(), core.end(), 0);
    std::memcpy(core.data(), "RKSD0006", 8);

    for (unsigned slot = 0; slot < kSlots; ++slot)
        ResetLicence(std::span<uint8_t, kLicenceStride>(core.data() + slot * kLicenceStride + 8, kLicenceStride));

    // RKSYS::Reset also initializes the PAL global ghost directory.
    auto* global = core.data() + 0x23308;
    std::memcpy(global, "RKGD", 4);
    WriteWord(global + 4, 39);
    for (unsigned entry = 0; entry < 10; ++entry)
        WriteWord(global + 8 + entry * 900, 0xffffffffu);
    core[0x26b0a] = 0x20;
    SetChecksum(core);
}

enum class EditResult { Invalid, Unchanged, Changed };

inline EditResult CreateGuestLicence(std::span<uint8_t> core, unsigned slot, unsigned guest)
{
    if (slot >= kSlots || guest >= kGuestCount || !ValidCore(core)) return EditResult::Invalid;
    const std::span<uint8_t, kLicenceStride> rkpd(core.data() + slot * kLicenceStride + 8, kLicenceStride);
    // An empty slot has zero magic. Preserve unknown nonzero record types.
    if (ReadWord(rkpd.data())) return EditResult::Invalid;
    ResetLicence(rkpd);
    std::memcpy(rkpd.data(), "RKPD", 4);
    std::copy(kFirstGuestId.begin(), kFirstGuestId.end(), rkpd.begin() + 40);
    rkpd[43] = uint8_t(guest);
    for (unsigned i = 0; i < std::size(kGuestName); ++i) {
        rkpd[20 + 2 * i] = uint8_t(kGuestName[i] >> 8);
        rkpd[21 + 2 * i] = uint8_t(kGuestName[i]);
    }
    // The initialized PAL licence writes the defaults for RKPD_55f0 and
    // RKPD_5680 in its first WriteToRKPD. ResetRKPD itself leaves them zero.
    std::fill_n(rkpd.begin() + 0x55f0, 64, uint8_t{0x80});
    WriteWord(rkpd.data() + 0x5680, 0x0e210000);
    SetChecksum(core.first<kCoreBytes>());
    return EditResult::Changed;
}

struct CupAward {
    uint8_t trophy{}, rank{};
    bool completed = false;
};

// The PAL RKPD cup table has eight 96-byte entries per engine class.
inline constexpr unsigned kEngineClasses = 4, kCups = 8;
inline constexpr unsigned CupEntryOffset(unsigned engine, unsigned cup)
{
    return 8 + (engine * kCups + cup) * 96;
}

inline CupAward ReadCupAward(std::span<const uint8_t> slot, unsigned engine, unsigned cup)
{
    if (engine >= kEngineClasses || cup >= kCups) return {};
    const unsigned entry = CupEntryOffset(engine, cup);
    if (slot.size() <= entry + 0x212) return {};
    const auto* bytes = slot.data() + entry;
    return {uint8_t(bytes[0x20f] >> 6), uint8_t(bytes[0x211] & 0x0f), bool(bytes[0x212] & 0x80)};
}

inline bool UpdateGrandPrixUnlocks(std::span<uint8_t, kLicenceStride> licence, unsigned engine)
{
    // Pages::Unlock selects the four cup checks in 80860F2C, then maps
    // them to the serialized completion bits via 80862AB8.
    auto* first = licence.data() + 0x38;
    auto* second = first + sizeof(uint32_t);
    const auto oldFirst = ReadWord(first);
    const auto oldSecond = ReadWord(second);
    auto flags = oldFirst;
    auto extendedFlags = oldSecond;
    const auto podium = [&](unsigned cup) {
        const auto award = ReadCupAward(licence, engine, cup);
        return award.completed && award.trophy < 3;
    };
    if (podium(0) && podium(1)) flags |= 1u << (14 + engine);
    if (podium(2)) flags |= 1u << (18 + engine);
    if (podium(4) && podium(5)) flags |= 1u << (22 + engine);
    if (podium(6)) flags |= 1u << (26 + engine);
    // Special and Lightning podiums unlock mixed vehicles in 50cc and 100cc.
    if (engine < 2 && podium(3) && podium(7)) flags |= 1u << (30 + engine);

    const auto gold = [&](unsigned cup) {
        const auto award = ReadCupAward(licence, engine, cup);
        return award.completed && award.trophy == 0;
    };
    const auto oneStar = [&](unsigned firstCup, unsigned lastCup) {
        for (unsigned cup = firstCup; cup <= lastCup; ++cup) {
            const auto award = ReadCupAward(licence, engine, cup);
            if (!award.completed || award.rank > 2) return false;
        }
        return true;
    };

    // Grand Prix branches in Pages::Unlock (80860F2C). The bit numbers
    // follow its completion table (80862AB8).
    struct GoldUnlock { unsigned engine, cup, bit; };
    constexpr GoldUnlock goldUnlocks[] = {
        {1, 6, 0}, {0, 7, 4}, {2, 3, 6}, {0, 2, 9}, {1, 3, 12},
        {3, 7, 36}, {0, 6, 37}, {2, 6, 38}, {0, 3, 40}, {2, 7, 42},
        {2, 2, 43}, {3, 6, 45}, {1, 7, 46}, {3, 2, 48}, {1, 2, 49},
        {3, 3, 51},
    };
    for (const auto& unlock : goldUnlocks) {
        if (unlock.engine != engine || !gold(unlock.cup)) continue;
        if (unlock.bit < 32) flags |= 1u << unlock.bit;
        else extendedFlags |= 1u << (unlock.bit - 32);
    }

    if (engine == 0 && oneStar(0, 3)) flags |= 1u << 2;
    if (engine == 1 && oneStar(4, 7)) flags |= 1u << 5;
    if (engine == 2 && oneStar(0, 3)) flags |= 1u << 8;
    if (engine == 3 && oneStar(0, 7)) flags |= 1u << 11;
    if (engine == 0 && oneStar(4, 7)) extendedFlags |= 1u << (34 - 32);
    if (engine == 2 && oneStar(4, 7)) extendedFlags |= 1u << (41 - 32);
    if (engine == 1 && oneStar(0, 3)) extendedFlags |= 1u << (47 - 32);

    // The Mirror check requires Gold on every 150cc cup.
    constexpr unsigned mirrorBit = 52 - 32;
    if (engine == 2 && !(extendedFlags & (1u << mirrorBit))) {
        bool allGold = true;
        for (unsigned cup = 0; cup < kCups; ++cup) allGold &= gold(cup);
        if (allGold) extendedFlags |= 1u << mirrorBit;
    }
    if (flags == oldFirst && extendedFlags == oldSecond) return false;
    WriteWord(first, flags);
    WriteWord(second, extendedFlags);
    return true;
}

inline EditResult SetCupAward(std::span<uint8_t> core, unsigned slot, unsigned engine, unsigned cup,
                              CupAward award)
{
    if (slot >= kSlots || engine >= kEngineClasses || cup >= kCups ||
        !award.completed || award.trophy > 3 || award.rank > 8 || !ValidCore(core))
        return EditResult::Invalid;
    auto* licence = core.data() + slot * kLicenceStride;
    if (std::memcmp(licence + 8, "RKPD", 4)) return EditResult::Invalid;

    // AwardResults::InitRank (805BD050) retains the better trophy and
    // rank independently. Their lower numerical values are better.
    const auto previous = ReadCupAward({licence, kLicenceStride}, engine, cup);
    const unsigned trophy = previous.completed ? std::min(previous.trophy, award.trophy) : award.trophy;
    const unsigned rank = previous.completed ? std::min(previous.rank, award.rank) : award.rank;
    const bool changed = !previous.completed || previous.trophy != trophy || previous.rank != rank;
    if (changed) {
        auto* entry = licence + CupEntryOffset(engine, cup);
        entry[0x20f] = (entry[0x20f] & 0x3f) | (trophy << 6);
        entry[0x211] = (entry[0x211] & 0xf0) | rank;
        entry[0x212] |= 0x80;
    }
    const bool unlocked = UpdateGrandPrixUnlocks(std::span<uint8_t, kLicenceStride>(licence, kLicenceStride), engine);
    if (!changed && !unlocked) return EditResult::Unchanged;
    SetChecksum(core.first<kCoreBytes>());
    return EditResult::Changed;
}

inline EditResult SetDefaultDrift(std::span<uint8_t> core, unsigned slot, unsigned selection)
{
    if (slot >= kSlots || selection > 1 || !ValidCore(core)) return EditResult::Invalid;
    const unsigned start = slot * kLicenceStride;
    if (std::memcmp(core.data() + start + 8, "RKPD", 4)) return EditResult::Invalid;

    // RKSYS::LicenseMgr::WriteDefaultDrift stores Automatic=1, Manual=2
    // in the high two bits of the big-endian field.
    auto& packed = core[start + kDriftOffset];
    const uint8_t updated = (packed & 0x3f) | ((selection + 1) << 6);
    if (packed == updated) return EditResult::Unchanged;
    packed = updated;

    SetChecksum(core.first<kCoreBytes>());
    return EditResult::Changed;
}

} // namespace PspLicenceSave
