#include <dolphin/pad.h>
#include <pspctrl.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_AUTOCONFIRM)
#include "memory.h"
#include <cstdio>
extern "C" int g_gxFrameCount;
#endif

namespace {
bool initialized = false;

#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_AUTOCONFIRM)
u16 ReadGrandPrixButtonsForQa()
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
    if (!enabled) return 0;
#if defined(MKW_PSP_QA_PERF)
    static const bool navigate = [] {
        auto* file = std::fopen("qa-navigate-class", "rb");
        if (!file) return false;
        std::fclose(file);
        return true;
    }();
    static const bool continueAfterClass = [] {
        auto* file = std::fopen("qa-continue-after-class", "rb");
        if (!file) return false;
        std::fclose(file);
        return true;
    }();
    if (!navigate && g_gxFrameCount % 8 >= 2) return 0;
#else
    if (g_gxFrameCount % 8 >= 2) return 0;
#endif
    uint32_t manager, section, id;
    // Advance only the known default single-player menu route and stop before
    // race gameplay begins. QA-only builds can retain this without hot tracing.
    if (!Memory::TryRead32(0x809c1e38u, manager) || !manager ||
        !Memory::TryRead32(manager, section) || !section ||
        !Memory::TryRead32(section, id)) return 0;
#if defined(MKW_PSP_QA_PERF)
    static const unsigned holdSection = [] {
        unsigned sectionId = 0;
        if (auto* file = std::fopen("qa-hold-section", "rb")) {
            if (std::fscanf(file, "%x", &sectionId) != 1) sectionId = 0;
            std::fclose(file);
        }
        return sectionId;
    }();
    if (holdSection && id == holdSection) {
        static int enteredAt = -1;
        if (enteredAt < 0) {
            std::fprintf(stderr, "[psp qa] holding active section %02x at GX frame %d\n",
                         id, g_gxFrameCount);
            enteredAt = g_gxFrameCount;
        }
        if (navigate && id == 0x48) {
            const int elapsed = g_gxFrameCount - enteredAt;
            static unsigned nextStep = 0;
            constexpr struct Step { int frame; u16 buttons; } steps[] = {
                {96, PAD_BUTTON_DOWN}, {144, PAD_BUTTON_DOWN},
                {192, PAD_BUTTON_UP}, {240, PAD_BUTTON_UP},
                {288, PAD_BUTTON_B},
            }, route[] = {
                {96, PAD_BUTTON_DOWN}, {144, PAD_BUTTON_DOWN},
                {192, PAD_BUTTON_UP}, {240, PAD_BUTTON_UP},
                {288, PAD_BUTTON_A}, {384, PAD_BUTTON_A},
                {480, PAD_BUTTON_A}, {576, PAD_BUTTON_A},
            };
            const auto* replay = continueAfterClass ? route : steps;
            const size_t replaySize = continueAfterClass ? std::size(route) : std::size(steps);
            if (nextStep < replaySize) {
                const auto& step = replay[nextStep];
                if (elapsed >= step.frame && elapsed < step.frame + 2) {
                    static int lastReportedFrame = -1;
                    if (lastReportedFrame != step.frame) {
                        std::fprintf(stderr, "[psp qa] class input %04x at GX frame %d\n",
                                     step.buttons, g_gxFrameCount);
                        lastReportedFrame = step.frame;
                    }
                    return step.buttons;
                }
                if (elapsed >= step.frame + 2) ++nextStep;
            }
        }
        return 0;
    }
#endif
    if (g_gxFrameCount % 8 >= 2) return 0;
    const bool menuPage = id == 0x3f || id == 0x48 || id == 0x4b ||
                          (id >= 0x65 && id <= 0x6e) || (id == 0x6f && confirmFirstCourse);
    if (!menuPage) return 0;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
    static uint32_t lastLoggedId = UINT32_MAX;
    if (lastLoggedId != id) {
        lastLoggedId = id;
        std::fprintf(stderr, "[psp qa] auto-confirming default selection on page=%02x\n", id);
    }
#endif
    return PAD_BUTTON_A;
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
    pad.button |= ReadGrandPrixButtonsForQa();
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
