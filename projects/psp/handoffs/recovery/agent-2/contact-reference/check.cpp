#include "kart-item-contact.h"
#include "ppc_runtime.h"
#include "isa/ppc_isa_cr.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <random>
#include <sys/mman.h>

bool GuestFlat::g_requiresCheckedAccess = false;
#include "../flight-reference/reference-memory.inc"
#define MKW_STATIC_TRANSLATED_CALL(address, function, cpu) function(cpu)
using namespace MemoryInline;

constexpr uint32_t Actor = 0x809d1000, Kart = 0x809d2000, Links = 0x809d2100;
constexpr uint32_t Params = 0x809d2200, Status = 0x809d2300, Body = 0x809d2400;
constexpr uint32_t Physics = 0x809d2500, Dynamics = 0x809d2600, Bounds = 0x809d2700;
constexpr uint32_t Proxy = 0x809d2800, Sphere = 0x809d2900, Stack = 0x809d8000;

using Banana::Vector;
using KartItem::ContactActor;
using KartItem::ContactKart;

unsigned suppliedHullCalls{}, nativeHullCalls{};
bool hullHit{};
ContactActor activeActor{};

void WriteVector(uint32_t address, Vector point)
{
    FlatWriteRamFloat32(address, point.x);
    FlatWriteRamFloat32(address + 4, point.y);
    FlatWriteRamFloat32(address + 8, point.z);
}

void VerifyContactShape(Vector point, float radius)
{
    assert(point.x == activeActor.center.x && point.y == activeActor.center.y);
    assert(point.z == activeActor.center.z && radius == activeActor.radius);
}

extern "C" void func_8081E25C(CpuContext* ctx)
{
    assert(ctx->gpr[3] == Proxy && ctx->gpr[4] == Sphere);
    VerifyContactShape({FlatReadFloat32(Sphere + 32), FlatReadFloat32(Sphere + 36),
                        FlatReadFloat32(Sphere + 40)}, FlatReadFloat32(Sphere + 28));
    ++suppliedHullCalls;
    ctx->gpr[3] = unsigned(hullHit);
}
#include "supplied-contact.inc"

unsigned cases{}, hitCases{}, hullCases{};

void Compare(ContactActor actor, ContactKart kart, bool boundsOnly, bool hullReturnsHit)
{
    activeActor = actor;
    hullHit = hullReturnsHit;
    nativeHullCalls = suppliedHullCalls = 0;
    FlatWriteRam32(Actor + 176, actor.hasCollisionObject ? Sphere : 0);
    FlatWriteRam8(Actor + 108, actor.ownerIndex);
    FlatWriteRam32(Actor + 120, actor.flags);
    FlatWriteRam32(Actor + 124, actor.collisionFlags);
    FlatWriteRamFloat32(Actor + 184, actor.radius);
    WriteVector(Actor + 68, actor.center);
    FlatWriteRam32(Status + 8, unsigned(kart.inAction));
    FlatWriteRam8(Params + 16, kart.racerIndex);
    FlatWriteRamFloat32(Bounds + 20, kart.boundingRadius);
    WriteVector(Dynamics + 104, kart.center);
    CpuContext ctx{};
    ctx.gpr[1] = Stack;
    ctx.gpr[3] = Actor;
    ctx.gpr[4] = Kart;
    ctx.gpr[5] = unsigned(boundsOnly);
    func_807A14D4(&ctx);

    const bool native = KartItem::CheckContact(actor, kart, boundsOnly, [](Vector point, float radius) {
        ++nativeHullCalls;
        VerifyContactShape(point, radius);
        return hullHit;
    });
    if (ctx.gpr[3] != unsigned(native) || suppliedHullCalls != nativeHullCalls) {
      std::fprintf(stderr, "case %u Wii %u native %u detailed %u/%u obj %u flags %x/%x owner %u/%u active %u bor %u hull %u p %a %a %a k %a %a %a radius %a %a\n", cases, ctx.gpr[3], unsigned(native), suppliedHullCalls, nativeHullCalls, actor.hasCollisionObject, actor.flags, actor.collisionFlags, actor.ownerIndex, kart.racerIndex, kart.inAction, boundsOnly, hullReturnsHit, actor.center.x, actor.center.y, actor.center.z, kart.center.x, kart.center.y, kart.center.z, actor.radius, kart.boundingRadius);
    }
    assert(ctx.gpr[3] == unsigned(native) && suppliedHullCalls == nativeHullCalls);
    ++cases;
    hitCases += native;
    hullCases += nativeHullCalls;
}

