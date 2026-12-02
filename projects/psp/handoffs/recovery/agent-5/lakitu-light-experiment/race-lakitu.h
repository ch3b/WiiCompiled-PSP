#pragma once

#include "kinoko-drive.h"
#include "race-driver-pose.h"
#include "race-log.h"

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

class RaceLakitu {
    enum class Clip : unsigned { Wait, Lap, Countdown, WrongWay, HoldSign, Pickup, Count };
    using Rig = RaceFx::SkeletalRig<Clip>;
    using Vector = Rig::Vector;
    using Matrix = Rig::Matrix;
    enum class Part : unsigned { Body, Rod, Hair, Reverse };
    enum class Cue : unsigned { None, WrongWay, Rescue };
    static constexpr unsigned PaletteColors = 64;
    static constexpr unsigned EnvironmentSide = 64;
    static constexpr float WiiToPsp = .01f;

    struct SourceVertex {
        float u, v;
        Vector point;
        uint32_t rgba;
        uint8_t bones[2], padding[2];
        float weights[2];
    };
    static_assert(sizeof(SourceVertex) == 36);

    struct Vertex {
        float u, v;
        uint32_t rgba;
        float x, y, z;
    };

    struct Batch {
        ~Batch() { free(pixels); }
        uint32_t part, count, blend, frames;
        uint16_t width, height, wrap;
        unsigned start;
        bool lit = false;
        std::vector<SourceVertex> vertices;
        std::vector<std::array<int16_t, 3>> normals;
        uint8_t* pixels = nullptr;
    };

public:
    ~RaceLakitu() { free(vertices_); free(highlights_); }

    bool Load()
    {
        auto* file = std::fopen("lakitu.actor", "rb");
        if (!file) return false;
        const bool loaded = Load(file);
        std::fclose(file);
        if (loaded) RaceLog("lakitu-assets batches=%u\n", batchCount_);
        return loaded;
    }

    void Step(const DriveState& kart, const KinokoLakituState& input, unsigned raceMs)
    {
        if (!batchCount_ || kart.stage != 2) return;
        // EnableBackwardsAction::EnableAction, PAL 80725C98. The two strict
        // comparisons and the single-precision accumulator are significant.
        if (input.wrongWay) {
            if (!input.inAction) wrongProgress_ += 1.0f / 60.0f;
            if (wrongProgress_ > 1.0f && !input.beforeRespawn) {
                wrongProgress_ = 1.0f;
                wrongEnabled_ = true;
            }
        } else {
            wrongProgress_ -= 1.0f / 60.0f;
            if (wrongProgress_ < 0.0f) {
                wrongProgress_ = 0.0f;
                wrongEnabled_ = false;
            }
        }
        if (input.inRespawn && !wasInRespawn_) {
            cue_ = Cue::Rescue;
            cueFrame_ = releaseFrame_ = 0;
            RaceLog("lakitu-rescue-start race_ms=%u\n", raceMs);
        } else if (cue_ == Cue::Rescue && !input.inRespawn) {
            if (++releaseFrame_ >= 60) {
                cue_ = Cue::None;
                RaceLog("lakitu-rescue-end race_ms=%u\n", raceMs);
            }
        } else if (cue_ == Cue::None && wrongEnabled_ && !input.beforeRespawn) {
            cue_ = Cue::WrongWay;
            cueFrame_ = leaveFrame_ = 0;
            RaceLog("lakitu-wrong-start race_ms=%u\n", raceMs);
        } else if (cue_ == Cue::WrongWay && !wrongEnabled_) {
            if (++leaveFrame_ >= 40) {
                cue_ = Cue::None;
                RaceLog("lakitu-wrong-end race_ms=%u\n", raceMs);
            }
        }
        wasInRespawn_ = input.inRespawn;
        if (cue_ == Cue::None) return;
        ++cueFrame_;
        const Vector forward{input.kartForward.x, input.kartForward.y, input.kartForward.z};
        if (input.inRespawn || cue_ == Cue::WrongWay) {
            // 8071F204 makes the actor face opposite the horizontal kart quaternion.
            facing_ = Horizontal(-forward);
        }
        if (input.inRespawn) {
            // 80724430 tracks the kart root plus 180 units along its quaternion and 100 up.
            rescueAnchor_ = Vector{kart.position.x, kart.position.y + 100.0f * WiiToPsp, kart.position.z}
                + forward * (180.0f * WiiToPsp);
        } else if (cue_ == Cue::WrongWay) {
            const auto& motion = input.movementForward;
            trackForward_ = Horizontal(forward + Vector{motion.x, motion.y, motion.z});
        }
    }

