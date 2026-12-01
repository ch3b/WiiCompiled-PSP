#include "psp_gx_texture.h"
#include "psp_menu_atlas_samples.h"

#include <array>
#include <cassert>

int main()
{
    constexpr unsigned width = 16, height = 8, step = 4;
    std::array<uint8_t, width * height> ia4{};
    for (size_t i = 0; i < ia4.size(); ++i) ia4[i] = static_cast<uint8_t>(i);
    std::array<uint32_t, (width / step) * (height / step)> before{}, after{};
    assert(PspGx::DecodeTexture(GX_TF_IA4, width, height, ia4, before, width / step,
                                {}, GX_TL_IA8, step));
    assert(PspGx::Ia4SampleSnapshotSize(width, height, step) == before.size());
    assert(PspGx::Ia4SampleSnapshotSize(15, height, step) == 0);
    assert(PspGx::Ia4SampleSnapshotSize(width, height, 1) == 0);
    std::array<uint8_t, before.size()> samples{};
    PspGx::CaptureIa4Samples(ia4.data(), samples);
    for (size_t i = 0; i < ia4.size(); ++i) {
        const bool sampled = i % 32 == 0 || i % 32 == 4;
        ia4[i] ^= 0xff;
        assert(PspGx::MatchIa4Samples(ia4.data(), samples) != sampled);
        assert(PspGx::DecodeTexture(GX_TF_IA4, width, height, ia4, after, width / step,
                                    {}, GX_TL_IA8, step));
        assert((before != after) == sampled);
        ia4[i] ^= 0xff;
    }
}
