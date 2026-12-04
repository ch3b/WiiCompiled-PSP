#pragma once

#include <algorithm>

namespace ItemPickup {

class LightningVisualState {
public:
    // 807987B0 resets Effects::Player +76. The Thunder Cloud shock
    // paths 805805EC and 80580648 reset +80 before applying shrink.
    void ApplyLightning() { primary_ = 0; }
    void ApplyCloudShock() { secondary_ = 0; }

    struct Frame {
        bool strike, smallStrike, electric, smallElectric;
        unsigned strikeAge;
    };

    Frame Advance(unsigned racer, bool kartFlag, bool suppressCreation, bool retireBoth)
    {
        if (retireBoth) primary_ = secondary_ = PrimaryEnd;

        // Effects::Player::UpdateThunderEffects (8069DBA4) processes
        // both strike windows, then processes and advances each timer
        // in order through its corresponding electric-state window.
        const bool primaryEdge = primary_ == StrikeEnd;
        if (primaryEdge) secondary_ = SecondaryEnd;
        const unsigned stagger = racer % 6 + 1;
        const bool strike = primary_ >= stagger && primary_ < StrikeEnd && !suppressCreation;
        const unsigned primaryStrikeAge = strike ? primary_ - stagger : 0;
        const bool secondaryEdge = secondary_ == StrikeEnd;
        if (secondaryEdge) primary_ = PrimaryEnd;
        const bool smallStrike = secondary_ >= stagger && secondary_ < StrikeEnd && !suppressCreation;
        const unsigned secondaryStrikeAge = smallStrike ? secondary_ - stagger : 0;

        const unsigned start = racer + StrikeEnd + 1;
        const bool electric = kartFlag && !primaryEdge && secondary_ == SecondaryEnd &&
                              primary_ >= start && primary_ < PrimaryEnd && !suppressCreation;
        primary_ = std::min(primary_ + 1, PrimaryEnd);
        const bool smallElectric = kartFlag && !secondaryEdge && primary_ == PrimaryEnd &&
                                   secondary_ >= start && secondary_ < SecondaryEnd && !suppressCreation;
        secondary_ = std::min(secondary_ + 1, SecondaryEnd);
        return {strike, smallStrike, electric, smallElectric,
                strike ? primaryStrikeAge : secondaryStrikeAge};
    }

private:
    static constexpr unsigned StrikeEnd = 70, PrimaryEnd = 690, SecondaryEnd = 540;
    unsigned primary_ = PrimaryEnd, secondary_ = SecondaryEnd;
};

}