    void Draw(const DriveState& kart, const ScePspFVector3& viewRight, const ScePspFVector3& viewUp)
    {
        if (cue_ == Cue::None || kart.stage != 2) return;
        const bool reverse = cue_ == Cue::WrongWay;
        auto bodyClip = Clip::Wait;
        auto rodClip = Clip::Pickup;
        unsigned clipTick = cueFrame_ - 1;
        if (reverse) {
            // 80724C04 and 80724CA8 alternate slots 3 and 4. Each has a
            // start tick and advances on strictly more than 204 or 196 ticks.
            constexpr unsigned WrongWayTicks = 204 + 2, HoldSignTicks = 196 + 2;
            clipTick %= WrongWayTicks + HoldSignTicks;
            bodyClip = Clip::WrongWay;
            if (clipTick >= WrongWayTicks) {
                bodyClip = Clip::HoldSign;
                clipTick -= WrongWayTicks;
            }
            rodClip = bodyClip;
        }
        const float frame = float(clipTick % 98);
        if (!body_.Sample(bodyClip, frame, bodySkin_, bodyJoints_) ||
            !rod_.Sample(rodClip, frame, rodSkin_, rodJoints_))
            return;

        const auto origin = Origin(kart, reverse);
        const float sine = facing_.x, cosine = facing_.z;
        const Matrix& rodAnchor = bodyJoints_[rodBone_];
        const Matrix board = rodAnchor.multiplyTo(rodJoints_[hookBone_]);

        sceGumLoadIdentity();
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthMask(GU_FALSE);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuTexFilter(GU_LINEAR, GU_LINEAR);
        sceGuTexOffset(0, 0);
        sceGuTexScale(1, 1);
        sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
        auto* highlight = highlights_;
        for (unsigned i = 0; i < batchCount_; ++i) {
            const auto& batch = batches_[i];
            const auto part = static_cast<Part>(batch.part);
            if (part == Part::Reverse && !reverse) continue;
            auto* vertices = vertices_ + batch.start;
            for (unsigned n = 0; n < batch.count; ++n) {
                const auto& source = batch.vertices[n];
                Vector pos = source.point;
                if (part == Part::Body) {
                    pos = Skin(bodySkin_, source);
                } else if (part == Part::Rod) {
                    pos = Transform(rodAnchor, Skin(rodSkin_, source));
                } else {
                    pos = Transform(part == Part::Hair ? bodyJoints_[headBone_] : board, pos);
                }
                vertices[n] = {source.u, source.v, source.rgba,
                    origin.x + (pos.x * cosine + pos.z * sine) * WiiToPsp,
                    origin.y + pos.y * WiiToPsp,
                    origin.z + (pos.z * cosine - pos.x * sine) * WiiToPsp};
                if (batch.lit) {
                    const auto& xyz = batch.normals[n];
                    Vector normal{float(xyz[0]), float(xyz[1]), float(xyz[2])};
                    if (part == Part::Body || part == Part::Rod) {
                        normal = SkinNormal(part == Part::Body ? bodySkin_ : rodSkin_, source, normal);
                        if (part == Part::Rod) normal = TransformNormal(rodAnchor, normal);
                    } else {
                        normal = TransformNormal(part == Part::Hair ? bodyJoints_[headBone_] : board, normal);
                    }
                    const auto uv = EnvironmentUV(normal, viewRight, viewUp);
                    const auto light = SampleEnvironment(diffuse_, uv[0], uv[1]);
                    const unsigned alpha = source.rgba >> 24;
                    uint32_t tint = 0xff000000;
                    // TEV 0 saturates RASC + lm_0 * RASA. TEV 1 multiplies the base texture by it.
                    for (unsigned c = 0; c < light.size(); ++c) {
                        const unsigned base = (source.rgba >> (c * 8)) & 255;
                        tint |= std::min(255u, base + unsigned(alpha * light[c] + .5f)) << (c * 8);
                    }
                    vertices[n].rgba = tint;
                    highlight[n] = vertices[n];
                    highlight[n].u = uv[0];
                    highlight[n].v = uv[1];
                    highlight[n].rgba = (alpha << 24) | 0xffffff;
                }
            }
            sceKernelDcacheWritebackRange(vertices, batch.count * sizeof(Vertex));
            if (batch.blend) {
                sceGuEnable(GU_BLEND);
                sceGuDepthMask(GU_TRUE);
                sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
            } else {
                sceGuDisable(GU_BLEND);
                sceGuDepthMask(GU_FALSE);
            }
            sceGuTexWrap(batch.wrap & 1 ? GU_REPEAT : GU_CLAMP, batch.wrap & 2 ? GU_REPEAT : GU_CLAMP);
            constexpr unsigned VertexType = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D;
            if (batch.frames > 1) {
                const size_t frame = (cueFrame_ - 1) % batch.frames;
                const auto* palette = batch.pixels + size_t(batch.width) * batch.height;
                sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
                sceGuClutMode(GU_PSM_8888, 0, 0xff, 0);
                sceGuTexImage(0, batch.width, batch.height, batch.width, batch.pixels);
                if (arrowEnvironment_) {
                    // Each side is a plane with the authored +Z or -Z normal.
                    const auto* environment = palette + batch.frames * PaletteColors * sizeof(uint32_t);
                    const auto* current = palette + frame * PaletteColors * sizeof(uint32_t);
                    BuildArrowPalettes(board, viewRight, viewUp, current, environment);
                    for (unsigned side = 0; side < 2; ++side) {
                        sceGuClutLoad(PaletteColors / 8, arrowPalettes_[side]);
                        sceGumDrawArray(GU_TRIANGLES, VertexType, 6, nullptr, vertices + side * 6);
                    }
                    continue;
                }
                sceGuClutLoad(PaletteColors / 8, palette + frame * PaletteColors * sizeof(uint32_t));
            } else {
                sceGuTexMode(GU_PSM_4444, 0, 0, GU_FALSE);
                sceGuTexImage(0, batch.width, batch.height, batch.width, batch.pixels);
            }
            sceGumDrawArray(GU_TRIANGLES, VertexType, batch.count, nullptr, vertices);
            if (batch.lit) {
                // TEV 2 adds lm_1 scaled by TEV 1 alpha. Test on the base's
                // depth so the additional pass never lights occluding scenery.
                sceKernelDcacheWritebackRange(highlight, batch.count * sizeof(Vertex));
                sceGuDepthFunc(GU_EQUAL);
                sceGuDepthMask(GU_TRUE);
                sceGuEnable(GU_BLEND);
                sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xffffff);
                sceGuTexWrap(GU_CLAMP, GU_CLAMP);
                sceGuTexImage(0, EnvironmentSide, EnvironmentSide, EnvironmentSide, specular_);
                sceGumDrawArray(GU_TRIANGLES, VertexType, batch.count, nullptr, highlight);
                sceGuDepthFunc(GU_GEQUAL);
                sceGuDepthMask(GU_FALSE);
                // Submitted GU vertices stay resident until GE sync.
                highlight += batch.count;
            }
        }
        sceGuDepthMask(GU_FALSE);
    }

