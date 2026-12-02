#pragma once

// A GE vertex outside the 4096-pixel coordinate range can discard its entire
// triangle. Guard planes leave room for GE rounding outside the visible screen.
namespace CourseClip {
struct Vertex {
    float u, v;
    uint32_t color;
    ScePspFVector3 point;
};
static_assert(sizeof(Vertex) == 24);

struct Plane {
    ScePspFVector3 normal;
    float offset, length;
    float Evaluate(const ScePspFVector3& point) const
    {
        return normal.x * point.x + normal.y * point.y + normal.z * point.z + offset;
    }
};

inline float Mix(float a, float b, float t) { return a + (b - a) * t; }

inline Vertex Intersect(const Vertex& a, const Vertex& b, float t)
{
    Vertex cut{Mix(a.u, b.u, t), Mix(a.v, b.v, t), 0,
               {Mix(a.point.x, b.point.x, t), Mix(a.point.y, b.point.y, t), Mix(a.point.z, b.point.z, t)}};
    if (a.color == b.color) {
        cut.color = a.color;
        return cut;
    }
    for (unsigned shift = 0; shift < 32; shift += 8)
        cut.color |= unsigned(Mix((a.color >> shift) & 255, (b.color >> shift) & 255, t) + 0.5f) << shift;
    return cut;
}

inline unsigned Clip(const Plane& plane, const Vertex* src, unsigned count, Vertex* dest)
{
    unsigned out = 0;
    auto previous = src[count - 1];
    auto before = plane.Evaluate(previous.point);
    for (unsigned i = 0; i < count; ++i) {
        const auto& current = src[i];
        const auto after = plane.Evaluate(current.point);
        if ((before < 0 && after > 0) || (before > 0 && after < 0))
            dest[out++] = Intersect(previous, current, before / (before - after));
        if (after >= 0) dest[out++] = current;
        previous = current;
        before = after;
    }
    return out;
}
}
