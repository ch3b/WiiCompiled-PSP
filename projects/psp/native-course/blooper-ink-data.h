#pragma once

#include "item-pickup-curve.h"
#include "item-pickup-motion.h"

#include <array>
#include <cstdio>
#include <memory>
#include <vector>

namespace BlooperInk {

// Initial deep-splat texture keys in RKRace use the two-entry random table.
// nw4r::ef::AnimCurveExecuteTexture (8002D590–8002D6A4) derives the index
// from the particle seed and curve salt. The key index and loop count are zero.
constexpr unsigned DeepSplatTexture(uint32_t particleSeed, uint16_t curveSalt)
{
    uint32_t random = particleSeed * 1065481781u + uint32_t(curveSalt) * 816267667u + 311123u;
    random ^= (random & 0xffu) << 8;
    random ^= (random & 0xff00u) << 8;
    random ^= (random & 0xff0000u) << 8;
    return ((random >> 16) & 1u) ? 3u : 4u;
}

class Bank {
public:
    static constexpr unsigned RacerCount = 12;
    static constexpr unsigned EmitterCount = 5;
    static constexpr unsigned Lifetime = 450;

    bool Load(const char* path, unsigned racer)
    {
        if (racer >= RacerCount) return false;
        using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
        File file(std::fopen(path, "rb"), &std::fclose);
        Header header{};
        if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
            std::memcmp(header.magic, "WCGESSO1", 8) || header.emitters != RacerCount * EmitterCount ||
            header.textures != EmitterCount || header.size > 1024 * 1024)
            return false;

        const auto at = sizeof(Header) + racer * EmitterCount * sizeof(Record);
        std::array<Record, EmitterCount> records;
        if (std::fseek(file.get(), long(at), SEEK_SET) ||
            std::fread(records.data(), sizeof(Record), records.size(), file.get()) != records.size())
            return false;
        std::array<std::vector<uint8_t>, EmitterCount> bytes;
        std::array<Emitter, EmitterCount> emitters;
        for (unsigned i = 0; i < EmitterCount; ++i) {
            const auto [offset, size] = records[i];
            if (!size || size > 16 * 1024 || offset % 16 || offset > header.size ||
                size > header.size - offset || std::fseek(file.get(), long(offset), SEEK_SET))
                return false;
            bytes[i].resize(size);
            if (std::fread(bytes[i].data(), size, 1, file.get()) != 1 || !emitters[i].Bind(bytes[i]))
                return false;
        }
        bytes_ = std::move(bytes);
        emitters_ = std::move(emitters);
        return true;
    }

    struct Emission {
        unsigned count = 0;
        uint16_t authoredSeed = 0;
        uint32_t form = 0;
        std::array<float, 6> shape{};
    };

    // Disc::Emission at 800389D0 and 80038A5C. The deep-splat flags
    // use linear radial sampling, a fixed start angle, and per-particle azimuth.
    static ItemPickup::Vec3 NextDiscPosition(const Emission& emission, uint32_t& emitterSeed,
                                            std::span<const uint8_t> sineTable)
    {
        if (emission.form != 0x01060000u || sineTable.size() != ItemPickup::EmitterBank::SineTableBytes)
            return {};
        const auto& shape = emission.shape;
        const float radial = ItemPickup::NextRandom(emitterSeed);
        const float inner = shape[1] / 100.f;
        const float fraction = radial + (1.f - radial) * inner;
        const float azimuth = shape[2] + (shape[3] - shape[2]) * ItemPickup::NextRandom(emitterSeed);
        const auto [sine, cosine] = ItemPickup::SinCos(sineTable, azimuth);
        return {(sine * fraction) * shape[0], 0.f, (-cosine * fraction) * shape[4]};
    }

    Emission EmitterEmission(unsigned emitter) const
    {
        return emitter < emitters_.size() ? emitters_[emitter].EmissionData() : Emission{};
    }

    struct RadialField {
        float strength = 0.f;
        float fullStrengthRadius = 0.f;
        ItemPickup::Vec3 center{};

        // 80034668 preserves full strength inside the radius, then
        // multiplies by radius²/distance² outside. A negative value repels.
        ItemPickup::Vec3 Delta(ItemPickup::Vec3 position) const
        {
            const float x = center.x - position.x;
            const float y = center.y - position.y;
            const float z = center.z - position.z;
            const float distanceSquared = x * x + y * y + z * z;
            if (!(distanceSquared > 0.f)) return {};
            const float radiusSquared = fullStrengthRadius * fullStrengthRadius;
            const float attenuation = distanceSquared > radiusSquared ? radiusSquared / distanceSquared : 1.f;
            const float factor = strength * attenuation / std::sqrt(distanceSquared);
            return {x * factor, y * factor, z * factor};
        }
    };

    RadialField DeepSplatField(unsigned emitter) const
    {
        return emitter >= 2 && emitter < emitters_.size() ? emitters_[emitter].Field() : RadialField{};
    }

    struct DiscParticle {
        ItemPickup::Vec3 position{}, velocity{};
        float scale = 1.f;
        unsigned lifetime = 0;
        unsigned texture = 0;
    };

    static void StepDiscParticle(DiscParticle& particle, const RadialField& field)
    {
        // Field mode 0 accumulates into this tick's position delta at 80034878.
        const auto delta = field.Delta(particle.position);
        particle.position.x += particle.velocity.x + delta.x;
        particle.position.y += particle.velocity.y + delta.y;
        particle.position.z += particle.velocity.z + delta.z;
    }

