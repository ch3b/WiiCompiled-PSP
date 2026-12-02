#pragma once

#include <pspctrl.h>

class PspButtonEdges {
public:
    void Reset()
    {
        held_ = pending_ = 0;
        primed_ = false;
        unsigned discarded;
        SceCtrlData pad{};
        Poll(pad, discarded);
        pending_ = 0;
    }

    bool Poll(SceCtrlData& pad, unsigned& pressed, bool useLatch = true)
    {
        // Drain before peeking. A press between the calls can appear in
        // both reads, but the next latch is masked by the held snapshot.
        SceCtrlLatch latch{};
        if (useLatch && sceCtrlReadLatch(&latch) > 0) pending_ |= latch.uiMake;
        pressed = 0;
        if (sceCtrlPeekBufferPositive(&pad, 1) != 1) return false;
        if (primed_) pressed = (pad.Buttons | pending_) & ~held_;
        held_ = pad.Buttons;
        pending_ = 0;
        primed_ = true;
        return true;
    }

private:
    unsigned held_ = 0, pending_ = 0;
    bool primed_ = false;
};
