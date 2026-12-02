#include "race-exhaust-control.h"
#include "guest_abi/guest_abi.h"

#include <cassert>
#include <iostream>
#include <random>

extern "C" void func_8069BAF8(CpuContext*);

namespace {
using RaceFx::ExhaustInputs;
using namespace MemoryInline;
constexpr std::uint32_t Actor = 0x2000, RaceInfo = 0x3000, RaceTimer = 0x4000;
constexpr std::uint32_t KartLink = 0x6000, Kart = 0x6100, Status = 0x6200;
constexpr std::uint32_t EffectVtable = 0x7000;

void CheckSource(const ExhaustInputs& in, unsigned sequence)
{
    FlatWriteRam32(0x809bd728, RaceInfo);
    FlatWriteRam32(0x809bd730, RaceTimer);
    FlatWriteRam32(RaceInfo+2928, in.stage);
    FlatWriteRam32(RaceInfo+2932, in.nextStage);
    FlatWriteRam32(RaceTimer+32, uint32_t(240 - in.countdownRemaining));

    FlatWriteRam32(Actor+280, KartLink);
    FlatWriteRam32(KartLink, Kart);
    FlatWriteRam32(Kart+4, Status);
    FlatWriteRam32(Status+4, in.accelerateStart ? 0x100u : 0);

    FlatWrite16(Actor+26, in.suppressionDuration);
    FlatWriteRam32(Actor+28, in.suppressionElapsed);
    FlatWriteRam32(Actor+304, in.updatesSinceActivation);
    FlatWrite16(Actor+2768, in.emissionControl);
    FlatWrite8(Actor+44, in.countdownGate);
    FlatWrite8(Actor+270, in.priorAccelerationPulse);
    FlatWrite8(Actor+185, in.inAction);
    FlatWrite8(Actor+187, in.effectSuppress187);
    FlatWrite8(Actor+188, in.thunderActive);
    FlatWrite8(Actor+1940, in.effectSuppress1940);
    FlatWrite8(Actor+342, in.extraSuppress342);
    FlatWrite8(Actor+12, in.extraSuppress12);

    for (unsigned i=0; i<4; ++i) {
        const auto continuous = Oracle::EmitterBase + i * Oracle::EmitterStride;
        const auto pulse = Oracle::EmitterBase + (i+4)*Oracle::EmitterStride;
        const auto bit = 1u << i;
        FlatWriteRam32(Actor+728+4*i, (in.allocatedContinuous & bit) ? continuous : 0);
        FlatWriteRam32(Actor+744+4*i, (in.allocatedPulse & bit) ? pulse : 0);
        FlatWriteRam32(continuous, EffectVtable);
        FlatWriteRam32(pulse, EffectVtable);
        FlatWrite8(Actor+2120+i, bool(in.activeSockets & bit));
        FlatWrite8(Actor+2413+i, bool(in.suppressedPulseSockets & bit));
    }

    Oracle::createPulse = Oracle::killContinuous = 0;
    Oracle::updateContinuous = false;
    CpuContext cpu{};
    cpu.gpr[1] = 0x8000;
    cpu.gpr[3] = Actor;
    func_8069BAF8(&cpu);

    const auto result = RaceFx::SelectExhaustCommands(in);
    const bool same = result.countdownSuppressed == bool(FlatRead8(Actor+58)) &&
        result.durationSuppressed == bool(FlatRead8(Actor+59)) &&
        result.accelerationPulse == bool(FlatRead8(Actor+270)) &&
        result.updateContinuous == Oracle::updateContinuous &&
        result.createPulse == Oracle::createPulse && result.killContinuous == Oracle::killContinuous;
    if (!same) {
        std::cerr << "Mismatch " << sequence << ' ' << result.countdownSuppressed << '/' << unsigned(FlatRead8(Actor+58))
                  << ' ' << result.durationSuppressed << '/' << unsigned(FlatRead8(Actor+59))
                  << ' ' << result.accelerationPulse << '/' << unsigned(FlatRead8(Actor+270))
                  << ' ' << result.updateContinuous << '/' << Oracle::updateContinuous
                  << ' ' << unsigned(result.createPulse) << '/' << unsigned(Oracle::createPulse)
                  << ' ' << unsigned(result.killContinuous) << '/' << unsigned(Oracle::killContinuous) << '\n';
        std::abort();
    }
}
}

int main()
{
    std::mt19937 rng(0x8069baf8);
    for (unsigned i=0; i<1u<<17; ++i) {
        const auto bits=i&0x1ff;
        const unsigned stages[]={0,1,5,11,12,13};
        const int countdownTimes[]={240,-79,-80,-81,0,-120};
        const unsigned elapsedCases[]={0,1,999,65536,0xffffffff};
        ExhaustInputs in{
            countdownTimes[rng()%6], stages[rng()%6], stages[rng()%6],
            std::uint16_t(rng()%1000), elapsedCases[rng()%5], uint32_t(rng()%4),
            std::uint16_t(rng()%4), std::uint8_t(rng()%16), std::uint8_t(rng()%16),
            std::uint8_t(rng()%16), std::uint8_t(rng()%16),
            bool(bits&1),bool(bits&2),bool(bits&4),bool(bits&8),bool(bits&16),
            bool(bits&32),bool(bits&64),bool(bits&128),bool(bits&256),
        };
        CheckSource(in,i);
    }

    unsigned intro = 0;
    for (;;) {
        if ((std::cin >> std::ws).peek() == std::char_traits<char>::eof())
            break;
        ExhaustInputs in{};
        unsigned control, active, allocCont, allocPulse, suppressed;
        unsigned expect;
        if (!(std::cin >> in.countdownRemaining >> in.stage >> in.nextStage >> in.suppressionDuration
            >> in.suppressionElapsed >> in.updatesSinceActivation >> control >> active >> allocCont
            >> allocPulse >> suppressed >> in.countdownGate >> in.accelerateStart
            >> in.priorAccelerationPulse >> in.effectSuppress187 >> in.inAction >> in.thunderActive
            >> in.effectSuppress1940 >> in.extraSuppress342 >> in.extraSuppress12 >> expect)) {
            std::cerr << "Malformed intro input at row " << intro + 1 << '\n';
            return 1;
        }
        in.emissionControl = control;
        in.activeSockets = active;
        in.allocatedContinuous = allocCont;
        in.allocatedPulse = allocPulse;
        in.suppressedPulseSockets = suppressed;
        CheckSource(in,(1u<<17)+intro);
        assert(RaceFx::SelectExhaustCommands(in).updateContinuous == bool(expect));
        ++intro;
    }
    std::cout << "Verified 131072 native-versus-source combinations and " << intro << " live intro ticks.\n";
}
