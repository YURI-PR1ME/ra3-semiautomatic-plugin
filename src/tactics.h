#pragma once
#include "orders.h"
#include <cmath>

// The mission owns a snapshot of friendly identities, never a game selection.
namespace tactics {
using sel::U;
using handoff::Ref;
// Immediate is Assault without the rally phase: it submits the native
// attack-move at once and keeps the same 900-frame hold.
enum class Command : U { None, Assault, Immediate, Strike, Guard, Free };
enum class Phase : U { Idle, Rally, Assault, Immediate, Strike, Guard, Release };
enum class Notice : U { Normal, Empty, Cancelled, Expired, Invalid, Failed, Done };
constexpr U move=0x214, advance=0x215, attack=0x20d, guard=0x218, stop=0x21a;
constexpr U inputTimeout=15000, rallyFrames=300, strikeFrames=450, assaultFrames=900;
struct Point { float x,y,z; };
static_assert(sizeof(Point)==12);
inline bool valid(Point p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
           std::fabs(p.x)<1000000 && std::fabs(p.y)<1000000 && std::fabs(p.z)<1000000;
}
inline float distance2(Point a,Point b) {
    const float dx=a.x-b.x,dy=a.y-b.y;
    return dx*dx+dy*dy;
}
struct Target { Point point{}; U id=0; };
inline bool pointerOrder(U k) { return k==move || k==advance || k==attack; }
template<class Read>
bool decode(Read read,const orders::Header &h,Command op,Target &target) {
    target={};
    if (!pointerOrder(h.kind) || !h.count || h.count>h.capacity ||
        !sel::valid(h.args)) return false;
    orders::Arg arg{};
    if (!read(h.args,&arg,sizeof arg)) return false;
    if (op==Command::Strike) {
        // Accept only the game's own ordinary object attack. Never acquire
        // an enemy by scanning, or query its location after losing vision.
        if (h.kind!=attack || arg.type!=4 || !arg.value || arg.value==0xffffffffu) return false;
        target.id=arg.value;
        return true;
    }
    if ((op!=Command::Assault && op!=Command::Immediate && op!=Command::Guard) ||
        h.kind==attack || arg.type!=7)
        return false;
    std::memcpy(&target.point,&arg.value,sizeof(Point));
    return valid(target.point);
}

// KindOf CAN_ATTACK, excluding harvesters, deployable cores and MCVs.
template<class Read>
bool fighter(Read read,U player,Ref r) {
    U team=0,type=0,bits=0,deploy=0,extra=0,update=0;
    using handoff::word;
    return r.role==handoff::Role::Unit && handoff::objectTeam(read,r,player,team) &&
           handoff::ownedTeam(read,team,player) &&
           handoff::roleOf(read,r.object)==handoff::Role::Unit &&
           word(read,r.object+0x374,update) && sel::valid(update) &&
           word(read,r.object+4,type) && sel::valid(type) && word(read,type+0xc0,bits) &&
           (bits&(1u<<5)) && !(bits&(1u<<17)) &&
           word(read,type+0xd0,deploy) && !(deploy&(1u<<(158-128))) &&
           word(read,type+0xe0,extra) && !(extra&(1u<<(260-256)));
}
template<class Read>
bool position(Read read,Ref r,Point &p) {
    return read(r.object+0x38,&p,sizeof p) && valid(p);
}
struct Squad : handoff::List {
    void remember(Ref r) {
        if (has(r)) return;
        forget(r.id);
        if (count==sel::limit) {
            std::memmove(tracked,tracked+1,(count-1)*sizeof(Ref));
            --count;
        }
        tracked[count++]=r;
    }
    template<class Allow>
    void prune(Allow allow) {
        for (U i=0;i<count;) {
            if (!allow(tracked[i])) erase(i);
            else ++i;
        }
    }
    template<class Read>
    U gathered(Read read,Point rally) const {
        U ready=0;
        for (U i=0;i<count;++i) {
            Point p{};
            if (position(read,tracked[i],p) && distance2(p,rally)<=180.f*180.f) ++ready;
        }
        return ready;
    }
    // Rally at a real unit near the centre of the squad, never at an
    // arbitrary average point that might lie in water or on a cliff.
    template<class Read>
    bool rallyAt(Read read,Point &result) const {
        Point centre{};
        U n=0;
        for (U i=0;i<count;++i) {
            Point p{};
            if (position(read,tracked[i],p)) { centre.x+=p.x; centre.y+=p.y; ++n; }
        }
        if (!n) return false;
        centre.x/=n; centre.y/=n;
        float best=1e20f;
        for (U i=0;i<count;++i) {
            Point p{};
            if (!position(read,tracked[i],p)) continue;
            const float d=distance2(p,centre);
            if (d<best) { best=d; result=p; }
        }
        return best<1e20f;
    }
};
struct Mission {
    Phase phase=Phase::Idle;
    Command waiting=Command::None;
    Notice notice=Notice::Normal;
    U armedAt=0,started=0,lastCheck=0;
    Squad squad{};
    Target target{};
    Point rally{};
    bool send=false;
    void end(Notice why) {
        // An old task finishing must not disarm the player's new target.
        phase=Phase::Idle; notice=why;
        squad.clear(); target={}; rally={}; send=false;
    }
    void cancel(Notice why) {
        waiting=Command::None;
        notice=why;
    }
    void click(Command op,U now) {
        if (op==Command::Free) {
            cancel(Notice::Normal);
            if (squad.count) { phase=Phase::Release; send=true; }
            else end(Notice::Normal);
        } else if (op==waiting) cancel(Notice::Cancelled);
        else { waiting=op; armedAt=now; notice=Notice::Normal; }
    }
    void expire(bool focus,U now) {
        if (waiting!=Command::None && (!focus || now-armedAt>=inputTimeout))
            cancel(focus ? Notice::Expired : Notice::Cancelled);
    }
    template<class Read>
    bool start(Read read,const Squad &members,Target aim,U frame) {
        if (!members.count) { cancel(Notice::Empty); return false; }
        if (waiting==Command::Assault) {
            if (!members.rallyAt(read,rally)) { cancel(Notice::Invalid); return false; }
            phase=members.gathered(read,rally)*3>=members.count*2 ? Phase::Assault : Phase::Rally;
        } else if (waiting==Command::Immediate) {
            phase=Phase::Immediate;
        } else if (waiting==Command::Strike) phase=Phase::Strike;
        else if (waiting==Command::Guard) phase=Phase::Guard;
        else return false;
        cancel(Notice::Normal);
        target=aim; squad=members; started=lastCheck=frame; send=true;
        return true;
    }
    template<class Read,class Allow>
    void step(Read read,Allow allow,U frame) {
        if (phase==Phase::Idle) return;
        if (!send && frame-lastCheck<8) return;
        lastCheck=frame;
        squad.prune(allow);
        if (!squad.count) { end(Notice::Empty); return; }
        if (phase==Phase::Rally && (frame-started>=rallyFrames ||
            squad.gathered(read,rally)*3>=squad.count*2)) {
            phase=Phase::Assault; started=frame; send=true;
        }
        if ((phase==Phase::Strike && frame-started>=strikeFrames) ||
            ((phase==Phase::Assault || phase==Phase::Immediate) &&
             frame-started>=assaultFrames)) end(Notice::Done);
    }
    U kind() const {
        switch (phase) {
            case Phase::Rally: return move;
            case Phase::Assault: return advance;
            case Phase::Immediate: return advance;
            case Phase::Strike: return attack;
            case Phase::Guard: return guard;
            case Phase::Release: return stop;
            default: return 0;
        }
    }
};
} // namespace tactics
