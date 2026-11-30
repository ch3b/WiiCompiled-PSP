#include <dolphin/pad.h>
#include <pspctrl.h>

#include <algorithm>
#include <cstdlib>
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_AUTOCONFIRM)
#include "memory.h"
#include <cstdio>
extern "C" int g_gxFrameCount;
#endif

namespace {
bool initialized = false;

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_AUTOCONFIRM)
bool ConfirmGrandPrixForQa()
{
    static const bool enabled = [] {
        if (auto* marker = std::fopen("qa-auto-confirm", "rb")) {
            std::fclose(marker);
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
            std::fputs("[psp qa] confirming default Grand Prix menu selections\n", stderr);
#endif
            return true;
        }
        return false;
    }();
    static const bool confirmFirstCourse = [] {
        auto* marker = std::fopen("qa-auto-course-confirm", "rb");
        if (!marker) return false;
        std::fclose(marker);
#if defined(MKW_PSP_QA_PERF)
        std::fputs("[psp qa] course auto-confirm enabled for the default Luigi Circuit\n", stderr);
#endif
        return true;
    }();
    if (!enabled || g_gxFrameCount % 8 >= 2) return false;
    uint32_t manager, section, id;
    // Advance only the known default single-player menu route and stop before
    // race gameplay begins. QA-only builds can retain this without hot tracing.
    if (!Memory::TryRead32(0x809c1e38u, manager) || !manager ||
        !Memory::TryRead32(manager, section) || !section ||
        !Memory::TryRead32(section, id)) return false;
    const bool menuPage = id == 0x3f || id == 0x48 || id == 0x4b ||
                          (id >= 0x65 && id <= 0x6e) || (id == 0x6f && confirmFirstCourse);
    if (!menuPage) return false;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    static uint32_t lastLoggedId = UINT32_MAX;
    if (lastLoggedId != id) {
        lastLoggedId = id;
        std::fprintf(stderr, "[psp qa] auto-confirming default selection on page=%02x\n", id);
    }
#endif
    return true;
}
#endif

s8 Axis(int sample)
{
    constexpr int deadZone = 12;
    constexpr int fullScale = 80;
    const int magnitude = std::abs(sample);
    if (magnitude <= deadZone) return 0;
    const int scaled = (magnitude - deadZone) * fullScale / (127 - deadZone);
    return static_cast<s8>(std::clamp(sample < 0 ? -scaled : scaled, -fullScale, fullScale));
}
}

extern "C" BOOL PADInit()
{
    if (!initialized)
        initialized = sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG) >= 0;
    return initialized;
}

extern "C" u32 PADRead(PADStatus* status)
{
    if (!status) return 0;
    for (unsigned port = 0; port < PAD_CHANMAX; ++port) {
        status[port] = {};
        status[port].err = PAD_ERR_NO_CONTROLLER;
    }

    SceCtrlData sample{};
    if (!PADInit() || sceCtrlPeekBufferPositive(&sample, 1) <= 0) return 0;

    auto& pad = status[0];
    pad.err = PAD_ERR_NONE;
    pad.stickX = Axis(int(sample.Lx) - 128);
    pad.stickY = Axis(128 - int(sample.Ly));
    constexpr struct Mapping { unsigned source, target; } buttons[] = {
        {PSP_CTRL_LEFT, PAD_BUTTON_LEFT}, {PSP_CTRL_RIGHT, PAD_BUTTON_RIGHT},
        {PSP_CTRL_UP, PAD_BUTTON_UP}, {PSP_CTRL_DOWN, PAD_BUTTON_DOWN},
        {PSP_CTRL_CROSS, PAD_BUTTON_A}, {PSP_CTRL_CIRCLE, PAD_BUTTON_B},
        {PSP_CTRL_SQUARE, PAD_BUTTON_X}, {PSP_CTRL_TRIANGLE, PAD_BUTTON_Y},
        {PSP_CTRL_START, PAD_BUTTON_START}, {PSP_CTRL_SELECT, PAD_TRIGGER_Z},
        {PSP_CTRL_LTRIGGER, PAD_TRIGGER_L}, {PSP_CTRL_RTRIGGER, PAD_TRIGGER_R},
    };
    for (const auto& button : buttons)
        if (sample.Buttons & button.source) pad.button |= button.target;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_AUTOCONFIRM)
    if (ConfirmGrandPrixForQa()) pad.button |= PAD_BUTTON_A;
#endif
#if defined(MKW_PSP_BOOT_TRACE)
    static unsigned previousButtons = 0;
    if (pad.button != previousButtons) {
        previousButtons = pad.button;
        std::fprintf(stderr, "[psp pad] buttons=%04x\n", previousButtons);
    }
#endif
    pad.triggerL = (pad.button & PAD_TRIGGER_L) ? 255 : 0;
    pad.triggerR = (pad.button & PAD_TRIGGER_R) ? 255 : 0;
    return 0; // No rumble-capable controller ports.
}

extern "C" BOOL PADReset(u32) { return PADInit(); }
extern "C" BOOL PADRecalibrate(u32) { return PADInit(); }
extern "C" void PADControlMotor(u32, u32) {} // The PSP has no rumble motor.
