#include "guest_abi/guest_abi.h"
#include "race-exhaust-sockets.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <span>
#include <string>
#include <vector>

extern "C" void func_806A0B4C(CpuContext*);

using Kinoko::EGG::Matrix34f;
using Kinoko::EGG::Vector3f;
using namespace MemoryInline;

static std::vector<uint8_t> ReadFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static uint32_t ReadLE(std::span<const uint8_t> word)
{
    return uint32_t(word[0]) | uint32_t(word[1]) << 8 | uint32_t(word[2]) << 16 |
        uint32_t(word[3]) << 24;
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string root = argv[1];
    const auto kexh = ReadFile(root + "/stock.kexh");
    assert(kexh.size() == 8 + 18 * 48);
    const auto d = ReadFile(root + "/socket-constants.bin");
    const auto trig = ReadFile(root + "/trig-table.bin");
    const auto sdata2 = ReadFile(root + "/sdata2.bin");
    const auto sdata = ReadFile(root + "/sdata.bin");
    assert(d.size() == 88 && trig.size() == 4096 && sdata2.size() < 0x4000);
    std::memcpy(ram.data() + ((0x808A0000u - 10592) & 0xffffffu), d.data(), d.size());
    std::memcpy(ram.data() + 0x248010, trig.data(), trig.size());
    std::memcpy(ram.data() + 0x386fa0, sdata2.data(), sdata2.size());
    std::memcpy(ram.data() + 0x384c00, sdata.data(), sdata.size());

    constexpr uint32_t actor = 0x1000, groups = 0x2000, link = 0x3000, accessor = 0x3100,
                       parameters = 0x3200;
    std::size_t cases = 0, errors = 0;
    float largest = 0.0f;
    std::mt19937 random(0x806A0B4Cu);
    const auto value = [&random](float max) {
        return static_cast<float>(static_cast<int>(random() % 32769) - 16384) *
            (max / 16384.0f);
    };
    const auto verify = [&errors, &largest](float native, uint32_t address, unsigned kart,
                                            unsigned iteration, unsigned socket, const char* field,
                                            unsigned element) {
        const float stock = FlatReadFloat32(address);
        if (std::bit_cast<uint32_t>(native) == std::bit_cast<uint32_t>(stock))
            return;
        largest = std::max(largest, std::abs(native - stock));
        if (++errors <= 12)
            std::fprintf(stderr, "kart %u pose %u socket %u %s[%u] native %a stock %a\n",
                kart, iteration, socket, field, element, native, stock);
    };

    for (unsigned kart = 0; kart < 18; ++kart) {
        for (unsigned i = 0; i < 512; ++i) {
            std::array<RaceFx::ExhaustSocketGroup, 2> input;
            for (unsigned j = 0; j < 2; ++j) {
                std::array<uint32_t, 6> words;
                for (unsigned k = 0; k < words.size(); ++k)
                    words[k] = ReadLE(std::span(kexh).subspan(8 + kart * 48 + j * 24 + k * 4, 4));
                if (i >= 500)
                    words[0] = std::bit_cast<uint32_t>(int32_t(i % 6) - 2);
                const auto f = [&words](unsigned k) { return std::bit_cast<float>(words[k]); };
                input[j] = {std::bit_cast<int32_t>(words[0]), {f(1), f(2), f(3)}, f(4), f(5)};
                for (unsigned k = 0; k < words.size(); ++k)
                    FlatWriteRam32(groups + j * 24 + k * 4, words[k]);
            }
            Matrix34f pose;
            pose.makeR({value(3.141f), value(3.141f), value(3.141f)});
            pose.setBase(3, {value(100000), value(10000), value(100000)});
            const Vector3f cached(1.0f + value(0.4f), 1.0f + value(0.4f), 1.0f + value(0.4f));
            const Vector3f live(1.0f + value(0.4f), 1.0f + value(0.4f), 1.0f + value(0.4f));
            const bool useLiveScale = (i % 2 == 0);
            FlatWriteRam32(actor + 176, useLiveScale ? 1u << 24 : 0);
            FlatWriteRam32(actor + 280, link);
            FlatWriteRam32(link, accessor);
            FlatWriteRam32(accessor + 40, parameters);
            FlatWriteRam32(actor + 1740, groups);
            FlatWriteRamFloat32(actor + 1836, cached.x);
            FlatWriteRamFloat32(actor + 1840, cached.y);
            FlatWriteRamFloat32(actor + 1844, cached.z);
            FlatWriteRamFloat32(parameters + 356, live.x);
            FlatWriteRamFloat32(parameters + 360, live.y);
            FlatWriteRamFloat32(parameters + 364, live.z);
            for (unsigned row = 0; row < 3; ++row)
                for (unsigned col = 0; col < 4; ++col)
                    FlatWriteRamFloat32(actor + 1780 + 16 * row + 4 * col, pose[row, col]);

            CpuContext reference{};
            reference.gpr[1] = 0xff00;
            reference.gpr[2] = 0x8038EFA0;
            reference.gpr[3] = actor;
            func_806A0B4C(&reference);
            const auto native = RaceFx::ProjectExhaustSockets(input, pose, cached,
                                                               useLiveScale ? &live : nullptr);
            for (unsigned socket = 0; socket < native.size(); ++socket) {
                const auto& out = native[socket];
                const std::array pos{out.position.x, out.position.y, out.position.z};
                for (unsigned row = 0; row < 3; ++row) {
                    verify(pos[row], actor + 2124 + 12 * socket + 4 * row,
                           kart, i, socket, "position", row);
                    for (unsigned col = 0; col < 4; ++col)
                        verify(out.emitterMatrix[row, col],
                               actor + 2220 + 48 * socket + 16 * row + 4 * col,
                               kart, i, socket, "matrix", 4 * row + col);
                }
            }
            ++cases;
        }
    }
    std::printf("%zu cases, %zu outlets, %zu components, %zu unequal, max absolute error %a\n",
        cases, cases * 4, cases * 60, errors, largest);
    return errors ? 1 : 0;
}
