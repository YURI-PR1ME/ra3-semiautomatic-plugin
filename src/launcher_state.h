#pragma once
#include <cstdint>

// Windows can briefly report two game processes, then the closing one
// without its status channel. A transient zero must not clear this guard.
struct RecentConnection {
    std::uint32_t owner=0,lastSeen=0;
    void remember(std::uint32_t id,std::uint32_t now) {
        if (id) { owner=id; lastSeen=now; }
    }
    bool closing(std::uint32_t id,std::uint32_t now) const {
        return id && id==owner && std::uint32_t(now-lastSeen)<15000u;
    }
};
