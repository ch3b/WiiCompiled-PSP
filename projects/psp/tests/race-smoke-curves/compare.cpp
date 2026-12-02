#include "guest_abi/guest_abi.h"
#include "race-smoke-curves.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace MemoryInline {
inline uint16_t ReadResolved16(uint8_t*, unsigned, uint32_t addr) { return FlatRead16(addr); }
inline void FlatWrite8(uint32_t addr, uint8_t value) { ram[addr & 0xffffff] = value; }
inline void FlatWriteRam8(uint32_t addr, uint8_t value) { FlatWrite8(addr, value); }
}

extern "C" void func_80021478(CpuContext*);
extern "C" void func_8002E9B0(CpuContext*);
template<>
void InvokeDirectCpu<0x8002E660u>(CpuContext*) { std::abort(); }
template<>
void InvokeDirectCpu<0x8002E9B0u>(CpuContext* ctx) { func_8002E9B0(ctx); }

#include "oracle.h"

static std::vector<std::uint8_t> Load(const std::string& name)
{
    std::ifstream file(name, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

struct Result {
    unsigned count;
    unsigned mismatches;
};

template <auto Oracle, typename Sample>
Result Compare(const std::string& name, const Sample& sample, unsigned outputStride)
{
    using namespace MemoryInline;
    Result result{};
    for (unsigned lifetime : {0, 1, 2, 3, 4, 7, 8, 9, 11, 12, 13, 17, 24, 29, 32, 57, 61, 100, 65535}) {
        for (unsigned n = 0; n < 143; ++n) {
            const unsigned seed = n < 64 ? n : (n - 64) * 2654435761u;
            for (unsigned i = 0; i < 105; ++i) {
                const unsigned age = lifetime < 100 ? i : i * lifetime / 100;
                CpuContext cpu{};
                cpu.gpr[1] = 0x8000;
                cpu.gpr[2] = 0x8038efa0;
                cpu.gpr[3] = 0x1000;
                cpu.gpr[4] = 0x2000;
                cpu.gpr[5] = age;
                cpu.gpr[6] = seed;
                cpu.gpr[7] = lifetime;
                FlatWriteRam32(0x2000, 0xcc00a000);
                FlatWriteRam32(0x2004, 0xcc00a000);
                Oracle(&cpu);
                const auto actual = sample(age, lifetime, seed);
                for (unsigned lane = 0; lane < actual.size(); ++lane) {
                    const auto address = 0x2000 + lane * outputStride;
                    const auto expected = outputStride == 1 ? FlatRead8(address) : FlatRead32(address);
                    ++result.count;
                    if (actual[lane] != expected && ++result.mismatches <= 10)
                        std::printf("%s seed %08x age %u life %u lane %u actual %08x expected %08x\n",
                                    name.c_str(), seed, age, lifetime, lane, actual[lane], expected);
                }
            }
        }
    }
    return result;
}

int main(int argc, char** argv)
{
    using namespace MemoryInline;
    if (argc != 2)
        return 1;
    const std::string root = argv[1];
    for (const auto [name, addr] : {std::pair{"_sdata2", 0x386fa0u},
                                  std::pair{"_rodata", 0x244ec0u},
                                  std::pair{"_data", 0x258580u}}) {
        const auto bytes = Load(root + "/" + name + ".bin");
        if (bytes.empty())
            return 1;
        std::memcpy(ram.data() + addr, bytes.data(), bytes.size());
    }
    Result opacity{}, dimensions{};
    for (const std::string name : {"rk_gasSmoke", "rk_gasSmokeOneT", "rk_gasSmokeOneTS"}) {
        const auto emitter = Load(root + "/" + name + ".reff");
        for (unsigned offset : {3u, 16u, 24u}) {
            const auto label = name + "." + std::to_string(offset);
            const auto curve = Load(root + "/" + label + ".curve");
            if (curve.empty())
                return 1;
            std::memcpy(ram.data() + 0x1000, curve.data(), curve.size());
            if (offset == 3) {
                RaceFx::SmokeAlpha native;
                if (!native.BindEmitter(emitter))
                    return 1;
                const auto result = Compare<func_80029E20>(label, [&native](auto age, auto life, auto seed) {
                    return std::array{unsigned(native.Sample(age, life, seed))};
                }, 1);
                opacity.count += result.count;
                opacity.mismatches += result.mismatches;
            } else {
                RaceFx::SmokeDimensions native;
                if (!native.BindEmitter(emitter, static_cast<RaceFx::SmokeDimensions::Channel>(offset)))
                    return 1;
                const auto result = Compare<func_8002B100>(label, [&native](auto age, auto life, auto seed) {
                    const auto sample = native.Sample(age, life, seed);
                    return std::array{std::bit_cast<std::uint32_t>(sample[0]),
                                      std::bit_cast<std::uint32_t>(sample[1])};
                }, 4);
                dimensions.count += result.count;
                dimensions.mismatches += result.mismatches;
            }
        }
    }
    std::printf("opacity=%u mismatches=%u\ndimensions=%u mismatches=%u\n",
                opacity.count, opacity.mismatches, dimensions.count, dimensions.mismatches);
    return opacity.mismatches || dimensions.mismatches;
}
