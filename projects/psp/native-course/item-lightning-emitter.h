#pragma once

#include "item-pickup-curve.h"
#include "item-pickup-motion.h"

#include <string_view>

namespace ItemPickup {

inline Vec3 LightningPointVelocity(std::span<const uint8_t> sineTable, uint32_t& seed, float speed)
{
    // Form 9 uses EmitterFormPoint::Emission at 80038110.
    const float draw = 2.f * NextRandom(seed) - 1.f;
    const float x = draw * (.66f + .34f * std::fabs(draw));
    const float radius = std::sqrt(std::max(0.f, 1.f - x * x));
    const auto [sine, cosine] = SinCos(sineTable, (3.1415927410125732f * NextRandom(seed)) * 2.f);
    return {x * speed, sine * radius * speed, cosine * radius * speed};
}

class LightningBank {
public:
    bool Bind(std::span<const uint8_t> bytes)
    {
        *this = {};
        if (bytes.size() < HeaderSize || std::memcmp(bytes.data(), "WCLTFX01", 8) ||
            Read32(bytes.data() + 8) != bytes.size())
            return false;
        const unsigned emitters = Read32(bytes.data() + 12), textures = Read32(bytes.data() + 16);
        if (!emitters || !textures || emitters > 64 || textures > 64)
            return false;
        const size_t textureStart = HeaderSize + emitters * EmitterSize;
        const size_t dataStart = textureStart + textures * TextureSize;
        if (dataStart > bytes.size()) return false;

        size_t end = dataStart;
        for (unsigned i = 0; i < emitters; ++i) {
            const auto* row = bytes.data() + HeaderSize + EmitterSize * i;
            if (!Advance(bytes, row, Read32(row + 32), Read32(row + 36), end)) return false;
        }
        for (unsigned i = 0; i < textures; ++i) {
            const auto* row = bytes.data() + textureStart + TextureSize * i;
            const unsigned width = Read32(row + 32), height = Read32(row + 36);
            if (!TextureDimension(width) || !TextureDimension(height) ||
                !Advance(bytes, row, Read32(row + 40), width * height * 4, end))
                return false;
        }
        if (end != bytes.size()) return false;

        bytes_ = bytes;
        emitters_ = bytes.subspan(HeaderSize, emitters * EmitterSize);
        textures_ = bytes.subspan(textureStart, textures * TextureSize);
        return true;
    }

    std::span<const uint8_t> Emitter(std::string_view name) const
    {
        const auto* row = Find(emitters_, EmitterSize, name);
        return row ? bytes_.subspan(Read32(row + 32), Read32(row + 36)) : std::span<const uint8_t>{};
    }

    struct TextureMap {
        unsigned width = 0, height = 0;
        std::span<const uint8_t> pixels;
    };

    TextureMap Texture(std::string_view name) const
    {
        const auto* row = Find(textures_, TextureSize, name);
        if (!row) return {};
        const unsigned width = Read32(row + 32), height = Read32(row + 36);
        return {width, height, bytes_.subspan(Read32(row + 40), width * height * 4)};
    }

private:
    static constexpr size_t HeaderSize = 20, EmitterSize = 40, TextureSize = 44;

    static uint32_t Read32(const uint8_t* word)
    {
        return uint32_t(word[0]) | uint32_t(word[1]) << 8 | uint32_t(word[2]) << 16 | uint32_t(word[3]) << 24;
    }

    static bool TextureDimension(unsigned size)
    {
        return size && size <= 512 && !(size & (size - 1));
    }

    static bool Advance(std::span<const uint8_t> bytes, const uint8_t* row,
                        size_t offset, size_t length, size_t& end)
    {
        if (!row[0] || !std::memchr(row, 0, 32) || offset % 16 || offset < end ||
            offset > bytes.size() || !length || length > bytes.size() - offset)
            return false;
        end = offset + length;
        return true;
    }

    // Bind validates the terminator in every row before exposing the table.
    static const uint8_t* Find(std::span<const uint8_t> table, size_t stride, std::string_view name)
    {
        for (size_t offset = 0; offset < table.size(); offset += stride) {
            const auto* row = table.data() + offset;
            if (std::string_view(reinterpret_cast<const char*>(row)) == name) return row;
        }
        return nullptr;
    }

    std::span<const uint8_t> bytes_, emitters_, textures_;
};

class LightningStrikeChildren {
public:
    enum class Creation { Particle, Emitter };

