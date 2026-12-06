#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace PspGrandPrixMerit {

enum Source : unsigned {
    Timing = 1u << 0,
    Controller = 1u << 1,
    Boosts = 1u << 2,
    Offroad = 1u << 3,
    ItemHits = 1u << 4,
    EffectContacts = 1u << 5,
    DamageCollisions = 1u << 6,
    Respawns = 1u << 7,
    AllSources = Timing | Controller | Boosts | Offroad | ItemHits | EffectContacts |
                 DamageCollisions | Respawns,
};

class ObjectWallEffect {
public:
    void Update(float speed, bool beforeRespawn, bool overZipper, bool bullet)
    {
        speed_ = speed;
        beforeRespawn_ = beforeRespawn;
        if (!bullet) {
            cachedOverZipper_ = overZipper;
            age_ = std::min(age_ + 1, 100u);
        }
    }

    bool Contact(bool overZipper, bool zipperBoost, int zipperBoostFrames)
    {
        // PAL Effects::Player::806A6334 and Kart::Link::8059184C.
        if (beforeRespawn_ || speed_ <= 30.0f || age_ <= 30) return false;
        age_ = 0;
        return !cachedOverZipper_ && !overZipper && (!zipperBoost || zipperBoostFrames >= 3);
    }

private:
    float speed_ = 0.0f;
    unsigned age_ = 0;
    bool beforeRespawn_ = false;
    bool cachedOverZipper_ = false;
};

class TrackWallEffect {
public:
    // PAL 806A66A4 uses movement speed and its own cooldown.
    bool BushContact(float movementSpeed, bool overZipper, bool zipperBoost, int zipperBoostFrames)
    {
        if (!(movementSpeed >= 0.5f) || bushAge_ <= 30) return false;
        bushAge_ = 0;
        return !cachedOverZipper_ && !overZipper && (!zipperBoost || zipperBoostFrames >= 3);
    }

    static bool RegularContact(unsigned type, unsigned variant)
    {
        // One closest KCL entry reaches PAL Effects::Player::UpdateFromKartCollision.
        switch (type) {
        case 0x0c: return variant != 5; // Variant 5 takes OnBushCollision.
        case 0x0d: return variant == 1 || variant == 2;
        case 0x0f: return true;
        case 0x14: return variant == 7;
        case 0x1e: return variant == 0 || variant == 3;
        default: return false;
        }
    }

    void Contact(unsigned type, unsigned variant)
    {
        contact_ |= RegularContact(type, variant);
    }

    bool Update(float speed, bool beforeRespawn, bool overZipper,
                bool zipperBoost, int zipperBoostFrames, bool bullet)
    {
        // PAL 80693D84 skips the ordinary cooldown tick and contact clear in Bill.
        if (!bullet) {
            age_ = std::min(age_ + 1, 100u);
            bushAge_ = std::min(bushAge_ + 1, 100u);
            // PAL 806946BC copies the effect-state flag from status bit 42.
            cachedOverZipper_ = overZipper;
        }
        const bool triggers = contact_ && !beforeRespawn && speed > 30.0f && age_ > 30;
        if (!bullet) contact_ = false;
        if (!triggers) return false;
        age_ = 0;
        return !cachedOverZipper_ && !overZipper && (!zipperBoost || zipperBoostFrames >= 3);
    }

private:
    unsigned age_ = 0;
    unsigned bushAge_ = 0;
    bool contact_ = false;
    bool cachedOverZipper_ = false;
};

struct RaceInputs {
    uint32_t frames, leadingFrames;
    uint32_t miniTurbos, itemsHit, offroad, effectContacts, collisions;
    uint16_t respawns;
    bool startBoost, wheelController, driftTypeFlag;
};

