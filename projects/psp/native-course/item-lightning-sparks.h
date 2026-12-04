#pragma once

#include "item-lightning-emitter.h"

namespace ItemPickup {

// The non-random emission-count and interval path in Emitter::Emission.
class LightningEmission {
public:
    bool Bind(const EmitterRecord& emitter)
    {
        const auto data = emitter.EmitterParameters();
        if (data.size() < 28 || data[14] || data[15] || (emitter.FormFlags() & 0x20100))
            return false;
        delay_ = emitter.StartDelay();
        reload_ = unsigned(data[24]) << 8 | data[25];
        rate_ = emitter.BaseEmissionCount();
        return std::isfinite(rate_) && rate_ >= 0.f && rate_ <= 8.f;
    }

    struct Clock {
        unsigned wait = 0;
        float remainder = 0.f;
        bool first = true;
    };

    unsigned Tick(Clock& clock, unsigned age) const
    {
        if (age < delay_) return 0;
        if (clock.wait) {
            --clock.wait;
            return 0;
        }
        clock.wait = reload_;
        clock.remainder += rate_;
        if (clock.first && rate_ > 0.f && clock.remainder < 1.f)
            clock.remainder = 1.f;
        clock.first = false;
        const unsigned count = unsigned(clock.remainder);
        clock.remainder -= float(count);
        return count;
    }

private:
    unsigned delay_ = 0, reload_ = 0;
    float rate_ = 0.f;
};

class LightningGroundSpark {
public:
    bool Bind(const LightningBank& bank, bool small, std::span<const uint8_t> upwardSine = {})
    {
        *this = {};
        small_ = small;
        const bool upward = !upwardSine.empty();
        const auto name = upward ? "rk_thunder_upSpark" :
                          small ? "rk_thunder_gndSparkS" : "rk_thunder_gndSpark";
        if (!emitter_.Bind(bank.Emitter(name)) ||
            (upward ? !sphere_.Bind(upwardSine, emitter_) : emitter_.FormFlags() != 9) ||
            bank.Texture(upward ? "sparkTex3" : "rk_ring1_").pixels.empty() ||
            !emission_.Bind(emitter_))
            return false;
        const auto emitter = emitter_.EmitterParameters();
        const auto particle = emitter_.ParticleParameters();
        if (emitter.size() < 322 || particle.size() < 32) return false;
        offset_ = {ReadFloat(emitter.data() + 120), ReadFloat(emitter.data() + 124),
                   ReadFloat(emitter.data() + 128)};
        for (unsigned i = 0; i < 2; ++i) {
            initialSize_[i] = ReadFloat(particle.data() + 16 + i * 4);
            initialScale_[i] = ReadFloat(particle.data() + 24 + i * 4);
        }
        std::copy_n(particle.begin(), color_.size(), color_.begin());
        std::copy_n(particle.begin() + 4, baseColor_.size(), baseColor_.begin());
        radialSpeed_ = ReadFloat(emitter.data() + 56);
        if (small)
            return emitter_.ParticleCurveCount() == 1 && emitter[321] == 0 &&
                   size_.Bind(emitter_.ParticleCurve(0)) && size_.Offset() == 16;
        return emitter_.ParticleCurveCount() == 3 && emitter[321] == (upward ? 0 : 1) &&
               BindSizeRanges(emitter_.ParticleCurve(0)) &&
               alpha_.Bind(emitter_.ParticleCurve(1)) && alpha_.Offset() == 3 &&
               scale_.Bind(emitter_.ParticleCurve(2)) && scale_.Offset() == 24;
    }

    struct Pose {
        Vec3 offset;
        std::array<float, 2> size, scale;
        std::array<uint8_t, 4> color;
    };

    Pose Sample(unsigned age, unsigned life, unsigned particleRandom) const
    {
        Pose pose{offset_, initialSize_, initialScale_, color_};
        if (small_) {
            size_.Sample(age, life, pose.size);
        } else {
            pose.size = RangeSize(age, particleRandom);
            alpha_.Sample(age, life, std::span(pose.color).subspan(3));
            scale_.Sample(age, life, pose.scale);
        }
        return pose;
    }

