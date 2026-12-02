from pathlib import Path

destination = Path(__file__).resolve().parent
root = destination.parents[3]
source = root / 'projects/psp/native-course/race-driver-pose.h'
s = source.read_text()
s = s.replace('#include "race-driver-curve.h"', '#include "race-driver-curve.h"\n#include "driver-blend-basis.h"')
at=s.index('\nprivate:\n')
s=s[:at]+'''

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
'''+s[at:]
start=s.index('    static Matrix SampleNode(')
end=s.index('    const std::uint8_t* bytes_',start)
s=s[:start]+'''    struct NodeComponents {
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

'''+s[end:]
(destination / source.name).write_text(s)
