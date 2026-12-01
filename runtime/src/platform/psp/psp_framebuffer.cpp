#include "psp_menu_timing.h"
#include "psp_framebuffer.h"
#include "psp_gx_target.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <pspdisplay.h>
#include <pspdebug.h>
#include <pspge.h>
#if defined(MKW_PSP_QA_PERF)
#include <pspgu.h>
#endif

#if defined(MKW_PSP_BOOT_SAMPLER)
extern "C" void PspFlushBootEpilogue() noexcept;
#endif
#if defined(MKW_PSP_QA_PERF)
extern "C" int g_gxFrameCount;
#endif

namespace {
constexpr unsigned kWidth = 480, kHeight = 272, kStride = 512;
int displayedPage = -1;
struct NativeMenuFrame {
    uint32_t address;
    const uint32_t* pixels;
    unsigned width, height;
};
NativeMenuFrame pendingMenuFrame{};

#if defined(MKW_PSP_QA_PERF)
bool TryMappedMenuScanout(const NativeMenuFrame& native, uint32_t* target)
{
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-menu-scanout-map", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    if (!enabled) return false;

    struct Map {
        unsigned width = 0, height = 0;
        std::array<uint16_t, kWidth> columns{};
        std::array<uint16_t, kHeight> rows{};
    };
    static Map map;
    if (map.width != native.width || map.height != native.height) {
        for (unsigned x = 0; x < kWidth; ++x)
            map.columns[x] = x * native.width / kWidth;
        for (unsigned y = 0; y < kHeight; ++y)
            map.rows[y] = y * native.height / kHeight;
        map.width = native.width;
        map.height = native.height;
    }
    for (unsigned y = 0; y < kHeight; ++y) {
        const auto* row = native.pixels + map.rows[y] * kStride;
        auto* output = target + y * kStride;
        if (native.width == kWidth) {
            std::memcpy(output, row, kWidth * sizeof(*output));
        } else {
#pragma GCC unroll 8
            for (unsigned x = 0; x < kWidth; ++x)
                output[x] = row[map.columns[x]];
        }
    }
    return true;
}

bool TryGeMenuScanout(const NativeMenuFrame& native, uint32_t* target)
{
    static const bool enabled = [] {
        auto* marker = std::fopen("qa-ge-menu-scanout", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    const auto source = reinterpret_cast<uintptr_t>(native.pixels);
    if (!enabled || native.width != kWidth || native.height != kHeight || (source & 15))
        return false;

    // CopyDisplay already completed the preceding GX list before staging
    // a native menu frame. The two endpoints are distinct eDRAM pages.
    auto* src = reinterpret_cast<void*>(source & ~uintptr_t{0x40000000u});
    auto* dst = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(target) & ~uintptr_t{0x40000000u});
    alignas(16) static uint32_t commands[64];
    PSP_TIME_SCOPE(geScanout);
    if (sceGuStart(GU_DIRECT, commands) < 0) return false;
    sceGuCopyImage(GU_PSM_8888, 0, 0, kWidth, kHeight, kStride, src, 0, 0, kStride, dst);
    sceGuFinish();
    return sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE) >= 0;
}
#endif


#if defined(MKW_PSP_BOOT_SAMPLER)
void TraceScanout(const char* phase, uint32_t address, uint32_t width, uint32_t height, int result)
{
    if (auto* log = std::fopen("wiicompiled-boot.log", "a")) {
        std::fprintf(log, "scanout %s xfb=%08x size=%ux%u result=%d\n",
                     phase, address, width, height, result);
        std::fclose(log);
    }
}
#endif

uint32_t Pixel(uint8_t luma, int red, int green, int blue)
{
    const int y = 298 * std::max(0, int(luma) - 16) + 128;
    const auto clamp = [](int channel) { return uint32_t(std::clamp(channel / 256, 0, 255)); };
    return 0xff000000u | (clamp(y + blue) << 16) |
           (clamp(y + green) << 8) | clamp(y + red);
}
}

