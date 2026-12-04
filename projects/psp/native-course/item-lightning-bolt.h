#pragma once

#include "item-lightning-emitter.h"
#include "item-lightning-sparks.h"

namespace ItemPickup {

// The centered, equally distributed line form used by rk_thunder_thunder.
class LightningBoltLine {
public:
    bool Bind(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        *this = {};
        EmitterRecord emitter;
        if (sine.size() != EmitterBank::SineTableBytes ||
            !emitter.Bind(bank.Emitter("rk_thunder_thunder")) ||
            emitter.FormFlags() != 0x60001 || emitter.BaseEmissionCount() != 5.f ||
            !widthCurve_.Bind(emitter.ParticleCurve(4)) || widthCurve_.Offset() != 24 ||
            !BindFields(emitter))
            return false;
        const auto parameters = emitter.EmitterParameters();
        if (emitter.FormParameter(1) || emitter.FormParameter(2) || emitter.FormParameter(3) ||
            ReadFloat(parameters.data() + 112) || ReadFloat(parameters.data() + 116))
            return false;
        const auto body = emitter.ParticleParameters();
        std::copy_n(body.begin(), frontColor_.size(), frontColor_.begin());
        std::copy_n(body.begin() + 4, backColor_.size(), backColor_.begin());
        const auto textureName = std::string_view("rk_thunder1");
        if (std::search(body.begin(), body.end(), textureName.begin(), textureName.end()) == body.end() ||
            bank.Texture(textureName).pixels.empty())
            return false;
        record_ = emitter;
        width_ = ReadFloat(body.data() + 16);
        height_ = ReadFloat(body.data() + 20);
        length_ = emitter.FormParameter(0);
        const auto [s,c] = SinCos(sine, ReadFloat(parameters.data() + 108));
        direction_ = {0.f, -s, c};
        origin_ = {ReadFloat(parameters.data() + 120), ReadFloat(parameters.data() + 124),
                   ReadFloat(parameters.data() + 128)};
        return true;
    }

    struct Particle { Vec3 position; float width, height; };

    struct BurstParticle { unsigned life, random; };

    BurstParticle Emit(uint32_t& seed) const
    {
        // The distributed line has no random position draw. Its scale
        // variance still consumes a draw, as in EmitterFormLine.
        NextEffectSeed(seed);
        const unsigned life = record_.ParticleLife(seed);
        const unsigned particleRandom = NextEffectSeed(seed);
        NextEffectSeed(seed);
        return {life, particleRandom};
    }

    std::array<uint8_t, 4> Shade(std::array<uint8_t, 4> texel) const
    {
        const auto mix = [](int a, int b, int c) {
            return uint8_t((256*a + (b-a)*(c + (c >> 7)) + 128) >> 8);
        };
        for (unsigned i = 0; i < 3; ++i)
            texel[i] = mix(backColor_[i], frontColor_[i], texel[i]);
        texel[3] = mix(0, frontColor_[3], texel[3]);
        return texel;
    }

    Vec3 LocalVelocityDelta(Vec3 velocity, unsigned age, unsigned particleRandom) const
    {
        // ParticleManager::Calc derives a new jitter seed from the current
        // particle age, its birth seed, and the authored field seed. This
        // child enables the X/Y random components without normalization.
        uint32_t seed = uint32_t(age) * 923834343u + uint32_t(particleRandom) * 1065481781u +
                        uint32_t(jitterSeed_) * 816267667u + 311123u;
        const uint32_t d = seed & 255u;
        const uint32_t c = (seed >> 8 & 255u) ^ d;
        const uint32_t b = (seed >> 16 & 255u) ^ c;
        const uint32_t a = (seed >> 24) ^ b;
        seed = a << 24 | b << 16 | c << 8 | d;
        const float x = SignedHigh(seed);
        NextEffectSeed(seed);
        const float y = SignedHigh(seed);
        std::array<float, 2> field{0.f, jitterAmplitude_};
        amplitudeCurve_.Sample(age, 5, field);
        const float drag = drag_ - 1.f;
        return {velocity.x * drag + x * field[1], velocity.y * drag + y * field[1],
                velocity.z * drag};
    }

