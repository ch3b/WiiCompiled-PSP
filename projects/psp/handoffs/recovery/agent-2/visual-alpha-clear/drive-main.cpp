#include <pspkernel.h>
#include <psppower.h>
#if MKW_PSP_KINOKO
#include <cstdio>
#endif
#if MKW_PSP_QA_DIRECT_COURSE
#include <cerrno>
#include "qa-direct-course.h"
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

#if MKW_PSP_QA_DIRECT_COURSE
int Boot()
{
    auto* file = std::fopen("qa-direct-course.txt", "rb");
    if (!file) {
        if (errno == ENOENT) return PspMenuBoot();
        std::puts("qa-direct-course request-open-failed");
        return 1;
    }
    char text[64];
    const auto size = std::fread(text, 1, sizeof(text), file);
    const bool complete = size < sizeof(text) && std::feof(file) && !std::ferror(file);
    std::fclose(file);
    PspDirectCourseQa::Selection selection;
    if (!complete || !PspDirectCourseQa::Parse({text, size}, selection)) {
        std::puts("qa-direct-course invalid-request");
        return 1;
    }
    std::printf("qa-direct-course id=%u driver=%u vehicle=%u\n",
                selection.course, selection.race.driver, selection.race.vehicle);
    if (PspDirectCourseQa::Run(selection)) return 0;
    std::puts("qa-direct-course load-failed");
    return 1;
}
#endif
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
#if MKW_PSP_QA_DIRECT_COURSE
    const int result = Boot();
#else
    const int result = PspMenuBoot();
#endif
    sceKernelExitGame();
    return result;
}
