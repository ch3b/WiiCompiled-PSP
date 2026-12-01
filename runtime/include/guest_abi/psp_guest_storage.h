#pragma once

// Only the cooperative guest scheduler accesses these variables on PSP.
// All units that declare or access them must use the same build option.
#if defined(MKW_PSP_RUNTIME) && defined(MKW_PSP_SINGLE_GUEST_THREAD)
#define MKW_GUEST_SCHEDULER_LOCAL
#else
#define MKW_GUEST_SCHEDULER_LOCAL thread_local
#endif