void PspShowLoadingMessage(const char* message)
{
    if (displayedPage < 0) return;
    // The SDK font writes to the displayed PSP page without modifying Wii
    // memory. The next game frame naturally replaces the message.
    pspDebugScreenSetOffset(displayedPage * kStride * kHeight * sizeof(uint32_t));
    pspDebugScreenSetBackColor(0xff181818);
    pspDebugScreenEnableBackColor(1);
    for (unsigned x = 0; *message && x + 8 <= kWidth; x += 8)
        pspDebugScreenPutChar(x, kHeight - 8, 0xffffffff, *message++);
    pspDebugScreenSetOffset(0);
    pspDebugScreenSetBackColor(0);
}

void PspStageMenuFrame(uint32_t address, const uint32_t* pixels, unsigned width, unsigned height)
{
    pendingMenuFrame = {address, pixels, width, height};
}

void PspPresentXfb(uint32_t address, uint32_t width, uint32_t height)
{
#if defined(MKW_PSP_BOOT_SAMPLER)
    static unsigned blackAttempts = 0, frameAttempts = 0;
    const bool trace = address ? frameAttempts++ < 3 : blackAttempts++ < 3;
    if (trace) TraceScanout("requested", address, width, height, 0);
#endif
    const auto native = pendingMenuFrame;
    pendingMenuFrame = {};
    const bool nativeMenu = address && native.pixels && native.address == address;
    const uint8_t* xfb = nullptr;
    // Wii XFB rows are 16-pixel aligned and store two Y samples per U/V pair.
    if (address && !nativeMenu) {
        if (!width || !height || width > 720 || height > 576) return;
        const unsigned pitch = ((width + 15) & ~15u) * 2;
        if (!Memory::Contains(address, pitch * height)) return;
        xfb = Memory::GetPointer(address, pitch * height);
    }

    static bool showingBlack = false;
    if (!address && showingBlack) return;

    static bool initialized = false;
    if (!initialized) {
        const int mode = sceDisplaySetMode(0, kWidth, kHeight);
#if defined(MKW_PSP_BOOT_SAMPLER)
        if (trace) TraceScanout("display mode", address, width, height, mode);
#endif
        if (mode < 0) return;
        initialized = true;
    }
    static unsigned buffer = 0;
    auto* vram = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u);
#if defined(MKW_PSP_QA_PERF)
    static const bool asyncFlip = [] {
        auto* marker = std::fopen("qa-async-flip", "rb");
        if (!marker) return false;
        std::fclose(marker);
        return true;
    }();
    static int pendingPage = -1;
    static bool pendingFresh = false;
    if (pendingPage >= 0) {
        const auto latched = [&] {
            void* pixels = nullptr;
            int stride = 0, format = 0;
            if (sceDisplayGetFrameBuf(&pixels, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE) < 0)
                return false;
            const auto expected = vram + pendingPage * kStride * kHeight;
            return ((reinterpret_cast<uintptr_t>(pixels) ^ reinterpret_cast<uintptr_t>(expected))
                    & 0x1fffffffu) == 0;
        };
        if (!latched()) {
            PSP_TIME_SCOPE(vblankWait);
            if (sceDisplayWaitVblankStart() < 0 || !latched()) return;
        }
        displayedPage = pendingPage;
        pendingPage = -1;
        if (pendingFresh) PspMenuTiming::Presented();
    }