    bool Bind(const LightningBank& bank, std::string_view emitter)
    {
        *this = {};
        EmitterRecord root;
        if (!root.Bind(bank.Emitter(emitter))) return false;
        std::span<const uint8_t> curve;
        for (unsigned i = 0; i < root.ParticleCurveCount(); ++i) {
            const auto candidate = root.ParticleCurve(i);
            if (candidate[2] != 5) continue;
            if (!curve.empty()) return false;
            curve = candidate;
        }
        if (curve.size() < 40 || curve[0] != 0xac || curve[2] != 5 ||
            (curve[4] != 0 && curve[4] != 0x30) || curve[5] ||
            Be32(curve.data() + 16) || Be32(curve.data() + 20) || Be32(curve.data() + 28))
            return false;
        const unsigned keySize = Be32(curve.data() + 12), nameSize = Be32(curve.data() + 24);
        const unsigned count = Be16(curve.data() + 32);
        if (!count || keySize != 4 + 24 * count || nameSize < 4 ||
            uint64_t(32) + keySize + nameSize != curve.size())
            return false;
        const auto names = curve.last(nameSize);
        const unsigned namesCount = Be16(names.data());
        if (!namesCount || namesCount > names_.size() || 4 + 4 * namesCount > names.size())
            return false;
        size_t offset = 4 + 4 * namesCount;
        for (unsigned i = 0; i < namesCount; ++i) {
            if (names.size() - offset < 2) return false;
            const unsigned length = Be16(names.data() + offset);
            offset += 2;
            if (length < 2 || length > names.size() - offset || names[offset + length - 1]) return false;
            names_[i] = {reinterpret_cast<const char*>(names.data() + offset), length - 1};
            if (bank.Emitter(names_[i]).empty()) return false;
            offset += length;
        }
        const auto keys = curve.subspan(36, 24 * count);
        for (unsigned i = 0; i < count; ++i) {
            const auto* key = keys.data() + 24 * i;
            if (key[2] || key[18] > 1 || Be16(key + 22) >= namesCount ||
                (i && Be16(key - 24) > Be16(key)))
                return false;
        }
        frames_ = Be16(curve.data() + 8);
        if (!frames_ || Be16(keys.data() + keys.size() - 24) >= frames_) return false;
        emitterClock_ = curve[4] & 0x10;
        repeat_ = curve[4] & 0x20;
        keys_ = keys;
        return true;
    }

    // The caller supplies the particle frame after NW4R's playback mapping.
    // Equal time keys are visited in order by AnimCurveExecuteChild.
    template<class Spawn>
    void ForEachKey(unsigned frame, Spawn spawn) const
    {
        for (size_t i = 0; i < keys_.size(); i += 24) {
            const auto row = keys_.subspan(i, 24);
            if (Be16(row.data()) == frame)
                spawn(names_[Be16(row.data() + 22)], row.subspan(12));
        }
    }

    template<class Spawn>
    void ForEachCreation(unsigned emitterAge, unsigned particleAge, Spawn spawn) const
    {
        if (keys_.empty()) return;
        // ParticleManager selects the clock at 80033E78. Child animation
        // loops over its full duration, unlike the F32 emitter curves.
        unsigned frame = emitterClock_ ? emitterAge : particleAge;
        if (repeat_) frame %= frames_;
        else if (frame >= frames_) return;
        ForEachKey(frame, [&](std::string_view name, auto parameters) {
            // CreateChild at 8002D824 switches on the child type byte.
            const auto creation = parameters[6] ? Creation::Emitter : Creation::Particle;
            spawn(name, creation);
        });
    }

private:
    static unsigned Be16(const uint8_t* p) { return unsigned(p[0]) << 8 | p[1]; }
    static uint32_t Be32(const uint8_t* p) { return uint32_t(Be16(p)) << 16 | Be16(p + 2); }
    std::span<const uint8_t> keys_;
    std::array<std::string_view, 4> names_{};
    unsigned frames_ = 0;
    bool emitterClock_ = false, repeat_ = false;
};

class LightningTextureCurve {
public:
    bool Bind(std::span<const uint8_t> bytes)
    {
        *this = {};
        if (bytes.size() < 60 || bytes[0] != 0xac || bytes[1] != 104 ||
            bytes[2] != 4 || bytes[3] != 1 || bytes[4] || bytes[5] ||
            Be16(bytes.data() + 8) != 1 || Be32(bytes.data() + 12) != 20)
            return false;
        const unsigned rangeSize = Be32(bytes.data() + 16), listSize = Be32(bytes.data() + 20);
        const unsigned nameSize = Be32(bytes.data() + 24);
        if (Be32(bytes.data() + 28) || uint64_t(52) + rangeSize + listSize + nameSize != bytes.size())
            return false;
        const auto* key = bytes.data() + 36;
        if (Be16(bytes.data() + 32) != 1 || Be16(key) || Be16(key + 12))
            return false;
        if (key[2] == 1 && rangeSize == 12 && !listSize && Be16(bytes.data() + 52) == 1 &&
            bytes[60] == 3) {
            entries_ = bytes.subspan(56, 4);
        } else if (key[2] == 2 && !rangeSize && listSize >= 8 && (listSize - 4) % 4 == 0 &&
                   Be16(bytes.data() + 52) == (listSize - 4) / 4) {
            entries_ = bytes.subspan(56, listSize - 4);
        } else return false;

        const auto names = bytes.last(nameSize);
        if (names.size() < 4) return false;
        const unsigned count = Be16(names.data());
        if (!count || count > names_.size() || 4 + 4 * count > names.size()) return false;
        size_t offset = 4 + 4 * count;
        for (unsigned i = 0; i < count; ++i) {
            if (names.size() - offset < 2) return false;
            const unsigned length = Be16(names.data() + offset);
            offset += 2;
            if (length < 2 || length > names.size() - offset || names[offset + length - 1]) return false;
            names_[i] = {reinterpret_cast<const char*>(names.data() + offset), length - 1};
            offset += length;
        }
        for (size_t i = 0; i < entries_.size(); i += 4)
            if (Be16(entries_.data() + i + 2) >= count) return false;
        seed_ = Be16(bytes.data() + 6);
        randomFlip_ = key[2] == 1;
        ready_ = true;
        return true;
    }

