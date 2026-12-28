#pragma once

#include <QtGlobal>

#if defined(Q_OS_LINUX)
#include <optional>

namespace arachnel::core::wivrn {

// libmonado v25 mnd_pose_t layout. Keep WiVRn optional at build and run time.
struct Pose {
    struct { float x, y, z, w; } orientation;
    struct { float x, y, z; } position;
};

class RoomAlignment {
public:
    std::optional<Pose> update(const Pose& floor, const Pose& stage);

private:
    std::optional<Pose> previous;
};

int runHelper();

} // namespace arachnel::core::wivrn
#endif
