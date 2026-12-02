#include "CpuRouteResync.hh"

#include <array>
#include <cassert>
#include <cstdio>

using namespace Kinoko;

int main() {
    constexpr std::array<std::uint8_t, 4> values{0, 1, 2, 255};
    int cases = 0;
    for (std::uint8_t pending : values) {
        for (std::uint8_t latch : values) {
            for (std::uint8_t bypass : values) {
                for (bool grounded : {false, true}) {
                    Kart::Status status{};
                    if (grounded) {
                        status.setBit(Kart::eStatus::TouchingGround);
                    }
                    System::CpuRouteResyncState state{pending, latch, bypass};
                    unsigned expectedCalls = 0;
                    std::uint8_t expectedLatch = latch;
                    if (pending == 0) {
                        expectedLatch = 0;
                    } else if (latch == 0) {
                        const std::uint32_t sourceWord = grounded ? 1u << 18 : 0u;
                        const std::uint32_t rotated = (sourceWord << 14) | (sourceWord >> 18);
                        if (bypass != 0 || (rotated & 1u) == 0) {
                            expectedLatch = 1;
                            expectedCalls = 1;
                        }
                    }
                    unsigned calls = 0;
                    System::UpdateCpuRouteResync(state, status, [&] {
                        assert(state.requested == pending && state.latched == latch);
                        ++calls;
                    });
                    assert(calls == expectedCalls);
                    assert(state.requested == 0 && state.latched == expectedLatch);
                    assert(state.allowWhileGrounded == bypass);
                    System::UpdateCpuRouteResync(state, status, [&] { ++calls; });
                    assert(calls == expectedCalls && state.latched == 0);
                    ++cases;
                }
            }
        }
    }
    std::printf("%d source route resync cases matched the native status, callback and adjacent tick\n", cases);
}
