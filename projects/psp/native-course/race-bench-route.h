#pragma once

#include "driving.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

// Drives a kart with analog and throttle inputs along a closed course route.
class RaceBenchRoute {
public:
    bool Load(const char* path = "qa-gp-route.bin")
    {
        count_ = 0;
        auto* file = std::fopen(path, "rb");
        if (!file) return false;
        unsigned count = 0;
        const bool read = std::fread(&count, sizeof(count), 1, file) == 1 &&
            count >= 3 && count <= points_.size() &&
            std::fread(points_.data(), sizeof(Point), count, file) == count;
        std::fclose(file);
        if (!read) return false;
        float lapLength = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto delta = points_[(i + 1) % count] - points_[i];
            const float lengthSq = Dot(delta, delta);
            if (!std::isfinite(lengthSq) || lengthSq < 1.0f || lengthSq > 10000.0f)
                return false;
            lengths_[i] = std::sqrt(lengthSq);
            lapLength += lengths_[i];
            inverseSquaredLengths_[i] = 1.0f / lengthSq;
        }
        lapLength_ = lapLength;
        count_ = count;
        return true;
    }

    void Steer(const DriveState& kart, SceCtrlData& input)
    {
        if (kart.stage != 2 || count_ == 0 || !std::isfinite(kart.position.x) ||
            !std::isfinite(kart.position.z) || !std::isfinite(kart.heading) ||
            !std::isfinite(kart.speed)) return;
        const Point position{kart.position.x, kart.position.z};
        unsigned nearest = 0;
        float along = 0, distanceSq = INFINITY;
        for (unsigned i = 0; i < count_; ++i) {
            const auto offset = position - points_[i];
            const auto segment = points_[(i + 1) % count_] - points_[i];
            const float t = std::clamp(Dot(offset, segment) * inverseSquaredLengths_[i], 0.0f, 1.0f);
            const auto difference = offset - segment * t;
            const float candidate = Dot(difference, difference);
            if (!(candidate < distanceSq)) continue;
            nearest = i;
            along = t * lengths_[i];
            distanceSq = candidate;
        }
        if (!std::isfinite(distanceSq)) return;
        const Point direction = Ahead(nearest, along + 8 + std::abs(kart.speed) * 0.20f) - position;
        const auto sine = std::sin(kart.heading), cosine = std::cos(kart.heading);
        const float turn = std::atan2(Dot(direction, {-cosine, sine}), Dot(direction, {sine, cosine}));
        const float limit = 34.0f / (1 + 1.8f * std::abs(turn));
        input.Lx = 128 + int(std::clamp(turn * 280.0f, -127.0f, 127.0f));
        if (kart.speed < limit) input.Buttons = PSP_CTRL_CROSS;
    }

private:
    struct Point {
        float x, z;
        Point operator-(Point other) const { return {x - other.x, z - other.z}; }
        Point operator*(float amount) const { return {x * amount, z * amount}; }
    };
    static_assert(sizeof(Point) == 8);
    static float Dot(Point a, Point b) { return a.x * b.x + a.z * b.z; }

    Point Ahead(unsigned index, float distance) const
    {
        if (distance > lapLength_) distance = std::fmod(distance, lapLength_);
        while (distance > lengths_[index]) {
            distance -= lengths_[index];
            index = (index + 1) % count_;
        }
        const auto from = points_[index], to = points_[(index + 1) % count_];
        return from - (from - to) * (distance / lengths_[index]);
    }

    std::array<Point, 128> points_{};
    std::array<float, 128> lengths_{}, inverseSquaredLengths_{};
    float lapLength_ = 0;
    unsigned count_ = 0;
};