    Particle Sample(Vec3 anchor, unsigned index, unsigned age, unsigned life) const
    {
        // EmitterFormLine::Emission at 80038564 samples index/(count-1).
        // This source form subtracts 0.5 before multiplying by line length.
        const float distance = (float(index) * .25f - .5f) * length_;
        std::array<float, 2> scale{1.f, 1.f};
        widthCurve_.Sample(age, life, scale);
        return {{anchor.x + origin_.x + direction_.x * distance,
                 anchor.y + origin_.y + direction_.y * distance,
                 anchor.z + origin_.z + direction_.z * distance},
                width_ * scale[0], height_ * scale[1]};
    }

private:
    static float SignedHigh(uint32_t value)
    {
        return float(std::bit_cast<int16_t>(uint16_t(value >> 16))) / 32768.f;
    }

    bool BindFields(const EmitterRecord& emitter)
    {
        if (!amplitudeCurve_.Bind(emitter.ParticleCurve(0)) || amplitudeCurve_.Offset() != 80)
            return false;
        const auto drag = emitter.ParticleCurve(1), jitter = emitter.ParticleCurve(2);
        if (drag.size() != 40 || drag[2] != 7 || drag[1] != 1 || drag[32] != 2 ||
            jitter.size() != 48 || jitter[2] != 7 || jitter[1] != 7 ||
            jitter[32] != 1 || jitter[33] != 1 || jitter[34] || jitter[35] != 14)
            return false;
        drag_ = ReadFloat(drag.data() + 36);
        jitterSeed_ = unsigned(jitter[6]) << 8 | jitter[7];
        jitterAmplitude_ = ReadFloat(jitter.data() + 36);
        return std::isfinite(drag_) && std::isfinite(jitterAmplitude_);
    }

    SampledCurve widthCurve_;
    SampledCurve amplitudeCurve_;
    EmitterRecord record_;
    std::array<uint8_t, 4> frontColor_{};
    std::array<uint8_t, 3> backColor_{};
    Vec3 origin_{}, direction_{};
    float width_ = 0.f, height_ = 0.f, length_ = 0.f;
    unsigned jitterSeed_ = 0;
    float drag_ = 1.f, jitterAmplitude_ = 0.f;
};

class LightningSmallBolt {
public:
    bool Bind(const LightningBank& bank)
    {
        if (!record_.Bind(bank.Emitter("rk_thunder_thunderS")) || record_.FormFlags() != 9 ||
            !texture_.Bind(record_.ParticleCurve(0)) || !scale_.Bind(record_.ParticleCurve(1)) ||
            scale_.Offset() != 24 || !alpha_.Bind(record_.ParticleCurve(4)) || alpha_.Offset() != 3)
            return false;
        const auto body = record_.ParticleParameters(), parameters = record_.EmitterParameters();
        width_ = ReadFloat(body.data() + 16);
        height_ = ReadFloat(body.data() + 20);
        speed_ = ReadFloat(parameters.data() + 56);
        offset_ = {ReadFloat(parameters.data() + 120), ReadFloat(parameters.data() + 124),
                   ReadFloat(parameters.data() + 128)};
        std::copy_n(body.begin(), color_.size(), color_.begin());
        std::copy_n(body.begin() + 4, baseColor_.size(), baseColor_.begin());
        return true;
    }

    struct Pose {
        Vec3 offset;
        float width, height;
        unsigned alpha;
        LightningTextureCurve::Choice texture;
    };

    Pose Sample(unsigned age, unsigned life, unsigned random) const
    {
        std::array<float, 2> scale{1.f, 1.f};
        std::array<uint8_t, 1> alpha{color_[3]};
        scale_.Sample(age, life, scale);
        alpha_.Sample(age, life, alpha);
        return {offset_, width_ * scale[0], height_ * scale[1], alpha[0], texture_.Select(random)};
    }

    Vec3 Velocity(std::span<const uint8_t> sine, uint32_t& seed) const
    {
        return LightningPointVelocity(sine, seed, speed_);
    }
    unsigned Life(uint32_t& seed) const { return record_.ParticleLife(seed); }