    struct Choice { std::string_view texture; unsigned wrap, flip; };

    Choice Select(unsigned particleRandom) const
    {
        if (!ready_) return {};
        // AnimCurveExecuteTexture at 8002D590. These tracks have one
        // key at frame zero and use no repeat cycle or range override.
        const uint32_t mixed = uint32_t(seed_) * 816267667u +
                               uint32_t(particleRandom) * 1065481781u + 311123u;
        const unsigned low = mixed & 255u;
        const unsigned second = (mixed >> 8 & 255u) ^ low;
        const unsigned third = (mixed >> 16 & 255u) ^ second;
        const unsigned fourth = (mixed >> 24) ^ third;
        const unsigned random = (fourth << 8) | third;
        const auto* entry = entries_.data() + 4 * (randomFlip_ ? 0 : random % (entries_.size() / 4));
        return {names_[Be16(entry + 2)], unsigned(entry[0]) & 15,
                randomFlip_ ? random & 3 : unsigned(entry[1]) & 3};
    }

private:
    static unsigned Be16(const uint8_t* p) { return unsigned(p[0]) << 8 | p[1]; }
    static uint32_t Be32(const uint8_t* p) { return uint32_t(Be16(p)) << 16 | Be16(p + 2); }
    std::span<const uint8_t> entries_;
    std::array<std::string_view, 4> names_{};
    unsigned seed_ = 0;
    bool randomFlip_ = false, ready_ = false;
};

class LightningElectricParticle {
public:
    bool Bind(const LightningBank& bank, std::string_view emitter)
    {
        *this = {};
        if (!record_.Bind(bank.Emitter(emitter)) || record_.ParticleCurveCount() > 2 ||
            !texture_.Bind(record_.ParticleCurve(0)))
            return false;
        const auto parameters = record_.EmitterParameters();
        if (parameters.size() < 322 || record_.FormFlags() != 9 || parameters[54] || parameters[55] ||
            BeFloat(parameters.data() + 60) || BeFloat(parameters.data() + 64) ||
            BeFloat(parameters.data() + 68) || BeFloat(parameters.data() + 76))
            return false;
        radialSpeed_ = BeFloat(parameters.data() + 56);
        const auto draw = parameters.subspan(148);
        const auto match = [&](unsigned offset, auto expected) {
            return std::equal(expected.begin(), expected.end(), draw.begin() + offset);
        };
        // _InitTev selects RGB = lerp(C0, C1, TEXC) and A = A0*TEXA.
        // _SetupTevReg takes C0 from particle RGBA #2 and C1/A0 from #1.
        if (draw[5] != 1 || draw[8] || !match(12, std::array{2, 4, 8, 15}) ||
            !match(28, std::array{0, 0, 0, 1, 0}) || !match(48, std::array{7, 1, 4, 7}) ||
            !match(64, std::array{0, 0, 0, 1, 0}) || draw[84] || draw[88] ||
            !match(92, std::array{1, 4, 1, 0}) || !match(97, std::array{2, 1, 0}) ||
            !match(105, std::array{1, 0, 0}) || draw[112] != 3 || parameters[321])
            return false;
        const auto alpha = record_.ParticleCurve(1);
        // The neutral effect has a literal U8 alpha curve. The two team
        // effects use the constant alpha from their particle parameters.
        if (!alpha.empty() && (alpha.size() != 64 || alpha[0] != 0xac || alpha[1] != 3 ||
            alpha[2] != 0 || alpha[3] != 1 || alpha[4] || alpha[5] ||
            Be16(alpha.data() + 32) != 2 || Be16(alpha.data() + 36) != 0 ||
            Be16(alpha.data() + 50) != 2 || alpha[38] || alpha[52] ||
            (alpha[40] & 3)))
            return false;
        const auto body = record_.ParticleParameters();
        for (unsigned axis = 0; axis < 2; ++axis) {
            size_[axis] = BeFloat(body.data() + 16 + axis * 4);
            scale_[axis] = BeFloat(body.data() + 24 + axis * 4);
            if (!(size_[axis] > 0.f && scale_[axis] > 0.f)) return false;
        }
        std::copy_n(body.begin(), color_.size(), color_.begin());
        std::copy_n(body.begin() + 4, baseColor_.size(), baseColor_.begin());
        alphaStart_ = alpha.empty() ? color_[3] : alpha[48];
        alphaEnd_ = alpha.empty() ? color_[3] : alpha[62];
        return true;
    }

