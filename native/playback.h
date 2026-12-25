#pragma once
#include <cstdint>
#include <string>

namespace playback {
// Core Audio may announce the active endpoint before it changes the default.
// Only consider the first change per role during this short transition.
struct Arrival {
    bool active = false;
    uint64_t until = 0;
    unsigned handled = 0;

    void observe(bool connected, bool requested, uint64_t now) {
        if (connected == active) return;
        active = connected;
        handled = 0;
        until = connected && !requested ? now + 1500 : 0;
    }

    bool takeover(unsigned role, uint64_t now) {
        if (!active || !until || now > until || role > 1 || (handled & (1u << role))) return false;
        handled |= 1u << role;
        return true;
    }
};

struct Route {
    std::wstring previous;

    template<class Restore>
    void update(unsigned role, const std::wstring &current, Arrival *pods, uint64_t now,
                Restore restore) {
        // Windows can briefly report no default during a transition. The
        // restore callback rechecks whether the old endpoint is still active.
        if (current.empty() || current == previous) return;
        if (pods && pods->takeover(role, now) && !previous.empty() && restore(previous)) return;
        previous = current;
    }
};
}