    unsigned StartDelay() const { return emitter_.StartDelay(); }
    unsigned TickEmission(LightningEmission::Clock& clock, unsigned age) const
    {
        return emission_.Tick(clock, age);
    }
    unsigned ParticleLife(uint32_t& seed) const { return emitter_.ParticleLife(seed); }
    Vec3 Velocity(std::span<const uint8_t> sine, uint32_t& seed) const
    {
        return LightningPointVelocity(sine, seed, radialSpeed_);
    }
    bool BirthUpward(uint32_t& seed, ParticleBirth& particle) const
    {
        return sphere_.NextParticle(emitter_, seed, particle);
    }
    std::array<uint8_t, 4> Shade(std::array<uint8_t, 4> texel, unsigned alpha) const
    {
        const auto mix = [](int a, int b, int c) {
            return uint8_t((256*a + (b-a)*(c + (c >> 7)) + 128) >> 8);
        };
        for (unsigned i = 0; i < 3; ++i) texel[i] = mix(baseColor_[i], color_[i], texel[i]);
        texel[3] = mix(0, alpha, texel[3]);
        return texel;
    }

private:
    static unsigned Be16(const uint8_t* p) { return unsigned(p[0]) << 8 | p[1]; }

    bool BindSizeRanges(std::span<const uint8_t> curve)
    {
        if (curve.size() != 148 || curve[0] != 0xac || curve[1] != 16 ||
            curve[2] != 3 || curve[3] != 3 || curve[4] != 0x14 ||
            Be16(curve.data() + 32) != 3 || Be16(curve.data() + 96) != 3)
            return false;
        sizeRangeSeed_ = Be16(curve.data() + 6);
        for (unsigned i = 0; i < 3; ++i) {
            const auto* data = curve.data() + 36 + i * 20;
            if (data[2] != 1 || (data[4] & 3) || (data[5] & 3) || Be16(data + 12) != i)
                return false;
            sizeRanges_[i].frame = Be16(data);
            if (i && sizeRanges_[i].frame <= sizeRanges_[i-1].frame) return false;
            const auto* range = curve.data() + 100 + i * 16;
            for (unsigned axis = 0; axis < 2; ++axis) {
                sizeRanges_[i].size[axis] = ReadFloat(range + 8 * axis);
                sizeRanges_[i].variation[axis] = ReadFloat(range + 8 * axis + 4);
            }
        }
        return true;
    }

    std::array<float, 2> RangeSize(unsigned age, unsigned particleRandom) const
    {
        const auto size = [&](unsigned key) {
            // AnimCurveExecuteF32's literal range. Flag 0x04 shares
            // the upper sixteen bits of the mixed seed across both axes.
            const uint32_t mixed = key * 923834343u + particleRandom * 1065481781u +
                                   uint32_t(sizeRangeSeed_) * 816267667u + 311123u;
            const unsigned low = mixed & 255u;
            const unsigned second = (mixed >> 8 & 255u) ^ low;
            const unsigned third = (mixed >> 16 & 255u) ^ second;
            const unsigned fourth = (mixed >> 24) ^ third;
            const float random = float(fourth << 8 | third);
            const auto& range = sizeRanges_[key];
            return std::array{range.size[0] + range.variation[0] * random,
                              range.size[1] + range.variation[1] * random};
        };
        for (unsigned i = 1; i < sizeRanges_.size(); ++i) {
            const auto end = sizeRanges_[i].frame;
            if (age < end) {
                const auto start = sizeRanges_[i - 1].frame;
                const auto a = size(i - 1), b = size(i);
                const float t = float(age - start) / float(end - start);
                return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
            }
        }
        return size(sizeRanges_.size() - 1);
    }

