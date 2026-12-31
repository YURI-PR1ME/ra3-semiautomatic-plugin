#pragma once
#include "control.h"

namespace unified {
enum class Mode { None, Solo, Online };

static inline Mode fromVersion(LONG version) {
    if (version == SOLO_VERSION) return Mode::Solo;
    if (version == MERGE_VERSION) return Mode::Online;
    return Mode::None;
}

// Selection belongs to this launcher until a game publishes its status.
// No fallback to solo on a missing room profile, stale handle or unknown ABI.
struct Session {
    Mode mode = Mode::None;
    DWORD owner = 0;
    Mode loaded = Mode::None;
    bool selectable = true;
    bool busy = false;

    void update(DWORD pid, Link link, LONG version, bool multiple) {
        if (pid && (link == Link::Starting || link == Link::Ready || link == Link::SetupFailed)) {
            owner = pid;
            loaded = fromVersion(version);
        }
        const bool locked = pid && pid == owner;
        if (locked) mode = loaded;
        else if (owner && !multiple && !busy) {
            // Require a fresh selection when the previous game has exited.
            owner = 0;
            loaded = mode = Mode::None;
        }
        selectable = !multiple && !busy && !locked &&
                     (link == Link::NoGame || link == Link::NotLoaded);
    }
    bool choose(Mode value) {
        if (!selectable || busy || value == Mode::None) return false;
        mode = value;
        return true;
    }
    bool canLoad(Link link, LONG build) const {
        return selectable && !busy && mode != Mode::None && link == Link::NotLoaded &&
               (build == BUILD_STEAM || build == BUILD_RETAIL);
    }
};
} // namespace unified