private:
    bool Load(std::FILE* file)
    {
        char magic[8];
        uint32_t header[6];
        if (std::fread(magic, sizeof(magic), 1, file) != 1) return false;
        const bool lighting = std::memcmp(magic, "WCLAKTU4", 8) == 0;
        arrowEnvironment_ = lighting || std::memcmp(magic, "WCLAKTU3", 8) == 0;
        if ((!arrowEnvironment_ && std::memcmp(magic, "WCLAKTU2", 8) != 0) ||
            std::fread(header, sizeof(header), 1, file) != 1 || header[0] != std::size(batches_) ||
            !LoadRig(file, header[1], bodyData_, body_) || !LoadRig(file, header[2], rodData_, rod_))
            return false;
        rodBone_ = header[3];
        headBone_ = header[4];
        hookBone_ = header[5];
        if (rodBone_ >= body_.BoneCount() || headBone_ >= body_.BoneCount() || hookBone_ >= rod_.BoneCount())
            return false;
        unsigned totalVertices = 0, litVertices = 0;
        for (auto& batch : batches_) {
            uint32_t data[4];
            uint16_t texture[4];
            if (std::fread(data, sizeof(data), 1, file) != 1 ||
                std::fread(texture, sizeof(texture), 1, file) != 1)
                return false;
            batch.part = data[0];
            batch.count = data[1];
            batch.blend = data[2];
            batch.frames = data[3];
            batch.width = texture[0];
            batch.height = texture[1];
            batch.wrap = texture[2];
            batch.lit = lighting && texture[3] == 1;
            if (batch.part > unsigned(Part::Reverse) || !batch.count || batch.count > 2400 || batch.count % 3 ||
                batch.blend > 1 || (batch.frames != 1 && batch.frames != 60) || batch.wrap > 3 ||
                !ValidDimension(batch.width) || !ValidDimension(batch.height) ||
                (lighting && texture[3] > 1) || (batch.lit && (batch.blend || batch.frames != 1)))
                return false;
            batch.start = totalVertices;
            totalVertices += batch.count;
            batch.vertices.resize(batch.count);
            if (std::fread(batch.vertices.data(), sizeof(SourceVertex), batch.count, file) != batch.count)
                return false;
            if (batch.lit) {
                litVertices += batch.count;
                batch.normals.resize(batch.count);
                if (std::fread(batch.normals.data(), sizeof(batch.normals[0]), batch.count, file) != batch.count)
                    return false;
            }
            const unsigned bones = batch.part == unsigned(Part::Body) ? body_.BoneCount()
                : batch.part == unsigned(Part::Rod) ? rod_.BoneCount() : 1;
            for (const auto& vertex : batch.vertices) {
                if (vertex.bones[0] >= bones || vertex.bones[1] >= bones ||
                    !std::isfinite(vertex.u) || !std::isfinite(vertex.v) ||
                    !std::isfinite(vertex.point.x) || !std::isfinite(vertex.point.y) ||
                    !std::isfinite(vertex.point.z) || !std::isfinite(vertex.weights[0]) ||
                    !std::isfinite(vertex.weights[1]))
                    return false;
            }
            const auto texels = size_t(batch.width) * batch.height;
            if (batch.frames > 1 && (texels % 64 || batch.count != 12 || batch.part != unsigned(Part::Reverse)))
                return false;
            const auto bytes = batch.frames == 1 ? texels * sizeof(uint16_t)
                : texels + (batch.frames * PaletteColors + (arrowEnvironment_ ? EnvironmentSide * EnvironmentSide : 0)) *
                    sizeof(uint32_t);
            batch.pixels = static_cast<uint8_t*>(memalign(64, bytes));
            if (!batch.pixels || std::fread(batch.pixels, bytes, 1, file) != 1) return false;
            if (batch.frames > 1 && std::any_of(batch.pixels, batch.pixels + texels,
                                                [](uint8_t index) { return index >= PaletteColors; }))
                return false;
            sceKernelDcacheWritebackRange(batch.pixels, bytes);
        }
        if (lighting) {
            if (!litVertices || std::fread(diffuse_, sizeof(diffuse_), 1, file) != 1 ||
                std::fread(specular_, sizeof(specular_), 1, file) != 1)
                return false;
            sceKernelDcacheWritebackRange(specular_, sizeof(specular_));
            highlights_ = static_cast<Vertex*>(memalign(64, litVertices * sizeof(Vertex)));
            if (!highlights_) return false;
        }
        if (std::fgetc(file) != EOF) return false;
        vertices_ = static_cast<Vertex*>(memalign(64, totalVertices * sizeof(Vertex)));
        if (!vertices_) return false;
        batchCount_ = header[0];
        return true;
    }

    static bool ValidDimension(unsigned value)
    {
        return value && value <= 256 && !(value & (value - 1));
    }

    static bool LoadRig(std::FILE* file, unsigned bytes, std::vector<uint8_t>& data, Rig& rig)
    {
        if (!bytes || bytes > 65536) return false;
        data.resize(bytes);
        return std::fread(data.data(), bytes, 1, file) == 1 && rig.Open(data);
    }

    static Vector Transform(const Matrix& matrix, const Vector& point)
    {
        return {matrix[0, 0] * point.x + matrix[0, 1] * point.y + matrix[0, 2] * point.z + matrix[0, 3],
                matrix[1, 0] * point.x + matrix[1, 1] * point.y + matrix[1, 2] * point.z + matrix[1, 3],
                matrix[2, 0] * point.x + matrix[2, 1] * point.y + matrix[2, 2] * point.z + matrix[2, 3]};
    }

    static Vector Skin(const std::array<Matrix, Rig::MaxBones>& palette, const SourceVertex& vertex)
    {
        auto p = Transform(palette[vertex.bones[0]], vertex.point) * vertex.weights[0];
        if (vertex.weights[1] != 0.0f)
            p += Transform(palette[vertex.bones[1]], vertex.point) * vertex.weights[1];
        return p;
    }

    static Vector Horizontal(const Vector& input)
    {
        const float squared = input.x * input.x + input.z * input.z;
        if (squared <= std::numeric_limits<float>::epsilon()) return Vector::ez;
        const float inverse = 1.f / std::sqrt(squared);
        return {input.x * inverse, 0.f, input.z * inverse};
    }

    static Vector TransformNormal(const Matrix& matrix, const Vector& normal)
    {
        const Vector x{matrix[0, 0], matrix[1, 0], matrix[2, 0]};
        const Vector y{matrix[0, 1], matrix[1, 1], matrix[2, 1]};
        const Vector z{matrix[0, 2], matrix[1, 2], matrix[2, 2]};
        return y.cross(z) * normal.x + z.cross(x) * normal.y + x.cross(y) * normal.z;
    }

    static Vector SkinNormal(const std::array<Matrix, Rig::MaxBones>& palette, const SourceVertex& vertex,
                             const Vector& normal)
    {
        auto result = TransformNormal(palette[vertex.bones[0]], normal) * vertex.weights[0];
        if (vertex.weights[1] != 0.f)
            result += TransformNormal(palette[vertex.bones[1]], normal) * vertex.weights[1];
        return result;
    }

    std::array<float, 2> EnvironmentUV(Vector normal, const ScePspFVector3& right,
                                       const ScePspFVector3& up) const
    {
        const auto length = normal.length();
        normal = length > 0.f ? normal / length : Vector::ez;
        const Vector world{normal.x * facing_.z + normal.z * facing_.x, normal.y,
                           normal.z * facing_.z - normal.x * facing_.x};
        return {.5f + .5f * world.dot({right.x, right.y, right.z}),
                .5f - .5f * world.dot({up.x, up.y, up.z})};
    }

    static std::array<float, 3> SampleEnvironment(const uint8_t* environment, float u, float v)
    {
        const auto coord = [](float value) {
            return std::clamp(value * EnvironmentSide - 0.5f, 0.0f, float(EnvironmentSide - 1));
        };
        const float px = coord(u), py = coord(v);
        const auto x = unsigned(px), y = unsigned(py);
        const unsigned nx = std::min(x + 1, EnvironmentSide - 1), ny = std::min(y + 1, EnvironmentSide - 1);
        std::array<float, 3> light{};
        for (unsigned c = 0; c < light.size(); ++c) {
            const auto texel = [&](unsigned s, unsigned t) { return float(environment[(t * EnvironmentSide + s) * 4 + c]); };
            const float a = std::lerp(texel(x, y), texel(nx, y), px - x);
            const float b = std::lerp(texel(x, ny), texel(nx, ny), px - x);
            light[c] = std::lerp(a, b, py - y) / 255.0f;
        }
        return light;
    }

    void BuildArrowPalettes(const Matrix& anchor, const ScePspFVector3& right, const ScePspFVector3& up,
                            const uint8_t* palette, const uint8_t* environment)
    {
        auto normal = Vector{anchor[0, 0], anchor[1, 0], anchor[2, 0]}
            .cross(Vector{anchor[0, 1], anchor[1, 1], anchor[2, 1]});
        for (unsigned side = 0; side < 2; ++side) {
            const auto uv = EnvironmentUV(side ? -normal : normal, right, up);
            const auto light = SampleEnvironment(environment, uv[0], uv[1]);
            for (unsigned i = 0; i < PaletteColors; ++i) {
                const auto* original = palette + i * 4;
                uint32_t color = 0;
                // Final yajirushi TEV: CPREV + ENV_RGB * APREV, output alpha zero.
                for (unsigned c = 0; c < light.size(); ++c) {
                    const unsigned value = std::min(255u, unsigned(original[c] + original[3] * light[c] + 0.5f));
                    color |= value << (c * 8);
                }
                arrowPalettes_[side][i] = color;
            }
        }
        sceKernelDcacheWritebackRange(arrowPalettes_, sizeof(arrowPalettes_));
    }

    Vector Origin(const DriveState& kart, bool reverse) const
    {
        if (!reverse) {
            // 8072462C freezes the anchor, then rises by 5 + 2*t in Wii units each tick.
            const auto t = releaseFrame_;
            const auto rise = float(t * (t + 6)) * WiiToPsp;
            return rescueAnchor_ + Vector{0.f, rise, 0.f};
        }
        // PAL 80724880 uses the initialized vectors at 809C2A64,
        // 809C2A7C, 809C2A94 and the translation rate at 808C95B0.
        float height, reach;
        if (leaveFrame_) {
            height = std::lerp(2.5f, 20.0f, float(leaveFrame_) / 40);
            reach = 3.5f;
        } else if (cueFrame_ <= 40) {
            height = std::lerp(20.f, 5.f, float(cueFrame_) / 40);
            reach = 0.f;
        } else {
            const float t = std::min(float(cueFrame_ - 40) / 40, 1.f);
            height = std::lerp(5.f, 2.5f, t);
            reach = 3.5f * t;
        }
        // MapToWorldSpace, PAL 807230D4, derives the basis from world up and
        // the sum of the quaternion forward and the physics movement direction.
        return Vector{kart.position.x, kart.position.y + height, kart.position.z} + trackForward_ * reach;
    }

    Batch batches_[7]{};
    Vertex* vertices_ = nullptr;
    Vertex* highlights_ = nullptr;
    uint8_t diffuse_[EnvironmentSide * EnvironmentSide * 4]{};
    alignas(64) uint16_t specular_[EnvironmentSide * EnvironmentSide]{};
    unsigned batchCount_ = 0, rodBone_ = 0, headBone_ = 0, hookBone_ = 0;
    std::vector<uint8_t> bodyData_, rodData_;
    Rig body_, rod_;
    std::array<Matrix, Rig::MaxBones> bodySkin_, bodyJoints_, rodSkin_, rodJoints_;
    alignas(64) uint32_t arrowPalettes_[2][PaletteColors]{};
    float wrongProgress_ = 0;
    bool wrongEnabled_ = false, wasInRespawn_ = false, arrowEnvironment_ = false;
    Cue cue_ = Cue::None;
    unsigned cueFrame_ = 0, releaseFrame_ = 0, leaveFrame_ = 0;
    Vector rescueAnchor_{}, facing_ = Vector::ez, trackForward_ = Vector::ez;
};
