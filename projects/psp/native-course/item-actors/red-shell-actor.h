#pragma once

#include "red-shell-kcl.h"
#include "red-shell-curve.h"

namespace RedShell {
struct HomingTarget {
    const Banana::Vector* position;
    uint8_t itemPoint;
};

struct RouteTuning {
    int setupTicks = 45;
    bool alternateBranch = false;
    float speedBlend = .01f;
};

class HomingActor {
public:
    // Shared launch establishes velocity and orientation before 807B4878 sets up homing.
    void Start(const KartItem::RouteData& route, const RouteStep& ownerRoute, HomingTarget target,
               int raceParameter, RouteTuning tuning = {})
    {
        tuning_ = tuning;
        setupTicks_ = tuning.setupTicks;
        acquired_ = false;
        follow_ = {};
        follow_.current = ownerRoute;
        follow_.upcoming = ownerRoute;
        NextRouteStep(route, follow_.current, target.position, target.itemPoint, raceParameter, tuning_.alternateBranch,
                      follow_.upcoming);
    }

    template <class StepStraight, class Grounded, class RefreshSurface, class Break, class RoadEffect>
    void Tick(const KartItem::RouteData& route, HomingTarget target, int raceParameter,
              RouteCollisionMotion& collision, ShellMotion& motion, float& speed,
              float radius, unsigned timeOffset, StepStraight stepStraight, Grounded grounded,
              RefreshSurface refreshSurface, Break breakItem, RoadEffect roadEffect,
              float targetSpeed = 130.f)
    {
        TickHomingPhase(setupTicks_, [&] {
            stepStraight();
            if (target.position && collision.airMode && collision.specialSurface) {
                const float cap = target.position->y + 300.f;
                if (collision.position.y < cap) collision.position.y = cap;
            }
            if (!grounded()) return;
            if (!collision.airMode && collision.specialSurface) return;
            if (AdvanceShellRoute(route, collision.position, follow_.upcoming, follow_.current))
                NextRouteStep(route, follow_.current, target.position, target.itemPoint,
                              raceParameter, tuning_.alternateBranch, follow_.upcoming);
            motion.velocity = collision.velocity;
            SteerTowardWaypoint(collision.position, follow_.upcoming.position, collision.up,
                               speed, setupTicks_, 1.f / float(tuning_.setupTicks), acquired_, motion);
            collision.velocity = motion.velocity;
        }, [&] { return !collision.specialSurface || collision.airMode; }, [&] {
            if (!BeginRouteCurve(collision.position, follow_.upcoming.position, motion.direction,
                                 collision.airMode, follow_.points)) return false;
            follow_.curve = BuildRouteCurve(follow_.points);
            follow_.rate = {speed, follow_.curve.distanceScale, speed, speed * follow_.curve.distanceScale, 0.f};
            follow_.gain = 1.f;
            return true;
        }, [&] {
            // ObjRedShell's update 807AAE78 supplies 130 and .01 here.
            FollowRouteTick(route, target.position, target.itemPoint, raceParameter, tuning_.alternateBranch, targetSpeed, tuning_.speedBlend,
                            collision.airMode && collision.specialSurface, collision.velocity.y,
                            follow_, collision.position);
            speed = follow_.rate.speed;
            const auto contact = SweepRouteContact(collision.previous, collision.position, radius,
                                                   timeOffset, collision.airMode);
            ResolveRouteContact(contact, collision, [](uint32_t mask) {
                using namespace Kinoko::Field;
                return CollisionDirector::Instance()->findClosestCollisionEntry(KCLTypeMask(mask));
            }, refreshSurface, breakItem, roadEffect);
            motion.velocity = collision.velocity;
        });
    }

    [[nodiscard]] int SetupTicks() const { return setupTicks_; }
    [[nodiscard]] const RouteFollowState& Route() const { return follow_; }

private:
    RouteFollowState follow_{};
    RouteTuning tuning_{};
    int setupTicks_ = 45;
    bool acquired_ = false;
};
}
