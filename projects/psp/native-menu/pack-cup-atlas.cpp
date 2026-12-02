#include "psp_gx_texture.h"
#include "psp_native_menu_atlas.h"
#include "u8_archive.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

using PspNativeMenu::CupImage;

constexpr std::array names{
    "tt_cup_icon_kinoko_00.tpl", "tt_cup_icon_flower_00.tpl", "tt_cup_icon_star_00.tpl",
    "tt_cup_icon_oukan_00.tpl", "tt_cup_icon_koura_00.tpl", "tt_cup_icon_banana_00.tpl",
    "tt_cup_icon_konoha_00.tpl", "tt_cup_icon_thunder_00.tpl",
    "tt_hatena_64x64.tpl", "tt_pattern_chek_alpha_nasi_32x32.tpl",
};
static_assert(names.size() == static_cast<unsigned>(CupImage::Count));

void StoreImage(const std::vector<uint8_t>& tpl, CupImage image, std::span<uint8_t> atlas)
{
    if (tpl.size() < 20 || BigEndian::Read32(tpl.data()) != 0x0020af30 ||
        BigEndian::Read32(tpl.data() + 4) != 1) throw std::runtime_error("invalid single-image TPL");
    const size_t table = BigEndian::Read32(tpl.data() + 8);
    if (table > tpl.size() - 8 || BigEndian::Read32(tpl.data() + table + 4))
        throw std::runtime_error("invalid or indexed TPL");
    const size_t header = BigEndian::Read32(tpl.data() + table);
    if (header > tpl.size() - 12) throw std::runtime_error("invalid texture header");
    const unsigned height = BigEndian::Read16(tpl.data() + header);
    const unsigned width = BigEndian::Read16(tpl.data() + header + 2);
    const unsigned format = BigEndian::Read32(tpl.data() + header + 4);
    const size_t offset = BigEndian::Read32(tpl.data() + header + 8);

    const auto rect = PspNativeMenu::CupImageRect(image);
    const unsigned step = width == rect.width ? 1 : 2;
    if (width != rect.width * step || height != rect.height * step || offset > tpl.size())
        throw std::runtime_error("unexpected Cup image dimensions");
    std::vector<uint32_t> pixels(rect.width * rect.height);
    if (!PspGx::DecodeTexture(format, width, height, std::span(tpl).subspan(offset), pixels,
                              rect.width, {}, GX_TL_IA8, step))
        throw std::runtime_error("invalid Cup image texels");

    for (unsigned y = 0; y < rect.height; ++y) {
        for (unsigned x = 0; x < rect.width; ++x) {
            const size_t dst = PspNativeMenu::SwizzledOffset(rect.x + x, rect.y + y);
            const auto rgba = pixels[y * rect.width + x];
            for (unsigned channel = 0; channel < 4; ++channel)
                atlas[dst + channel] = uint8_t(rgba >> (channel * 8));
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "Usage: pack-cup-atlas decoded-MenuSingle.u8 output.atlas\n";
        return 2;
    }
    try {
        std::ifstream input(argv[1], std::ios::binary);
        if (!input) throw std::runtime_error("could not open decoded MenuSingle archive");
        const std::vector<uint8_t> archive(std::istreambuf_iterator<char>{input}, {});
        const auto& header = PspNativeMenu::kAtlasHeader;
        std::vector<uint8_t> result(header.size() + PspNativeMenu::kAtlasBytes);
        std::copy(header.begin(), header.end(), result.begin());
        for (unsigned image = 0; image < names.size(); ++image) {
            std::vector<uint8_t> tpl;
            if (!RuntimeU8::Extract(archive, std::string("./button/timg/") + names[image], tpl))
                throw std::runtime_error(std::string("missing Cup asset ") + names[image]);
            StoreImage(tpl, static_cast<CupImage>(image), std::span(result).subspan(header.size()));
        }
        std::ofstream output(argv[2], std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(result.data()), result.size());
        output.close();
        if (!output) throw std::runtime_error("could not write Cup texture atlas");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
