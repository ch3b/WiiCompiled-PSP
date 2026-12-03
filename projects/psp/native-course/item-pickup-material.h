#pragma once

#include "item-pickup-resource.h"

#include <algorithm>

namespace ItemPickup {

class ParticleMaterial {
public:
    struct Operation { uint8_t op, bias, scale, clamp, destination; };
    struct Stage {
        std::array<uint8_t, 4> colorInputs, alphaInputs;
        Operation color, alpha;
        uint8_t texture, textureSwap, rasterSwap;
    };

    struct Blend { uint8_t mode, source, destination, logic; };

    bool Read(const EmitterRecord& emitter)
    {
        const auto bytes = emitter.EmitterParameters();
        constexpr unsigned DrawSettingOffset = 148;
        if (bytes.size() < DrawSettingOffset + 184) return false;
        const auto settings = bytes.subspan(DrawSettingOffset, 184);
        if (settings[5] != stages.size()) return false;

        // DrawStrategyImpl::_InitTev (8003C4A0) supplies these fields
        // separately to GXSetTevOrder, GXSetTevColorIn and GXSetTevAlphaIn.
        for (unsigned i = 0; i < stages.size(); ++i) {
            const auto readInputs = [&](unsigned at) {
                return std::array{settings[at], settings[at + 1], settings[at + 2], settings[at + 3]};
            };
            const auto readOp = [&](unsigned at) -> Operation {
                return {settings[at], settings[at + 1], settings[at + 2], settings[at + 3], settings[at + 4]};
            };
            stages[i] = {readInputs(12 + 4 * i), readInputs(48 + 4 * i),
                         readOp(28 + 5 * i), readOp(64 + 5 * i),
                         settings[8 + i], settings[88 + i], settings[84 + i]};
            const auto& stage = stages[i];
            const auto valid = [](Operation op) {
                return op.op <= 1 && op.bias <= 2 && op.scale <= 3 && op.destination < 4;
            };
            if (stage.texture > 1 || stage.textureSwap || stage.rasterSwap ||
                !valid(stage.color) || !valid(stage.alpha) ||
                std::any_of(stage.colorInputs.begin(), stage.colorInputs.end(),
                            [](uint8_t input) { return input > 9 && input != 15; }) ||
                std::any_of(stage.alphaInputs.begin(), stage.alphaInputs.end(),
                            [](uint8_t input) { return input > 4 && input != 7; }))
                return false;
        }
        // The blend and depth fields go directly to GX in _InitTev.
        blend = {settings[92], settings[93], settings[94], settings[95]};
        depthFunction = settings[112];
        for (unsigned i = 0; i < alphaSources_.size(); ++i) {
            if (settings[97 + i] != 0 || settings[105 + i] > 4) return false;
            alphaSources_[i] = settings[105 + i];
        }

        // DrawBillboardStrategy::Draw reads this byte at resource +329.
        // The emitter data span starts eight bytes after that resource pointer.
        billboard = bytes[321];
        return true;
    }

    using Rgba = std::array<uint8_t, 4>;

    // The caller supplies each map sampled in its own authored coordinates.
    // _SetupTevReg selects the animated particle alpha inputs for A0–A2.
    Rgba Shade(const std::array<Rgba, 2>& maps, const std::array<uint8_t, 16>& colors) const
    {
        std::array<std::array<int, 4>, 4> registers{};
        for (unsigned i = 0; i < alphaSources_.size(); ++i)
            if (alphaSources_[i])
                registers[i + 1][3] = colors[4 * alphaSources_[i] - 1];
        for (const auto& stage : stages) {
            const auto& tex = maps[stage.texture];
            const auto previous = registers;
            for (unsigned c = 0; c < 3; ++c) {
                const auto input = [&](unsigned sel) -> int {
                    if (sel < 8) return previous[sel / 2][(sel & 1) ? 3 : c];
                    if (sel == 8 || sel == 9) return tex[sel == 8 ? c : 3];
                    return 0;
                };
                registers[stage.color.destination][c] = Apply(stage.color, stage.colorInputs, input);
            }
            const auto alpha = [&](unsigned sel) -> int {
                if (sel < 4) return previous[sel][3];
                return sel == 4 ? tex[3] : 0;
            };
            registers[stage.alpha.destination][3] = Apply(stage.alpha, stage.alphaInputs, alpha);
        }
        Rgba pixel{};
        for (unsigned c = 0; c < pixel.size(); ++c)
            pixel[c] = uint8_t(std::clamp(registers[0][c], 0, 255));
        return pixel;
    }

    std::array<Stage, 2> stages{};
    Blend blend{};
    uint8_t depthFunction = 0;
    uint8_t billboard = 0;

private:
    template <class Input>
    static int Apply(Operation op, const std::array<uint8_t, 4>& args, const Input& input)
    {
        const int a = input(args[0]), b = input(args[1]), c = input(args[2]);
        int d = input(args[3]);
        if (op.bias) d += op.bias == 1 ? 128 : -128;
        int extended = a * 256 + (b - a) * (c + (c >> 7));
        if (op.scale < 3) {
            d *= 1 << op.scale;
            extended = extended * (1 << op.scale) + (op.op ? 127 : 128);
        }
        const int mix = extended >> 8;
        int value = d + (op.op ? -mix : mix);
        if (op.scale == 3) value >>= 1;
        return op.clamp ? std::clamp(value, 0, 255) : std::clamp(value, -1024, 1023);
    }

    std::array<uint8_t, 3> alphaSources_{};
};

}