// RaceinfoPlayer::ComputeGPRank (805368F8), for offline GP. The extra
// +24 statistic is disabled by the original cadence in 50cc.
inline int RaceMerit(const RaceInputs& in, unsigned referenceFrames)
{
    const auto reference = static_cast<float>(referenceFrames);
    const int time = int(1000.0f * (reference - static_cast<float>(in.frames)) / reference);
    const int lead = int(150u * in.leadingFrames / referenceFrames);
    const auto merit = int64_t(time) + lead + 25 * int(in.startBoost) + in.miniTurbos +
            in.itemsHit - in.offroad - in.effectContacts - in.collisions - 70 * int(in.respawns) +
            10 * int(in.wheelController) + 25 * int(in.driftTypeFlag);
    return int(std::clamp<int64_t>(merit, -50, 250));
}

struct MeritRange {
    int minimum, maximum;
};

// PAL object reaction member table at 808B551C. Only these handlers
// return an action, or use the separate reaction-20 shrink path.
constexpr bool ObjectDamageCandidate(unsigned reaction)
{
    switch (reaction) {
    case 9: case 10: case 11: case 13: case 14: case 15: case 16: case 17:
    case 20: case 21: case 25: case 30: case 31: case 32:
        return true;
    default:
        return false;
    }
}

class ObjectWallCooldownBound {
public:
    void Contact(uint32_t tick)
    {
        // PAL Effects::Player object wall age +1973 is incremented once per
        // normal update. The penalty requires age > 30 and resets the age.
        // Taking the earliest candidate maximizes the number of eligible events.
        if (count_ && tick - lastTick_ < 31) return;
        lastTick_ = tick;
        ++count_;
    }

    uint32_t Count() const { return count_; }

private:
    uint32_t lastTick_ = 0;
    uint32_t count_ = 0;
};

struct CollisionCandidates {
    uint32_t bodyMask = 0;
    uint32_t trackWall = 0;
    uint32_t bush = 0;
    uint32_t objectWall = 0;
    ObjectWallCooldownBound objectWallCooldown;
    uint32_t objectDamage = 0;
    uint32_t specialWall = 0;
};

struct PenaltyLimits {
    std::optional<uint32_t> effectContacts;
    std::optional<uint32_t> collisions;
};

// The collision archive and reaction audit covers these 50cc courses only.
inline PenaltyLimits MushroomCollisionLimits(unsigned course, const RaceInputs& measured,
                                              const CollisionCandidates& contacts)
{
    if (course != 8 && course != 1 && course != 2 && course != 4) return {};

    const uint64_t effect = uint64_t(contacts.bodyMask) + contacts.objectWallCooldown.Count();
    const uint64_t damage = uint64_t(contacts.objectDamage) + contacts.specialWall;
    PenaltyLimits limits;
    if (contacts.trackWall <= contacts.bodyMask && contacts.bush <= contacts.bodyMask &&
            contacts.objectWallCooldown.Count() <= contacts.objectWall &&
            effect <= UINT32_MAX && measured.effectContacts <= effect)
        limits.effectContacts = uint32_t(effect);
    if (damage <= UINT32_MAX && measured.collisions <= damage)
        limits.collisions = uint32_t(damage);
    return limits;
}

inline std::optional<MeritRange> RaceMeritRange(const RaceInputs& measured, unsigned referenceFrames,
                                                unsigned sources, PenaltyLimits limits = {})
{
    constexpr auto unresolvedPenalties = EffectContacts | DamageCollisions;
    constexpr auto required = AllSources & ~unresolvedPenalties;
    if (!referenceFrames || (sources & required) != required) return {};
    if ((sources & unresolvedPenalties) == unresolvedPenalties) {
        const int merit = RaceMerit(measured, referenceFrames);
        return MeritRange{merit, merit};
    }

    // Unresolved contacts can only lower the authored merit. Partial contact counts
    // are not authoritative, so neither is used for the upper bound when unverified.
    RaceInputs upper = measured;
    if (!(sources & EffectContacts)) upper.effectContacts = 0;
    if (!(sources & DamageCollisions)) upper.collisions = 0;
    const int maximum = RaceMerit(upper, referenceFrames);
    RaceInputs lower = upper;
    if (!(sources & EffectContacts)) {
        if (!limits.effectContacts) return MeritRange{-50, maximum};
        lower.effectContacts = *limits.effectContacts;
    }
    if (!(sources & DamageCollisions)) {
        if (!limits.collisions) return MeritRange{-50, maximum};
        lower.collisions = *limits.collisions;
    }
    return MeritRange{RaceMerit(lower, referenceFrames), maximum};
}

