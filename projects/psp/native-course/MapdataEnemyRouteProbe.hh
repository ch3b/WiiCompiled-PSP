#pragma once

#include <egg/math/Vector.hh>
#include <game/system/map/MapdataFileAccessor.hh>

#include <array>
#include <cstring>
#include <span>

namespace Kinoko::System {

// Native views of the two sections loaded by 805127EC via 80513D18 and 80513E40.
class MapdataEnemyRouteProbe {
public:
    struct Point {
        EGG::Vector3f position;
        f32 radius;
        std::array<u8, 4> settings;
    };

    struct Group {
        u8 first;
        u8 count;
        std::array<u8, 6> previous;
        std::array<u8, 6> next;
        std::array<u8, 2> settings;
    };

    explicit MapdataEnemyRouteProbe(const MapdataFileAccessor& map)
        : points_(map.findSection(0x454e5054)), groups_(map.findSection(0x454e5048)) {}

    [[nodiscard]] u16 pointCount() const { return points_ ? parse<u16>(points_->count) : 0; }
    [[nodiscard]] u16 groupCount() const { return groups_ ? parse<u16>(groups_->count) : 0; }

    [[nodiscard]] Point point(size_t index) const
    {
        Point value;
        const auto* data = reinterpret_cast<const u8*>(points_) + 8 + index * 20;
        std::memcpy(&value, data, 20);
        value.position.x = parse<f32>(value.position.x);
        value.position.y = parse<f32>(value.position.y);
        value.position.z = parse<f32>(value.position.z);
        value.radius = parse<f32>(value.radius);
        return value;
    }

    [[nodiscard]] Group group(size_t index) const
    {
        Group value;
        const auto* data = reinterpret_cast<const u8*>(groups_) + 8 + index * 16;
        std::memcpy(&value, data, 16);
        return value;
    }

private:
    static_assert(sizeof(Point) == 20);
    static_assert(sizeof(Group) == 16);
    const MapSectionHeader* points_;
    const MapSectionHeader* groups_;
};

} // namespace Kinoko::System
