#pragma once

#include "trail-motion.h"

#include <array>
#include <span>

namespace KartItem {

struct ShellOrbitFrame {
    Banana::Vector anchor, right, up, forward;
    float width, length, scaleX, scaleZ, scaleY;
    float anchorHeight, hop, itemRadius, speed;
    bool stopSpin, slowSpin;
};

struct ShellOrbitObject {
    Banana::Vector center{}, correction{};
    unsigned slot = 0;
};

class TripleShellOrbit {
public:
    // PlayerObj::SpinPrepare (8079455C) seeds the speed at 600 and assigns slot ordinals.
    void Prepare(const ShellOrbitFrame& frame, std::span<ShellOrbitObject> objects)
    {
        using Banana::operator+;
        using Banana::operator*;
        phase_ = wobble_ = 0;
        increment_ = 600;
        verticalResponse_ = lateralRadius_ = forwardRadius_ = 0.f;
        center_ = frame.anchor + frame.up * (frame.scaleY * frame.anchorHeight);
        for (unsigned slot = 0; slot < objects.size(); ++slot)
            objects[slot] = {{}, {}, slot};
    }

    // The update uses truncated speed*3, the 70-unit acceleration and
    // a 2000-unit auxiliary phase from 80794694.
    void Advance(const ShellOrbitFrame& frame)
    {
        using Banana::operator+;
        using Banana::operator*;
        if (frame.stopSpin) {
            increment_ = 0;
        } else {
            if (frame.slowSpin) increment_ = uint16_t(float(increment_) * .7f);
            if (increment_ < 1200) increment_ += 70;
            phase_ = uint16_t(phase_ + increment_ + std::min(int(3.f * frame.speed), 300));
        }
        verticalResponse_ = (verticalResponse_ + .4f * frame.hop) * .8f;
        wobble_ = uint16_t(wobble_ + 2000);
        const float forward = (frame.length + 30.f) * frame.scaleZ;
        const float lateral = (frame.width + 30.f) * frame.scaleX;
        lateralRadius_ += .2f * (lateral - lateralRadius_);
        forwardRadius_ += .2f * (forward - forwardRadius_);
        const float height = frame.itemRadius + ((verticalResponse_ - frame.hop) +
                                                   frame.scaleY * frame.anchorHeight);
        center_ = frame.anchor + frame.up * height;
    }

    // Obj positions in 807941F0. The later two slots use the original
    // 120-degree offset constants and independent course correction.
    template <class Collide>
    void Position(const ShellOrbitFrame& frame, std::span<ShellOrbitObject> objects,
                  Collide collide) const
    {
        using Banana::operator+;
        using Banana::operator*;
        const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(float(phase_) / 256.f);
        const auto forward = frame.forward * forwardRadius_;
        const auto right = frame.right * lateralRadius_;
        constexpr float side = .8660253882408142f;
        const float cosineHalf = -.5f * cosine;
        const float sineHalf = -.5f * sine;
        const float sideCosine = side * cosine;
        const float sideSine = side * sine;
        for (auto& object : objects) {
            float along = cosine;
            float across = sine;
            if (object.slot == 1) {
                along = cosineHalf - sideSine;
                across = sineHalf + sideCosine;
            } else if (object.slot == 2) {
                along = cosineHalf + sideSine;
                across = sineHalf - sideCosine;
            }
            const auto position = center_ + forward * along + right * across;
            Banana::Vector correction{};
            if (collide(position, object.center, frame.itemRadius, correction))
                object.correction = Banana::InterpolateTrail(object.correction, correction, .2f);
            else
                object.correction = object.correction * .9f;
            object.center = position + object.correction;
        }
    }

    // 80791644 rotates the item side and forward columns around the owner up.
    Banana::TrailBasis Basis(const ShellOrbitFrame& frame) const
    {
        using Banana::operator+;
        using Banana::operator*;
        const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(float(wobble_) / 256.f);
        return {frame.right * cosine + frame.forward * -sine, frame.up,
                frame.right * sine + frame.forward * cosine};
    }

private:
    Banana::Vector center_{};
    float verticalResponse_ = 0.f, lateralRadius_ = 0.f, forwardRadius_ = 0.f;
    uint16_t phase_ = 0, increment_ = 0, wobble_ = 0;
};

}
