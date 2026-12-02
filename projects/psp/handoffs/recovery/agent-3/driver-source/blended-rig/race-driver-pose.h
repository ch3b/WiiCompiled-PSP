#pragma once

#include "race-driver-curve.h"
#include "driver-blend-basis.h"
#include "egg/math/Matrix.hh"

#include <array>
#include <cmath>
#include <cstring>
#include <span>

namespace RaceFx {

enum class DriverClip : unsigned { Drive, DriftLeft, DriftRight, Count };

namespace DriverCurveDetail {

// PAL rotation result 80054460 passes Euler angles to 80085940 in
// units of 256 per turn. Preserve its paired-float multiply/add order.
inline void SetRotation(Kinoko::EGG::Matrix34f& matrix, const Kinoko::EGG::Vector3f& degrees)
{
    using Kinoko::EGG::Mathf::SinCosFIdx;
    using Kinoko::EGG::Mathf::fma;
    constexpr float DegreeToIndex = 0x1.6c16c2p-1f;
    const auto [sx, cx] = SinCosFIdx(degrees.x * DegreeToIndex);
    const auto [sy, cy] = SinCosFIdx(degrees.y * DegreeToIndex);
    const auto [sz, cz] = SinCosFIdx(degrees.z * DegreeToIndex);

    matrix[0, 0] = cz * cy;
    matrix[0, 1] = fma(sx * cz, sy, -cx * sz);
    matrix[0, 2] = fma(cx * cz, sy, sx * sz);
    matrix[1, 0] = sz * cy;
    matrix[1, 1] = fma(sx * sz, sy, cx * cz);
    matrix[1, 2] = fma(cx * sz, sy, -sx * cz);
    matrix[2, 0] = -sy;
    matrix[2, 1] = sx * cy;
    matrix[2, 2] = cx * cy;
}

}

class DriverRig {
public:
    using Matrix = Kinoko::EGG::Matrix34f;
    using Vector = Kinoko::EGG::Vector3f;
    static constexpr unsigned MaxBones = 64;

    // The caller owns the cooked data and keeps it resident while sampling.
    bool Open(std::span<const std::uint8_t> data)
    {
        *this = {};
        if (data.size() < 8 || std::memcmp(data.data(), "DCHR", 4) != 0 ||
            Read<std::uint16_t>(data.data() + 4) != 1)
            return false;
        const auto count = Read<std::uint16_t>(data.data() + 6);
        if (count == 0 || count > MaxBones)
            return false;
        const std::size_t ourClipStride = sizeof(Clip) + sizeof(std::uint32_t) * count;
        const std::size_t clipsOffset = 8 + sizeof(Bone) * count;
        const std::size_t dataOffset = clipsOffset + ourClipStride * unsigned(DriverClip::Count);
        if (dataOffset > data.size())
            return false;
        for (unsigned i = 0; i < count; ++i) {
            const auto bone = Read<Bone>(data.data() + 8 + i * sizeof(Bone));
            if (bone.parent < -1 || bone.parent >= int(i))
                return false;
            for (unsigned row = 0; row < 3; ++row)
                for (unsigned col = 0; col < 4; ++col)
                    if (!std::isfinite(bone.local[row, col]) || !std::isfinite(bone.inverseBind[row, col]))
                        return false;
            if (!std::isfinite(bone.scale.x) || !std::isfinite(bone.scale.y) || !std::isfinite(bone.scale.z))
                return false;
        }
        for (unsigned i = 0; i < unsigned(DriverClip::Count); ++i) {
            const auto* entry = data.data() + clipsOffset + i * ourClipStride;
            const auto clip = Read<Clip>(entry);
            if (clip.finalFrame > UINT16_MAX || clip.loop > 1 || clip.offset < dataOffset ||
                clip.offset > data.size() || clip.size > data.size() - clip.offset || clip.size < 44)
                return false;
            const auto original = data.subspan(clip.offset, clip.size);
            if (std::memcmp(original.data(), "CHR0", 4) != 0 ||
                DriverCurveDetail::Read32(original.data() + 4) != clip.size ||
                DriverCurveDetail::Read32(original.data() + 8) != 5 ||
                DriverCurveDetail::Read16(original.data() + 32) != clip.finalFrame ||
                DriverCurveDetail::Read32(original.data() + 36) != clip.loop)
                return false;
            const auto* nodes = entry + sizeof(Clip);
            for (unsigned j = 0; j < count; ++j) {
                const auto offset = Read<std::uint32_t>(nodes + j * sizeof(std::uint32_t));
                if (offset && !CheckNode(original, offset, clip.finalFrame))
                    return false;
            }
        }

        bytes_ = data.data();
        clips_ = bytes_ + clipsOffset;
        clipStride_ = ourClipStride;
        count_ = count;
        return true;
    }

