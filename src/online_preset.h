#pragma once
#include "control.h"
#include "online_policy.h"

// Both peers use the engine slot index. Never use the local perspective,
// lobby display order, a player's name, faction or spawn point as the key.
namespace preset {
using online::U;
constexpr U mask=(1u<<2)|(1u<<3);
constexpr OnlineSettings settings(U index) {
    return index==2 ? OnlineSettings{1,MODE_FULL,DIFF_HARD} :
           index==3 ? OnlineSettings{1,MODE_SELECTED,DIFF_BRUTAL} :
                      OnlineSettings{0,MODE_FULL,DIFF_HARD};
}
constexpr bool supports(U participants,U local) {
    return participants==mask && (local==2 || local==3);
}

// Read-only diagnostics. Only compare identities within the current process.
// The creation callback runs before either team is guaranteed to exist.
enum class Status { Unchecked, Stale, NoManual, NoAutomatic, Same, ManualOwner, AutomaticOwner, Ready };
inline const char* reason(Status state) {
    switch(state) {
        case Status::Stale: return "stale-player";
        case Status::NoManual: return "missing-manual";
        case Status::NoAutomatic: return "missing-automatic";
        case Status::Same: return "same-team";
        case Status::ManualOwner: return "manual-owner";
        case Status::AutomaticOwner: return "automatic-owner";
        case Status::Ready: return "ok";
        default: return "unchecked";
    }
}
template<class Read>
Status check(Read read,const online::Match& match) {
    if (!online::current(read,match)) return Status::Stale;
    U manual=0,automatic=0;
    if (!handoff::word(read,match.ai+0x10,manual) || !sel::valid(manual))
        return Status::NoManual;
    if (!handoff::word(read,match.player+0xac,automatic) || !sel::valid(automatic))
        return Status::NoAutomatic;
    if (manual==automatic) return Status::Same;
    if (!handoff::ownedTeam(read,manual,match.player)) return Status::ManualOwner;
    if (!handoff::ownedTeam(read,automatic,match.player)) return Status::AutomaticOwner;
    return Status::Ready;
}
} // namespace preset
