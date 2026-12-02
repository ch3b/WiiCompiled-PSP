#include "trail-motion.h"
#include "trail-params.h"
#include "kart-item-owner.h"
#include "ppc_runtime.h"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sys/mman.h>
#include <vector>

bool GuestFlat::g_requiresCheckedAccess = false;
#include "reference-memory.inc"
#define MKW_STATIC_TRANSLATED_CALL(address, function, context) function(context)
#include "supplied-behavior.inc"

namespace {
constexpr uint32_t Player = 0x809D1400, Actor = 0x809D1800, Owner = 0x809D2000;
constexpr uint32_t KartLinks = 0x809D3000, Sub = 0x809D3500, Phys = 0x809D4000;
constexpr uint32_t KartFlags=0x809D4400, Course=0x809D4800;
constexpr uint32_t Manager = 0x809DA000, Vtable = 0x809D5000, Launch = 0x807A3BE0;
Banana::TrailRelease observedRelease{};
unsigned inventoryCallbacks{};
std::array<unsigned,5> callbacks{};
unsigned callbackCount{};
bool stubMotion=true, collisionHit{};
Banana::Vector collisionPush{}, queryCenter{}, queryPrevious{};
float queryRadius{};
unsigned queryCalls{};
}

extern "C" void func_80792618(CpuContext*);
void WriteVector(uint32_t, Banana::Vector);
Banana::Vector ReadVector(uint32_t);
template<uint32_t Address> void InvokeDirectCpu(CpuContext* ctx)
{
    static_assert(Address == 0x8078F500u);
    assert(ctx->gpr[3]==Course && ctx->gpr[4]==Actor+68 && ctx->gpr[5]==Actor+188);
    assert(ctx->gpr[6]==Banana::TrailCourseMask && ctx->gpr[7]==Actor+216);
    assert(ctx->gpr[8]==0 && ctx->gpr[9]==0);
    ++queryCalls;
    queryCenter=ReadVector(ctx->gpr[4]);
    queryPrevious=ReadVector(ctx->gpr[5]);
    queryRadius=float(ctx->fpr[1].d);
    WriteVector(Actor+240,collisionPush);
    ctx->gpr[3]=collisionHit;
}
void ReferenceTrailMotion(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Player);
    if (!stubMotion) func_80792618(ctx);
}
extern "C" void func_807961F0(CpuContext* ctx) {
    assert(ctx->gpr[3] == Manager + 72 + 36 * 2 && ctx->gpr[4] == Actor);
    callbacks[callbackCount++]=1;
}
extern "C" void func_807988F0(CpuContext* ctx) {
    assert(ctx->gpr[3] == Owner && ctx->gpr[4] == Actor);
    callbacks[callbackCount++]=2;
}
extern "C" void func_807984DC(CpuContext* ctx) {
    assert(ctx->gpr[3] == Owner);
    observedRelease=Banana::TrailRelease::Forced;
}
extern "C" void func_80798928(CpuContext* ctx) {
    assert(ctx->gpr[3] == Owner && ctx->gpr[4] == Actor);
    ++inventoryCallbacks;
    callbacks[callbackCount++]=4;
}
extern "C" void func_80792B08(CpuContext*);
extern "C" void func_805901D0(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Player && ctx->gpr[4] == 0);
    MemoryInline::FlatWriteRam32(Player,KartLinks);
}
extern "C" void func_8065D2B0(CpuContext*) { std::abort(); }
extern "C" void func_8065CEC0(CpuContext*) { std::abort(); }
extern "C" void func_80795E04(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Manager + 72 + 36 * 2 && ctx->gpr[4] == 1);
    assert(ctx->gpr[5] == Player+32 && ctx->gpr[7] == Player+124 && ctx->gpr[8] == 1);
    assert(MemoryInline::FlatRead32(Owner+140)==2);
    MemoryInline::FlatWriteRam32(ctx->gpr[5],Actor);
    callbacks[callbackCount++]=1;
}
void VerifySourceOwnerBinding(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Player);
    callbacks[callbackCount++]=2;
}
extern "C" void func_80021450(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Player);
    assert(MemoryInline::FlatRead32(ctx->gpr[12]+8) == 0x80792B08);
    assert(MemoryInline::FlatRead32(Owner+140)==2);
    callbacks[callbackCount++]=3;
    func_80792B08(ctx);
}
extern "C" void func_8079EA58(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Actor);
    assert(MemoryInline::FlatRead32(Owner+140)==20);
    callbacks[callbackCount++]=4;
}
namespace MemoryInline {
void WriteResolvedFallbackFloat32(uint32_t address, double value) { FlatWriteFloat32(address,value); }
}