    unsigned BoneCount() const { return count_; }

    bool Sample(DriverClip id, float frame, std::span<Matrix> skin) const
    {
        const auto index = unsigned(id);
        if (!bytes_ || index >= unsigned(DriverClip::Count) || !std::isfinite(frame) || skin.size() < count_)
            return false;

        const auto* entry = clips_ + index * clipStride_;
        const auto clip = Read<Clip>(entry);
        frame = std::clamp(frame, 0.0f, float(clip.finalFrame));
        const auto* raw = bytes_ + clip.offset;
        const auto* nodes = entry + sizeof(Clip);
        std::array<Matrix, MaxBones> world;
        for (unsigned i = 0; i < count_; ++i) {
            const auto bone = Read<Bone>(bytes_ + 8 + i * sizeof(Bone));
            const auto offset = Read<std::uint32_t>(nodes + i * sizeof(std::uint32_t));
            const auto local = offset ? SampleNode(bone, raw + offset, clip.finalFrame, frame) : bone.local;
            world[i] = bone.parent < 0 ? local : world[bone.parent].multiplyTo(local);
            skin[i] = world[i].multiplyTo(bone.inverseBind);
        }
        return true;
    }


    bool SampleBlend(DriverClip previous, float previousFrame, DriverClip active, float activeFrame,
                     float activeWeight, std::span<Matrix> skin) const
    {
        if (!std::isfinite(activeWeight) || activeWeight < 0 || activeWeight > 1)
            return false;
        if (activeWeight == 0) return Sample(previous, previousFrame, skin);
        if (activeWeight == 1) return Sample(active, activeFrame, skin);
        if (!bytes_ || unsigned(previous) >= unsigned(DriverClip::Count) ||
            unsigned(active) >= unsigned(DriverClip::Count) || skin.size() < count_ ||
            !std::isfinite(previousFrame) || !std::isfinite(activeFrame))
            return false;

        const auto* first = clips_ + unsigned(previous) * clipStride_;
        const auto* second = clips_ + unsigned(active) * clipStride_;
        const auto a = Read<Clip>(first);
        const auto b = Read<Clip>(second);
        previousFrame = std::clamp(previousFrame, 0.0f, float(a.finalFrame));
        activeFrame = std::clamp(activeFrame, 0.0f, float(b.finalFrame));

        const float previousWeight = 1.0f - activeWeight;
        const float inverseWeight = Kinoko::EGG::Mathf::finv(previousWeight + activeWeight);
        const auto* firstNodes = first + sizeof(Clip);
        const auto* secondNodes = second + sizeof(Clip);
        std::array<Matrix, MaxBones> world;
        for (unsigned i = 0; i < count_; ++i) {
            const auto bone = Read<Bone>(bytes_ + 8 + i * sizeof(Bone));
            const auto aOffset = Read<std::uint32_t>(firstNodes + i * sizeof(std::uint32_t));
            const auto bOffset = Read<std::uint32_t>(secondNodes + i * sizeof(std::uint32_t));
            const auto* aNode = aOffset ? bytes_ + a.offset + aOffset : nullptr;
            const auto* bNode = bOffset ? bytes_ + b.offset + bOffset : nullptr;
            Matrix local;
            if (aNode && bNode) {
                const auto from = SampleNodeComponents(aNode, a.finalFrame, previousFrame);
                const auto to = SampleNodeComponents(bNode, b.finalFrame, activeFrame);
                if ((from.flags | to.flags) & 0x380)
                    return false;  // Model fallback components are absent in the authored driving clips.
                local = BlendLocal(from, previousWeight * inverseWeight, to, activeWeight * inverseWeight);
            } else if (aNode) {
                local = SampleNode(bone, aNode, a.finalFrame, previousFrame);
            } else if (bNode) {
                local = SampleNode(bone, bNode, b.finalFrame, activeFrame);
            } else {
                local = bone.local;
            }
            world[i] = bone.parent < 0 ? local : world[bone.parent].multiplyTo(local);
            skin[i] = world[i].multiplyTo(bone.inverseBind);
        }
        return true;
    }

private:
    struct Bone {
        std::int32_t parent;
        Matrix local, inverseBind;
        Vector scale;
    };

