#pragma once

#include <cstdint>

enum class PspBootTracePoint : uint32_t {
    InnerVirtualReturn, InnerR0Read, InnerR0Done, InnerR31Read, InnerR31Done,
    InnerR30Read, InnerR30Done, InnerR29Read, InnerR29Done, InnerNativeReturn,
    MeterChildDispatch, MeterChildReturned, MeterRestoreStart,
    MeterPair0, MeterPair8, MeterPair16, MeterPair24, MeterPair32, MeterPair40, MeterPair48,
    MeterSavedLrRead, MeterSavedLrDone, MeterNativeReturn,
    CallerMeterDispatch, CallerMeterReturned, CallerNextVirtual,
    DispatchWrapperEnter, DispatchInvokerReturnWithScope, DispatchInvokerReturn,
    DispatchContextDone, DispatchGprDone, DispatchFprDone, DispatchAddressDone,
    InnerNativeEntryPc, InnerNativeExitPc,
    SchedulerCallbackEnter, SchedulerCallbackReturned,
    SchedulerThreadSelected, SchedulerCallbackScopeRestored, SchedulerRunningContextWritten,
    SchedulerCurrentContextSet, SchedulerFiberLookup, SchedulerFiberSwitch,
    SchedulerFiberResumed, SchedulerLoadContext, SchedulerLoadContextReturned,
    HostFiberSavedStack, HostFiberSavedRegisters, HostFiberTrampoline, HostFiberResume,
    GuestFiberEntry, GuestFiberLookup, GuestFiberContext, GuestFiberInterrupts,
    GuestFiberDispatch,
    HostFiberProbeStart, HostFiberProbeReturned,
    HostFiberEntryProbeStart, HostFiberEntryProbeReturned,
    HostFiberKernelProbeStart, HostFiberKernelProbeReturned,
    Count
};

extern "C" void PspTraceBootEpilogue(PspBootTracePoint, uint32_t, uint32_t) noexcept;
