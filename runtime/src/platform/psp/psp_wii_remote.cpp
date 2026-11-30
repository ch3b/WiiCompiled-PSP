#include "wii_remote_input.h"

namespace WiiRemoteInput {
// The PSP's built-in controls are presented through PAD, the GameCube port.
Kind EffectiveKind(uint32_t) { return Kind::NotWii; }
bool IsRemoteChannel(uint32_t) { return false; }
bool ReadKpadSample(uint32_t, KpadSample&) { return false; }
void Poll() {}
}