    struct Clip {
        std::uint32_t finalFrame, loop, offset, size;
    };

    struct Channel {
        unsigned count, fixedBits, format;
    };

    static_assert(sizeof(Bone) == 112 && sizeof(Clip) == 16);
    static constexpr unsigned Scale = 0, Rotation = 1, Translation = 2;

    template<class T>
    static T Read(const std::uint8_t* bytes)
    {
        T value;
        std::memcpy(&value, bytes, sizeof(value));
        return value;
    }

    static constexpr Channel Channels(std::uint32_t flags, unsigned component)
    {
        constexpr unsigned shifts[]{25, 27, 30}, masks[]{3, 7, 3};
        const unsigned count = !(flags & (1u << (22 + component))) ? 0 :
            (flags & (1u << (4 + component))) ? 1 : 3;
        return {count, (flags >> (13 + 3 * component)) & 7, (flags >> shifts[component]) & masks[component]};
    }

    static bool CheckNode(std::span<const std::uint8_t> clip, std::size_t offset, unsigned finalFrame)
    {
        using namespace DriverCurveDetail;
        if (offset > clip.size() || clip.size() - offset < 8)
            return false;
        const auto flags = Read32(clip.data() + offset + 4);
        std::size_t cursor = offset + 8;
        for (unsigned component = 0; component < 3; ++component) {
            const auto channel = Channels(flags, component);
            if (4 * channel.count > clip.size() - cursor)
                return false;
            for (unsigned axis = 0; axis < channel.count; ++axis, cursor += 4) {
                const auto* field = clip.data() + cursor;
                if (channel.fixedBits & (1u << axis)) {
                    if (!std::isfinite(ReadFloat(field)))
                        return false;
                    continue;
                }
                const auto relative = Read32(field);
                if (relative >= clip.size() - offset)
                    return false;
                const auto* curve = clip.data() + offset + relative;
                const auto remaining = clip.size() - offset - relative;
                if (channel.format == 4 && component == Rotation) {
                    if (remaining < 9 + finalFrame || !std::isfinite(ReadFloat(curve)) ||
                        !std::isfinite(ReadFloat(curve + 4)))
                        return false;
                    continue;
                }
                if (channel.format == 3) {
                    if (remaining < 8 || !std::isfinite(ReadFloat(curve + 4)) || ReadFloat(curve + 4) < 0)
                        return false;
                    const unsigned keys = Read16(curve);
                    if (!keys || keys > (remaining - 8) / 12 ||
                        !CheckKeys<DriverKeyFormat::Float96>(curve + 8, keys))
                        return false;
                    continue;
                }
                if ((channel.format != 1 && channel.format != 2) || remaining < 16)
                    return false;
                const unsigned keys = Read16(curve);
                if (!keys || keys > (remaining - 16) / (channel.format == 1 ? 4 : 6) ||
                    !std::isfinite(ReadFloat(curve + 4)) || ReadFloat(curve + 4) < 0 ||
                    !std::isfinite(ReadFloat(curve + 8)) || !std::isfinite(ReadFloat(curve + 12)))
                    return false;
                if (channel.format == 1) {
                    if (!CheckKeys<DriverKeyFormat::Packed32>(curve + 16, keys))
                        return false;
                } else if (!CheckKeys<DriverKeyFormat::Fixed48>(curve + 16, keys)) {
                    return false;
                }
            }
        }
        return true;
    }

    template<DriverKeyFormat Format>
    static bool CheckKeys(const std::uint8_t* keys, unsigned count)
    {
        using Key = DriverCurveDetail::Key<Format>;
        auto last = Key(keys).Frame();
        for (unsigned i = 0; i < count; ++i) {
            const Key key(keys + i * Key::stride);
            const auto current = key.Frame();
            if (i && current <= last)
                return false;
            if constexpr (Format == DriverKeyFormat::Float96) {
                if (!std::isfinite(current) || !std::isfinite(key.Value()) || !std::isfinite(key.Slope()))
                    return false;
            }
            last = current;
        }
        return true;
    }