    std::array<uint8_t, 4> Shade(std::array<uint8_t, 4> texel, unsigned alpha) const
    {
        const auto mix = [](int a, int b, int c) {
            return uint8_t((256*a+(b-a)*(c+(c>>7))+128)>>8);
        };
        for (unsigned i=0; i<3; ++i) texel[i]=mix(baseColor_[i], color_[i], texel[i]);
        texel[3]=mix(0, alpha, texel[3]);
        return texel;
    }

private:
    EmitterRecord record_;
    LightningTextureCurve texture_;
    SampledCurve scale_, alpha_;
    std::array<uint8_t, 4> color_{};
    std::array<uint8_t, 3> baseColor_{};
    Vec3 offset_{};
    float width_ = 0, height_ = 0, speed_ = 0;
};

class LightningBoltPlayback {
public:
    struct Strike {
        Vec3 position{};
        unsigned age = 0;
        bool active = false, small = false;
    };

    bool Bind(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        ready_ = line_.Bind(bank, sine) && children_.Bind(bank, "rk_thunder");
        sparkReady_ = spark_.Bind(bank, false);
        upwardReady_ = upward_.Bind(bank, false, sine);
        chipsReady_ = chip_.Bind(bank, sine);
        smallReady_ = smallChildren_.Bind(bank, "rk_thunderS") &&
                      smallRoot_.Bind(bank.Emitter("rk_thunderS")) &&
                      smallForm_.Bind(sine, smallRoot_) &&
                      smallBolt_.Bind(bank) && smallSpark_.Bind(bank, true);
        sine_ = sine;
        return ready_;
    }

    void Tick(std::span<const Strike> strikes, uint32_t& systemSeed)
    {
        if (!ready_) return;
        for (unsigned racer = 0; racer < strikes.size() && racer < racers_.size(); ++racer) {
            const auto& strike = strikes[racer];
            if (!strike.active && !(occupied_ & (1u << racer))) continue;
            auto& state = racers_[racer];
            for (auto& particle : state.sparks)
                if (particle.life && ++particle.age >= particle.life) particle.life = 0;
            for (auto& particle : state.upward)
                if (particle.life && ++particle.age >= particle.life) particle.life = 0;
            for (auto& p : state.chips) {
                if (!p.birth.life) continue;
                if (++p.age >= p.birth.life) {
                    p.birth.life = 0;
                    continue;
                }
                auto& birth = p.birth;
                birth.velocity = chip_.Velocity(birth.velocity);
                birth.position = {birth.position.x + birth.velocity.x,
                                  birth.position.y + birth.velocity.y,
                                  birth.position.z + birth.velocity.z};
            }
            for (auto& particle : state.small)
                if (particle.life && ++particle.age >= particle.life) particle.life = 0;
            for (auto& particle : state.particles) {
                if (!particle.life) continue;
                if (++particle.age >= particle.life) {
                    particle.life = 0;
                    continue;
                }
                const auto delta = line_.LocalVelocityDelta(particle.velocity, particle.age, particle.random);
                particle.velocity = {particle.velocity.x + delta.x, particle.velocity.y + delta.y,
                                     particle.velocity.z + delta.z};
                particle.offset = {particle.offset.x + particle.velocity.x,
                                   particle.offset.y + particle.velocity.y,
                                   particle.offset.z + particle.velocity.z};
            }
            if (!strike.active) {
                const auto alive = [](const auto& particles, auto lifetime) {
                    return std::any_of(particles.begin(), particles.end(), lifetime);
                };
                const auto hasLife = [](const Particle& p) { return p.life != 0; };
                if (!alive(state.particles, hasLife) && !alive(state.sparks, hasLife) &&
                    !alive(state.upward, hasLife) &&
                    !alive(state.chips, [](const ChipParticle& p) { return p.birth.life != 0; }) &&
                    !alive(state.small, [](const SmallParticle& p) { return p.life != 0; })) {
                    occupied_ &= ~(1u << racer);
                }
                continue;
            }
            occupied_ |= 1u << racer;
            if (strike.small) {
                if (smallReady_) TickSmall(state, strike, systemSeed);
                continue;
            }
            if (strike.age == 0) {
                NextEffectSeed(systemSeed); // The root emitter is created first.
                children_.ForEachCreation(0, 0, [&](std::string_view name, auto) {
                    const auto seed = NextEffectSeed(systemSeed);
                    if (name == "rk_thunder_thunder") state.seed = seed;
                    if (name == "rk_thunder_gndSpark") state.sparkSeed = seed;
                    if (name == "rk_thunder_upSpark") state.upwardSeed = seed;
                    if (name == "rk_thunder_chip") state.chipSeed = seed;
                });
                state.anchor = strike.position;
                state.sparkClock = {};
                state.upwardClock = {};
                state.chipClock = {};
            }
            if (chipsReady_ && chip_.TickEmission(state.chipClock,strike.age)) {
                const auto slot=std::find_if(state.chips.begin(),state.chips.end(),
                                            [](const ChipParticle& p){return !p.birth.life;});
                if (slot!=state.chips.end()) *slot={chip_.Emit(state.chipSeed),0};
            }
            if (upwardReady_ && upward_.TickEmission(state.upwardClock, strike.age)) {
                const auto slot = std::find_if(state.upward.begin(), state.upward.end(),
                                              [](const Particle& particle) { return !particle.life; });
                ParticleBirth birth{};
                if (slot != state.upward.end() && upward_.BirthUpward(state.upwardSeed,birth)) {
                    const unsigned random = NextEffectSeed(state.upwardSeed);
                    NextEffectSeed(state.upwardSeed);
                    *slot = {birth.velocity,birth.position,0,birth.life,random};
                }
            }
            if (sparkReady_ && spark_.TickEmission(state.sparkClock, strike.age)) {
                auto slot = std::find_if(state.sparks.begin(), state.sparks.end(),
                                         [](const Particle& particle) { return !particle.life; });
                if (slot != state.sparks.end()) {
                    const auto velocity = spark_.Velocity(sine_, state.sparkSeed);
                    NextEffectSeed(state.sparkSeed); // Point form scale draw.
                    const unsigned life = spark_.ParticleLife(state.sparkSeed);
                    const unsigned random = NextEffectSeed(state.sparkSeed);
                    NextEffectSeed(state.sparkSeed);
                    *slot = {velocity, {}, 0, life, random};
                }
            }
            // Emitter::Emission reloads four skipped ticks after a burst.
            if (strike.age % 5) continue;
            for (auto& particle : state.particles) {
                const auto birth = line_.Emit(state.seed);
                particle = {{}, {}, 0, birth.life, birth.random};
            }
        }
    }

