#include "CpuRouteLane.hh"

float SeparateRouteLane(unsigned slot, std::uint8_t point, float lateral, float width,
        const Kinoko::System::CpuRouteLaneRacer* racers, unsigned count) {
    return Kinoko::System::CpuSeparateRouteLane(slot, point, lateral, width, {racers, count});
}
