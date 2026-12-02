#include "CpuRouteProgress.hh"

#include <cassert>
#include <cstdio>

using namespace Kinoko;
using namespace Kinoko::System;

int main() {
    const std::array<MapdataEnemyRouteProbe::Point, 4> points{{
        {{0.0f, 0.0f, -10.0f}, 4.0f, {0x12, 0x34, 0x56, 0x78}},
        {{0.0f, 0.0f, 0.0f}, 4.0f, {0xab, 0xcd, 0x12, 0x34}},
        {{0.0f, 0.0f, 10.0f}, 4.0f, {0x98, 0x76, 0x54, 0x32}},
        {{10.0f, 0.0f, 10.0f}, 4.0f, {0x23, 0x45, 0x67, 0x89}},
    }};
    unsigned checked = 0;
    for (unsigned mode = 0; mode <= 3; ++mode) {
        for (f32 near : {-1.0f, 0.0f, 4.0f, 5.0f, 10.0f}) {
            for (f32 nextNear : {-1.0f, 8.0f}) {
                for (int kartZ = -14; kartZ <= 14; ++kartZ) {
                    for (bool firstLinkOnly : {false, true}) {
                        const EGG::Vector3f kart{0.0f, 0.0f, f32(kartZ)};
                        CpuRouteProgress route{};
                        route.target = {points[1].position, 2, 1, 0};
                        route.mode = mode;
                        route.defaultMode = 3;
                        route.activeMode = 2;
                        route.nearDistance = near;
                        route.nextNearDistance = nextNear;
                        route.lateral = 12.0f;
                        route.lateralAdjustment = 19.0f;
                        route.currentTurn = -0.25f;
                        route.activePoint = true;
                        route.firstLinkOnly = firstLinkOnly;
                        std::array<unsigned, 8> readOrder{};
                        unsigned reads = 0;
                        unsigned advances = 0;
                        UpdateCpuRouteProgress(route, kart, [&](u8 id) {
                            assert(!route.activePoint && route.updating && id < points.size());
                            readOrder[reads++] = id;
                            return points[id];
                        }, [&](auto &state, const auto &advancePosition) {
                            assert(!state.activePoint && state.nearDistance == nextNear);
                            assert(state.lateralAdjustment == 0.0f && state.lateral == 12.0f);
                            assert(state.mode == 1 && state.activeMode == 1);
                            assert(state.firstLinkOnly == firstLinkOnly);
                            assert(state.currentProfile.setting == 0xabcd);
                            assert(state.currentProfile.flags == 0x12 &&
                                    state.currentProfile.action == 0x34 &&
                                    state.currentProfile.turn == -0.25f);
                            assert(advancePosition.z == kart.z && readOrder[reads - 1] == 1);
                            ++advances;
                            state.target = {points[2].position, 3, 2, 1};
                            state.currentTurn = 0.625f;
                        });
                        const f32 oldDistance = std::abs(kartZ);
                        const bool within = EGG::Mathf::sqrt(oldDistance * oldDistance) < near;
                        const bool advance = within || ((mode == 1 || mode == 2) && kartZ >= 0);
                        assert(advances == unsigned(advance) && route.updating);
                        assert(route.activePoint == advance && route.defaultMode == 3);
                        if (advance) {
                            assert(route.target.currentPoint == 2);
                            assert(readOrder[reads - 2] == 1 && readOrder[reads - 1] == 2);
                            assert(route.nextProfile.setting == 0x9876);
                            assert(route.nextProfile.flags == 0x54 && route.nextProfile.action == 0x32 &&
                                    route.nextProfile.turn == 0.625f);
                            assert(std::fabs(route.distance - std::abs(kartZ - 10)) < 0.0001f);
                        } else {
                            assert(route.target.currentPoint == 1);
                            assert(std::fabs(route.distance - oldDistance) < 0.0001f);
                            assert(route.mode == mode && route.activeMode == 2);
                            assert(route.nearDistance == near && route.lateralAdjustment == 19.0f);
                        }
                        ++checked;
                    }
                }
            }
        }
    }
    std::printf("%u GP route progress cases passed distance, plane, and ENPT profile update order\n",
            checked);
}
