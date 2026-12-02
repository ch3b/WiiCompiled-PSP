#include "guest_abi/guest_abi.h"
#include "race-driver-curve.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

extern "C" void func_80054460(CpuContext*);

static std::vector<uint8_t> ReadFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    using namespace MemoryInline;
    using namespace RaceFx;
    const std::string root = argv[1];
    const auto input = ReadFile(root + "/source-curves");
    const auto constants = ReadFile(root + "/constants");
    constexpr uint32_t smallDataBase = 0x8038efa0, curve = 0x1000,
                       node = 0x800, raw = 0x900, info = 0xa00, matrix = 0xb00;
    assert(constants.size() == 32 && !input.empty());
    std::memcpy(ram.data() + ((smallDataBase - 29792) & 65535), constants.data(), constants.size());

    std::size_t channels[5]{};
    std::size_t cases[5]{};
    std::size_t differences = 0;
    for (std::size_t offset = 0; offset < input.size();) {
        const uint8_t format = input[offset];
        const std::size_t bytes = (unsigned(input[offset + 1]) << 8) | input[offset + 2];
        const uint16_t finalFrame = (unsigned(input[offset + 3]) << 8) | input[offset + 4];
        offset += 5;
        assert((format >= 1 && format <= 4) && bytes && offset + bytes <= input.size());
        const uint8_t* source = input.data() + offset;
        std::memcpy(ram.data() + curve, source, bytes);
        offset += bytes;
        ++channels[format];
        if (format == 4) {
            FlatWriteRam32(node + 4, (4u << 27) | (1u << 17) | (1u << 18));
            FlatWriteRam32(node + 8, curve - node);
            FlatWriteRam32(node + 12, 0);
            FlatWriteRam32(node + 16, 0);
            FlatWriteRam16(info, finalFrame);
        }

        for (int tick = -16; tick <= 33 * 64; ++tick) {
            const float frame = tick / 64.0f;
            CpuContext reference{};
            reference.gpr[1] = 0x6000;
            reference.gpr[2] = smallDataBase;
            reference.gpr[3] = curve;
            reference.fpr[1].d = frame;
            float native;
            if (format == 1) {
                func_80054270(&reference);
                native = SampleSparseDriverCurve<DriverKeyFormat::Packed32>(source, frame);
            } else if (format == 2) {
                func_800540F0(&reference);
                native = SampleSparseDriverCurve<DriverKeyFormat::Fixed48>(source, frame);
            } else if (format == 3) {
                func_80053FB0(&reference);
                native = SampleFloatDriverCurve(source, frame);
            } else {
                reference.gpr[3] = matrix;
                reference.gpr[4] = raw;
                reference.gpr[5] = info;
                reference.gpr[6] = node;
                reference.gpr[7] = node + 8;
                func_80054460(&reference);
                native = SampleByteDriverCurve(source, finalFrame, frame);
            }

            ++cases[format];
            const float stock = format == 4 ? FlatReadFloat32(raw) : reference.fpr[1].d;
            if (std::bit_cast<uint32_t>(native) == std::bit_cast<uint32_t>(stock))
                continue;
            if (++differences <= 12)
                std::fprintf(stderr, "format %u channel %zu frame %a native %a stock %a\n",
                             format, channels[format], frame, native, stock);
        }
    }
    std::printf("FVS32 %zu channels, %zu samples | FVS48 %zu channels, %zu samples | FVS96 %zu channels, "
                "%zu samples | CV8 %zu channels, %zu samples | %zu differences\n",
                channels[1], cases[1], channels[2], cases[2], channels[3], cases[3], channels[4], cases[4], differences);
    return differences ? 1 : 0;
}
