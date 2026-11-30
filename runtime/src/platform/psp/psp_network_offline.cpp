#include "hle/net/network.h"

// An offline PSP session exposes no IOS network device handles.
extern "C" int32_t Network_HLE_OpenDevice(const char*, uint32_t) { return 0; }
extern "C" bool Network_HLE_IsFd(uint32_t) { return false; }
extern "C" int32_t Network_HLE_Close(uint32_t) { return -4; }
extern "C" int32_t Network_HLE_Ioctl(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return -4;
}
extern "C" int32_t Network_HLE_Ioctlv(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return -4;
}
NetworkDeferredContract::StartOutcome Network_HLE_StartIoctlSync(
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return NetworkDeferredContract::StartOutcome::NotApplicable();
}
NetworkDeferredContract::StartOutcome Network_HLE_StartIoctlvSync(
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    return NetworkDeferredContract::StartOutcome::NotApplicable();
}
bool Network_HLE_TakeSyncResult(uint64_t, int32_t*) { return false; }
bool Network_HLE_ProcessCompletions(CpuContext*) { return false; }

#include "discord_presence.h"
#include "hle/bluetooth_hle.h"

int32_t Bluetooth_HLE_OpenDevice(const char*) { return 0; }
bool Bluetooth_HLE_IsFd(uint32_t) { return false; }
int32_t Bluetooth_HLE_Close(uint32_t) { return -4; }
int32_t Bluetooth_HLE_Ioctlv(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return -4; }
bool Bluetooth_HLE_ProcessCompletions(CpuContext*) { return false; }

namespace DiscordPresence {
void SetClient(const std::string&) {}
void SetActivity(Activity) {}
void Reset() {}
}
