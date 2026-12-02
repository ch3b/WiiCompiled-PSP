#include <pspkernel.h>
#include <psppower.h>
#if MKW_PSP_KINOKO
#include <cstdio>
#endif

PSP_MODULE_INFO(WiiCompiledDrive, PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);

extern "C" int PspMenuBoot();

namespace {
int Exit(int, int, void*)
{
    sceKernelExitGame();
    return 0;
}

int WaitForExit(SceSize, void*)
{
    const auto callback = sceKernelCreateCallback("Exit", Exit, nullptr);
    if (callback < 0) return callback;
    sceKernelRegisterExitCallback(callback);
    sceKernelSleepThreadCB();
    return 0;
}
}

int main()
{
    const auto thread = sceKernelCreateThread("Exit callback", WaitForExit, 0x11,
                                               4096, PSP_THREAD_ATTR_USER, nullptr);
    if (thread >= 0) sceKernelStartThread(thread, 0, nullptr);
    scePowerSetClockFrequency(333, 333, 166);
#if MKW_PSP_KINOKO
    if (std::freopen("luigi-physics.log", "w", stdout)) {
        std::setvbuf(stdout, nullptr, _IOLBF, 0);
    }
#endif
    const int result = PspMenuBoot();
    sceKernelExitGame();
    return result;
}
