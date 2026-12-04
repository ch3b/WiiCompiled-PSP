#pragma once

#include "menu-preview-camera.h"

namespace PspMenuPreview::Kinoko {
inline constexpr auto View = ConvertWiiView({0x1.0000000000000p+0f, 0x0.0p+0f, 0x0.0p+0f, -0x0.0p+0f, 0x0.0p+0f, 0x1.0000000000000p+0f, 0x0.0p+0f, -0x0.0p+0f, 0x0.0p+0f, 0x0.0p+0f, 0x1.fffffe0000000p-1f, -0x1.dffffe0000000p+3f});
inline constexpr auto Projection = ConvertWiiProjection({0x1.cf876a0000000p+0f, 0x0.0p+0f, 0x0.0p+0f, 0x0.0p+0f, 0x0.0p+0f, 0x1.3504f20000000p+1f, 0x0.0p+0f, 0x0.0p+0f, 0x0.0p+0f, 0x0.0p+0f, -0x1.a378ec0000000p-14f, -0x1.00068e0000000p+0f, 0x0.0p+0f, 0x0.0p+0f, -0x1.0000000000000p+0f, 0x0.0p+0f});
inline constexpr float Scale = 0.14f;
inline constexpr float Y = -5.1f;
inline constexpr float FramesPerTick = 0.4f;
} // namespace PspMenuPreview::Kinoko
