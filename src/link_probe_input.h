#pragma once
#include <cstdint>

// Panel-thread state only. The caller supplies a button state exclusively
// for the foreground game's active round. No OS hook, cursor or key history.
namespace probeinput {
using U=std::uint32_t;
constexpr U maxGapMs=80, maxHoldMs=450, maxTaps=2048;
struct Stamp { U frame=0, ms=0; };
struct Tap {
    Stamp prior{}, down{}, up{};
    U gap=0;
};
enum class Result { None, Complete, Cancelled, Limit };
struct Sampler {
    U round=0, accepted=0, rejected=0;
    bool primed=false, held=false, enabled=false;
    Stamp last{};
    Tap current{};

    Result cancel() {
        const bool pending=held;
        primed=held=enabled=false;
        if (pending) {++rejected; return Result::Cancelled;}
        return Result::None;
    }
    Result step(U seq,bool active,bool down,Stamp now) {
        if (round!=seq) {
            *this={};
            round=seq;
        }
        if (!seq || !active || !now.frame) return cancel();
        enabled=true;
        // Require seeing an up state after any focus gap, including startup.
        if (!primed) {
            if (!down) {primed=true; last=now;}
            return Result::None;
        }
        const U elapsed=now.ms-last.ms;
        if (now.frame<last.frame || elapsed>maxGapMs) return cancel();
        if (down && !held) {
            current={last,now,{},elapsed};
            held=true;
        }
        last=now;
        if (!held) return Result::None;
        if (elapsed>current.gap) current.gap=elapsed;
        if (now.ms-current.down.ms>maxHoldMs) return cancel();
        if (down) return Result::None;
        current.up=now;
        held=false;
        if (accepted>=maxTaps) {
            if (accepted==maxTaps) {++accepted;return Result::Limit;}
            return Result::None;
        }
        ++accepted;
        return Result::Complete;
    }
};
} // namespace probeinput
