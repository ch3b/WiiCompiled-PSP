#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <dolphin/gx/GXEnum.h>

// The Wii often draws a solid clear quad with TEV reading C0 and A0.
// The PSP can submit the same colour directly as a vertex attribute.
class PspGxTevRegisterCopy {
public:
    void Preset()
    {
        colorInput_ = alphaInput_ = false;
        colorOutput_ = alphaOutput_ = false;
    }

    void ColorInput(GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d)
    {
        colorInput_ = a == GX_CC_ZERO && b == GX_CC_ZERO && c == GX_CC_ZERO && d == GX_CC_C0;
    }

    void AlphaInput(GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d)
    {
        alphaInput_ = a == GX_CA_ZERO && b == GX_CA_ZERO && c == GX_CA_ZERO && d == GX_CA_A0;
    }

    void ColorOutput(GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID dest)
    {
        colorOutput_ = IsClampedCopy(op, bias, scale, clamp, dest);
    }

    void AlphaOutput(GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID dest)
    {
        alphaOutput_ = IsClampedCopy(op, bias, scale, clamp, dest);
    }

    void SetRegister(GXTevRegID reg, int red, int green, int blue, int alpha)
    {
        if (reg != GX_TEVREG0) return;
        const auto pack = [](int value) { return uint32_t(std::clamp(value, 0, 255)); };
        color_ = pack(red) | (pack(green) << 8) | (pack(blue) << 16) | (pack(alpha) << 24);
    }

    void InvalidateRegister() { color_.reset(); }

    std::optional<uint32_t> Resolve(unsigned stages) const
    {
        if (stages == 1 && colorInput_ && alphaInput_ && colorOutput_ && alphaOutput_)
            return color_;
        return std::nullopt;
    }

private:
    static bool IsClampedCopy(GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID dest)
    {
        return op == GX_TEV_ADD && bias == GX_TB_ZERO && scale == GX_CS_SCALE_1 &&
               clamp && dest == GX_TEVPREV;
    }

    bool colorInput_ = false, alphaInput_ = false;
    bool colorOutput_ = false, alphaOutput_ = false;
    std::optional<uint32_t> color_;
};
