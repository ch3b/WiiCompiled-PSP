#pragma once

#include "banana-flight.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <optional>

namespace KartItem {
class RouteData {
    using Bytes = std::span<const uint8_t>;

public:
    struct Point {
        Banana::Vector position;
        float radius;
        std::array<uint16_t, 2> settings;
    };

    struct Group {
        uint8_t first, count;
        std::array<uint8_t, 6> previous, next;
        std::array<uint8_t, 2> settings;
    };

    struct PointLinks {
        static constexpr uint8_t NoPoint = 0xff;
        std::array<uint8_t, 6> previous, next;
        uint8_t previousCount = 0, nextCount = 0;
    };

    bool Load(Bytes kmp)
    {
        points_ = groups_ = enemies_ = areas_ = {};
        if (kmp.size() < 16 || Word(kmp, 0) != 0x524b4d44u) return false;
        const size_t size = Word(kmp, 4);
        const size_t sections = Half(kmp, 8);
        const size_t header = Half(kmp, 10);
        if (size > kmp.size() || header > size || header < 16 + sections * 4) return false;
        kmp = kmp.first(size);

        Bytes points, groups, enemies, areas;
        for (size_t index = 0; index < sections; ++index) {
            const size_t relative = Word(kmp, 16 + index * 4);
            if (relative > size - header || size - header - relative < 8) return false;
            const size_t offset = header + relative;
            const auto section = kmp.subspan(offset);
            const auto tag = Word(section, 0);
            const size_t count = Half(section, 4);
            switch (tag) {
            case 0x49545054u: // ITPT
                if (!ReadSection(section, count, 20, points) || !count || count > 255) return false;
                break;
            case 0x49545048u: // ITPH
                if (!ReadSection(section, count, 16, groups) || !count || count > 255) return false;
                break;
            case 0x454e5054u: // ENPT
                if (!ReadSection(section, count, 20, enemies)) return false;
                break;
            case 0x41524541u: // AREA
                if (!ReadSection(section, count, Word(kmp, 12) < 2200 ? 44 : 48, areas)) return false;
                break;
            }
        }
        if (points.empty() || groups.empty()) return false;
        points_ = points;
        groups_ = groups;
        enemies_ = enemies;
        areas_ = areas;
        areaStride_ = Word(kmp, 12) < 2200 ? 44 : 48;
        return true;
    }

    [[nodiscard]] unsigned PointCount() const { return points_.size() / 20; }
    [[nodiscard]] unsigned GroupCount() const { return groups_.size() / 16; }

    [[nodiscard]] std::optional<Banana::Vector> EnemyPosition(unsigned index) const
    {
        if (index >= enemies_.size() / 20) return {};
        const auto bytes = enemies_.subspan(index * 20, 20);
        return Banana::Vector{Float(bytes, 0), Float(bytes, 4), Float(bytes, 8)};
    }

    [[nodiscard]] uint8_t AreaEnemyPoint(unsigned index) const
    {
        if (areaStride_ < 48 || index >= areas_.size() / areaStride_) return 0xff;
        return areas_[index * areaStride_ + 45];
    }

    [[nodiscard]] Point ReadPoint(unsigned index) const
    {
        const auto bytes = points_.subspan(index * 20, 20);
        return {{Float(bytes, 0), Float(bytes, 4), Float(bytes, 8)}, Float(bytes, 12),
                {Half(bytes, 16), Half(bytes, 18)}};
    }

    [[nodiscard]] Group ReadGroup(unsigned index) const
    {
        const auto bytes = groups_.subspan(index * 16, 16);
        return {bytes[0], bytes[1], {bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7]},
                {bytes[8], bytes[9], bytes[10], bytes[11], bytes[12], bytes[13]},
                {bytes[14], bytes[15]}};
    }

    // CourseMap's original 80517E88 expands group endpoints and interior neighbors.
    [[nodiscard]] PointLinks Links(unsigned point) const
    {
        PointLinks links;
        links.previous.fill(PointLinks::NoPoint);
        links.next.fill(PointLinks::NoPoint);
        if (point >= PointCount()) return links;
        for (unsigned index = 0; index < GroupCount(); ++index) {
            const Group group = ReadGroup(index);
            const auto last = LastPoint(group);
            if (point < group.first || point > last) continue;
            if (point == group.first) {
                for (const auto previous : group.previous) {
                    if (previous < GroupCount())
                        Append(links.previous, links.previousCount, LastPoint(ReadGroup(previous)));
                }
            } else {
                Append(links.previous, links.previousCount, point - 1);
            }
            if (point == last) {
                for (const auto next : group.next) {
                    if (next < GroupCount())
                        Append(links.next, links.nextCount, ReadGroup(next).first);
                }
            } else {
                Append(links.next, links.nextCount, point + 1);
            }
        }
        return links;
    }

    // 807B8900 counts first-link advances before revisiting a point.
    [[nodiscard]] unsigned FirstLinkAdvances() const
    {
        std::array<bool, 256> visited{};
        unsigned advances = 0;
        uint8_t point = 0;
        visited[point] = true;
        for (;;) {
            point = Links(point).next[0];
            if (visited[point]) return advances;
            visited[point] = true;
            ++advances;
        }
    }

private:
    static bool ReadSection(Bytes section, size_t count, size_t stride, Bytes& values)
    {
        if (!values.empty() || count > (section.size() - 8) / stride) return false;
        values = section.subspan(8, count * stride);
        return true;
    }

    static uint8_t LastPoint(const Group& group)
    {
        return static_cast<uint8_t>(group.first + group.count - 1);
    }

    static void Append(std::array<uint8_t, 6>& links, uint8_t& count, unsigned point)
    {
        if (count < links.size()) links[count++] = static_cast<uint8_t>(point);
    }

    static uint16_t Half(Bytes bytes, size_t offset)
    {
        return (uint16_t(bytes[offset]) << 8) | bytes[offset + 1];
    }

    static uint32_t Word(Bytes bytes, size_t offset)
    {
        return (uint32_t(Half(bytes, offset)) << 16) | Half(bytes, offset + 2);
    }

    static float Float(Bytes bytes, size_t offset)
    {
        return std::bit_cast<float>(Word(bytes, offset));
    }

    Bytes points_, groups_, enemies_, areas_;
    size_t areaStride_ = 0;
};
}
