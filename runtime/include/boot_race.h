#pragma once

#include <string_view>

// `--race[=<course id>]`: boot straight into a 1P VS race instead of the title screen.
// `--race-cpu`: the same, with the local racer driven by the CPU.
// `--race-cpu-trace`: also capture CPU controls and blended kart stats as CSV files.
// `--trace-gameplay`: capture the same data through the normal menu and race flow.
namespace BootRace {
// False when `arg` is not a boot-race option; throws on a malformed one.
bool ParseArgument(std::string_view arg);
bool Requested();
} // namespace BootRace
