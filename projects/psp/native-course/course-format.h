#pragma once

#include <cstdint>

inline constexpr uint32_t CourseBatchKartStrip = 1u << 30;

struct CourseHeader {
    char version[8];
    uint32_t bytes, textureCount, batchCount, triangles, reserved;
    float start[3], heading;
};

struct CourseTexture {
    uint32_t offset;
    uint16_t width, height, flags;
    uint8_t repeatU, repeatV;
};

struct CourseBatch {
    uint32_t vertices, indices, count, material;
    float center[3], radius;
};

static_assert(sizeof(CourseHeader) == 44 && sizeof(CourseTexture) == 12 && sizeof(CourseBatch) == 32);
