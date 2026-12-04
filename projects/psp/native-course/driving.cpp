#include "driving.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
constexpr float StepSeconds = 1.0f / 60;
constexpr float Pi = 3.14159265f;

ScePspFVector3 Difference(const ScePspFVector3& a, const ScePspFVector3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

float Dot(const ScePspFVector3& a, const ScePspFVector3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Approach(float value, float target, float limit)
{
    return value + std::clamp(target - value, -limit, limit);
}

float Angle(float angle)
{
    if (angle > Pi) return angle - 2 * Pi;
    if (angle < -Pi) return angle + 2 * Pi;
    return angle;
}
}

struct Driving::Triangle {
    ScePspFVector3 a, b, c, normal;
    uint32_t surface;

    bool Contains(const ScePspFVector3& point) const
    {
        const auto ab = Difference(b, a), ac = Difference(c, a), ap = Difference(point, a);
        const auto aa = Dot(ab, ab), bb = Dot(ac, ac), abac = Dot(ab, ac);
        const auto determinant = aa * bb - abac * abac;
        if (determinant <= 1e-9f) return false;
        const auto u = Dot(ap, ab), v = Dot(ap, ac);
        const auto s = u * bb - v * abac, t = v * aa - u * abac;
        constexpr float tolerance = 0.001f;
        return s >= -tolerance * determinant && t >= -tolerance * determinant &&
               s + t <= (1 + tolerance) * determinant;
    }
};

struct Driving::Stats {
    float speed, turnRetention, tilt;
    float accel[4], accelAt[3], driftAccel[2], driftAccelAt[1];
    float manualTurn, autoTurn, turnResponse;
    float manualDrift, autoDrift, driftResponse, driftAngle, driftRelease;
    float surfaceSpeed[32], surfaceTurn[32];
    uint32_t miniTurboFrames;
};

struct Driving::Grid {
    char magic[8];
    int32_t x, z;
    uint32_t width, depth, triangles, references;
};

Driving::~Driving()
{
    std::free(data_);
}

bool Driving::Load(const float* origin, float heading, const PspRaceRequest& request)
{
    static_assert(sizeof(Grid) == 32 && sizeof(Triangle) == 52 && sizeof(Stats) == 344 &&
                  sizeof(DriveCamera) == 16);
    auto* file = std::fopen("collision.psp", "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::rewind(file);
    if (size >= long(sizeof(Grid)) && size <= 2 * 1024 * 1024) data_ = std::malloc(size);
    const bool read = data_ && std::fread(data_, 1, size, file) == size_t(size);
    std::fclose(file);
    if (!read) return false;

    grid_ = static_cast<const Grid*>(data_);
    if (std::memcmp(grid_->magic, "WCCOLL02", 8) || !grid_->width || grid_->width > 128 ||
        !grid_->depth || grid_->depth > 128 || !grid_->triangles || grid_->triangles > 32768 ||
        grid_->references > 256000) return false;
    const unsigned count = grid_->width * grid_->depth;
    if (sizeof(Grid) + sizeof(Stats) + sizeof(DriveCamera) + grid_->triangles * sizeof(Triangle) + (count + 1) * sizeof(uint32_t) +
        grid_->references * sizeof(uint16_t) != size_t(size)) return false;
    stats_ = reinterpret_cast<const Stats*>(grid_ + 1);
    camera_ = reinterpret_cast<const DriveCamera*>(stats_ + 1);
    if (!(stats_->speed > 1 && stats_->speed < 150 && camera_->fov > 20 && camera_->fov < 90))
        return false;
    triangles_ = reinterpret_cast<const Triangle*>(camera_ + 1);
    offsets_ = reinterpret_cast<const uint32_t*>(triangles_ + grid_->triangles);
    indices_ = reinterpret_cast<const uint16_t*>(offsets_ + count + 1);
    if (offsets_[0] || offsets_[count] != grid_->references) return false;
    for (unsigned i = 0; i < count; ++i)
        if (offsets_[i] > offsets_[i + 1]) return false;
    for (unsigned i = 0; i < grid_->references; ++i)
        if (indices_[i] >= grid_->triangles) return false;

    start_ = {origin[0], origin[1], origin[2]};
    startHeading_ = Angle(heading);
    constexpr float classFactor[] = {0.8f, 0.9f, 1, 1};
    speedLimit_ = stats_->speed * 0.60f * classFactor[std::min(request.engine, 3u)];
    manual_ = request.drift != 0;
    if (!Ground(start_.x, start_.z, start_.y + 4, start_.y - 8, startGround_)) return false;
    start_.y = startGround_.height;
    Reset();
    return true;
}

void Driving::Reset()
{
    kart_.position = start_;
    kart_.heading = kart_.travel = kart_.cameraHeading = startHeading_;
    kart_.speed = kart_.pitch = kart_.vertical = kart_.boost = kart_.airborne = 0;
    kart_.steer = kart_.bank = 0;
    kart_.cameraFloor = start_.y;
    kart_.grounded = true;
    kart_.surface = startGround_.surface;
    lastGround_ = startGround_;
    groundKnown_ = true;
    kart_.driftCharge = reverseFrames_ = 0;
    driftDirection_ = pendingDrift_ = 0;
    previousDrift_ = false;
}

const uint16_t* Driving::Cell(float x, float z, unsigned& length) const
{
    const int column = int(std::floor(x / 16)) - grid_->x;
    const int row = int(std::floor(z / 16)) - grid_->z;
    length = 0;
    if (unsigned(column) >= grid_->width || unsigned(row) >= grid_->depth) return indices_;
    const unsigned cell = row * grid_->width + column;
    length = offsets_[cell + 1] - offsets_[cell];
    return indices_ + offsets_[cell];
}

bool Driving::Ground(float x, float z, float maxY, float minY, GroundHit& hit) const
{
    unsigned length;
    const auto* candidates = Cell(x, z, length);
    hit.height = minY;
    bool found = false;
    for (unsigned i = 0; i < length; ++i) {
        const auto& triangle = triangles_[candidates[i]];
        if (triangle.normal.y <= 0.25f || triangle.surface == 12 || triangle.surface == 13 ||
            triangle.surface == 15 || triangle.surface == 20 || triangle.surface >= 30) continue;
        const auto& a = triangle.a;
        const auto& n = triangle.normal;
        const float y = a.y - (n.x * (x - a.x) + n.z * (z - a.z)) / n.y;
        if (y < hit.height || y > maxY || !triangle.Contains({x, y, z})) continue;
        hit = {y, triangle.surface, n};
        found = true;
    }
    return found;
}

bool Driving::GroundBelowKart(const ScePspFVector3& point, float fallY, GroundHit& hit) const
{
    const auto dx = point.x - kart_.position.x, dz = point.z - kart_.position.z;
    // Continue from the last road plane even while hopping. The road can
    // rise into the kart as well as the kart falling onto the road.
    const auto& n = lastGround_.normal;
    const float predicted = groundKnown_ ?
        lastGround_.height - (n.x * dx + n.z * dz) / n.y : point.y;
    const float top = groundKnown_ ? predicted + 0.65f : std::max(point.y, fallY) + 0.08f;
    const float bottom = groundKnown_ ? predicted - 0.75f : std::min(point.y, fallY) - 0.08f;
    if (Ground(point.x, point.z, top, bottom, hit)) return true;

    // A single centre point can miss a seam while a tyre is still on the
    // same surface. Probe inside the kart's footprint only.
    if (!groundKnown_) return false;
    const float rightX = std::cos(kart_.heading), rightZ = -std::sin(kart_.heading);
    for (float side : {-0.37f, 0.37f}) {
        GroundHit shoulder;
        const float x = rightX * side, z = rightZ * side;
        const float expected = predicted - (n.x * x + n.z * z) / n.y;
        if (Ground(point.x + x, point.z + z, expected + 0.40f, expected - 0.40f, shoulder)) {
            const auto& up = shoulder.normal;
            shoulder.height += (up.x * x + up.z * z) / up.y;
            hit = shoulder;
            return true;
        }
    }
    return false;
}

void Driving::Walls(ScePspFVector3& next)
{
    constexpr float radius = 0.65f;
    unsigned length;
    const auto* candidates = Cell(next.x, next.z, length);
    for (unsigned i = 0; i < length; ++i) {
        const auto& t = triangles_[candidates[i]];
        if (t.surface != 12 && t.surface != 13 && t.surface != 15 &&
            t.surface != 20 && t.surface < 30) continue;
        const auto before = Dot(Difference({kart_.position.x, kart_.position.y + 0.65f, kart_.position.z}, t.a), t.normal);
        const ScePspFVector3 point{next.x, next.y + 0.65f, next.z};
        const auto after = Dot(Difference(point, t.a), t.normal);
        if (before < -0.25f || after >= radius || after >= before) continue;
        if (!t.Contains({point.x - after * t.normal.x, point.y - after * t.normal.y,
                         point.z - after * t.normal.z})) continue;
        const auto horizontal = t.normal.x * t.normal.x + t.normal.z * t.normal.z;
        if (horizontal < 0.1f) continue;
        next.x += (radius - after) * t.normal.x / horizontal;
        next.z += (radius - after) * t.normal.z / horizontal;
        kart_.speed *= 0.55f;
        ++kart_.walls;
    }
}

void Driving::Step(const SceCtrlData& pad)
{
    float steer = (int(pad.Lx) - 128) / 127.0f;
    steer = std::copysign(std::max(0.0f, std::abs(steer) - 0.15f) / 0.85f, steer);
    if (pad.Buttons & PSP_CTRL_LEFT) steer = -1;
    if (pad.Buttons & PSP_CTRL_RIGHT) steer = 1;
    const bool throttle = pad.Buttons & PSP_CTRL_CROSS;
    const bool brake = pad.Buttons & PSP_CTRL_SQUARE;
    const bool drift = manual_ && (pad.Buttons & PSP_CTRL_RTRIGGER);
    const bool fastEnough = kart_.speed > speedLimit_ * 0.52f;
    if (drift && !previousDrift_ && kart_.grounded && fastEnough && std::abs(steer) > 0.23f) {
        pendingDrift_ = steer > 0 ? 1 : -1;
        kart_.grounded = false;
        const auto& n = lastGround_.normal;
        const auto tangentY = -(n.x * std::sin(kart_.travel) + n.z * std::cos(kart_.travel)) / n.y;
        kart_.vertical = 3.3f + tangentY * kart_.speed;
    }
    previousDrift_ = drift;
    if (!drift || !throttle || brake || !fastEnough) {
        if (driftDirection_ && kart_.driftCharge >= 270 && !brake && fastEnough) {
            const auto multiplier = kart_.driftCharge >= 570 ? 3 : 1;
            kart_.boost = stats_->miniTurboFrames * multiplier * StepSeconds;
            ++kart_.miniTurbos;
        }
        kart_.driftCharge = 0;
        driftDirection_ = pendingDrift_ = 0;
    }
    if (driftDirection_ && kart_.grounded) {
        kart_.driftCharge = std::min(570u, kart_.driftCharge + (steer * driftDirection_ > 0.4f ? 5u : 2u));
        ++kart_.driftSteps;
    }

    const auto surface = kart_.surface;
    if (kart_.grounded && (surface == 6 || surface == 7)) kart_.boost = 0.55f;
    const bool boosted = kart_.boost > 0;
    const float limit = boosted ? speedLimit_ * 1.20f : speedLimit_ * stats_->surfaceSpeed[surface];
    if (boosted) kart_.boost = std::max(0.0f, kart_.boost - StepSeconds);
    const auto ratio = std::clamp(kart_.speed / std::max(1.0f, limit), 0.0f, 1.0f);
    const bool drifting = driftDirection_ != 0;
    const float* rates = drifting ? stats_->driftAccel : stats_->accel;
    const float* ratios = drifting ? stats_->driftAccelAt : stats_->accelAt;
    const unsigned segments = drifting ? 1 : 3;
    unsigned segment = 0;
    while (segment < segments && ratio >= ratios[segment]) ++segment;
    float acceleration = rates[segment];
    if (segment < segments) {
        const auto lower = segment ? ratios[segment - 1] : 0.0f;
        const auto weight = (ratio - lower) / (ratios[segment] - lower);
        acceleration += (rates[segment + 1] - acceleration) * weight;
    }

    if (brake && kart_.grounded) {
        if (kart_.speed > 0) kart_.speed = std::max(0.0f, kart_.speed - 0.9f);
        else if (++reverseFrames_ > 15) kart_.speed = std::max(-12.0f, kart_.speed - 1.2f);
    } else {
        reverseFrames_ = 0;
        if (boosted) kart_.speed = Approach(kart_.speed, limit, 2.1f);
        else if (!kart_.grounded) kart_.speed *= 0.999f;
        else if (throttle) {
            if (kart_.speed > limit) kart_.speed = std::max(limit, kart_.speed * 0.96f);
            else kart_.speed = std::min(limit, kart_.speed + acceleration * 0.60f);
        } else kart_.speed *= kart_.speed > 0 ? 0.98f : 0.95f;
    }

    const float response = drifting ? stats_->driftResponse : stats_->turnResponse;
    kart_.steer += (steer - kart_.steer) * response;
    const float speedScale = std::clamp(std::abs(kart_.speed) / 12, 0.0f, 1.0f);
    const float handling = manual_ ? stats_->manualTurn : stats_->autoTurn;
    const float turnInput = drifting ? 0.6f * driftDirection_ + 0.4f * kart_.steer : kart_.steer;
    float turn = turnInput * (drifting ? stats_->manualDrift : handling) * speedScale;
    if (pendingDrift_) turn *= 1.4f;
    else if (!kart_.grounded) turn *= 0.25f;
    if (kart_.speed < 0) turn = -turn;
    if (!drifting && !boosted && kart_.grounded)
        kart_.speed *= 1 - (1 - stats_->turnRetention) * std::abs(kart_.steer) * ratio;
    kart_.heading = Angle(kart_.heading - turn * stats_->surfaceTurn[surface]);
    const float slip = driftDirection_ * stats_->driftAngle * (Pi / 180) * 0.75f;
    const float align = drifting ? 0.16f : std::clamp(stats_->driftRelease / 7.0f, 0.08f, 0.22f);
    kart_.travel = Angle(kart_.travel + Angle(kart_.heading + slip - kart_.travel) * align);
    kart_.cameraHeading = Angle(kart_.cameraHeading + Angle(kart_.travel - kart_.cameraHeading) * 0.10f);
    kart_.bank += (turnInput * speedScale * stats_->tilt * 3.0f - kart_.bank) * 0.14f;

    auto next = kart_.position;
    next.x += std::sin(kart_.travel) * kart_.speed * StepSeconds;
    next.z += std::cos(kart_.travel) * kart_.speed * StepSeconds;
    Walls(next);
    float velocity = kart_.vertical - 21 * StepSeconds;
    float fallY = next.y + velocity * StepSeconds;
    GroundHit contact;
    const bool supported = GroundBelowKart(next, fallY, contact);
    const bool roadRising = groundKnown_ && contact.height > lastGround_.height;
    const bool landed = supported && (kart_.grounded || ((velocity <= 0 || roadRising) && fallY <= contact.height));
    if (!supported && kart_.grounded && surface == 7) {
        velocity = 5;
        fallY = next.y + velocity * StepSeconds;
    }
    if (landed) {
        const float slope = -(contact.normal.x * std::sin(kart_.heading) +
                              contact.normal.z * std::cos(kart_.heading)) / contact.normal.y;
        kart_.pitch = Approach(kart_.pitch, -std::atan(slope), 0.07f);
        next.y = contact.height;
        kart_.surface = contact.surface;
        kart_.vertical = kart_.airborne = 0;
        kart_.grounded = true;
        if (pendingDrift_) {
            driftDirection_ = pendingDrift_;
            pendingDrift_ = 0;
        }
    } else {
        kart_.grounded = false;
        kart_.airborne += StepSeconds;
        kart_.vertical = velocity;
        next.y = fallY;
    }
    groundKnown_ = supported;
    if (supported) lastGround_ = contact;
    kart_.position = next;
    kart_.cameraFloor += ((kart_.grounded ? next.y : next.y - 0.4f) - kart_.cameraFloor) * 0.18f;
    if (kart_.airborne > 1.25f) {
        ++kart_.respawns;
        Reset();
    }
}

float Driving::CameraHeight(float x, float z) const
{
    GroundHit floor;
    const float fallback = kart_.cameraFloor + camera_->height * 0.01f;
    if (Ground(x, z, fallback + 5, fallback - 8, floor))
        return std::max(fallback, floor.height + 1.65f);
    return fallback;
}
