#include "race-exhaust-render.h"

#include "race-exhaust-control.h"
#include "race-log.h"
#include "race-smoke-burst.h"
#include "race-smoke-spawn.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

namespace RaceFx {
namespace {
using Kinoko::EGG::Matrix34f;
using Kinoko::EGG::Vector3f;
constexpr unsigned KartCount = 18;
constexpr unsigned SocketCount = 4;
constexpr unsigned RacerCount = 2;
constexpr unsigned ParticleCount = 12;
constexpr unsigned BurstParticleCount = 7; // At most one initial birth plus 0.5 per tick over 12 ticks.
constexpr unsigned Side = 32;
constexpr float WiiToPsp = 0.01f;

std::span<const uint8_t> ReadFile(const char* path, std::span<uint8_t> buffer)
{
    auto* file = std::fopen(path, "rb");
    if (!file) return {};
    const auto bytes = std::fread(buffer.data(), 1, buffer.size(), file);
    const bool valid = !std::ferror(file) && std::fgetc(file) == EOF;
    std::fclose(file);
    return valid ? buffer.first(bytes) : std::span<const uint8_t>{};
}

std::span<const uint8_t> ArchiveEntry(std::span<const uint8_t> archive, const char* name)
{
    if (archive.size() < 32 || SmokeCurve::Read32(archive.data()) != 0x55aa382du)
        return {};
    const auto root = SmokeCurve::Read32(archive.data() + 4);
    const auto bytes = SmokeCurve::Read32(archive.data() + 8);
    if (root > archive.size() || bytes > archive.size() - root || bytes < 12)
        return {};
    const auto* entry = archive.data() + root;
    const auto count = SmokeCurve::Read32(entry + 8);
    if (!count || count > bytes / 12) return {};
    const auto strings = archive.subspan(root + 12 * count, bytes - 12 * count);
    for (unsigned i = 1; i < count; ++i) {
        entry += 12;
        const auto string = SmokeCurve::Read32(entry);
        const auto length = std::strlen(name);
        if (string >= strings.size() || length >= strings.size() - string ||
            strings[string + length] || std::memcmp(strings.data() + string, name, length))
            continue;
        const auto at = SmokeCurve::Read32(entry + 4);
        const auto size = SmokeCurve::Read32(entry + 8);
        if (at <= archive.size() && size <= archive.size() - at)
            return archive.subspan(at, size);
    }
    return {};
}

uint32_t Get32(const uint8_t* bytes)
{
    uint32_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

float GetFloat(const uint8_t* bytes)
{
    return std::bit_cast<float>(Get32(bytes));
}

float GetSourceFloat(const uint8_t* bytes)
{
    return std::bit_cast<float>(SmokeCurve::Read32(bytes));
}

uint16_t NextSeed(uint32_t& seed)
{
    seed = seed * 214013u + 2531011u;
    return seed >> 16;
}

unsigned ModifyAlpha(unsigned alpha, unsigned modifier)
{
    // Draw_ModifyColor preserves the original alpha at full strength.
    return modifier == 255 ? alpha : (alpha * modifier + 128) >> 8;
}

struct Particle {
    std::array<float, 3> position{}, velocity{};
    uint16_t age = 0, life = 0, seed = 0;
    float width = 0, height = 0, rotation = 0, stepScale = 1;
};

struct Outlet {
    Matrix34f matrix{};
    ExhaustEmission emission;
    std::array<Particle, ParticleCount> particles;
    uint32_t seed = 0;
    unsigned count = 0;
    unsigned life = 0, alpha = 255;
    float rate = 0;
    bool active = false;
};

struct Burst {
    Matrix34f matrix{};
    ExhaustEmission emission;
    std::array<Particle, BurstParticleCount> particles;
    uint32_t seed = 0;
    unsigned age = 0, count = 0;
    bool active = false;
};

struct Appearance {
    SmokeAlpha opacity;
    SmokeDimensions size, growth;

    bool Bind(std::span<const uint8_t> emitter)
    {
        return opacity.BindEmitter(emitter) && size.BindEmitter(emitter, SmokeDimensions::Channel::Size) &&
            growth.BindEmitter(emitter, SmokeDimensions::Channel::Scale);
    }
};

struct Racer {
    std::array<Outlet, SocketCount> outlets;
    unsigned updates = 0;
    bool priorAcceleration = false;
};

struct Vertex {
    float u, v;
    uint32_t color;
    float x, y, z;
};
}

struct RaceExhaust::Data {
    std::array<std::array<ExhaustSocketGroup, 2>, KartCount> display;
    std::array<Racer, RacerCount> racers;
    std::array<uint8_t, 12 * 1024> archive;
    alignas(64) std::array<uint32_t, Side * Side> texture;
    alignas(64) std::array<Vertex, SocketCount * (RacerCount * ParticleCount + BurstParticleCount) * 6> vertices;
    std::array<Burst, SocketCount> localBursts;
    ContinuousSmokePoint point;
    ExhaustBurstPoint burstPoint;
    Appearance smokeVisual, burstVisual;
    uint32_t seed = 0;
    uint16_t rotationSalt = 0;
    float rotationBase = 0, rotationSpread = 0;
    bool loggedEmission = false, loggedDraw = false, loggedBurst = false;
};

RaceExhaust::RaceExhaust() = default;
RaceExhaust::~RaceExhaust() = default;

bool RaceExhaust::Load()
{
    auto data = std::unique_ptr<Data>(new (std::nothrow) Data{});
    if (!data) return false;
    std::array<uint8_t, 8 + KartCount * 48> kexh{};
    const auto display = ReadFile("exhaust.kexh", kexh);
    if (display.size() != kexh.size() || std::memcmp(kexh.data(), "KEXH", 4) ||
        Get32(kexh.data() + 4) != (KartCount << 16 | 1)) return false;
    for (unsigned i = 0; i < KartCount * 2; ++i) {
        const auto* record = kexh.data() + 8 + 24 * i;
        data->display[i / 2][i % 2] = {
            std::bit_cast<int32_t>(Get32(record)),
            {GetFloat(record + 4), GetFloat(record + 8), GetFloat(record + 12)},
            GetFloat(record + 16), GetFloat(record + 20),
        };
    }

    const auto archive = ReadFile("exhaust.u8", data->archive);
    const auto emitter = ArchiveEntry(archive, "rk_gasSmoke.reff");
    const auto burst = ArchiveEntry(archive, "rk_gasSmokeOneT.reff");
    const auto texture = ArchiveEntry(archive, "rk_smoke1.rgba8");
    if (texture.size() != sizeof(data->texture) || !data->point.BindEmitter(emitter) ||
        !data->smokeVisual.Bind(emitter) || !data->burstPoint.BindEmitter(burst) ||
        !data->burstVisual.Bind(burst)) return false;

    const auto particle = emitter.subspan(8 + SmokeCurve::EmitterParameters(emitter).size() + 4);
    const auto burstParticle = burst.subspan(8 + SmokeCurve::EmitterParameters(burst).size() + 4);
    // Both authored emitters share the two RGB registers and texture.
    if (particle.size() < 16 || burstParticle.size() < 16 ||
        std::memcmp(particle.data(), burstParticle.data(), 3) ||
        std::memcmp(particle.data() + 4, burstParticle.data() + 4, 3)) return false;
    const auto rotation = SmokeCurve::FindParticleCurve(emitter, 6, 32);
    if (rotation.size() != 92 || rotation[3] != 7 ||
        SmokeCurve::Read32(rotation.data() + 12) != 28 ||
        SmokeCurve::Read32(rotation.data() + 16) != 32) return false;
    data->rotationSalt = SmokeCurve::Read16(rotation.data() + 6);
    data->rotationBase = GetSourceFloat(rotation.data() + 80);
    data->rotationSpread = GetSourceFloat(rotation.data() + 84);

    // Single authored TEV stage: C0/C1 are interpolated by the IA8
    // intensity and the particle's animated A0 multiplies texture alpha.
    for (unsigned i = 0; i < data->texture.size(); ++i) {
        const auto* source = texture.data() + 4 * i;
        const unsigned mix = unsigned(source[0]) + (source[0] >> 7);
        uint32_t pixel = uint32_t(source[3]) << 24;
        for (unsigned channel = 0; channel < 3; ++channel) {
            const unsigned low = particle[channel];
            const unsigned high = particle[channel + 4];
            const unsigned color = (low * (256 - mix) + high * mix) >> 8;
            pixel |= color << (8 * channel);
        }
        data->texture[i] = pixel;
    }
    sceKernelDcacheWritebackRange(data->texture.data(), sizeof(data->texture));
    data_ = std::move(data);
    RaceLog("exhaust load continuous original=1\n");
    return true;
}

void RaceExhaust::Step(unsigned racer, const KartExhaustView& view)
{
    if (!data_ || racer >= RacerCount || view.vehicle >= KartCount) return;
    auto& data = *data_;
    auto& owner = data.racers[racer];
    const auto sockets = ProjectExhaustSockets(data.display[view.vehicle], view.pose, view.scale, nullptr);
    uint8_t active = 0;
    for (unsigned i = 0; i < SocketCount; ++i)
        if (sockets[i].emitterMatrix[1, 3] != -10000.0f)
            active |= 1u << i;

    ExhaustInputs inputs{};
    inputs.activeSockets = active;
    inputs.allocatedContinuous = 15;
    // The supplied one-player GP trace confirms the local pulse palette.
    inputs.allocatedPulse = racer == 0 ? 15 : 0;
    inputs.stage = view.stage;
    inputs.countdownRemaining = view.countdown;
    inputs.updatesSinceActivation = ++owner.updates;
    inputs.accelerateStart = view.accelerateStart;
    inputs.priorAccelerationPulse = owner.priorAcceleration;
    inputs.inAction = view.inAction;
    const auto commands = SelectExhaustCommands(inputs);
    owner.priorAcceleration = view.accelerateStart;
    if (racer == 0) {
        const auto& point = data.burstPoint;
        for (unsigned i = 0; i < SocketCount; ++i) {
            const auto bit = 1u << i;
            auto& burst = data.localBursts[i];
            // EGG::Effect::Create reuses a handle while it is active.
            if (!burst.active && (commands.createPulse & bit)) {
                burst = {};
                burst.seed = NextSeed(data.seed);
                burst.active = true;
            }
            if (!burst.active) continue;
            if (active & bit) burst.matrix = sockets[i].emitterMatrix;
            unsigned remaining = 0;
            for (unsigned j = 0; j < burst.count; ++j) {
                auto& particle = burst.particles[j];
                if (++particle.age >= particle.life) continue;
                point.Advance(particle.position, particle.velocity, particle.stepScale);
                burst.particles[remaining++] = particle;
            }
            burst.count = remaining;
            if (burst.age >= point.Duration()) {
                burst.active = burst.count != 0;
                continue;
            }
            const float rate = point.Rate(burst.age);
            const auto born = burst.emission.Step(rate, RandomizeExhaustRatio(rate, point.CountSpread(), burst.seed));
            for (unsigned j = 0; j < born && burst.count < burst.particles.size(); ++j) {
                const auto birth = point.Spawn(burst.seed, burst.age);
                const auto& v = birth.velocity;
                // PAL 800329C4 clears translation and uses the same paired
                // matrix-vector order for velocity as it does for position.
                auto basis = burst.matrix;
                basis.setBase(3, {0.0f, 0.0f, 0.0f});
                const auto velocity = basis.ps_multVector({v[0], v[1], v[2]});
                const auto origin = burst.matrix.base(3);
                auto& particle = burst.particles[burst.count++];
                particle = {};
                particle.life = point.Lifetime();
                particle.stepScale = birth.stepScale;
                particle.position = {origin.x, origin.y, origin.z};
                particle.velocity = {velocity.x, velocity.y, velocity.z};
                particle.seed = NextSeed(burst.seed);
                NextSeed(burst.seed);
                const auto size = data.burstVisual.size.Sample(0, particle.life, particle.seed);
                particle.width = size[0];
                particle.height = size[1];
            }
            ++burst.age;
        }
    }
    const auto overrides = UpdateContinuousExhaust(SelectContinuousExhaustRange(false, false),
        {.speed = view.speed, .softSpeedLimit = view.softSpeedLimit,
         .activeSockets = active, .allocatedSockets = 15, .suppressedSockets = 0,
         .halveRate = false, .holdRatio = false, .holdLife = false, .holdColor = false});

    for (unsigned i = 0; i < SocketCount; ++i) {
        const auto bit = 1u << i;
        auto& outlet = owner.outlets[i];
        if (commands.killContinuous & bit) outlet = {};
        if (commands.updateContinuous && (overrides.sockets & bit)) {
            if (!outlet.active) {
                outlet.seed = NextSeed(data.seed);
                outlet.active = true;
            }
            outlet.matrix = sockets[i].emitterMatrix;
            outlet.rate = overrides.emissionRatio;
            outlet.life = overrides.particleLife;
            outlet.alpha = overrides.alpha;
        }
        if (!outlet.active) continue;
        unsigned remaining = 0;
        for (unsigned j = 0; j < outlet.count; ++j) {
            auto& particle = outlet.particles[j];
            if (++particle.age >= particle.life) continue;
            data.point.Advance(particle.position, particle.velocity);
            outlet.particles[remaining++] = particle;
        }
        outlet.count = remaining;
        const auto born = outlet.emission.Step(outlet.rate, outlet.rate);
        for (unsigned j = 0; j < born && outlet.count < ParticleCount; ++j) {
            auto& particle = outlet.particles[outlet.count++];
            particle = {};
            particle.life = outlet.life;
            const auto local = data.point.SpawnVelocity(outlet.seed);
            const Vector3f velocity = outlet.matrix.base(2) * local[2];
            const auto& origin = outlet.matrix.base(3);
            particle.position = {origin.x, origin.y, origin.z};
            particle.velocity = {velocity.x, velocity.y, velocity.z};
            particle.seed = NextSeed(outlet.seed);
            NextSeed(outlet.seed); // Alpha flicker seed, unused by the supplied material.
            const auto size = data.smokeVisual.size.Sample(0, particle.life, particle.seed);
            particle.width = size[0];
            particle.height = size[1];
            uint32_t seed = SmokeCurve::RangeSeed(data.rotationSalt, 0, particle.seed, 0);
            // Rotation's authored key advances once per X/Y channel.
            NextSeed(seed);
            NextSeed(seed);
            particle.rotation = data.rotationBase + data.rotationSpread * float(seed >> 16);
            if (!data.loggedEmission) {
                RaceLog("exhaust emission racer=%u socket=%u stage=%u speed=%.3f life=%u\n",
                        racer, i, view.stage, view.speed, particle.life);
                data.loggedEmission = true;
            }
        }
    }
}

unsigned RaceExhaust::Draw(const ScePspFVector3& right, const ScePspFVector3& up)
{
    if (!data_) return 0;
    auto& data = *data_;
    unsigned count = 0;
    constexpr unsigned triangles[]{0, 1, 2, 0, 2, 3};
    constexpr float corners[][2]{{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    const auto append = [&](const Particle& particle, const Appearance& visual, unsigned modifier) {
        const auto alpha = ModifyAlpha(visual.opacity.Sample(particle.age, particle.life, particle.seed),
                                       modifier);
        const auto scale = visual.growth.Sample(particle.age, particle.life, particle.seed);
        // PAL DrawNormalBillboard (8003E330) uses size times scale
        // directly as the half-extents of the authored quad.
        const auto halfWidth = particle.width * scale[0];
        const auto halfHeight = particle.height * scale[1];
        // DrawNormalBillboard passes the negated authored angle to
        // the fixed-index sine/cosine lookup.
        const auto [sine, cosine] = Kinoko::EGG::Mathf::SinCosFIdx(-particle.rotation * 0x1.45f306p+5f);
        for (unsigned index : triangles) {
            const float x = corners[index][0] * halfWidth, y = corners[index][1] * halfHeight;
            const float sx = cosine * x - sine * y, sy = sine * x + cosine * y;
            data.vertices[count++] = {(corners[index][0] + 1) * 0.5f, (1 - corners[index][1]) * 0.5f,
                uint32_t(alpha << 24) | 0xffffffu,
                (particle.position[0] + sx * right.x + sy * up.x) * WiiToPsp,
                (particle.position[1] + sx * right.y + sy * up.y) * WiiToPsp,
                (particle.position[2] + sx * right.z + sy * up.z) * WiiToPsp};
        }
    };
    for (const auto& racer : data.racers)
        for (const auto& outlet : racer.outlets)
            for (unsigned j = outlet.count; j > 0; --j)
                append(outlet.particles[j - 1], data.smokeVisual, outlet.alpha);
    const auto continuousVertices = count;
    for (const auto& burst : data.localBursts)
        for (unsigned j = burst.count; j > 0; --j)
            append(burst.particles[j - 1], data.burstVisual, 255);
    if (!count) return 0;
    sceKernelDcacheWritebackRange(data.vertices.data(), count * sizeof(Vertex));
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    sceGuEnable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuTexMode(GU_PSM_8888, 0, 0, 1);
    sceGuTexImage(0, Side, Side, Side, data.texture.data());
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                    count, nullptr, data.vertices.data());
    sceGuDepthMask(GU_FALSE);
    if (!data.loggedBurst && count != continuousVertices) {
        RaceLog("exhaust draw burst particles=%u\n", (count - continuousVertices) / 6);
        data.loggedBurst = true;
    }
    if (!data.loggedDraw) {
        RaceLog("exhaust draw particles=%u\n", count / 6);
        data.loggedDraw = true;
    }
    return count / 3;
}

}