    bool BindCloudWarning(const LightningBank& bank, std::span<const uint8_t> sine)
    {
        *this = {};
        if (!record_.Bind(bank.Emitter("rk_kaminariGumoPre")) ||
            record_.ParticleCurveCount() != 3 || !sphere_.Bind(sine, record_) ||
            !texture_.Bind(record_.ParticleCurve(0))) return false;
        const auto alpha = record_.ParticleCurve(1);
        const auto size = record_.ParticleCurve(2);
        if (alpha.size() != 60 || alpha[2] != 0 || alpha[38] != 1 ||
            size.size() != 76 || size[2] != 3 || size[4] != 4 || size[38] != 1)
            return false;
        const auto body = record_.ParticleParameters();
        std::copy_n(body.begin(), color_.size(), color_.begin());
        std::copy_n(body.begin() + 4, baseColor_.size(), baseColor_.begin());
        alphaRange_ = {alpha[56], alpha[57]};
        sizeSeed_ = Be16(size.data() + 6);
        alphaSeed_ = Be16(alpha.data() + 6);
        for (unsigned axis = 0; axis < 2; ++axis) {
            size_[axis] = BeFloat(size.data() + 60 + axis * 8);
            sizeVariation_[axis] = BeFloat(size.data() + 64 + axis * 8);
            scale_[axis] = BeFloat(body.data() + 24 + axis * 4);
        }
        const auto emission = record_.EmitterParameters();
        offset_ = {BeFloat(emission.data() + 120), BeFloat(emission.data() + 124),
                   BeFloat(emission.data() + 128)};
        cloudWarning_ = true;
        return true;
    }

    struct Pose {
        LightningTextureCurve::Choice texture;
        std::array<float, 2> size;
        std::array<uint8_t, 4> color;
    };

    Pose Sample(unsigned age, unsigned particleRandom) const
    {
        auto color = color_;
        if (cloudWarning_) {
            const float multiplier = float(RangeDraw(particleRandom, sizeSeed_) >> 16);
            // AnimCurveExecuteU8 advances the mixed seed after selecting
            // the only range row, then applies a signed Q15 displacement.
            const uint32_t alphaDraw = RangeDraw(particleRandom, alphaSeed_) * 214013u + 2531011u;
            const int displacement = int(std::bit_cast<int16_t>(uint16_t(alphaDraw >> 16)));
            color[3] = uint8_t(std::clamp(int(alphaRange_[0]) +
                              int(alphaRange_[1]) * displacement / 32768, 0, 255));
            return {texture_.Select(particleRandom),
                    {(size_[0] + sizeVariation_[0] * multiplier) * scale_[0],
                     (size_[1] + sizeVariation_[1] * multiplier) * scale_[1]}, color};
        }
        const float fraction = float(std::min(age, 2u)) * .5f;
        // AnimCurveExecuteU8 truncates the interpolated value.
        color[3] = uint8_t(float(alphaStart_) + fraction * (float(alphaEnd_) - float(alphaStart_)));
        return {texture_.Select(particleRandom), {size_[0] * scale_[0], size_[1] * scale_[1]}, color};
    }

    unsigned Life(uint32_t& seed) const { return record_.ParticleLife(seed); }

