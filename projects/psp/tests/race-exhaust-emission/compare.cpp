#include "guest_abi/guest_abi.h"
#include "race-exhaust-control.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace MemoryInline {
inline void FlatWrite8(uint32_t addr, uint8_t value) { ram[addr & 0xffffff] = value; }
inline void FlatWrite16(uint32_t addr, uint16_t value) { FlatWriteRam16(addr, value); }
inline void WriteResolved16(uint8_t*, unsigned, uint32_t addr, uint16_t value) { FlatWrite16(addr, value); }
inline void WriteResolvedFloat64(uint8_t*, unsigned, uint32_t addr, double value)
{
    FlatWriteRamFloat64(addr, value);
}
inline bool WriteResolvedPair16(uint8_t*, unsigned, uint32_t) { return false; }
}

struct Call {
    unsigned slot;
    unsigned method;
    unsigned argument;
    bool operator==(const Call&) const = default;
};

constexpr unsigned EffectAddress = 0x20000;
constexpr unsigned ActorAddress = 0x10000;
std::vector<Call> calls;

void InvokeIndirectCpu(unsigned address, CpuContext* cpu)
{
    const auto slot = (cpu->gpr[3] - EffectAddress) / 4;
    unsigned argument = 0;
    switch (address) {
    case 0x80222d90: // Create
    case 0x80223f58: // Update
        break;
    case 0x80223d80: // SetMtx
        argument = cpu->gpr[4];
        break;
    case 0x802230cc: // SetLife
        argument = cpu->gpr[4];
        break;
    case 0x8022318c: // SetEmitRatio
        argument = std::bit_cast<unsigned>(static_cast<float>(cpu->fpr[1].d));
        break;
    case 0x80223834: // SetColor
        assert(cpu->gpr[4] == 255 && cpu->gpr[5] == 255 && cpu->gpr[6] == 255);
        argument = cpu->gpr[7];
        break;
    default:
        std::abort();
    }
    calls.push_back({slot, address, argument});
}

#include "oracle.h"

static bool Load(const std::string& path, unsigned start)
{
    std::ifstream file(path, std::ios::binary);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    if (bytes.empty())
        return false;
    std::memcpy(MemoryInline::ram.data() + (start & 0xffffff), bytes.data(), bytes.size());
    return true;
}

static CpuContext NewCall()
{
    CpuContext cpu{};
    cpu.gpr[1] = 0x8000;
    cpu.gpr[3] = ActorAddress;
    return cpu;
}

int main(int argc, char** argv)
{
    using namespace RaceFx;
    using namespace MemoryInline;
    if (argc != 2)
        return 1;
    const std::string root = argv[1];
    if (!Load(root + "/StaticR.bin", 0x805102e0) || !Load(root + "/_data.bin", 0x80258580))
        return 1;

    for (unsigned i = 0; i < 4; ++i)
        FlatWriteRam32(EffectAddress + 4 * i, 0x802a2dc8);
    unsigned cases = 0;
    unsigned setters = 0;
    unsigned random = 0x13579bdf;
    const auto next = [&random] {
        random = random * 1664525u + 1013904223u;
        return random >> 16;
    };
    for (unsigned flags = 0; flags < 32; ++flags) {
        FlatWrite8(ActorAddress + 297, flags & 1);
        FlatWrite8(ActorAddress + 298, flags & 2);
        FlatWrite8(ActorAddress + 11, flags & 4);
        FlatWrite8(ActorAddress + 12, flags & 8);
        FlatWrite8(ActorAddress + 342, flags & 16);
        auto init = NewCall();
        func_806B11B0(&init);
        const auto range = SelectContinuousExhaustRange(
            FlatRead8(ActorAddress + 16) || FlatRead8(ActorAddress + 17) || FlatRead8(ActorAddress + 19),
            FlatRead8(ActorAddress + 18) || FlatRead8(ActorAddress + 20));
        const bool halveRate = FlatRead8(ActorAddress + 12);
        if (range.idleRate != FlatReadFloat32(ActorAddress + 2484)) {
            std::fprintf(stderr, "exhaust profile mismatch flags=%u actual=%g expected=%g\n",
                         flags, range.idleRate, FlatReadFloat32(ActorAddress + 2484));
            return 1;
        }
        assert(range.fullSpeedRate == FlatReadFloat32(ActorAddress + 2480));
        assert(range.idleLife == FlatReadFloat32(ActorAddress + 2488));
        assert(range.fullSpeedLife == FlatReadFloat32(ActorAddress + 2492));
        assert(range.idleAlpha == FlatRead8(ActorAddress + 2496));
        assert(range.fullSpeedAlpha == FlatRead8(ActorAddress + 2497));
        for (unsigned i = 0; i < 2048; ++i) {
            const auto speed = i == 0 ? 0.0f : (int(next()) - 12000) / 256.0f;
            const auto softLimit = i == 0 ? 50.0f : 20.0f + next() / 512.0f;
            const unsigned active = i == 0 ? 15 : next() & 15;
            const unsigned allocated = i == 0 ? 15 : next() & 15;
            const unsigned suppressed = i == 0 ? 0 : next() & 15;
            const unsigned held = i == 0 ? 0 : next() & 7;
            FlatWriteFloat32(ActorAddress + 1768, speed);
            FlatWriteFloat32(ActorAddress + 1776, softLimit < 50.0f ? 50.0f : softLimit);
            FlatWrite16(ActorAddress + 2740, held & 1);
            FlatWrite16(ActorAddress + 2742, held & 2);
            FlatWrite16(ActorAddress + 2744, held & 4);
            for (unsigned slot = 0; slot < 4; ++slot) {
                FlatWrite8(ActorAddress + 2120 + slot, (active >> slot) & 1);
                FlatWrite8(ActorAddress + 2413 + slot, (suppressed >> slot) & 1);
                FlatWriteRam32(ActorAddress + 728 + 4 * slot,
                               (allocated >> slot) & 1 ? EffectAddress + 4 * slot : 0);
            }
            calls.clear();
            auto cpu = NewCall();
            func_806A3D48(&cpu);
            const auto update = UpdateContinuousExhaust(range, {
                .speed = speed,
                .softSpeedLimit = softLimit,
                .activeSockets = static_cast<std::uint8_t>(active),
                .allocatedSockets = static_cast<std::uint8_t>(allocated),
                .suppressedSockets = static_cast<std::uint8_t>(suppressed),
                .halveRate = halveRate,
                .holdRatio = bool(held & 1),
                .holdLife = bool(held & 2),
                .holdColor = bool(held & 4),
            });
            std::vector<Call> actual;
            for (unsigned slot = 0; slot < 4; ++slot) {
                if (!(update.sockets & (1u << slot)))
                    continue;
                actual.push_back({slot, 0x80222d90, 0});
                actual.push_back({slot, 0x80223d80, ActorAddress + 2220 + 48 * slot});
                if (update.setRatio)
                    actual.push_back({slot, 0x8022318c, std::bit_cast<unsigned>(update.emissionRatio)});
                if (update.setLife)
                    actual.push_back({slot, 0x802230cc, update.particleLife});
                if (update.setColor)
                    actual.push_back({slot, 0x80223834, update.alpha});
                actual.push_back({slot, 0x80223f58, 0});
            }
            if (actual != calls) {
                std::fprintf(stderr, "exhaust command mismatch flags=%u case=%u\n", flags, i);
                return 1;
            }
            ++cases;
            setters += calls.size();
        }
    }
    std::printf("effect updates=%u matching ordered calls=%u\n", cases, setters);
}