    const LightningBoltLine& Line() const { return line_; }
    const LightningGroundSpark& Spark() const { return spark_; }
    const LightningGroundSpark& UpwardSpark() const { return upward_; }
    const LightningChip& Chip() const { return chip_; }

    template<class Draw>
    void ForEachChip(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (const auto& p : state.chips) {
                if (!p.birth.life) continue;
                const auto point=p.birth.position;
                draw(Vec3{state.anchor.x+point.x,state.anchor.y+point.y,state.anchor.z+point.z},
                     chip_.Size(p.age,p.birth.life,p.birth.scale));
            }
        }
    }

    template<class Draw>
    void ForEachUpward(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (const auto& p : state.upward) {
                if (!p.life) continue;
                const auto pose = upward_.Sample(p.age,p.life,p.random);
                draw(Vec3{state.anchor.x+pose.offset.x+p.offset.x+p.age*p.velocity.x,
                          state.anchor.y+pose.offset.y+p.offset.y+p.age*p.velocity.y,
                          state.anchor.z+pose.offset.z+p.offset.z+p.age*p.velocity.z}, pose,p.age);
            }
        }
    }
    const LightningSmallBolt& SmallBolt() const { return smallBolt_; }
    const LightningGroundSpark& SmallSpark() const { return smallSpark_; }

    template<class Draw>
    void ForEachSmall(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (const auto& p : state.small) {
                if (!p.life) continue;
                const Vec3 point{p.origin.x+p.age*p.velocity.x, p.origin.y+p.age*p.velocity.y,
                                 p.origin.z+p.age*p.velocity.z};
                if (p.bolt) {
                    const auto pose = smallBolt_.Sample(p.age,p.life,p.random);
                    draw(Vec3{point.x+pose.offset.x, point.y+pose.offset.y, point.z+pose.offset.z},
                         pose.width, pose.height, pose.alpha, pose.texture, true);
                } else {
                    const auto pose = smallSpark_.Sample(p.age,p.life,p.random);
                    draw(Vec3{point.x+pose.offset.x, point.y+pose.offset.y, point.z+pose.offset.z},
                         pose.size[0]*pose.scale[0], pose.size[1]*pose.scale[1], unsigned(pose.color[3]),
                         LightningTextureCurve::Choice{"rk_ring1_", 0, 0}, false);
                }
            }
        }
    }

    template<class Draw>
    void ForEachSpark(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (const auto& particle : state.sparks) {
                if (!particle.life) continue;
                const auto pose = spark_.Sample(particle.age, particle.life, particle.random);
                const Vec3 position{
                    state.anchor.x + pose.offset.x + particle.age * particle.velocity.x,
                    state.anchor.y + pose.offset.y + particle.age * particle.velocity.y,
                    state.anchor.z + pose.offset.z + particle.age * particle.velocity.z,
                };
                draw(position, pose, particle.age);
            }
        }
    }

    template<class Draw>
    void ForEachParticle(Draw draw) const
    {
        if (!occupied_) return;
        for (const auto& state : racers_) {
            for (unsigned index = 0; index < state.particles.size(); ++index) {
                const auto& particle = state.particles[index];
                if (!particle.life) continue;
                auto sample = line_.Sample(state.anchor, index, particle.age, particle.life);
                sample.position.x += particle.offset.x;
                sample.position.y -= particle.offset.z;
                sample.position.z += particle.offset.y;
                draw(sample);
            }
        }
    }