// PAL course-ID rows from Race/Common.szs ranktimeGP.krt. The native
// Mirror request uses the Wii 150cc column, as for the racing physics.
constexpr unsigned ReferenceFrames(unsigned course, unsigned engine)
{
    constexpr unsigned times[][3]{
        {10300,  8650,  8650}, { 9640,  8650,  7660},
        {11290, 10300,  9310}, {14260, 12610, 11950},
        {12610, 11620, 10630}, {13270, 11950, 11290},
        {13600, 12610, 11620}, {12940, 11620, 11290},
        { 8320,  7990,  6670}, {10630,  9970,  8650},
        {12940, 10960, 10300}, {15580, 14260, 12940},
        {17230, 15580, 14260}, {16900, 15580, 13930},
        {13930, 12610, 11620}, {15250, 13930, 12940},
        { 8980,  8320,  7330}, {11290, 10630,  8980},
        {13600, 12940, 12412}, {14920, 13270, 12940},
        { 7330,  6670,  6010}, {12280, 10630,  9640},
        {14590, 12610, 11620}, {14590, 12280, 11950},
        { 9970,  8320,  7990}, { 6340,  6340,  5680},
        {11290, 10630, 10300}, {14920, 13270, 11950},
        {17230, 15250, 14260}, {15910, 15250, 13270},
        {15910, 13600, 12940}, {12940, 11950, 10960},
    };
    static_assert(sizeof(times) / sizeof(times[0]) == 32);
    if (course >= 32 || engine > 3) return 0;
    return times[course][std::min(engine, 2u)];
}

constexpr uint8_t Trophy(unsigned place)
{
    return uint8_t(std::min(place - 1, 3u));
}

constexpr uint8_t Rank(int merit, unsigned points)
{
    // PAL StaticR tables at 808900C0 and 808900D8.
    constexpr std::array meritThresholds{1000, 700, 400, 200, 0};
    constexpr std::array pointThresholds{60u, 52u, 40u, 20u};
    const auto meritRank = std::ranges::find_if(meritThresholds, [merit](int limit) {
        return merit >= limit;
    }) - meritThresholds.begin();
    const auto pointsPenalty = std::ranges::find_if(pointThresholds, [points](unsigned limit) {
        return points >= limit;
    }) - pointThresholds.begin();
    return uint8_t(std::min<decltype(meritRank)>(meritRank + pointsPenalty, 7));
}
struct FinalAward {
    uint8_t trophy, rank;
};

class CupAwards {
public:
    bool Record(unsigned round, int merit)
    {
        return Record(round, MeritRange{merit, merit});
    }

    bool Record(unsigned round, MeritRange merit)
    {
        if (round != finished_ || round >= 4 ||
            merit.minimum < -50 || merit.maximum > 250 || merit.minimum > merit.maximum) return false;
        ++finished_;
        minMerit_ += merit.minimum;
        maxMerit_ += merit.maximum;
        return true;
    }

    std::optional<FinalAward> Complete(unsigned finalPlace, unsigned points) const
    {
        if (finished_ != 4 || finalPlace == 0 || finalPlace > 12 || points > 60) return {};
        const auto rank = Rank(minMerit_, points);
        if (rank != Rank(maxMerit_, points)) return {};
        return FinalAward{Trophy(finalPlace), rank};
    }

private:
    unsigned finished_ = 0;
    int minMerit_ = 0;
    int maxMerit_ = 0;
};
} // namespace PspGrandPrixMerit

extern "C" void PspGrandPrixItemHit(unsigned slot);
