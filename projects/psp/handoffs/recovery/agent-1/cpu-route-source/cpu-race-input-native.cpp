#include "CpuRaceInput.hh"

bool ApplySourceCpuInput(Kinoko::System::KPadHostController &pad, Kinoko::u16 buttons,
        Kinoko::f32 steering, Kinoko::u8 rawY, Kinoko::System::Trick trick) {
    return Kinoko::System::SubmitCpuRaceInput(pad, buttons, steering, rawY, trick);
}