private:
    struct Particle { Vec3 velocity, offset; unsigned age, life, random; };
    struct ChipParticle { ParticleBirth birth; unsigned age; };
    struct SmallParticle {
        Vec3 origin, velocity;
        unsigned age, life, random;
        bool bolt;
    };
    struct Racer {
        Vec3 anchor{};
        uint32_t seed = 0, sparkSeed = 0, smallSeed = 0, upwardSeed = 0, chipSeed = 0;
        LightningEmission::Clock sparkClock, upwardClock, chipClock;
        std::array<Particle, 5> particles{};
        std::array<Particle, 2> sparks{};
        std::array<Particle, 4> upward{};
        std::array<ChipParticle, 2> chips{};
        std::array<SmallParticle, 3> small{};
    };

    void TickSmall(Racer& state, const Strike& strike, uint32_t& systemSeed)
    {
        if (strike.age == 0) {
            state.smallSeed = NextEffectSeed(systemSeed);
            state.anchor = strike.position;
        }
        ParticleBirth parent{};
        if (!smallForm_.NextParticle(smallRoot_, state.smallSeed, parent)) return;
        NextEffectSeed(state.smallSeed);
        NextEffectSeed(state.smallSeed);
        const auto point = parent.position;
        smallChildren_.ForEachCreation(strike.age, 0, [&](std::string_view name, auto creation) {
            if (creation != LightningStrikeChildren::Creation::Particle) return;
            auto* slot = std::find_if(state.small.begin(), state.small.end(),
                                      [](const SmallParticle& p) { return !p.life; });
            if (slot == state.small.end()) return;
            const bool bolt = name == "rk_thunder_thunderS";
            uint32_t seed = NextEffectSeed(systemSeed);
            const auto velocity = bolt ? smallBolt_.Velocity(sine_,seed) : smallSpark_.Velocity(sine_,seed);
            NextEffectSeed(seed);
            const unsigned life = bolt ? smallBolt_.Life(seed) : smallSpark_.ParticleLife(seed);
            const unsigned random = NextEffectSeed(seed);
            *slot = {{state.anchor.x+point.x,state.anchor.y+point.y,state.anchor.z+point.z},
                     velocity,0,life,random,bolt};
        });
    }
    std::array<Racer, 12> racers_{};
    unsigned occupied_ = 0;
    LightningBoltLine line_;
    LightningStrikeChildren children_;
    LightningGroundSpark spark_, upward_;
    LightningChip chip_;
    LightningStrikeChildren smallChildren_;
    EmitterRecord smallRoot_;
    SphereSpawn smallForm_;
    LightningSmallBolt smallBolt_;
    LightningGroundSpark smallSpark_;
    std::span<const uint8_t> sine_;
    bool ready_ = false, sparkReady_ = false, smallReady_ = false, upwardReady_ = false, chipsReady_ = false;
};

}
