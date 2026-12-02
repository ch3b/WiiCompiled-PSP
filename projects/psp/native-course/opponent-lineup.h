#pragma once

#include "course-bank.h"

#include <array>
#include <bit>
#include <optional>
#include <random>

namespace PspOpponentLineup {

inline constexpr unsigned WeightClassCount = 3;
inline constexpr unsigned kMaxRacersPerWeightClass = 4;
using Lineup = std::array<PspCourseBank::RacerPair, PspCourseBank::MaxRacers>;
using DriverWeights = std::span<const unsigned, PspKartBank::DriverCount>;

// The caller supplies the current licence and race's eligible IDs. The bank
// supplies the existing model pairs, including driver/vehicle compatibility.
inline std::optional<Lineup> Select(
    std::span<const PspKartBank::Entry> entries, PspCourseBank::RacerPair player,
    DriverWeights weights, uint32_t eligibleDrivers, uint64_t eligibleVehicles, uint32_t seed)
{
    if (player.driver >= weights.size() || player.vehicle >= PspKartBank::VehicleCount ||
        weights[player.driver] >= WeightClassCount)
        return std::nullopt;

    std::array<uint64_t, PspKartBank::DriverCount> vehicleMasks{};
    bool playerInBank = false;
    for (const auto& entry : entries) {
        if (entry.driver >= weights.size() || entry.vehicle >= PspKartBank::VehicleCount)
            return std::nullopt;
        if (entry.driver == player.driver && entry.vehicle == player.vehicle) playerInBank = true;
        vehicleMasks[entry.driver] |= uint64_t{1} << entry.vehicle;
    }
    if (!playerInBank) return std::nullopt;

    std::array<std::array<uint8_t, PspKartBank::DriverCount>, WeightClassCount> drivers{};
    std::array<unsigned, WeightClassCount> remaining{}, selected{};
    for (unsigned driver = 0; driver < weights.size(); ++driver) {
        const auto weight = weights[driver];
        vehicleMasks[driver] &= eligibleVehicles;
        if (driver == player.driver || !(eligibleDrivers & (uint32_t{1} << driver)) ||
            !vehicleMasks[driver]) continue;
        if (weight >= WeightClassCount) return std::nullopt;
        drivers[weight][remaining[weight]++] = uint8_t(driver);
    }

    std::mt19937 random(seed);
    const auto draw = [&](unsigned count) {
        return std::uniform_int_distribution<unsigned>(0, count - 1)(random);
    };
    Lineup lineup{};
    lineup[0] = player;
    ++selected[weights[player.driver]];
    for (unsigned slot = 1; slot < lineup.size(); ++slot) {
        std::array<unsigned, WeightClassCount> available{};
        unsigned count = 0;
        for (unsigned weight = 0; weight < WeightClassCount; ++weight) {
            if (remaining[weight] && selected[weight] < kMaxRacersPerWeightClass)
                available[count++] = weight;
        }
        if (!count) return std::nullopt;

        const auto weight = available[draw(count)];
        const auto index = draw(remaining[weight]);
        const auto driver = drivers[weight][index];
        drivers[weight][index] = drivers[weight][--remaining[weight]];
        ++selected[weight];

        auto vehicles = vehicleMasks[driver];
        for (unsigned index = draw(std::popcount(vehicles)); index; --index) {
            vehicles &= vehicles - 1;
        }
        lineup[slot] = {driver, uint8_t(std::countr_zero(vehicles))};
    }
    return lineup;
}

} // namespace PspOpponentLineup
