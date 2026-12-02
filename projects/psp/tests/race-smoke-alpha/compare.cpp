#include "guest_abi/guest_abi.h"
#include "race-smoke-alpha.h"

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
template<>
void InvokeDirectCpu<0x8002E660u>(CpuContext*) { std::abort(); }

#include "oracle.h"

static std::vector<std::uint8_t> Load(const std::string& name)
{
    std::ifstream file(name, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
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
    unsigned checked = 0;
    unsigned mismatch = 0;
    for (const std::string name : {"rk_gasSmoke", "rk_gasSmokeOneT", "rk_gasSmokeOneTS"}) {
        const auto curve = Load(root + "/" + name + ".alpha");
        const auto emitter = Load(root + "/" + name + ".reff");
        RaceFx::SmokeAlpha native;
        if (curve.empty() || !native.BindEmitter(emitter)) {
            std::fprintf(stderr, "Could not load or bind %s\n", name.c_str());
            return 1;
        }
        std::memcpy(ram.data() + 0x1000, curve.data(), curve.size());
        for (unsigned lifetime : {0, 1, 2, 3, 4, 7, 8, 9, 11, 12, 13, 17, 24, 29, 32, 57, 61, 100, 65535}) {
            const unsigned samples = lifetime < 100 ? lifetime + 5 : 105;
            for (unsigned n = 0; n < 143; ++n) {
                const unsigned seed = n < 64 ? n : (n - 64) * 2654435761u;
                for (unsigned i = 0; i < samples; ++i) {
                    const unsigned age = lifetime < 100 ? i : i * lifetime / 100;
                    CpuContext cpu{};
                    cpu.gpr[1] = 0x8000;
                    cpu.gpr[2] = 0x8038efa0;
                    cpu.gpr[3] = 0x1000;
                    cpu.gpr[4] = 0x2000;
                    cpu.gpr[5] = age;
                    cpu.gpr[6] = seed;
                    cpu.gpr[7] = lifetime;
                    FlatWrite8(0x2000, 99);
                    func_80029E20(&cpu);
                    const auto expected = FlatRead8(0x2000);
                    const auto actual = native.Sample(age, lifetime, seed);
                    ++checked;
                    if (actual != expected && ++mismatch <= 30)
                        std::printf("%s seed %08x age %u life %u actual %u expected %u\n",
                                    name.c_str(), seed, age, lifetime, actual, expected);
                }
            }
        }
    }
    std::printf("compared=%u mismatch=%u\n", checked, mismatch);
    return mismatch != 0;
}
