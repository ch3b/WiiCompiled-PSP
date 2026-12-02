#include "psp_gx_tev_register_copy.h"

#include <cassert>

int main()
{
    PspGxTevRegisterCopy copy;
    copy.ColorInput(GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    copy.AlphaInput(GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    copy.ColorOutput(GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    copy.AlphaOutput(GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    assert(!copy.Resolve(1));
    copy.SetRegister(GX_TEVREG0, 0, 0, 0, 0);
    assert(copy.Resolve(1) == 0);
    assert(!copy.Resolve(2));

    copy.SetRegister(GX_TEVREG0, -12, 18, 512, 78);
    copy.SetRegister(GX_TEVREG1, 30, 30, 30, 30);
    assert(copy.Resolve(1) == 0x4eff1200u);

    copy.AlphaOutput(GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    assert(!copy.Resolve(1));
    copy.AlphaOutput(GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    copy.InvalidateRegister();
    assert(!copy.Resolve(1));
    copy.SetRegister(GX_TEVREG0, 0, 0, 0, 0);
    copy.Preset();
    assert(!copy.Resolve(1));
}