    struct Birth {
        Vec3 velocity;
        unsigned life, particleRandom;
        Vec3 position{};
    };

    Birth Emit(std::span<const uint8_t> sineTable, uint32_t& seed) const
    {
        if (sineTable.size() != EmitterBank::SineTableBytes) return {};
        if (cloudWarning_) {
            ParticleBirth particle{};
            if (!sphere_.NextParticle(record_, seed, particle)) return {};
            const auto random = NextEffectSeed(seed);
            NextEffectSeed(seed);
            return {particle.velocity, particle.life, random,
                    {particle.position.x + offset_.x, particle.position.y + offset_.y,
                     particle.position.z + offset_.z}};
        }
        // Form 9 dispatches to the point emitter at 80038110.
        // Its anchor is the emitter origin. The first two draws are
        // direction, the third is scale variance, and Initialize assigns
        // the particle's texture-selection seed after the lifetime draw.
        const auto velocity = LightningPointVelocity(sineTable, seed, radialSpeed_);
        NextEffectSeed(seed);
        const unsigned life = Life(seed);
        const unsigned particleRandom = NextEffectSeed(seed);
        // Particle::Initialize also draws its per-particle variation byte.
        NextEffectSeed(seed);
        return {velocity, life, particleRandom};
    }

    std::array<uint8_t, 4> Shade(std::array<uint8_t, 4> texel, const Pose& pose) const
    {
        const auto mix = [](int a, int b, int c) {
            return uint8_t((256 * a + (b - a) * (c + (c >> 7)) + 128) >> 8);
        };
        for (unsigned channel = 0; channel < 3; ++channel)
            texel[channel] = mix(baseColor_[channel], pose.color[channel], texel[channel]);
        texel[3] = mix(0, pose.color[3], texel[3]);
        return texel;
    }

private:
    static unsigned Be16(const uint8_t* p) { return unsigned(p[0]) << 8 | p[1]; }
    static float BeFloat(const uint8_t* p)
    {
        return std::bit_cast<float>(uint32_t(Be16(p)) << 16 | Be16(p + 2));
    }

    static uint32_t RangeDraw(unsigned random, unsigned seed)
    {
        const uint32_t mixed = random * 1065481781u + seed * 816267667u + 311123u;
        const unsigned low = mixed & 255u;
        const unsigned second = (mixed >> 8 & 255u) ^ low;
        const unsigned third = (mixed >> 16 & 255u) ^ second;
        const unsigned fourth = (mixed >> 24) ^ third;
        return fourth << 24 | third << 16 | second << 8 | low;
    }

    SphereSpawn sphere_;
    Vec3 offset_{};
    std::array<float, 2> sizeVariation_{};
    std::array<uint8_t, 2> alphaRange_{};
    unsigned sizeSeed_ = 0, alphaSeed_ = 0;
    bool cloudWarning_ = false;
    EmitterRecord record_;
    LightningTextureCurve texture_;
    std::array<float, 2> size_{}, scale_{};
    std::array<uint8_t, 4> color_{};
    std::array<uint8_t, 3> baseColor_{};
    uint8_t alphaStart_ = 0, alphaEnd_ = 0;
    float radialSpeed_ = 0.f;
};

class LightningEmitter {
public:
    bool Bind(std::span<const uint8_t> source)
    {
        *this = {};
        if (!record_.Bind(source) || record_.EmitterCurveCount() > 1 ||
            record_.InitialEmitterCurveCount())
            return false;
        if (!record_.EmitterCurveCount()) return true;
        if (!curve_.Bind(record_.EmitterCurve(0))) return false;
        return curve_.Offset() == EmissionCountOffset || curve_.Offset() == FirstFormParameterOffset;
    }

    struct Parameters {
        float emissionCount;
        std::array<float, 6> form;
    };

    Parameters Sample(unsigned elapsed) const
    {
        Parameters parameters{record_.BaseEmissionCount(), {}};
        for (unsigned i = 0; i < parameters.form.size(); ++i)
            parameters.form[i] = record_.FormParameter(i);
        if (curve_.Offset() == EmissionCountOffset)
            parameters.emissionCount = curve_.Sample(elapsed);
        else if (curve_.Offset() == FirstFormParameterOffset)
            parameters.form.front() = curve_.Sample(elapsed);
        return parameters;
    }

private:
    // CalcEmitter adds the target byte to the runtime block at +32.
    // InitializeDatas copies REFF +16 to runtime +40 and REFF +28 to +76.
    static constexpr unsigned EmissionCountOffset = 8, FirstFormParameterOffset = 44;
    EmitterRecord record_;
    KeyedEmitterCurve curve_;
};

}
