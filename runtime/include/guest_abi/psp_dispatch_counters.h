#pragma once

#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_COUNT_DISPATCH)
#include <cstdint>
namespace PspDispatchCounters {
inline uint32_t direct, indirectCall, indirectJump, directNative;
}
#define PSP_COUNT_GUEST_DISPATCH(field) (++PspDispatchCounters::field)
#else
#define PSP_COUNT_GUEST_DISPATCH(field) ((void)0)
#endif
