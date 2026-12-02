#include <pspdebug.h>
#include <pspkernel.h>
#include <psppower.h>

#include <atomic>
#include <cstdio>
#include <string_view>

#if MKW_PSP_QA_DIRECT_COURSE
#include <cerrno>
#include "qa-direct-course.h"
#endif

PSP_MODULE_INFO(WiiCompiledDrive, PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);

extern "C" int PspMenuBoot();

namespace {
std::atomic<bool> homeExitRequested{false};

int Exit(int, int, void*)
{
    // Let the game thread finish the current frame and release its resources.
    homeExitRequested.store(true, std::memory_order_relaxed);
    return 0;
}

int WaitForExit(SceSize, void*)
{
    const auto callback = sceKernelCreateCallback("Exit", Exit, nullptr);
    if (callback < 0) return callback;
    const auto registered = sceKernelRegisterExitCallback(callback);
    if (registered >= 0) sceKernelSleepThreadCB();
    sceKernelDeleteCallback(callback);
    return registered;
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

bool PspHomeExitRequested()
{
    return homeExitRequested.load(std::memory_order_relaxed);
}

int main(int argc, char* argv[])
{
    // PSPLINK ldstart supplies the full module path as argv[0].
    const bool hostLaunch = argc > 0 && argv[0] && std::string_view(argv[0]).starts_with("host0:");
    const auto thread = sceKernelCreateThread("Exit callback", WaitForExit, 0x11,
                                               4096, PSP_THREAD_ATTR_USER, nullptr);
    const bool callbackStarted = thread >= 0 && sceKernelStartThread(thread, 0, nullptr) >= 0;
    scePowerSetClockFrequency(333, 333, 166);
#if MKW_PSP_KINOKO
    const bool physicsLogOpen = std::freopen("luigi-physics.log", "w", stdout);
    if (physicsLogOpen) std::setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
#if MKW_PSP_QA_DIRECT_COURSE
    const int result = Boot();
#else
    const int result = PspMenuBoot();
#endif
    if (callbackStarted) {
        sceKernelWakeupThread(thread);
        sceKernelWaitThreadEnd(thread, nullptr);
    }
    if (thread >= 0) sceKernelDeleteThread(thread);
#if MKW_PSP_KINOKO
    if (physicsLogOpen) std::fclose(stdout);
#endif
    if (PspHomeExitRequested()) {
        if (auto* log = std::fopen("home-exit.log", "a")) {
            std::fputs(hostLaunch ? "HOME cleaned up; unloading host module\n"
                                 : "HOME cleaned up; returning to launcher\n", log);
            std::fclose(log);
        }
    }
    if (hostLaunch) {
        pspDebugScreenInit();
        pspDebugScreenSetTextColor(0xffffffff);
        pspDebugScreenPrintf("WiiCompiled PSP\n\nGame closed. PSPLINK is ready.\n");
        // PSPLINK hooks ExitGame and resets its whole session. Unload this module alone.
        const auto unloaded = sceKernelStopUnloadSelfModule(0, nullptr, nullptr, nullptr);
        if (unloaded < 0) {
            if (auto* log = std::fopen("home-exit.log", "a")) {
                std::fprintf(log, "Host module unload returned 0x%08x\n", unsigned(unloaded));
                std::fclose(log);
            }
        }
        // Returning through the SDK startup code can call ExitGame again.
        sceKernelExitDeleteThread(result);
        return result;
    }
    sceKernelExitGame();
    return result;
}
