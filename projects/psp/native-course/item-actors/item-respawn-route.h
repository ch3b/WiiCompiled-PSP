#pragma once

#include "item-route-data.h"
#include "banana-landing.h"

namespace KartItem {
struct RespawnAxes {
    Banana::Vector right, up, forward;
};

// The ratio is the original interpolated Wii sine divided by cosine at fidx 10.666667.
inline constexpr float RespawnConeRatio = 0x1.12615cp-2f;

// 80239F58 quaternion and 8023A2D0 basis rotation used by 805184FC.
inline RespawnAxes RespawnRotationAxes(Banana::Vector degrees, const Banana::SineTable& table)
{
    constexpr float RadiansPerDegree = 0.01745329238474369f;
    constexpr float IndicesPerRadian = 40.7436637878418f;
    const auto trig = [&](float degrees, bool sine) {
        const float radians = degrees * RadiansPerDegree;
        const float angle = radians * .5f * IndicesPerRadian;
        float magnitude = std::fabs(angle);
        while (magnitude > 65536.f) magnitude -= 65536.f;
        const auto integer = static_cast<unsigned>(magnitude);
        const auto& row = table[integer & 255];
        const float fraction = magnitude - static_cast<float>(integer);
        if (!sine) return row.cosine + fraction * row.cosineDelta;
        const float value = row.sine + fraction * row.sineDelta;
        return angle < 0.f ? -value : value;
    };
    const float cx = trig(degrees.x, false), sx = trig(degrees.x, true);
    const float cy = trig(degrees.y, false), sy = trig(degrees.y, true);
    const float cz = trig(degrees.z, false), sz = trig(degrees.z, true);
    const float cc = cz * cy, ss = sz * sy, cs = cz * sy, sc = sz * cy;
    const float x = cc * sx - ss * cx;
    const float y = cs * cx + sc * sx;
    const float z = sc * cx - cs * sx;
    const float w = cc * cx + ss * sx;
    const auto rotate = [&](Banana::Vector v) -> Banana::Vector {
        const float ax = (y * v.z - z * v.y) + w * v.x;
        const float ay = (z * v.x - x * v.z) + w * v.y;
        const float az = (x * v.y - y * v.x) + w * v.z;
        const float aw = -((x * v.x + y * v.y) + z * v.z);
        return {((ax * w + aw * -x) + ay * -z) - az * -y,
                (az * -x + (ay * w + aw * -y)) - ax * -z,
                (ax * -y + (az * w + aw * -z)) - ay * -x};
    };
    return {rotate({1, 0, 0}), rotate({0, 1, 0}), rotate({0, 0, 1})};
}

// Item-point half of Wii 805184FC. The course loader supplies the authored respawn basis.
[[nodiscard]] inline uint8_t RespawnItemPoint(const RouteData& route, Banana::Vector position,
                                            const RespawnAxes& axes)
{
    auto selected = RouteData::PointLinks::NoPoint;
    float best = 9999999.f;
    const auto dot = [](Banana::Vector a, Banana::Vector b) {
        return (a.x * b.x + a.y * b.y) + a.z * b.z;
    };
    for (unsigned index = 0; index < route.PointCount(); ++index) {
        const auto point = route.ReadPoint(index).position;
        const Banana::Vector delta{point.x - position.x, point.y - position.y, point.z - position.z};
        const float depth = dot(axes.forward, delta);
        if (!(depth >= 0.f)) continue;
        const float right = dot(axes.right, delta);
        const float up = dot(axes.up, delta);
        const float limit = depth * RespawnConeRatio;
        if (!(up * up + right * right < limit * limit)) continue;
        if (selected == RouteData::PointLinks::NoPoint || depth < best) {
            selected = static_cast<uint8_t>(index);
            best = depth;
        }
    }
    return selected == RouteData::PointLinks::NoPoint ? 0 : selected;
}
}
