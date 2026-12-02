#include "CpuRouteDrivePolicy.hh"

bool ApproachFromRoute(float measure, bool check32, bool check36, bool check40) {
    return Kinoko::System::CpuMayApproachDrift(measure, [=] { return check32; },
            [=] { return check36; }, [=] { return check40; });
}

bool ReleaseFromRoute(bool active, float current, float next, bool check32, bool check36, bool check40) {
    return Kinoko::System::CpuShouldReleaseDrift(active, current, next, [=] { return check32; },
            [=] { return check36; }, [=] { return check40; });
}
