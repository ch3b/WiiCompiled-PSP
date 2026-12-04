#pragma once

#include <cstdint>
#include <pspgu.h>

namespace PspMenuPreview {
struct VehicleGuTarget {
    static constexpr unsigned ReflectionRows = 64;
    uintptr_t colorOffset, depthOffset, reflectionOffset, scratchDepthOffset;
    unsigned stride, width, height;

    void BeginScratch(unsigned y, unsigned rows, bool stencil) const
    {
        sceGuDrawBufferList(GU_PSM_8888, reinterpret_cast<void*>(reflectionOffset), stride);
        sceGuDepthBuffer(reinterpret_cast<void*>(scratchDepthOffset), stride);
        sceGuOffset(2048 - width / 2, 2048 - height / 2 + y);
        sceGuScissor(0, 0, width, rows);
        sceGuDisable(GU_STENCIL_TEST);
        sceGuDisable(GU_BLEND);
        sceGuClearColor(0);
        sceGuClearStencil(0);
        sceGuClearDepth(0);
        sceGuDepthMask(GU_FALSE);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        if (stencil) {
            RestoreStencil();
            sceGuEnable(GU_STENCIL_TEST);
        }
    }

    void BeginMask(unsigned y, unsigned rows) const
    {
        // Each render surface owns its depth. Mark samples visible in the
        // model surface before compositing the matching scratch stripe.
        sceGuDrawBufferList(GU_PSM_8888, reinterpret_cast<void*>(colorOffset), stride);
        sceGuDepthBuffer(reinterpret_cast<void*>(depthOffset), stride);
        sceGuOffset(2048 - width / 2, 2048 - height / 2);
        sceGuScissor(0, y, width, y + rows);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_EQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuEnable(GU_STENCIL_TEST);
        sceGuStencilFunc(GU_ALWAYS, 254, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
        sceGuPixelMask(0x00ffffff);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_TEXTURE_2D);
    }

    void BeginComposite() const
    {
        // Restore the opaque stencil value as the composite is written.
        sceGuPixelMask(0);
        sceGuDisable(GU_DEPTH_TEST);
        sceGuStencilFunc(GU_EQUAL, 254, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_INCR);
        sceGuEnable(GU_BLEND);
    }

    void EndComposite() const
    {
        sceGuScissor(0, 0, width, height);
        RestoreStencil();
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
    }

private:
    static void RestoreStencil()
    {
        sceGuStencilFunc(GU_ALWAYS, 255, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
    }
};
} // namespace PspMenuPreview