    struct SizeRange { unsigned frame; std::array<float, 2> size, variation; };
    std::array<SizeRange, 3> sizeRanges_{};
    unsigned sizeRangeSeed_ = 0;
    EmitterRecord emitter_;
    LightningEmission emission_;
    SphereSpawn sphere_;
    SampledCurve alpha_, scale_, size_;
    Vec3 offset_{};
    std::array<float, 2> initialSize_{}, initialScale_{};
    std::array<uint8_t, 4> color_{};
    std::array<uint8_t, 3> baseColor_{};
    float radialSpeed_ = 0.f;
    bool small_ = false;
};

class LightningChip {
public:
    bool Bind(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        if (sine.size() != EmitterBank::SineTableBytes ||
            !record_.Bind(bank.Emitter("rk_thunder_chip")) || record_.FormFlags() != 9 ||
            !emission_.Bind(record_) || bank.Texture("rk_firechip").pixels.empty() ||
            !scale_.Bind(record_.ParticleCurve(2)) || scale_.Offset() != 24)
            return false;
        const auto e = record_.EmitterParameters(), p = record_.ParticleParameters();
        if (e[54] || ReadFloat(e.data()+56) || ReadFloat(e.data()+60) || ReadFloat(e.data()+64) ||
            ReadFloat(e.data()+68) || ReadFloat(e.data()+84) || ReadFloat(e.data()+92))
            return false;
        const auto gravity = record_.ParticleCurve(0), drag = record_.ParticleCurve(1);
        if (gravity.size()!=52 || gravity[1]!=0 || gravity[2]!=7 || gravity[32]!=1 ||
            drag.size()!=40 || drag[1]!=1 || drag[2]!=7 || drag[32]!=2)
            return false;
        gravity_ = ReadFloat(gravity.data()+36);
        const auto angles = Vec3{ReadFloat(gravity.data()+40),ReadFloat(gravity.data()+44),
                                 ReadFloat(gravity.data()+48)};
        gravityDirection_ = DirectionFromAngles(sine,angles);
        drag_ = ReadFloat(drag.data()+36);
        sine_=sine;
        speed_=ReadFloat(e.data()+76);
        cone_=ReadFloat(e.data()+80);
        yaw_=ReadFloat(e.data()+88);
        variance_=.01f*std::bit_cast<int8_t>(e[55]);
        origin_={ReadFloat(e.data()+120),ReadFloat(e.data()+124),ReadFloat(e.data()+128)};
        size_={ReadFloat(p.data()+16),ReadFloat(p.data()+20)};
        std::copy_n(p.begin(),color_.size(),color_.begin());
        std::copy_n(p.begin()+4,baseColor_.size(),baseColor_.begin());
        return true;
    }

    unsigned TickEmission(LightningEmission::Clock& clock, unsigned age) const
    {
        return emission_.Tick(clock,age);
    }

    ParticleBirth Emit(uint32_t& seed) const
    {
        // Point form consumes two direction draws before CalcVelocity,
        // even though this emitter's radial contribution is zero.
        NextEffectSeed(seed);
        NextEffectSeed(seed);
        const float azimuth = (3.1415927410125732f*NextRandom(seed))*2.f;
        const float tilt = cone_*NextRandom(seed);
        const auto local = DirectionFromAngles(sine_,{tilt,azimuth,0.f});
        const auto [s,c] = SinCos(sine_,yaw_);
        const Vec3 velocity{(c*local.x+s*local.z)*speed_,local.y*speed_,
                            (-s*local.x+c*local.z)*speed_};
        const float scale = 1.f+variance_*NextRandom(seed);
        const unsigned life = record_.ParticleLife(seed);
        NextEffectSeed(seed);
        NextEffectSeed(seed);
        return {origin_,velocity,scale,life};
    }

    Vec3 Velocity(Vec3 v) const
    {
        return {v.x*drag_+gravityDirection_.x*gravity_,v.y*drag_+gravityDirection_.y*gravity_,
                v.z*drag_+gravityDirection_.z*gravity_};
    }

    std::array<float,2> Size(unsigned age,unsigned life,float birthScale) const
    {
        std::array<float,2> size{1.f,1.f};
        scale_.Sample(age,life,size);
        return {size[0]*size_[0]*birthScale,size[1]*size_[1]*birthScale};
    }

    std::array<uint8_t,4> Shade(std::array<uint8_t,4> texel,unsigned alpha) const
    {
        const auto mix=[](int a,int b,int c){return uint8_t((256*a+(b-a)*(c+(c>>7))+128)>>8);};
        for(unsigned i=0;i<3;++i) texel[i]=mix(baseColor_[i],color_[i],texel[i]);
        texel[3]=mix(0,alpha,texel[3]);
        return texel;
    }

    unsigned Alpha() const {return color_[3];}

private:
    EmitterRecord record_;
    LightningEmission emission_;
    SampledCurve scale_;
    std::span<const uint8_t> sine_;
    Vec3 origin_{},gravityDirection_{};
    float speed_=0,cone_=0,yaw_=0,variance_=0,drag_=1,gravity_=0;
    std::array<float,2> size_{};
    std::array<uint8_t,4> color_{};
    std::array<uint8_t,3> baseColor_{};
};

}
