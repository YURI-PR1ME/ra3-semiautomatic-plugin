#pragma once
#include "tactics.h"
#include "online_policy.h"

// An armed command is per sender, on the simulation timeline. No remote
// client reads the UI selection, wall clock, foreground window or mouse.
namespace onlineTask {
using sel::U;
using tactics::Command;
using tactics::Phase;
using tactics::Notice;
using handoff::Ref;
// The pre-team merge no longer uses the old beta settings group. Only
// records with this marker belong to us. 0 cancels aim, 1..5 are buttons.
constexpr U group=84, marker=0x71c00000u, mask=0xfff00000u;
constexpr U maxExtra=253, aimFrames=225;
static_assert(group<=orders::maxTeam && group>online::maxEventGroup);
inline U tag(U serial,Command op) {
    return marker | ((serial&0xffffu)<<4) | U(op);
}
struct Click {
    U word=0;
    orders::Ids extra{};
    Command command() const { return Command(word&15); }
};
enum class Parse { Other, Invalid, Valid };
template<class Read>
Parse parse(Read read,const orders::Header& h,Click &out) {
    if (h.kind!=orders::saveTeam || h.count<2 || h.count>h.capacity ||
        !sel::valid(h.args) || h.args>0xffffffffu-2*sizeof(orders::Arg)) return Parse::Other;
    orders::Arg first[2]{};
    if (!read(h.args,first,sizeof(first)) || first[0].type!=0 || first[0].value!=group ||
        first[1].type!=4 || (first[1].value&mask)!=marker) return Parse::Other;
    Click tmp{};
    tmp.word=first[1].value;
    if (tmp.command()>Command::Free || !(tmp.word&0xffff0u) ||
        h.count>maxExtra+2 || h.args>0xffffffffu-h.count*sizeof(orders::Arg) ||
        (h.count!=2 && (tmp.command()==Command::None || tmp.command()==Command::Free)))
        return Parse::Invalid;
    for (U i=2;i<h.count;++i) {
        orders::Arg a{};
        if (!read(h.args+i*sizeof a,&a,sizeof a) || a.type!=4 ||
            !tmp.extra.add(a.value) || tmp.extra.size!=i-1) return Parse::Invalid;
    }
    out=tmp;
    return Parse::Valid;
}
inline U hash(const tactics::Squad &list) {
    U v=0;
    for (U i=0;i<list.count;++i) v=v*16777619u+list.tracked[i].id;
    return v;
}
template<class Read,class Slot>
bool member(Read read,const Slot& s,Ref r) {
    if (s.selected ? !s.delegated.has(r) : s.control.has(r)) return false;
    return tactics::fighter(read,s.match.player,r);
}
struct State {
    tactics::Mission mission{};
    tactics::Squad observed{},picked{};
    orders::Ids recipients{},delivered{};
    U version=0,queuedVersion=0,queuedKind=0,pausedAt=0,lastWord=0;
    void* queued=nullptr;
    void* delivering=nullptr;
    bool suspended=false,overdue=false;
    U queuedAt=0;
    bool aiming() const { return mission.waiting!=Command::None; }
    U view() const {
        return 1u | (U(mission.waiting)<<1) | (U(mission.phase)<<4) |
               (U(mission.notice)<<8) | (mission.squad.count<<12);
    }
    void cancel(Notice n) { mission.cancel(n); picked.clear(); }
    void click(Command op,U frame) {
        picked.clear();
        if (op==Command::None) { cancel(Notice::Cancelled); return; }
        if (op==Command::Free) ++version;
        mission.click(op,frame);
    }
    bool expire(U frame) {
        if (!aiming() || frame-mission.armedAt<aimFrames) return false;
        cancel(Notice::Expired);
        return true;
    }
    template<class Allow>
    void prune(Allow allow) {
        if (mission.phase==Phase::Idle) return;
        mission.squad.prune(allow);
        if (!mission.squad.count) {
            ++version;
            mission.end(Notice::Empty);
        }
    }
    template<class Allow>
    void pause(bool paused,U frame,Allow allow) {
        if (paused) {
            if (queued && queuedVersion==version) mission.send=true;
            ++version;
            cancel(Notice::Normal);
            suspended=mission.phase!=Phase::Idle;
            pausedAt=frame;
        } else if (suspended) {
            mission.started+=frame-pausedAt;
            mission.lastCheck+=frame-pausedAt;
            suspended=false;
            prune(allow);
        }
    }
    template<class Read,class Slot>
    bool capture(Read read,const Slot& s,const orders::Header& h,U frame) {
        if (!aiming() || s.paused || h.index!=s.match.index || !tactics::pointerOrder(h.kind) ||
            expire(frame)) return false;
        tactics::Target aim{};
        if (!tactics::decode(read,h,mission.waiting,aim)) {
            cancel(Notice::Invalid); return true;
        }
        auto allow=[&](Ref ref){return member(read,s,ref);};
        tactics::Squad squad{};
        if (s.selected) {
            for (U i=0;i<s.delegated.count;++i) {
                auto ref=s.delegated.tracked[i];
                if (allow(ref)) squad.remember(ref);
            }
        } else {
            observed.prune(allow);
            squad=observed;
            for (U i=0;i<picked.count;++i) {
                auto ref=picked.tracked[i];
                if (allow(ref)) squad.remember(ref);
            }
        }
        picked.clear();
        if (mission.start(read,squad,aim,frame)) ++version;
        // The one native targeting order is consumed even on an invalid
        // target or empty roster. A prior mission survives either failure.
        return true;
    }
    template<class Read,class Allow,class Post>
    bool pulse(Read read,Allow allow,U frame,Post post) {
        if (queued || suspended || mission.phase==Phase::Idle) return false;
        mission.step(read,allow,frame);
        if (!mission.send) return false;
        auto aim=mission.target;
        if (mission.phase==Phase::Rally) aim.point=mission.rally;
        queuedVersion=version;
        queuedKind=mission.kind();
        overdue=false; queuedAt=frame;
        queued=post(queuedKind,aim);
        mission.send=false;
        if (!queued) mission.end(Notice::Failed);
        return true;
    }
    bool validDelivery(U kind) const {
        return !suspended && queuedVersion==version && queuedKind==kind && mission.kind()==kind;
    }
    template<class Allow>
    void prepare(Allow allow) {
        mission.squad.prune(allow);
        recipients.size=delivered.size=0;
        for (U i=0;i<mission.squad.count;++i) recipients.add(mission.squad.tracked[i].id);
    }
    void finish() {
        if (mission.phase==Phase::Release) mission.end(Notice::Normal);
        else if (!delivered.size) mission.end(Notice::Empty);
        else mission.squad.prune([&](Ref r){return delivered.contains(r.id);});
    }
};
} // namespace onlineTask
