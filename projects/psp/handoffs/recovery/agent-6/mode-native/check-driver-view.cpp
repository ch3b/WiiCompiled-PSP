
#include "psp_native_cup_page.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <vector>
using namespace PspNativeMenu;
struct LicencePaneLayout {
    float x, y, width, height;
};
struct DriverLayout {
    struct State {
        LicencePaneLayout frame, portrait;
    };
    std::array<std::array<State, 2>, 3> buttons;
    std::array<std::array<std::array<float, 2>, 24>, 3> centers;
    std::array<float, 2> name;
};
static_assert(sizeof(DriverLayout) + 8 <= kDriverViewHeader);

namespace PspNativeMenu {
bool ValidateDriverView(std::span<const uint8_t> view)
{
    if (view.size() != kDriverViewBytes || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCDRVV01", 8)) return false;
    DriverLayout layout;
    std::memcpy(&layout, view.data() + 8, sizeof(layout));
    for (unsigned style = 0; style < layout.centers.size(); ++style) {
        for (const auto& [frame, portrait] : layout.buttons[style]) {
            if (!(std::abs(frame.x) <= 160 && std::abs(frame.y) <= 64 &&
                  frame.width > 0 && frame.width <= 160 && frame.height > 0 && frame.height <= 48 &&
                  std::abs(portrait.x) <= 160 && std::abs(portrait.y) <= 64 &&
                  portrait.width > 0 && portrait.width <= 64 && portrait.height > 0 && portrait.height <= 64))
                return false;
        }
        for (unsigned tile = 0; tile < (style + 2) * 6; ++tile) {
            const auto [x, y] = layout.centers[style][tile];
            if (!(x >= 0 && x <= 480 && y >= 0 && y <= 272)) return false;
        }
    }
    return layout.name[0] >= 0 && layout.name[0] + 128 <= 480 &&
           layout.name[1] >= 0 && layout.name[1] + 20 <= 272;
}

}
int main(int argc, char** argv)
{
    assert(argc == 2);
    std::ifstream data(argv[1], std::ios::binary);
    std::vector<uint8_t> view{std::istreambuf_iterator<char>(data), {}};
    assert(ValidateDriverView(view));
    DriverLayout layout;
    std::memcpy(&layout, view.data()+8, sizeof(layout));
    for (unsigned style=0; style<3; ++style) {
        const unsigned cols=style+2;
        for (unsigned row=0; row<6; ++row) {
            for (unsigned col=1; col<cols; ++col)
                assert(layout.centers[style][row*cols+col][0] > layout.centers[style][row*cols+col-1][0]);
            if (row)
                assert(layout.centers[style][row*cols][1] > layout.centers[style][(row-1)*cols][1]);
        }
    }
    assert(!ValidateDriverView(std::span(view).first(view.size()-1)));
    view[0] ^= 1;
    assert(!ValidateDriverView(view));
    std::cout << "Native driver schema, six rows at every width and invalid resource rejection passed.\n";
}
