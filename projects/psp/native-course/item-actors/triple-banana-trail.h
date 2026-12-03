#pragma once

#include "item-source-data.h"
#include "trail-motion.h"

#include <array>

namespace KartItem {

struct TripleTrailLinkFrame {
    Banana::Vector nominalAnchor, precedingAnchor, ownerAnchor, rear, up, observedOwnerMotion;
    Banana::Vector desiredDirection, previousCollisionPosition;
    float reachScale, rearExtent, verticalOffset, collisionRadius;
    unsigned link;
    bool movingForward;
};

struct TripleBananaTrail {
    std::array<Banana::TrailMotion, 3> actors{};
    Banana::Vector smoothedForward{};
    std::array<float, 3> initialFit{};

    // 807931DC seeds the leading object using the common tether geometry
    // and copies that position and basis to the following two objects.
    void Prepare(const Banana::TrailFrame& owner, float objectHeight)
    {
        constexpr unsigned ObjectId = 2;
        const auto lead = Banana::PrepareTrail(owner.kartCenter, owner.kartForward, owner.kartUp,
                                               owner.rearExtent, owner.verticalExtent,
                                               owner.kartScale, owner.scaleY, objectHeight, ObjectId);
        actors.fill({lead, {}});
        smoothedForward = owner.kartForward;
        initialFit.fill(.93f);
    }

    // The chain-fit stage of 8079356C limits each following anchor relative to
    // the preceding one, and retains separate course displacement for each item.
    template <class Query>
    void FitLink(const TripleTrailLinkFrame& frame, Query query)
    {
        using Banana::operator+;
        using Banana::operator*;
        // Source link numbers are one-based. The lead occupies actors[0].
        const unsigned index = frame.link - 1;
        auto& item = actors[index];
        auto anchor = frame.nominalAnchor;
        auto& fit = initialFit[index];
        if (frame.movingForward)
            anchor = anchor + frame.observedOwnerMotion * (15.f * float(frame.link - 1));
        else if (fit > 0.f)
            anchor = anchor + frame.observedOwnerMotion * fit;

        const auto fromOwner = anchor + frame.ownerAnchor * -1.f;
        const float distance = (40.f + frame.rearExtent) * frame.reachScale -
                               20.f * float(frame.link - 1);
        const float needed = distance - std::fma(fromOwner.x, frame.rear.x, fromOwner.y * frame.rear.y)
                             - fromOwner.z * frame.rear.z;
        if (needed > 0.f) anchor = anchor + frame.rear * needed;
        anchor.y += std::min(0.f, .4f * (frame.precedingAnchor.y - anchor.y));

        const auto segment = anchor + frame.precedingAnchor * -1.f;
        const float length = Kinoko::EGG::Mathf::sqrt(Banana::LaunchLengthSquared(segment));
        const float maxLength = 35.f * frame.reachScale;
        if (length > maxLength) {
            anchor = frame.precedingAnchor + segment * ((1.f / length) * maxLength);
            if (fit > 0.f) fit -= .15f;
        }

        const auto modelUp = Banana::NormalizeTrail(
            Banana::InterpolateTrail(item.trail.basis.up, frame.up, .08f), frame.up);
        item.trail.basis = Banana::BuildTrailBasis(modelUp, frame.desiredDirection);
        item.trail.anchor = anchor;
        item.trail.center = anchor + frame.up * frame.verticalOffset;
        Banana::Vector push{};
        if (query(item.trail.center, frame.previousCollisionPosition,
                  frame.collisionRadius, Banana::TrailCourseMask, push))
            item.courseOffset = Banana::InterpolateTrail(item.courseOffset, push, .2f);
        else
            item.courseOffset = item.courseOffset * .9f;
        item.trail.center = item.trail.center + item.courseOffset;
    }

};

}