void InvokeIndirectCpu(uint32_t address, CpuContext* ctx)
{
    assert(address == Launch && ctx->gpr[3] == Actor && ctx->gpr[4] == Player);
    assert(!(MemoryInline::FlatRead32(Actor + 120) & 1));
    if (observedRelease != Banana::TrailRelease::Forced)
        observedRelease=Banana::TrailRelease::Input;
    callbacks[callbackCount++]=3;
    ctx->gpr[3] = bool(MemoryInline::FlatRead16(Owner + 12) & 0x10);
}
#include "supplied-trail.inc"

void SuppliedReadButton(bool previousHeld, bool held)
{
    uint32_t r29=Owner, r30=previousHeld, r3=held;
    uint32_t r4=MemoryInline::FlatRead16(Owner+12), r0=-65536+3583;
#include "supplied-button.inc"
}

using namespace MemoryInline;

void WriteVector(uint32_t offset, Banana::Vector value)
{
    FlatWriteRamFloat32(offset,value.x);
    FlatWriteRamFloat32(offset + 4,value.y);
    FlatWriteRamFloat32(offset + 8,value.z);
}

Banana::Vector ReadVector(uint32_t offset)
{
    return {FlatReadFloat32(offset),FlatReadFloat32(offset + 4),FlatReadFloat32(offset + 8)};
}

void AssertVector(uint32_t offset, Banana::Vector value)
{
    const auto expected=ReadVector(offset);
    if (value.x != expected.x || value.y != expected.y || value.z != expected.z) {
        std::fprintf(stderr,"vector at %x was (%g, %g, %g), expected (%g, %g, %g)\n", offset,
                         double(value.x), double(value.y), double(value.z),
                         double(expected.x), double(expected.y), double(expected.z));
        std::abort();
    }
}

void VerifyTrail()
{
    constexpr Banana::Vector center{104.f,502.f,-33.f};
    unsigned count=0;
    for (unsigned type : {0u,1u,2u,5u,6u}) {
        for (float kartScale : {.35f,1.f,1.5f}) {
            for (float rearExtent : {16.f,33.f,75.f}) {
                for (float scaleY : {.5f,1.f,1.3f}) {
                    for (float height : {0.f,31.f,61.f}) {
                        for (int x = -9; x <= 9; ++x) {
                            const Banana::Vector forward{.21f * x,.05f + .013f * x,.6f};
                            const Banana::Vector up{-.024f*x,1.f,.12f};
                            const float verticalExtent=1.32f*x;
                            FlatWriteRam32(Player+32,Actor);
                            FlatWriteRam32(Actor+4,type);
                            WriteVector(Player+100,up);
                            WriteVector(Player+112,forward);
                            WriteVector(Player+124,center);
                            FlatWriteRamFloat32(Player+180,scaleY);
                            FlatWriteRamFloat32(Player+184,kartScale);
                            FlatWriteRamFloat32(Player+216,rearExtent);
                            FlatWriteRamFloat32(Player+220,verticalExtent);
                            FlatWriteRamFloat32(Actor+180,height);
                            CpuContext context{};
                            context.gpr[1]=0x809D8000;
                            context.gpr[2]=0x8038efa0;
                            context.gpr[3]=Player;
                            func_80792B08(&context);
                            const auto trail=Banana::PrepareTrail(center,forward,up,rearExtent,
                                                                   verticalExtent,kartScale,scaleY,height,type);
                            AssertVector(Player+228,trail.kartForward);
                            AssertVector(Player+240,trail.rear);
                            AssertVector(Player+252,trail.anchor);
                            AssertVector(Actor+68,trail.center);
                            AssertVector(Actor+32,trail.basis.right);
                            AssertVector(Actor+44,trail.basis.up);
                            AssertVector(Actor+56,trail.basis.rear);
                            assert(trail.yaw==FlatReadFloat32(Player+312));
                            assert(trail.pitch==FlatReadFloat32(Player+316));
                            assert(trail.yawStep==FlatReadFloat32(Player+320));
                            assert(trail.pitchStep==FlatReadFloat32(Player+324));
                            ++count;
                        }
                    }
                }
            }
        }
    }
    std::printf("%u initial single-item tether poses matched the supplied routines\n",count);
}