    static Vector SampleChannels(Channel channel, const std::uint8_t* node, const std::uint8_t*& fields,
                                 unsigned last, float frame, float fallback)
    {
        using namespace DriverCurveDetail;
        float values[3]{fallback, fallback, fallback};
        for (unsigned axis = 0; axis < channel.count; ++axis, fields += 4) {
            if (channel.fixedBits & (1u << axis)) {
                values[axis] = ReadFloat(fields);
            } else {
                const auto* curve = node + Read32(fields);
                switch (channel.format) {
                case 1: values[axis] = SampleSparseDriverCurve<DriverKeyFormat::Packed32>(curve, frame); break;
                case 2: values[axis] = SampleSparseDriverCurve<DriverKeyFormat::Fixed48>(curve, frame); break;
                case 3: values[axis] = SampleFloatDriverCurve(curve, frame); break;
                case 4: values[axis] = SampleByteDriverCurve(curve, last, frame); break;
                }
            }
        }
        if (channel.count == 1)
            return {values[0], values[0], values[0]};
        return {values[0], values[1], values[2]};
    }

    struct NodeComponents {
        unsigned flags;
        Vector scale, rotation, translation;
    };

    static NodeComponents SampleNodeComponents(const std::uint8_t* node, unsigned last, float frame)
    {
        const auto flags = DriverCurveDetail::Read32(node + 4);
        const auto* fields = node + 8;
        const auto scale = SampleChannels(Channels(flags, Scale), node, fields, last, frame, 1.0f);
        const auto rotation = SampleChannels(Channels(flags, Rotation), node, fields, last, frame, 0.0f);
        const auto translation = SampleChannels(Channels(flags, Translation), node, fields, last, frame, 0.0f);
        return {flags, scale, rotation, translation};
    }

    static Matrix SampleNode(const Bone& bone, const std::uint8_t* node, unsigned last, float frame)
    {
        const auto pose = SampleNodeComponents(node, last, frame);
        Matrix result = bone.local;
        if (!(pose.flags & (1u << 8))) {
            DriverCurveDetail::SetRotation(result, pose.rotation);
            const auto& localScale = pose.flags & (1u << 7) ? bone.scale : pose.scale;
            for (unsigned row = 0; row < 3; ++row)
                result.mulRow33(row, localScale);
        }
        if (!(pose.flags & (1u << 9)))
            result.setBase(3, pose.translation);
        return result;
    }

    static DriverRotationBasis ReadBasis(const Matrix& matrix)
    {
        return {{{matrix[0, 0], matrix[0, 1], matrix[0, 2]},
                 {matrix[1, 0], matrix[1, 1], matrix[1, 2]},
                 {matrix[2, 0], matrix[2, 1], matrix[2, 2]}}};
    }

    static Matrix BlendLocal(const NodeComponents& from, float fromWeight,
                             const NodeComponents& to, float toWeight)
    {
        Matrix fromRotation{}, toRotation{};
        DriverCurveDetail::SetRotation(fromRotation, from.rotation);
        DriverCurveDetail::SetRotation(toRotation, to.rotation);
        const auto first = ReadBasis(fromRotation);
        DriverRotationBasis basis{};
        Vector scale{}, translation{};
        const auto add = [&](const NodeComponents& pose, const Matrix& rotation, float weight) {
            constexpr unsigned UnitScale = 8, UnitRotation = 32, ZeroTranslation = 64;
            scale += (pose.flags & UnitScale ? Vector{1.0f, 1.0f, 1.0f} : pose.scale) * weight;
            if (pose.flags & UnitRotation) {
                basis[0].x += weight;
                basis[1].y += weight;
            } else {
                const auto rows = ReadBasis(rotation);
                for (unsigned row = 0; row < 2; ++row)
                    basis[row] += rows[row] * weight;
            }
            if (!(pose.flags & ZeroTranslation))
                translation += pose.translation * weight;
        };
        add(from, fromRotation, fromWeight);
        add(to, toRotation, toWeight);

        const auto rotation = FinishDriverBlendBasis(basis, first);
        Matrix local{};
        for (unsigned row = 0; row < 3; ++row) {
            local[row, 0] = rotation[row].x;
            local[row, 1] = rotation[row].y;
            local[row, 2] = rotation[row].z;
            local.mulRow33(row, scale);
        }
        local.setBase(3, translation);
        return local;
    }

    const std::uint8_t* bytes_ = nullptr;
    const std::uint8_t* clips_ = nullptr;
    std::size_t clipStride_ = 0;
    unsigned count_ = 0;
};

}
