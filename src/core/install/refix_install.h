#pragma once

#include <QString>

namespace arachnel::core {

struct LibraryGame;

// ReFix owns its installation, profiles and uninstall records. Sprout reads
// its public settings and never edits the game to select a ReFix product.
struct ReFixInstall {
    enum class Status { Absent, Lan, Mixed, Unclear, Incomplete, Conflict, Unsupported };
    Status status = Status::Absent;
    QString executable;

    bool present() const { return status != Status::Absent; }
    bool playable() const { return status == Status::Lan || status == Status::Mixed || status == Status::Unclear; }
    QString mode() const;
    QString issue() const;
};

ReFixInstall inspectReFix(const LibraryGame& game);
QString reFixRemovalNotice();

} // namespace arachnel::core