#endif
    auto* target = vram + buffer * kStride * kHeight;
    const unsigned pitch = ((width + 15) & ~15u) * 2;
    {
        PSP_TIME_SCOPE(scanout);
        bool copiedNative = false;
#if defined(MKW_PSP_QA_PERF)
        if (nativeMenu) copiedNative = TryGeMenuScanout(native, target) ||
            TryMappedMenuScanout(native, target);
#endif
        if (nativeMenu && !copiedNative) {
            std::array<unsigned, kWidth> columns;
            for (unsigned x = 0; x < kWidth; ++x) columns[x] = x * native.width / kWidth;
            for (unsigned y = 0; y < kHeight; ++y) {
                const auto* row = native.pixels + (y * native.height / kHeight) * kStride;
                auto* out = target + y * kStride;
                if (native.width == kWidth) std::memcpy(out, row, kWidth * sizeof(*out));
                else for (unsigned x = 0; x < kWidth; ++x) out[x] = row[columns[x]];
            }
        } else if (!nativeMenu) {
            std::array<unsigned, kWidth> sourceColumns;
            for (unsigned x = 0; x < kWidth; ++x)
                sourceColumns[x] = x * width / kWidth;
            const uint8_t* previousRow = nullptr;
            for (unsigned y = 0; y < kHeight; ++y) {
                auto* output = target + y * kStride;
                if (!xfb) {
                    std::fill_n(output, kWidth, 0xff000000u);
                    continue;
                }
                const auto* row = xfb + (y * height / kHeight) * pitch;
                if (previousRow && (row == previousRow || std::memcmp(row, previousRow, ((width + 1) & ~1u) * 2) == 0)) {
                    std::memcpy(output, output - kStride, kWidth * sizeof(*output));
                    continue;
                }
                previousRow = row;
                unsigned previousPair = kWidth * 2;
                int red = 0, green = 0, blue = 0;
                for (unsigned x = 0; x < kWidth; ++x) {
                    const unsigned sx = sourceColumns[x];
                    const unsigned pair = sx & ~1u;
                    if (pair != previousPair) {
                        const int u = int(row[pair * 2 + 1]) - 128;
                        const int v = int(row[pair * 2 + 3]) - 128;
                        red = 409 * v;
                        green = -100 * u - 208 * v;
                        blue = 516 * u;
                        previousPair = pair;
                    }
                    output[x] = Pixel(row[sx * 2], red, green, blue);
                }
            }
        }
#if defined(MKW_PSP_BOOT_SAMPLER)
    if (trace) TraceScanout(nativeMenu ? "native menu" : "converted", address, width, height, 0);
#endif
    }
    const int result = sceDisplaySetFrameBuf(target, kStride, PSP_DISPLAY_PIXEL_FORMAT_8888,
                                             PSP_DISPLAY_SETBUF_NEXTFRAME);
#if defined(MKW_PSP_QA_PERF)
    if (address && PspGx::ShouldTraceRaceFrame()) {
        unsigned colored = 0;
        unsigned peak = 0;
        for (unsigned y = 4; y < kHeight; y += 8) {
            for (unsigned x = 4; x < kWidth; x += 8) {
                const auto rgb = target[y * kStride + x];
                const unsigned brightness = std::max({rgb & 255u, (rgb >> 8) & 255u,
                                                      (rgb >> 16) & 255u});
                colored += brightness != 0;
                peak = std::max(peak, brightness);
            }
        }
        char line[144];
        std::snprintf(line, sizeof(line),
                      "[psp race scanout] frame=%d xfb=%08x color_samples=%u peak=%u result=%d\n",
                      g_gxFrameCount, address, colored, peak, result);
        std::fputs(line, stderr);
    }
#endif
#if defined(MKW_PSP_BOOT_TRACE)
    static unsigned submissions = 0;
    if (++submissions <= 3 || submissions % 30 == 0 || result < 0) {
        uint32_t sampledColor = 0;
        for (unsigned y = 0; y < kHeight; y += 8)
            for (unsigned x = 0; x < kWidth; x += 8)
                sampledColor |= target[y * kStride + x] & 0xffffffu;
        std::fprintf(stderr, "[psp scanout] submission=%u rgb=%06x xfb=%08x size=%ux%u result=%d\n",
                     submissions, sampledColor, address, width, height, result);
    }
#endif
#if defined(MKW_PSP_BOOT_SAMPLER)
    if (trace) TraceScanout("submitted", address, width, height, result);
#endif
    if (result >= 0) {
#if defined(MKW_PSP_BOOT_SAMPLER)
        static bool firstFramePending = true;
        if (address && firstFramePending) {
            firstFramePending = false;
            PspFlushBootEpilogue();
        }
#endif
#if defined(MKW_PSP_QA_PERF)
        if (asyncFlip) {
            pendingPage = buffer;
            pendingFresh = address != 0;
            buffer ^= 1;
            showingBlack = !address;
            return;
        }
#endif
        {
            PSP_TIME_SCOPE(vblankWait);
            sceDisplayWaitVblankStart();
        }
#if defined(MKW_PSP_BOOT_SAMPLER)
        if (trace) TraceScanout("vblank returned", address, width, height, 0);
#endif
        displayedPage = buffer;
#if defined(MKW_PSP_BOOT_TRACE) || defined(MKW_PSP_QA_PERF)
        if (address) PspMenuTiming::Presented();
#endif
        buffer ^= 1;
        showingBlack = !address;
    }
}
