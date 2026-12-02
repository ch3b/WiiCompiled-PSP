#include "psp_gx_texture.h"

#include <cstdlib>
#include <fstream>
#include <vector>

int main(int argc, char** argv)
{
    if (argc != 6) return 1;
    const unsigned format = std::strtoul(argv[1], nullptr, 10);
    const unsigned width = std::strtoul(argv[2], nullptr, 10);
    const unsigned height = std::strtoul(argv[3], nullptr, 10);
    std::ifstream input(argv[4], std::ios::binary);
    std::vector<uint8_t> encoded(PspGx::TextureBytes(format, width, height));
    if (encoded.empty() || !input.read(reinterpret_cast<char*>(encoded.data()), encoded.size()))
        return 2;
    std::vector<uint32_t> pixels(size_t(width) * height);
    if (!PspGx::DecodeTexture(format, width, height, encoded, pixels, width)) return 3;
    std::ofstream output(argv[5], std::ios::binary);
    output.write(reinterpret_cast<const char*>(pixels.data()), pixels.size() * sizeof(uint32_t));
    return output ? 0 : 4;
}
