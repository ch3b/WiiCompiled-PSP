#pragma once
#include <cstdint>

void PspPresentXfb(uint32_t address, uint32_t width, uint32_t height);

// Show a short message on the current scanout during synchronous menu loads.
void PspShowLoadingMessage(const char* message);

// The licence and Grand Prix screens hand their display-only XFB straight to VI.
bool PspCanPresentMenuFrame(uint32_t width, uint32_t height);
void PspStageMenuFrame(uint32_t address, const uint32_t* pixels, unsigned width, unsigned height);
