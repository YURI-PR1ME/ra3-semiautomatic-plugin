#pragma once
#include <cstdint>
#include <string>

namespace chatprobe {
// Operate on notifications only. No parsing or storage of the chat history.
struct JoinLines {
    std::string partial;
    bool skip = false;
    unsigned messages = 0;
    bool feed(const char* bytes, size_t n) {
        bool found = false;
        for (size_t i=0; i<n; ++i) {
            char c=bytes[i];
            if (c=='\n') {
                if (!skip && partial.size()>25 && partial[0]=='[' &&
                    partial[24]==']' &&
                    partial.compare(25, std::string::npos,
                          " [info] Raise event RA3BattleNet!RoomJoin success")==0)
                    found=true;
                if (!skip && partial.size()>25 && partial[0]=='[' && partial[24]==']' &&
                    partial.compare(25,std::string::npos,
                        " [info] Raise event RA3BattleNet!RoomMessage success")==0)
                    ++messages;
                partial.clear();
                skip=false;
            } else if (!skip && c!='\r') {
                if (partial.size()<200) partial+=c;
                else skip=true;
            }
        }
        return found;
    }
};

struct RoomTrigger {
    uint64_t entered=0, nextJoin=0, cooldown=0;
    bool local=false;
    void start(uint64_t now) { *this={}; entered=now; }
    bool fallbackDue(uint64_t now, bool known) const {
        return !known && !local && now>=entered && now-entered>=1500;
    }
    void memberJoined(uint64_t now) {
        // The first notification often precedes local entry. The initial
        // pair already covers notifications received before it is queued.
        if(local) nextJoin=now+1800;
    }
    bool takeJoin(uint64_t now) {
        if (!local || !nextJoin || now<nextJoin || now<cooldown) return false;
        nextJoin=0;
        cooldown=now+4000;
        return true;
    }
};
} // namespace chatprobe
