#pragma once

#include <charconv>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

#include "../native-menu/native-boot.h"
#include "kart-bank.h"

namespace PspDirectCourseQa {

struct Selection {
    unsigned course = 0;
    PspRaceRequest race;
};

inline bool Parse(std::string_view text, Selection& output)
{
    constexpr std::string_view whitespace = " \t\r\n";
    Selection selection;
    for (unsigned* id : {&selection.course, &selection.race.driver, &selection.race.vehicle}) {
        const auto start = text.find_first_not_of(whitespace);
        if (start == text.npos) return false;
        text.remove_prefix(start);
        const auto end = text.find_first_of(whitespace);
        const auto token = text.substr(0, end);
        const auto stop = token.data() + token.size();
        const auto result = std::from_chars(token.data(), stop, *id);
        if (result.ec != std::errc{} || result.ptr != stop) return false;
        text.remove_prefix(token.size());
    }
    if (text.find_first_not_of(whitespace) != text.npos ||
        selection.race.driver >= PspKartBank::DriverCount ||
        selection.race.vehicle >= PspKartBank::VehicleCount)
        return false;
    output = selection;
    return true;
}

inline bool IsPackedPhysicsArchive(const char* path)
{
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path, "rb"), &std::fclose);
    constexpr unsigned char U8Magic[]{0x55, 0xaa, 0x38, 0x2d};
    unsigned char header[32];
    return file && std::fread(header, sizeof(header), 1, file.get()) == 1 &&
        std::memcmp(header, U8Magic, sizeof(U8Magic)) == 0;
}

bool Run(const Selection& selection);

} // namespace PspDirectCourseQa
