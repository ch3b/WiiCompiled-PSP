#pragma once

#include <pspkernel.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern "C" int g_gxFrameCount;

namespace psp_menu_control_profile {
constexpr unsigned kKinds = 16;
constexpr unsigned kSlots = 256;

struct Control {
    uint32_t address;
    unsigned kind;
    unsigned visits;
    unsigned repeats;
    unsigned scenesSeen;
    unsigned lastScene;
    uint64_t micros;
    uint8_t localFields[32];
    uint8_t matrices[96];
    bool sampled;
};

struct Window {
    int firstFrame;
    unsigned scenes;
    unsigned visits[kKinds];
    uint64_t micros[kKinds];
    Control controls[kSlots];
    unsigned overflow;
    unsigned poseComparisons;
    unsigned unchangedFields;
    unsigned unchangedLocal;
    unsigned unchangedWorld;
    uint64_t poseMicros;
};

inline Window window{};
}

class PspMenuControlScope {
public:
    PspMenuControlScope(unsigned kind, uint32_t address)
        : parent_(active_), kind_(kind), address_(address) {
        auto& window = psp_menu_control_profile::window;
        if (kind == 0 && !parent_) {
            if (window.scenes == 0) window.firstFrame = g_gxFrameCount;
            ++window.scenes;
        } else if (!parent_) {
            return;
        }
        active_ = this;
        start_ = sceKernelGetSystemTimeWide();
    }

    ~PspMenuControlScope() {
        if (active_ != this) return;
        const uint64_t elapsed = sceKernelGetSystemTimeWide() - start_;
        const uint64_t exclusive = elapsed - childMicros_;
        auto& window = psp_menu_control_profile::window;
        active_ = parent_;
        if (parent_) parent_->childMicros_ += elapsed;
        ++window.visits[kind_];
        window.micros[kind_] += exclusive;
        if (kind_ == 1 || kind_ == 2 || kind_ == 8) {
            recordControl(exclusive);
        }
        if (!parent_ && window.scenes == 15) {
            char line[512];
            int used = std::snprintf(line, sizeof(line),
                                     "[menu exclusive] gx=%d..%d scenes=%u overflow=%u",
                                     window.firstFrame, g_gxFrameCount, window.scenes,
                                     window.overflow);
            for (unsigned i = 0; i < psp_menu_control_profile::kKinds; ++i) {
                if (used < 0 || static_cast<unsigned>(used) >= sizeof(line)) break;
                used += std::snprintf(line + used, sizeof(line) - used, " %u=%u:%llu",
                                      i, window.visits[i],
                                      static_cast<unsigned long long>(window.micros[i]));
            }
            if (used >= 0 && static_cast<unsigned>(used) < sizeof(line) - 1) {
                line[used++] = '\n';
                line[used] = '\0';
                std::fputs(line, stderr);
            }
            for (const unsigned kind : {1u, 2u, 8u}) {
                unsigned unique = 0, repeats = 0;
                psp_menu_control_profile::Control hottest{};
                for (const auto& control : window.controls) {
                    if (!control.visits || control.kind != kind) continue;
                    ++unique;
                    repeats += control.repeats;
                    if (control.micros > hottest.micros) hottest = control;
                }
                std::snprintf(line, sizeof(line),
                              "[menu visits] kind=%u unique=%u repeats=%u"
                              " hottest=%08x:%u:%u:%llu\n", kind, unique, repeats,
                              hottest.address, hottest.visits, hottest.scenesSeen,
                              static_cast<unsigned long long>(hottest.micros));
                std::fputs(line, stderr);
            }
            std::snprintf(line, sizeof(line),
                          "[menu pose] comparisons=%u fields=%u local=%u world=%u us=%llu\n",
                          window.poseComparisons, window.unchangedFields, window.unchangedLocal,
                          window.unchangedWorld, static_cast<unsigned long long>(window.poseMicros));
            std::fputs(line, stderr);
            std::memset(&window, 0, sizeof(window));
        }
    }

    PspMenuControlScope(const PspMenuControlScope&) = delete;
    PspMenuControlScope& operator=(const PspMenuControlScope&) = delete;

private:
    void recordControl(uint64_t exclusive) const {
        using namespace psp_menu_control_profile;
        const unsigned start = ((address_ >> 2) * 2654435761u + kind_) % kSlots;
        for (unsigned probe = 0; probe < kSlots; ++probe) {
            auto& control = window.controls[(start + probe) % kSlots];
            if (control.visits && (control.address != address_ || control.kind != kind_)) continue;
            control.address = address_;
            control.kind = kind_;
            ++control.visits;
            if (control.lastScene == window.scenes) {
                ++control.repeats;
            } else {
                control.lastScene = window.scenes;
                ++control.scenesSeen;
            }
            control.micros += exclusive;
            if (kind_ == 8) samplePane(control);
            return;
        }
        ++window.overflow;
    }

    // Snapshot only. Exact equality here measures candidate reuse and does not
    // validate draw-info, inherited state or register side effects.
    void samplePane(psp_menu_control_profile::Control& control) const {
        auto& window = psp_menu_control_profile::window;
        const uint64_t start = sceKernelGetSystemTimeWide();
        constexpr unsigned firstField = 44;
        constexpr unsigned matrixOffset = 84 - firstField;
        constexpr unsigned bytes = matrixOffset + 96;
        if (address_ <= UINT32_MAX - firstField - bytes &&
            Memory::Contains(address_ + firstField, bytes)) {
            const auto* fields = Memory::GetPointer(address_ + firstField, bytes);
            const auto* matrices = fields + matrixOffset;
            if (control.sampled) {
                ++window.poseComparisons;
                window.unchangedFields += std::memcmp(control.localFields, fields, 32) == 0;
                window.unchangedLocal += std::memcmp(control.matrices, matrices, 48) == 0;
                window.unchangedWorld += std::memcmp(control.matrices + 48, matrices + 48, 48) == 0;
            }
            std::memcpy(control.localFields, fields, 32);
            std::memcpy(control.matrices, matrices, 96);
            control.sampled = true;
        } else {
            control.sampled = false;
        }
        const uint64_t elapsed = sceKernelGetSystemTimeWide() - start;
        window.poseMicros += elapsed;
        if (parent_) parent_->childMicros_ += elapsed;
    }

    inline static PspMenuControlScope* active_;
    PspMenuControlScope* parent_;
    unsigned kind_;
    uint32_t address_;
    uint64_t start_ = 0;
    uint64_t childMicros_ = 0;
};
