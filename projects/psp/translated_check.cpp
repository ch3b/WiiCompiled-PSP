#include "translated_check.h"
#include "guest_flat_memory.h"
#include "pal_dol_layout.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <cstdlib>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspkernel.h>

PSP_MODULE_INFO("WiiCompiled PSP Check", PSP_MODULE_USER, 0, 1);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

extern "C" void func_8007FD40(CpuContext*);

uint32_t MemoryInline::FlatRead32(uint32_t address)
{
    const auto* bytes = GuestFlat::HostPointer(address);
    if (!bytes || address > UINT32_MAX - 3 ||
        GuestFlat::HostPointer(address + 3) != bytes + 3)
        std::abort();

    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value = (value << 8) | bytes[i];
    return value;
}

static void loadGameImage()
{
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("main.dol", "rb"), std::fclose);
    if (!file) {
        pspDebugScreenPrintf("Place your PAL main.dol next to EBOOT.PBP.\n");
        return;
    }
    if (std::fseek(file.get(), 0, SEEK_END) != 0)
        throw std::runtime_error("Cannot seek main.dol");
    const long length = std::ftell(file.get());
    if (length < 256 || length > 16 * 1024 * 1024 ||
        std::fseek(file.get(), 0, SEEK_SET) != 0)
        throw std::runtime_error("Invalid main.dol size");
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    if (std::fread(bytes.data(), 1, bytes.size(), file.get()) != bytes.size())
        throw std::runtime_error("Cannot read main.dol");
    const auto layout = PalDol::Parse(bytes.data(), bytes.size());
    if (layout.bssSize)
        std::memset(GuestFlat::HostPointer(layout.bss), 0, layout.bssSize);
    for (const auto& section : layout.sections)
        std::memcpy(GuestFlat::HostPointer(section.address), bytes.data() + section.offset, section.size);
    pspDebugScreenPrintf("Loaded %u PAL DOL sections into MEM1.\n",
                         static_cast<unsigned>(layout.sections.size()));
}

int main()
{
    pspDebugScreenInit();
    using GuestFlat::Backing;
    GuestFlat::Initialize({
        {0x00000000u, 24u * 1024 * 1024, Backing::Mem1},
        {0x80000000u, 24u * 1024 * 1024, Backing::Mem1},
        {0xc0000000u, 24u * 1024 * 1024, Backing::Mem1},
    });
    auto* guest_word = GuestFlat::HostPointer(0x80010000u);
    uint32_t word = 0x12345678u;
    unsigned failures = 0;
    for (unsigned i = 0; i < 1024; ++i) {
        word = word * 1664525u + 1013904223u;
        for (unsigned j = 0; j < 4; ++j)
            guest_word[j] = static_cast<uint8_t>(word >> (24 - 8 * j));

        for (uint32_t address : {0x10000u, 0x80010000u, 0xc0010000u}) {
            CpuContext cpu{};
            cpu.gpr[3] = address;
            func_8007FD40(&cpu);
            if (cpu.gpr[0] != word || cpu.gpr[3] != ((word >> 25) & 1u))
                ++failures;
        }
    }
    pspDebugScreenPrintf("WiiCompiled PSP runtime check\n");
    pspDebugScreenPrintf("%u / 3072 translated CPU cases passed.\n", 3072 - failures);
    try {
        loadGameImage();
    } catch (const std::exception& error) {
        pspDebugScreenPrintf("%s\n", error.what());
    }
    pspDebugScreenPrintf("Press Start to exit.\n");
    while (true) {
        SceCtrlData pad{};
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_START)
            break;
        sceDisplayWaitVblankStart();
    }
    sceKernelExitGame();
    return 0;
}
