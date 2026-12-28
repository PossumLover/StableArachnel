#include "wivrn_recenter.h"

#if defined(Q_OS_LINUX)
#include <QLibrary>
#include <QStandardPaths>
#include <cmath>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

namespace arachnel::core::wivrn {
namespace {

bool valid(const Pose& pose)
{
    const auto& q = pose.orientation;
    const auto& p = pose.position;
    return std::hypot(p.x, p.z) < 10 && std::isfinite(p.y)
        && std::abs(q.x) < 0.001f && std::abs(q.z) < 0.001f
        && std::abs(std::hypot(q.y, q.w) - 1) < 0.001f;
}

bool sameOrigin(const Pose& a, const Pose& b)
{
    // q and -q describe the same rotation.
    return std::hypot(a.position.x - b.position.x, a.position.z - b.position.z) < 0.001f
        && std::abs(a.orientation.y * b.orientation.w - b.orientation.y * a.orientation.w) < 0.0001f;
}

bool stillRunning(int timeout)
{
    pollfd parent{STDIN_FILENO, POLLIN, 0};
    return poll(&parent, 1, timeout) == 0;
}

// Only use the vendor-specific library. Generic Monado can control another session.
struct Root;
enum Space { Local = 1, LocalFloor = 2, Stage = 3 };
struct Api {
    int (*create)(Root**);
    void (*destroy)(Root**);
    int (*get)(Root*, Space, Pose*);
    int (*set)(Root*, Space, const Pose*);

    bool load(QLibrary& library)
    {
        for (const auto* prefix : {"/usr/lib", "/usr/lib64", "/usr/lib/x86_64-linux-gnu", "/usr/local/lib"}) {
            library.setFileName(QString::fromLatin1(prefix) + QStringLiteral("/wivrn/libmonado_wivrn.so.25"));
            if (library.load())
                break;
        }
        create = reinterpret_cast<decltype(create)>(library.resolve("mnd_root_create"));
        destroy = reinterpret_cast<decltype(destroy)>(library.resolve("mnd_root_destroy"));
        get = reinterpret_cast<decltype(get)>(library.resolve("mnd_root_get_reference_space_offset"));
        set = reinterpret_cast<decltype(set)>(library.resolve("mnd_root_set_reference_space_offset"));
        return create && destroy && get && set;
    }
};

void watchSession(const Api& api, Root* root, bool forceFloor)
{
    RoomAlignment alignment;
    FloorOverride height;
    do {
        Pose floor{}, stage{};
        if (api.get(root, LocalFloor, &floor) || api.get(root, Stage, &stage))
            break;
        Pose local{};
        if (forceFloor && !api.get(root, Local, &local)) {
            if (const auto target = height.apply(local); target && stillRunning(0))
                api.set(root, Local, &*target);
        }
        if (const auto target = alignment.update(floor, stage); target && stillRunning(0))
            api.set(root, Stage, &*target);
    } while (stillRunning(200));

    Pose local{};
    if (forceFloor && !api.get(root, Local, &local)) {
        if (const auto target = height.restore(local))
            api.set(root, Local, &*target);
    }
}

} // namespace

std::optional<Pose> RoomAlignment::update(const Pose& floor, const Pose& stage)
{
    if (!valid(floor) || std::abs(floor.position.y) > 0.01f || !valid(stage)) {
        previous.reset();
        return {};
    }
    // Never move on startup or fight manual room adjustments between resets.
    if (previous && sameOrigin(*previous, floor))
        return {};
    const bool initialized = previous.has_value();
    previous = floor;
    if (!initialized || sameOrigin(floor, stage))
        return {};
    Pose target = floor;
    target.position.y = stage.position.y;
    return target;
}

// LOCAL normally starts at eye height. Keep its current X/Z and heading,
// including any headset resets made during the game.
std::optional<Pose> FloorOverride::apply(const Pose& local)
{
    if (!valid(local) || local.position.y <= 0.001f || local.position.y > 3.0f)
        return {};
    originalHeight = local.position.y;
    Pose target = local;
    target.position.y = 0;
    return target;
}

std::optional<Pose> FloorOverride::restore(const Pose& local) const
{
    if (!originalHeight || !valid(local) || local.position.y != 0)
        return {};
    Pose target = local;
    target.position.y = *originalHeight;
    return target;
}

int runHelper(bool forceFloor)
{
    QLibrary library;
    Api api{};
    if (!api.load(library))
        return 1;
    const auto socket = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation).toLocal8Bit()
        + "/wivrn/comp_ipc";
    // A launch wrapper may still be connecting the headset. Each connection
    // gets a fresh baseline. EOF on the launcher's pipe ends the helper.
    while (stillRunning(500)) {
        struct stat info{};
        if (stat(socket.constData(), &info) || !S_ISSOCK(info.st_mode) || info.st_uid != getuid())
            continue;
        Root* root = nullptr;
        if (api.create(&root) == 0) {
            watchSession(api, root, forceFloor);
            api.destroy(&root);
        }
    }
    return 0;
}

} // namespace arachnel::core::wivrn
#endif