    DiscParticle NextDiscParticle(unsigned emitter, uint32_t& emitterSeed,
                                  std::span<const uint8_t> sineTable) const
    {
        if (emitter < 2 || emitter >= emitters_.size() ||
            sineTable.size() != ItemPickup::EmitterBank::SineTableBytes) return {};
        return emitters_[emitter].NextParticle(emitterSeed, sineTable);
    }

    struct Frame {
        uint8_t alpha = 0;
        std::array<float, 2> size{}, scale{};
        std::array<float, 2> primaryTextureScale{};
        std::array<float, 3> origin{};
        std::array<float, 3> secondTextureScale{};
        std::array<float, 3> secondTextureOffset{};
    };

    Frame Sample(unsigned emitter, unsigned age, unsigned lifetime = Lifetime) const
    {
        return emitter < emitters_.size() ? emitters_[emitter].Sample(age, lifetime) : Frame{};
    }


private:
    struct Header { char magic[8]; uint32_t size, emitters, textures; };
    struct Record { uint32_t offset, size; };

    class Emitter {
    public:
        bool Bind(std::span<const uint8_t> bytes)
        {
            if (!record_.Bind(bytes) || record_.Duration() != 1) return false;
            const auto parameters = record_.ParticleParameters();
            if (parameters.size() < 108) return false;
            defaults_.alpha = parameters[3];
            auto read = [&](auto& channels, std::span<const uint8_t> source, unsigned offset) {
                for (auto& channel : channels) {
                    const auto* p = source.data() + offset;
                    channel = std::bit_cast<float>(uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 |
                                                   uint32_t(p[2]) << 8 | p[3]);
                    offset += 4;
                }
            };
            read(defaults_.size, parameters, 16);
            read(defaults_.scale, parameters, 24);
            read(defaults_.primaryTextureScale, parameters, 44);
            read(defaults_.secondTextureScale, parameters, 60);
            read(defaults_.secondTextureOffset, parameters, 96);
            read(defaults_.origin, record_.EmitterParameters(), 120);
            for (unsigned i = 0; i < record_.ParticleCurveCount(); ++i) {
                const auto original = record_.ParticleCurve(i);
                if (original[0] != 0xab || (original[2] != 0 && original[2] != 3)) continue;
                if (count_ == curves_.size() || !curves_[count_++].Bind(original)) return false;
            }
            bool foundTexture = false;
            for (unsigned i = 0; i < record_.ParticleCurveCount(); ++i) {
                const auto original = record_.ParticleCurve(i);
                if (original.size() == 56 && original[0] == 0xac &&
                    original[1] == 3 && original[2] == 7 && original[32] == 1) {
                    const auto* data = original.data() + 36;
                    field_ = {ItemPickup::ReadFloat(data), ItemPickup::ReadFloat(data + 4),
                              {ItemPickup::ReadFloat(data + 8), ItemPickup::ReadFloat(data + 12),
                               ItemPickup::ReadFloat(data + 16)}};
                }
                if (original.size() < 32 || original[2] != 4 || original[1] != 104) continue;
                textureSalt_ = uint16_t(original[6]) << 8 | original[7];
                foundTexture = true;
            }
            return foundTexture;
        }

        RadialField Field() const { return field_; }

        Emission EmissionData() const
        {
            Emission data{unsigned(record_.BaseEmissionCount()), record_.AuthoredSeed(),
                          record_.FormFlags(), {}};
            for (unsigned i = 0; i < data.shape.size(); ++i)
                data.shape[i] = record_.FormParameter(i);
            return data;
        }

        DiscParticle NextParticle(uint32_t& seed, std::span<const uint8_t> sineTable) const
        {
            DiscParticle particle;
            particle.position = NextDiscPosition(EmissionData(), seed, sineTable);
            const auto parameters = record_.EmitterParameters();
            // 800378CC rotates +Y by the authored angles for the fixed directional term.
            const auto read = [&](unsigned offset) { return ItemPickup::ReadFloat(parameters.data() + offset); };
            const auto direction = ItemPickup::DirectionFromAngles(
                sineTable, {read(84), read(88), read(92)});
            const float speed = read(76);
            particle.velocity = {direction.x * speed, direction.y * speed, direction.z * speed};
            // The authored disc settings skip every random velocity branch.
            // Disc::Emission draws scale and life before Particle::Initialize.
            const float scaleDraw = ItemPickup::NextRandom(seed);
            particle.scale += .01f * float(std::bit_cast<int8_t>(parameters[55])) * scaleDraw;
            particle.lifetime = record_.ParticleLife(seed);
            particle.texture = DeepSplatTexture(ItemPickup::NextEffectSeed(seed), textureSalt_);
            return particle;
        }

        Frame Sample(unsigned age, unsigned lifetime) const
        {
            if (age >= lifetime) return {};
            auto value = defaults_;
            for (unsigned i = 0; i < count_; ++i) {
                const auto& curve = curves_[i];
                switch (curve.Offset()) {
                case 3: curve.Sample(age, lifetime, {&value.alpha, 1}); break;
                case 16: curve.Sample(age, lifetime, value.size); break;
                case 24: curve.Sample(age, lifetime, value.scale); break;
                case 60: curve.Sample(age, lifetime, value.secondTextureScale); break;
                case 96: curve.Sample(age, lifetime, value.secondTextureOffset); break;
                }
            }
            return value;
        }

    private:
        ItemPickup::EmitterRecord record_;
        std::array<ItemPickup::SampledCurve, 4> curves_{};
        Frame defaults_{};
        unsigned count_ = 0;
        uint16_t textureSalt_ = 0;
        RadialField field_{};
    };

    std::array<std::vector<uint8_t>, EmitterCount> bytes_;
    std::array<Emitter, EmitterCount> emitters_;
};

}