unsigned CompareOwnerProtection()
{
    unsigned testCases = 0;
    for (uint32_t mask = 0; mask < 16; ++mask) {
        const uint32_t flags = 0x02000009u |
            ((mask & 1) ? 0x20000u : 0) | ((mask & 2) ? 0x40000u : 0) |
            ((mask & 4) ? 0x80000u : 0) | ((mask & 8) ? 0x20u : 0);
        for (uint32_t age = 0; age < 255; ++age) {
            FlatWriteRam32(Actor + 120, flags);
            FlatWriteRam32(Actor + 352, age);
            uint32_t r0{}, r3{}, r4{}, cr{}, xer{};
            const uint32_t r29 = Actor;
            PPC_FPR f0{}, f1{}, f2{};
            [&] {
#include "supplied-owner-protection.inc"
            }();
            const auto updatedAge = FlatRead32(Actor + 352);
            assert(updatedAge == age + 1);
            assert(FlatRead32(Actor + 120) == KartItem::UpdateContactOwnerProtection(flags, updatedAge));
            ++testCases;
        }
    }
    return testCases;
}

int main()
{
    const auto mapped = MKW_FLAT_GUEST_BASE + 0x80800000;
    assert(mmap(mapped, 0x200000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) == mapped);
    FlatWriteRam32(Kart, Links);
    FlatWriteRam32(Links, Params);
    FlatWriteRam32(Links + 4, Status);
    FlatWriteRam32(Links + 8, Body);
    FlatWriteRam32(Links + 48, Bounds);
    FlatWriteRam32(Links + 52, Proxy);
    FlatWriteRam32(Body + 144, Physics);
    FlatWriteRam32(Physics + 4, Dynamics);
    FlatWriteRam32(0x809c3628, Sphere);
    FlatWriteRamFloat32(0x808a5200, 0.f);

    ContactActor actor{{0.f, 0.f, 0.f}, 29.f, 0, 0, 0, true};
    ContactKart kart{{0.f, 0.f, 0.f}, 50.f, 0, false};
    for (uint32_t flags : {0u, 1u, 0x20000u, 0x20001u}) {
        actor.flags = flags;
        for (uint32_t collisionFlags : {0u, 4u}) {
            actor.collisionFlags = collisionFlags;
            for (unsigned mask = 0; mask < 32; ++mask) {
                actor.hasCollisionObject = mask & 1;
                kart.inAction = mask & 2;
                kart.racerIndex = mask & 4 ? 0 : 11;
                actor.radius = flags & 1 ? 60.f : 29.f;
                for (float boundary : {0.f, actor.radius, kart.boundingRadius + actor.radius}) {
                    for (float towards : {-100.f, boundary, 100.f}) {
                        const float distance = std::nextafter(boundary, towards);
                        for (int axis = 0; axis < 3; ++axis) {
                            kart.center = {axis == 0 ? distance : 0.f, axis == 1 ? distance : 0.f,
                                           axis == 2 ? distance : 0.f};
                            Compare(actor, kart, mask & 8, mask & 16);
                        }
                    }
                }
            }
        }
    }

    std::mt19937 rand(807);
    std::uniform_real_distribution<float> offset(-90.f, 90.f), world(-40000.f, 40000.f);
    std::uniform_real_distribution<float> radius(0.f, 100.f);
    actor = {{}, 0.f, 0, 0, 0, true};
    for (unsigned i = 0; i < 40000; ++i) {
        actor.center = {world(rand), world(rand), world(rand)};
        actor.radius = radius(rand);
        kart.center = {actor.center.x + offset(rand), actor.center.y + offset(rand),
                       actor.center.z + offset(rand)};
        kart.boundingRadius = radius(rand);
        Compare(actor, kart, i & 1, i & 2);
    }
    std::printf("%u Wii owner-protection transitions matched\n", CompareOwnerProtection());
    assert(hitCases > 0 && hullCases > 0);
    std::printf("%u Wii contact decisions matched (%u hits, %u detailed calls with exact center and radius)\n",
                cases, hitCases, hullCases);
}
