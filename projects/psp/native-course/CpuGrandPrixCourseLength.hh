#pragma once

#include <array>
#include <optional>
#include <span>

namespace Kinoko::System {

struct CpuCourseCheckpointLink {
    unsigned next;
    float distance;
};

// 80512370/80512064 average the outgoing segments at each checkpoint.
// A segment into the start checkpoint ends the traversal for that branch.
template <typename CheckpointLinks>
[[nodiscard]] std::optional<float> CpuGrandPrixCourseLength(unsigned start, unsigned count,
        const CheckpointLinks &checkpointLinks) {
    constexpr unsigned MaxCheckpoints = 256;
    if (count == 0) return 0.0f;
    if (count > MaxCheckpoints || start >= count) return std::nullopt;

    enum class Visit { Pending, Visiting, Done };
    std::array<Visit, MaxCheckpoints> visits{};
    std::array<float, MaxCheckpoints> lengths{};
    const auto measure = [&](auto &&self, unsigned checkpoint) -> bool {
        if (checkpoint >= count || visits[checkpoint] == Visit::Visiting) return false;
        if (visits[checkpoint] == Visit::Done) return true;

        visits[checkpoint] = Visit::Visiting;
        float length = 0.0f;
        const auto links = checkpointLinks(checkpoint);
        if (links.empty()) return false;
        for (const auto &link : links) {
            length += link.distance;
            if (link.next != start) {
                if (!self(self, link.next)) return false;
                length += lengths[link.next];
            }
        }
        lengths[checkpoint] = length / static_cast<float>(links.size());
        visits[checkpoint] = Visit::Done;
        return true;
    };
    if (!measure(measure, start)) return std::nullopt;
    return lengths[start];
}

} // namespace Kinoko::System
