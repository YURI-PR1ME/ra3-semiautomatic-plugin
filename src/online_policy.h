#pragma once
#include "orders.h"

// Online alpha-1b policy. Every human slot has its own Match and control list.
// Full (global) mode only: the list contains the units/buildings the player
// has taken back from the AI. Existing single-player helpers in handoff.h use
// the local-player PlayerList shortcut, so the online path checks the slot's
// own PlayerList entry and Player index instead.
namespace online {
using U = sel::U;
using handoff::Ref;
using handoff::Role;
using handoff::Teams;

constexpr U groupReserve = 80;    // Z+A: keep selected objects for the player
constexpr U groupRelease = 81;    // Z+S: return selected objects to the AI
constexpr U groupReleaseAll = 82; // X+S: return all tracked objects to the AI
constexpr U groupPause = 83;      // X+A: toggle this slot's AI command filter
constexpr U maxEventGroup = groupPause;
inline bool eventGroup(U group) {
    return group >= groupReserve && group <= maxEventGroup;
}

struct Match {
    U serial = 0, index = 0, player = 0, ai = 0, manager = 0;
};

template<class Read>
bool current(Read read, const Match &m) {
    U list = 0, player = 0, index = 0, ai = 0, manager = 0;
    if (!m.serial || m.index < 2 || m.index >= 20 ||
        !sel::valid(m.player) || !m.ai || !m.manager) return false;
    if (!read(sel::players, &list, sizeof list) || !sel::valid(list)) return false;
    if (!read(list + 0x30 + 4 * m.index, &player, sizeof player) ||
        player != m.player) return false;
    if (!read(m.player + 0x20, &index, sizeof index) || index != m.index) return false;
    if (!read(m.player + 0x8c, &ai, sizeof ai) || ai != m.ai) return false;
    if (!read(m.player + 0x90, &manager, sizeof manager) || manager != m.manager)
        return false;
    return true;
}

template<class Read>
bool teams(Read read, const Match &m, Teams &out) {
    return current(read, m) &&
           handoff::word(read, m.ai + 0x10, out.manual) &&
           handoff::word(read, m.player + 0xac, out.automatic) &&
           out.manual != out.automatic &&
           handoff::ownedTeam(read, out.manual, m.player) &&
           handoff::ownedTeam(read, out.automatic, m.player);
}

template<class Read>
void prune(Read read, handoff::Control &list, const Match &m, const Teams &dest) {
    for (U i = 0; i < list.count;) {
        U team = 0;
        const Ref &ref = list.tracked[i];
        if (!handoff::objectTeam(read, ref, m.player, team) ||
            (ref.role == Role::Unit
                 ? team != dest.manual
                 : !handoff::ownedTeam(read, team, m.player) ||
                       handoff::roleOf(read, ref.object) != ref.role)) {
            list.erase(i);
        } else {
            ++i;
        }
    }
}

// Same transitions as handoff::Control::apply in full mode, with per-slot
// Match/teams. Native team transfer is supplied by the caller.
template<class Read, class Invoke>
handoff::Result apply(Read read, const Match &m, const handoff::Box &s,
                      handoff::Action action, handoff::Control &list,
                      Invoke invoke) {
    handoff::Result result{};
    Teams dest{};
    if (action == handoff::Action::None || s.invalid ||
        s.count > sel::limit || s.local != m.player ||
        !teams(read, m, dest)) {
        result.expired = true;
        return result;
    }
    prune(read, list, m, dest);
    const bool give = action == handoff::Action::Give;
    const U target = give ? dest.automatic : dest.manual;
    for (U i = 0; i < s.count; ++i) {
        const auto &x = s.rows[i];
        bool duplicate = false;
        for (U j = 0; j < i; ++j)
            if (s.rows[j].id == x.id || s.rows[j].object == x.object) {
                duplicate = true;
                break;
            }
        U before = 0;
        const Role role = handoff::roleOf(read, x.object);
        if (role == Role::Factory || role == Role::Yard) {
            const Ref ref{x.id, x.object, role};
            if (!current(read, m)) { result.expired = true; break; }
            if (duplicate ||
                !handoff::eligible(read, x, m.player, before, false) ||
                (give ? !list.has(ref) : list.has(ref) || list.count >= sel::limit)) {
                ++result.skipped;
                continue;
            }
            if (give) list.forget(x.id);
            else list.tracked[list.count++] = ref;
            ++result.changed;
            continue;
        }
        // A just-produced unit can already be in the list while still in
        // the AI team, waiting for its deferred transfer. Giving it back
        // only needs the list removal; the pending transfer is cancelled by
        // the caller.
        const bool isEligible = handoff::eligible(read, x, m.player, before);
        const Ref ref{x.id, x.object};
        if (give && isEligible && list.has(ref) && before == dest.automatic) {
            list.forget(x.id);
            ++result.changed;
            continue;
        }
        if (duplicate ||
            !isEligible ||
            (give ? before != dest.manual : before == dest.manual) ||
            (!give && list.count >= sel::limit)) {
            ++result.skipped;
            continue;
        }
        Teams now{};
        if (!teams(read, m, now) || now.manual != dest.manual ||
            now.automatic != dest.automatic) {
            result.expired = true;
            break;
        }
        invoke(m.player, x.object, give, x.id, before, target);
        U after = 0;
        if (!current(read, m)) {
            ++result.failed;
            result.expired = true;
            break;
        }
        if (!handoff::objectTeam(read, ref, m.player, after) ||
            after != target) {
            ++result.failed;
            continue;
        }
        list.forget(x.id);
        if (!give) list.tracked[list.count++] = ref;
        ++result.changed;
    }
    return result;
}

// Build a short-lived Box from the slot's full-mode list (X+S).
template<class Read>
U boxFromList(Read read, const Match &m, const handoff::Control &list,
              handoff::Box &box) {
    box = {};
    box.local = m.player;
    for (U i = 0; i < list.count && box.count < sel::limit; ++i) {
        const Ref &r = list.tracked[i];
        U vt = 0, back = 0, team = 0, owner = 0;
        if (r.id && sel::valid(r.object) &&
            handoff::word(read, r.object, vt) &&
            handoff::word(read, r.object + 0xf4, back) &&
            handoff::word(read, r.object + 0x414, team) &&
            handoff::word(read, r.object + 0x418, owner)) {
            auto &x = box.rows[box.count++];
            x.id = r.id; x.object = r.object; x.vtable = vt;
            x.drawable = back; x.back = back; x.team = team;
            x.owner = owner; x.marked = 0;
        }
    }
    return box.count;
}

struct Born {
    bool assigned = false;
    bool needTransfer = false;
    U team = 0;
    U producer = 0;
    Ref unit{};
};

// Full-mode half of handoff::inheritProduction for one slot.
template<class Read>
Born inherit(Read read, const Match &m, U producerObject, U unitObject,
             handoff::Control &list) {
    Born result{};
    if (!current(read, m) || !sel::valid(producerObject) ||
        !sel::valid(unitObject)) return result;
    U producerId = 0, unitId = 0;
    if (!handoff::word(read, producerObject + 0xdc, producerId) || !producerId ||
        !handoff::word(read, unitObject + 0xdc, unitId) || !unitId ||
        unitId == producerId) return result;
    const Ref *producer = list.find(producerId);
    if (!producer || producer->object != producerObject ||
        producer->role == Role::Unit || producer->role == Role::Unknown)
        return result;
    const Role producerRole = handoff::roleOf(read, producerObject);
    if (producerRole == Role::Unit || producerRole == Role::Unknown ||
        producerRole != producer->role) return result;
    if (!list.manualProducer(read, m.player, producerId)) return result;
    Ref unit{unitId, unitObject, Role::Unit};
    if (handoff::roleOf(read, unitObject) != Role::Unit) return result;
    if (list.find(unitId)) return result;
    Teams sides{};
    U team = 0;
    if (!teams(read, m, sides) ||
        !handoff::objectTeam(read, unit, m.player, team)) return result;
    if (list.count >= sel::limit) return result;
    list.tracked[list.count++] = unit;
    result.assigned = true;
    result.needTransfer = team != sides.manual;
    result.team = team;
    result.producer = producerId;
    result.unit = unit;
    return result;
}

// Find the owning slot from each slot's own producer list and the unit's
// Player at +0x418; inherit() verifies that ownership. A notification for an
// unrelated AI player, or for a producer no slot has taken back, reaches no
// slot and returns zero. Slot selection does not depend on the production
// callback's context register.
template<class Read, class SlotT>
U inheritFirst(Read read, SlotT *slots, U count, U producerObject,
               U unitObject, Born &found) {
    found = {};
    for (U i = 0; i < count; ++i) {
        SlotT &s = slots[i];
        if (!s.active) continue;
        const Born result = inherit(read, s.match, producerObject, unitObject,
                                    s.control);
        if (result.assigned) {
            found = result;
            return s.match.index;
        }
    }
    return 0;
}

} // namespace online
