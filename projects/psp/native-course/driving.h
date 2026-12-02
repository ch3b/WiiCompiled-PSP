#pragma once

#include "../native-menu/native-boot.h"

#include <pspctrl.h>
#include <pspgum.h>

struct DriveState {
    ScePspFVector3 position{};
    float heading = 0, travel = 0, speed = 0, cameraHeading = 0, pitch = 0, vertical = 0;
    float boost = 0, airborne = 0, steer = 0, bank = 0, cameraFloor = 0;
    unsigned surface = 0, walls = 0, respawns = 0, miniTurbos = 0, driftSteps = 0;
    unsigned driftCharge = 0, hops = 0;
    unsigned stickX = 128, steerLeftSteps = 0, steerRightSteps = 0;
    float gripSpeedFactor = 1, hopHeight = 0;
    unsigned stage = 0, checkpoint = 0, finishMs = 0;
    bool grounded = false;
};

struct DriveCamera {
    float fov, distance, height, targetHeight;
};

class Driving {
public:
    ~Driving();
    bool Load(const float* origin, float heading, const PspRaceRequest& request);
    void Step(const SceCtrlData& pad);
    const DriveState& State() const { return kart_; }
    const DriveCamera& Camera() const { return *camera_; }
    float CameraHeight(float x, float z) const;

private:
    struct Triangle;
    struct Grid;
    struct Stats;
    struct GroundHit {
        float height = 0;
        unsigned surface = 0;
        ScePspFVector3 normal{0, 1, 0};
    };
    void Reset();
    const uint16_t* Cell(float x, float z, unsigned& length) const;
    bool Ground(float x, float z, float maxY, float minY, GroundHit& hit) const;
    bool GroundBelowKart(const ScePspFVector3& point, float fallY, GroundHit& hit) const;
    void Walls(ScePspFVector3& next);

    void* data_ = nullptr;
    const Grid* grid_ = nullptr;
    const Triangle* triangles_ = nullptr;
    const uint32_t* offsets_ = nullptr;
    const uint16_t* indices_ = nullptr;
    const Stats* stats_ = nullptr;
    const DriveCamera* camera_ = nullptr;
    ScePspFVector3 start_{};
    float startHeading_ = 0, speedLimit_ = 20;
    int driftDirection_ = 0, pendingDrift_ = 0;
    GroundHit startGround_{}, lastGround_{};
    unsigned reverseFrames_ = 0;
    bool groundKnown_ = false;
    bool previousDrift_ = false;
    bool manual_ = true;
    DriveState kart_{};
};
