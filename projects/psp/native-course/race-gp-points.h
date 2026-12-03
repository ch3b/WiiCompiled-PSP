#pragma once

// RacedataScenario::UpdatePoints (8052E950), table at 80890030.
[[nodiscard]] constexpr unsigned GrandPrixPoints(unsigned racers, unsigned place)
{
    constexpr unsigned points[12][12] = {
        {15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {15, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {15, 8, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {15, 9, 4, 1, 0, 0, 0, 0, 0, 0, 0, 0},
        {15, 9, 5, 2, 1, 0, 0, 0, 0, 0, 0, 0},
        {15, 10, 6, 3, 1, 0, 0, 0, 0, 0, 0, 0},
        {15, 10, 7, 5, 3, 1, 0, 0, 0, 0, 0, 0},
        {15, 11, 8, 6, 4, 2, 1, 0, 0, 0, 0, 0},
        {15, 11, 8, 6, 4, 3, 2, 1, 0, 0, 0, 0},
        {15, 12, 10, 8, 6, 4, 3, 2, 1, 0, 0, 0},
        {15, 12, 10, 8, 6, 5, 4, 3, 2, 1, 0, 0},
        {15, 12, 10, 8, 7, 6, 5, 4, 3, 2, 1, 0}
    };
    return racers >= 1 && racers <= 12 && place >= 1 && place <= racers ? points[racers - 1][place - 1] : 0;
}
