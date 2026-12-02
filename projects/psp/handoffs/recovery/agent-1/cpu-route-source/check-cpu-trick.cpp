#include "CpuTrickAction.hh"

#include <cstdio>

using namespace Kinoko::System;

static bool check(unsigned setup, unsigned inputs) {
    CpuTrickAction action;
    Trick actual = Trick::Left;
    if (setup != 0) {
        action.update({true, true, true, false, false}, actual);
        if (setup == 2) action.reset();
    }
    actual = Trick::Left;
    const bool active = inputs & 1;
    const bool pointValid = inputs & 2;
    const bool routeRequests = inputs & 4;
    const bool suppressUp = inputs & 8;
    const bool pointDown = inputs & 16;
    unsigned sourceOutput = 3;
    unsigned sourceLatch = setup == 1;
    if (!active) goto end;
    if (!pointValid || !routeRequests || suppressUp) goto checkDown;
    sourceLatch = 1;
checkDown:
    if (!pointDown) goto checkUp;
    sourceLatch = 0;
    sourceOutput = 2;
checkUp:
    if (!sourceLatch) goto end;
    sourceOutput = 1;
end:
    action.update({active, pointValid, routeRequests, suppressUp, pointDown}, actual);
    if (unsigned(actual) != sourceOutput) return false;
    // Check the previous latch even if the supplied checks suppressed packet output.
    actual = Trick::None;
    action.update({true, false, false, false, false}, actual);
    return unsigned(actual) == sourceLatch;
}

int main() {
    for (unsigned setup = 0; setup < 3; ++setup) {
        for (unsigned inputs = 0; inputs < 32; ++inputs) {
            if (!check(setup, inputs)) return 1;
        }
    }
    std::puts("96 start/held/reset trick cases match the supplied transition order");
}