void VerifyRelease()
{
    unsigned samples=0;
    for (unsigned priority = 0; priority <= 0xffff; priority+=257) {
        for (const bool previousHeld : {false,true}) {
            for (const bool held : {false,true}) {
                FlatWriteRam16(Owner+12,priority);
                SuppliedReadButton(previousHeld,held);
                const auto flags=FlatRead16(Owner+12);
                const auto edges=Banana::ReadItemButton(previousHeld,held);
                assert(edges.held == bool(flags & 0x1000));
                assert(edges.pressed == bool(flags & 0x2000));
                assert(edges.released == bool(flags & 0x4000));
                ++samples;
            }
        }
    }
    std::printf("%u held-button edge cases matched the supplied player input block\n",samples);
    unsigned transitions=0;
    FlatWriteRam32(0x809C3618,Manager);
    FlatWriteRam32(Vtable+32,Launch);
    const unsigned fullMask=0x284;
    const Banana::Vector authored{71.f,2.f,-3.f}, initial{1.f,2.f,3.f};
    for (unsigned release : {0u, 4u, 0x80u, 0x84u, 0x200u, 0x204u, 0x280u, fullMask}) {
        for (const bool blocked : {false,true}) {
            for (const bool waiting : {false,true}) {
                for (const bool configured : {false,true}) {
                    for (const bool eject : {false,true}) {
                        for (const bool forward : {false,true}) {
                            for (const bool rearModifier : {false,true}) {
                                for (unsigned existingActorFlags : {1u, 0x41u, 0x81u}) {
                                    FlatWriteRam32(Player+12,Owner);
                                    FlatWriteRam32(Player+20,configured ? 2 : 16);
                                    FlatWriteRam32(Player+24,2);
                                    FlatWriteRam32(Player+32,Actor);
                                    FlatWriteRam32(Player+80,1);
                                    FlatWriteRam32(Player+84,waiting);
                                    FlatWriteRam8(Player+340,eject);
                                    FlatWriteRam32(Actor,Vtable);
                                    FlatWriteRam32(Actor+4,2);
                                    const uint32_t initialFlags=0x02000000 | existingActorFlags;
                                    FlatWriteRam32(Actor+120,initialFlags);
                                    FlatWriteRam32(Actor+356,0);
                                    WriteVector(Actor+360,initial);
                                    WriteVector(0x809C2F48 + 116 * (configured ? 2 : 16) + 24,authored);
                                    FlatWriteRamFloat32(Actor+104,1.f);
                                    const unsigned input=release | (forward ? 0x10 : 0);
                                    FlatWriteRam16(Owner+12,input);
                                    FlatWriteRam8(Owner+26,blocked);
                                    FlatWriteRam32(Owner+120,2);
                                    FlatWriteRam8(Owner+569,rearModifier);
                                    CpuContext context{};
                                    context.gpr[1]=0x809D8000;
                                    context.gpr[2]=0x8038efa0;
                                    context.gpr[3]=Player;
                                    observedRelease=Banana::TrailRelease::Keep;
                                    inventoryCallbacks=0;
                                    callbackCount=0;
                                    callbacks={};
                                    func_80792C68(&context);
                                    const auto expected=Banana::SelectTrailRelease(blocked,release==fullMask,
                                                                                    configured,waiting,eject);
                                    assert(observedRelease==expected);
                                    const bool launched=expected!=Banana::TrailRelease::Keep;
                                    Banana::TrailActorRelease state{1,initialFlags,initial};
                                    std::array<unsigned,5> nativeCallbacks{};
                                    unsigned nativeCount=0;
                                    if (launched) {
                                        Banana::FinishTrailRelease(state,rearModifier,authored,
                                            [&]{ nativeCallbacks[nativeCount++]=1; },
                                            [&]{ nativeCallbacks[nativeCount++]=2; },
                                            [&](uint32_t actorFlags) {
                                                assert(!(actorFlags & 1));
                                                nativeCallbacks[nativeCount++]=3;
                                                return forward;
                                            },
                                            [&]{ nativeCallbacks[nativeCount++]=4; });
                                    }
                                    assert(FlatRead32(Player+80)==state.attachedCount);
                                    assert(FlatRead32(Actor+120)==state.flags);
                                    AssertVector(Actor+360,state.releaseVector);
                                    assert(inventoryCallbacks==unsigned(launched));
                                    assert(callbackCount==nativeCount && callbacks==nativeCallbacks);
                                    assert(FlatRead16(Owner+12)==(input|0x100));
                                    ++transitions;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    std::printf("%u single-item tether release and ordered handoff cases matched the supplied update\n",transitions);
}

void VerifyAttach()
{
    FlatWriteRam32(0x809C3618,Manager);
    FlatWriteRam32(Player,KartLinks);
    FlatWriteRam32(Player+12,Owner);
    FlatWriteRam32(KartLinks+8,Sub);
    FlatWriteRam32(Sub+144,Phys);
    constexpr std::array<float,12> transform{
        .98f,0,.22f,-205.f, 0,1.f,0,700.f, -.22f,0,.98f,180.f};
    for (unsigned i=0;i<transform.size();++i) FlatWriteRamFloat32(Phys+156+4*i,transform[i]);
    FlatWriteRamFloat32(Player+180,1.f);
    FlatWriteRamFloat32(Player+184,1.f);
    FlatWriteRamFloat32(Player+216,35.f);
    FlatWriteRamFloat32(Player+220,5.f);
    FlatWriteRamFloat32(Actor+180,31.f);
    FlatWriteRam32(Actor+4,2);
    FlatWriteRam32(Owner+140,2);
    FlatWriteRam32(Owner+144,1);
    FlatWriteRam32(Player+20,16);
    FlatWriteRam32(Player+32,0);
    callbacks={};
    callbackCount=0;
    CpuContext context{};
    context.gpr[1]=0x809D8000;
    context.gpr[2]=0x8038efa0;
    context.gpr[3]=Player;
    func_80791910(&context);
    assert(callbackCount==4 && (callbacks==std::array<unsigned,5>{1,2,3,4,0}));
    assert(FlatRead32(Owner+140)==20 && FlatRead32(Owner+144)==0);
    assert(FlatRead32(Player+20)==2 && FlatRead32(Player+24)==2 && FlatRead32(Player+28)==1);
    assert(FlatRead32(Player+32)==Actor && FlatRead32(Player+80)==1);
    const auto pose=Banana::PrepareTrail({-205,700,180},{.22f,0,.98f},{0,1,0},35.f,5.f,1.f,1.f,31.f,2);
    AssertVector(Actor+68,pose.center);
    AssertVector(Actor+32,pose.basis.right);
    AssertVector(Actor+44,pose.basis.up);
    AssertVector(Actor+56,pose.basis.rear);
    AssertVector(Player+156,{0,0,0});
    std::puts("Normal local single-Banana use attached the actor and cleared the inventory in source order");
}

void VerifyMotion()
{
    stubMotion=false;
    FlatWriteRam32(Player,KartLinks);
    FlatWriteRam32(Player+12,Owner);
    FlatWriteRam32(Player+32,Actor);
    FlatWriteRam32(KartLinks+4,KartFlags);
    FlatWriteRam32(0x809C2F44,Course);
    unsigned frames=0;
    for (unsigned object : {0u,1u,2u,5u}) {
        for (unsigned attachedCount : {1u,2u,3u}) {
            for (unsigned scenario=0;scenario<16;++scenario) {
                const Banana::Vector center{-105.f,117.f,300.f}, front{.31f,-.29f,.92f}, up{.06f,.99f,.1f};
                Banana::TrailMotion motion{Banana::PrepareTrail(center,front,up,70.f,22.f,.97f,1.08f,31.f,object),{}};
                WriteVector(Player+228,motion.trail.kartForward);
                WriteVector(Player+44,{});
                WriteVector(Actor+44,motion.trail.basis.up);
                FlatWriteRamFloat32(Player+320,motion.trail.yawStep);
                FlatWriteRamFloat32(Player+324,motion.trail.pitchStep);
                FlatWriteRamFloat32(Player+312,motion.trail.yaw);
                FlatWriteRamFloat32(Player+316,motion.trail.pitch);
                for (int k=0;k<75;++k) {
                    const float phase=float(k)-25.f;
                    const bool zeroDelta=(scenario & 1) && k%5<2;
                    const bool stripForward=scenario & 2;
                    const bool resetBlend=(scenario & 4) && k%5<3;
                    const bool groundStart=(scenario & 8) && k%7<3;
                    collisionHit=k%7<4;
                    collisionPush={phase*.13f,3.f + phase*.084f, phase*-.1f};
                    const Banana::TrailFrame frame{
                        {center.x+2*phase,center.y+phase,center.z-4*phase}, front, up,
                        {.7f*phase,17.f*phase,.33f*phase},
                        motion.trail.center,70.f,22.f,.97f,1.08f,31.f,phase*.067f,object,attachedCount,
                        zeroDelta,stripForward,resetBlend,groundStart};
                    FlatWriteRam32(KartFlags+4,(stripForward ? 0x10000 : 0) | (groundStart ? 0x200 : 0));
                    FlatWriteRam32(KartFlags+8,(zeroDelta ? 0x10 : 0) | (resetBlend ? 1 : 0));
                    FlatWriteRam32(Actor+4,object);
                    FlatWriteRam32(Player+80,attachedCount);
                    WriteVector(Actor+188,frame.previousCollisionPosition);
                    WriteVector(Player+100,frame.kartUp);
                    WriteVector(Player+112,frame.kartForward);
                    WriteVector(Player+124,frame.kartCenter);
                    WriteVector(Player+156,frame.motionDelta);
                    FlatWriteRamFloat32(Player+168,frame.speedBonus);
                    FlatWriteRamFloat32(Player+180,frame.scaleY);
                    FlatWriteRamFloat32(Player+184,frame.kartScale);
                    FlatWriteRamFloat32(Player+216,frame.rearExtent);
                    FlatWriteRamFloat32(Player+220,frame.verticalExtent);
                    FlatWriteRamFloat32(Actor+180,frame.radius);
                    CpuContext context{};
                    context.gpr[1]=0x809D8000;
                    context.gpr[2]=0x8038efa0;
                    context.gpr[3]=Player;
                    queryCalls=0;
                    func_80792618(&context);
                    assert(queryCalls==1);
                    Banana::AdvanceTrail(motion,frame,[&](Banana::Vector center, Banana::Vector previous, float radius,
                                                          uint32_t mask, Banana::Vector& push) {
                        if (center.x!=queryCenter.x || center.y!=queryCenter.y || center.z!=queryCenter.z) {
                            std::fprintf(stderr,"object %u scenario %u frame %d, query %.9g %.9g %.9g versus %.9g %.9g %.9g\n",
                                object,scenario,k,double(center.x),double(center.y),double(center.z),
                                double(queryCenter.x),double(queryCenter.y),double(queryCenter.z));
                            AssertVector(Player+228,motion.trail.kartForward);
                            AssertVector(Player+240,motion.trail.rear);
                            AssertVector(Player+252,motion.trail.anchor);
                            assert(FlatReadFloat32(Player+312)==motion.trail.yaw);
                            std::abort();
                        }
                        assert(previous.x==queryPrevious.x && previous.y==queryPrevious.y && previous.z==queryPrevious.z);
                        assert(radius==queryRadius && mask==Banana::TrailCourseMask);
                        push=collisionPush;
                        return collisionHit;
                    });
                    AssertVector(Player+44,motion.courseOffset);
                    AssertVector(Player+228,motion.trail.kartForward);
                    AssertVector(Player+240,motion.trail.rear);
                    AssertVector(Player+252,motion.trail.anchor);
                    AssertVector(Actor+68,motion.trail.center);
                    AssertVector(Actor+32,motion.trail.basis.right);
                    AssertVector(Actor+44,motion.trail.basis.up);
                    AssertVector(Actor+56,motion.trail.basis.rear);
                    assert(FlatReadFloat32(Player+312)==motion.trail.yaw);
                    assert(FlatReadFloat32(Player+316)==motion.trail.pitch);
                    assert(FlatReadFloat32(Player+320)==motion.trail.yawStep);
                    assert(FlatReadFloat32(Player+324)==motion.trail.pitchStep);
                    ++frames;
                }
            }
        }
    }
    std::printf("%u consecutive tether motion frames and course queries matched the supplied update\n",frames);
}

void VerifyDimensions(const char* path)
{
    std::ifstream file(path,std::ios::binary);
    assert(file);
    const std::vector<uint8_t> data{std::istreambuf_iterator<char>(file),{}};
    constexpr uint32_t Table=0x809E0000, Holder=0x809DEC00;
    for (size_t i=0;i<data.size();++i) FlatWriteRam8(Table+i,data[i]);
    const auto vehicles=FlatRead32(Table);
    assert(vehicles==36 && data.size()==4+vehicles*396);
    FlatWriteRam32(KartLinks,KartFlags);
    FlatWriteRam32(KartFlags+20,Holder);
    FlatWriteRam8(Owner+24,0);
    for (unsigned id=0;id<vehicles;++id) {
        const auto statsAddr=Table+4+396*id;
        FlatWriteRam32(Holder,statsAddr);
        const auto body=static_cast<Kinoko::Kart::KartParam::Stats::Body>(FlatRead32(statsAddr));
        const float rear=FlatReadFloat32(statsAddr+0x170);
        const float vertical=FlatReadFloat32(statsAddr+0x178);
        FlatWriteRam8(Owner+27,unsigned(body)==1);
        CpuContext context{};
        context.gpr[1]=0x809D8000;
        context.gpr[2]=0x8038efa0;
        context.gpr[3]=Player;
        context.gpr[4]=Owner;
        func_80791840(&context);
        const auto dimensions=Banana::ReadTrailDimensions(body,rear,vertical);
        assert(FlatReadFloat32(Player+216)==dimensions.rearExtent);
        assert(FlatReadFloat32(Player+220)==dimensions.verticalExtent);
    }
    std::printf("Tether dimensions matched source initialization for all %u supplied vehicles\n",vehicles);
}

void VerifyOwners()
{
    constexpr uint32_t Move=0x809D8700, Dynamics=0x809D8B00;
    FlatWriteRam32(Player,KartLinks);
    FlatWriteRam32(KartLinks+4,KartFlags);
    FlatWriteRam32(KartLinks+8,Sub);
    FlatWriteRam32(KartLinks+40,Move);
    FlatWriteRam32(Sub+144,Phys);
    FlatWriteRam32(Phys+4,Dynamics);
    unsigned compared=0;
    for (const bool followBodyUp : {false,true}) {
        for (const bool wheelie : {false,true}) {
            for (const float itemAnchor : {-3.f,0.f,8.f,31.f}) {
                Banana::ItemOwner state{{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}},
                                         {-4.f,10.f,19.f},{},{1.f,1.f,1.f},0.f,false};
                WriteVector(Player+100,state.axes.up);
                WriteVector(Player+124,state.anchor);
                WriteVector(Player+176,state.scale);
                FlatWriteRamFloat32(Player+204,state.wheelieOffset);
                FlatWriteRamFloat32(Player+224,itemAnchor);
                FlatWriteRam32(KartFlags+4,wheelie ? 0x20000000u : 0);
                FlatWriteRam32(KartFlags+8,followBodyUp ? 1 : 0);
                for (int tick=0;tick<=300;++tick) {
                    const float phase=float((tick%40)-19);
                    const Banana::WheelPivot pivot{phase*.07f+8.f,-23.f+phase*.11f,2.7f+phase*.02f};
                    const Banana::ItemOwnerFrame owner{
                        {-29.f+phase*.5f,95.f+phase*1.1f,71.f-phase*3.f},
                        {.6f,.024f*phase,.85f},{.1f,.91f,-.04f*phase},{.08f,.97f,-.05f},
                        {-13.7f,.2f*phase,10.f-phase*1.4f},{1.f,.98f+phase*.003f,1.02f+phase*.0045f},
                        14.f+phase*.5f,.7f+phase*.0065f,phase>0.f ? phase*.8f : 0.f,followBodyUp,wheelie};
                    FlatWriteRamFloat32(Player+192,pivot.localY);
                    FlatWriteRamFloat32(Player+196,pivot.localZ);
                    FlatWriteRamFloat32(Player+200,pivot.heightAboveCenter);
                    WriteVector(Dynamics+104,owner.center);
                    WriteVector(Dynamics+212,owner.velocity);
                    WriteVector(Move+56,owner.smoothedUp);
                    WriteVector(Move+356,owner.scale);
                    FlatWriteRamFloat32(Move+32,owner.speed);
                    FlatWriteRamFloat32(Move+176,owner.cappedSpeedRatio);
                    FlatWriteRamFloat32(Move+556,owner.hopHeight);
                    FlatWriteRamFloat32(Phys+160,owner.bodyUp.x);
                    FlatWriteRamFloat32(Phys+176,owner.bodyUp.y);
                    FlatWriteRamFloat32(Phys+192,owner.bodyUp.z);
                    FlatWriteRamFloat32(Phys+164,owner.bodyForward.x);
                    FlatWriteRamFloat32(Phys+180,owner.bodyForward.y);
                    FlatWriteRamFloat32(Phys+196,owner.bodyForward.z);
                    CpuContext context{};
                    context.gpr[1]=0x809D8000;
                    context.gpr[2]=0x8038efa0;
                    context.gpr[3]=Player;
                    func_80791E5C(&context);
                    Banana::UpdateItemOwner(state,owner,pivot,itemAnchor);
                    AssertVector(Player+88,state.axes.right);
                    AssertVector(Player+100,state.axes.up);
                    AssertVector(Player+112,state.axes.rear);
                    AssertVector(Player+124,state.anchor);
                    AssertVector(Player+136,owner.velocity);
                    AssertVector(Player+156,state.motionDelta);
                    AssertVector(Player+176,state.scale);
                    assert(FlatReadFloat32(Player+148)==owner.speed);
                    assert(FlatReadFloat32(Player+152)==owner.cappedSpeedRatio);
                    assert(FlatReadFloat32(Player+168)==owner.hopHeight);
                    assert(FlatReadFloat32(Player+204)==state.wheelieOffset);
                    assert(bool(FlatRead8(Player+172))==state.movingForward);
                    ++compared;
                }
            }
        }
    }
    std::printf("%u consecutive kart-to-item owner frames matched UpdateParams\n",compared);
}

int main(int argc, char** argv)
{
    assert(argc == 4);
    constexpr uint32_t Start = 0x80500000;
    const auto mapped = MKW_FLAT_GUEST_BASE + Start;
    assert(mmap(mapped, 0x500000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) == mapped);
    const auto dol = MKW_FLAT_GUEST_BASE + 0x80300000;
    assert(mmap(dol, 0x100000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) == dol);
    const auto mapFile=[](const char* path, uint32_t address) {
        std::ifstream blob(path,std::ios::binary);
        assert(blob);
        const std::vector<uint8_t> data{std::istreambuf_iterator<char>(blob),{}};
        for (size_t i=0;i<data.size();++i) FlatWriteRam8(address + i,data[i]);
    };
    mapFile(argv[1],0x805102e0);
    mapFile(argv[2],0x80386fa0);

    CpuContext context{};
    context.gpr[1] = 0x809D8000;
    func_807BCAE0(&context);
    for (unsigned item = 0; item <= 18; ++item) {
        const auto row = 0x809C36A0 + item * 28;
        std::printf("item %2u flags=%02x %02x object=%2u count=%2u fields=%08x,%02x holder-mode=%u handler=%08x\n",
            item, FlatRead8(row), FlatRead8(row + 1), FlatRead32(row + 4),
            FlatRead32(row + 8), FlatRead32(row + 12), FlatRead8(row + 16),
            FlatRead32(row + 20), FlatRead32(row + 24));
    }
    for (unsigned field = 0; field != 12; ++field) {
        const auto row = 0x808D18D0 + field * 12;
        std::printf("holder group %u member %u function=%08x %08x %08x\n",
            field / 4, field % 4, FlatRead32(row), FlatRead32(row + 4), FlatRead32(row + 8));
    }
    VerifyTrail();
    VerifyRelease();
    VerifyAttach();
    VerifyMotion();
    VerifyDimensions(argv[3]);
    VerifyOwners();
}
