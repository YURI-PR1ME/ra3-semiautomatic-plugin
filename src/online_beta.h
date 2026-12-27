#pragma once
#include "online_policy.h"

// Per-sender selected-mode rules. No local-player or UI lookups here.
namespace online {
template<class Read,class Invoke>
handoff::Result selectedApply(Read read,const Match &m,const handoff::Box &box,
                              handoff::Action action,handoff::Delegated &list,Invoke move) {
    if (action==handoff::Action::Give)
        return list.apply(read,m,box,action,move);
    handoff::Result result{};
    if (action!=handoff::Action::Take || box.invalid || box.count>sel::limit ||
        box.local!=m.player || !current(read,m)) {
        result.expired=true;
        return result;
    }
    list.prune(read,m.player);
    for (U i=0;i<box.count;++i) {
        if (!current(read,m)) { result.expired=true; break; }
        const auto &x=box.rows[i];
        const Ref ref{x.id,x.object};
        U before=0;
        if (x.owner!=m.player || !handoff::objectTeam(read,ref,m.player,before) ||
            !handoff::ownedTeam(read,before,m.player)) {
            ++result.skipped;
            continue;
        }
        // Revoke the grant even when native transfer fails. Z+A must also
        // physically recall units that never had a grant.
        const bool listed=list.has(ref);
        if (listed) list.forget(ref.id);
        if (handoff::roleOf(read,x.object)!=Role::Unit) {
            if (listed) ++result.changed;
            else ++result.skipped;
            continue;
        }
        Teams side{};
        if (!teams(read,m,side)) { ++result.failed; continue; }
        if (before==side.manual) {
            if (listed) ++result.changed;
            else ++result.skipped;
            continue;
        }
        move(m.player,x.object,false,x.id,before,side.manual);
        U after=0;
        if (!current(read,m)) { ++result.failed; result.expired=true; break; }
        if (handoff::objectTeam(read,ref,m.player,after) && after==side.manual)
            ++result.changed;
        else ++result.failed;
    }
    return result;
}

template<class Read,class Invoke>
handoff::Result recallAll(Read read,const Match &m,handoff::Delegated &list,Invoke move) {
    // Snapshot before erasing. A production callback may not have a drawable yet.
    handoff::Box all{};
    all.local=m.player;
    for (U i=0;i<list.count && i<sel::limit;++i) {
        auto &row=all.rows[all.count++];
        row.id=list.tracked[i].id;
        row.object=list.tracked[i].object;
        row.owner=m.player;
    }
    return selectedApply(read,m,all,handoff::Action::Take,list,move);
}

template<class Read>
bool selectedOrder(Read read,const Match &m,const handoff::Delegated &list,
                   const orders::Selection &selection,const orders::Header &h) {
    if (h.index!=m.index || !list.count || !current(read,m)) return false;
    if (orders::productionOrder(h.kind)) {
        orders::Production p{};
        return orders::productionArgs(h,read,p) &&
               list.permitsProduction(read,m.player,p.producer,h.kind!=orders::queueUnit);
    }
    // The final group builder rechecks every resolved object. Restrict
    // forwarding here too so that an unrelated selection cannot issue orders.
    if (!orders::unitOrder(h.kind) || !selection.valid) return false;
    for (U i=0;i<selection.ids.size;++i) {
        const auto *r=list.find(selection.ids.data[i]);
        if (r && list.permits(read,m.player,*r)) return true;
    }
    return false;
}

// Ownership is determined by the producer/child pair, not by callback ECX.
template<class Read,class SlotT>
U inheritBySlot(Read read,SlotT *slots,U count,U producer,U unit,Born &found) {
    found={};
    for (U i=0;i<count;++i) {
        SlotT &s=slots[i];
        if (!s.active) continue;
        if (!s.selected) {
            if (!s.control.count) continue;
            const auto full=inherit(read,s.match,producer,unit,s.control);
            if (!full.assigned) continue;
            found=full;
            return s.match.index;
        }
        if (!s.delegated.count) continue;
        const auto b=handoff::inheritProduction(read,s.match,true,producer,unit,
                                                 s.delegated,s.control);
        if (!b.assigned) continue;
        found.assigned=true;
        found.needTransfer=b.needTransfer;
        found.team=b.team;
        found.producer=b.producer;
        found.unit=b.unit;
        return s.match.index;
    }
    return 0;
}
} // namespace online
