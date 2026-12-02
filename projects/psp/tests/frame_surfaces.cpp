#include "psp_frame_surfaces.h"

using namespace PspFrameSurfaces;
constexpr uintptr_t Vram = 0x04000000u;
constexpr uintptr_t Surface = 512u * 272u * 4u;

static_assert(Index(Vram, Vram, Surface) == 0);
static_assert(Index(Vram + Surface + 128, 0x44000000u, Surface) == 1);
static_assert(Index(Vram + 2 * Surface, Vram, Surface) == 2);
static_assert(Index(Vram + 3 * Surface, Vram, Surface) == None);
static_assert(Index(0, Vram, Surface) == None);

static_assert(Acquire(2, None, None, None) == 2);
static_assert(Acquire(0, 0, 1, None) == 2);
static_assert(Acquire(0, 0, 0, 2) == 1);
static_assert(Acquire(2, 2, None, 0) == 1);
static_assert(Acquire(0, 0, 1, 2) == None);

int main() {}
