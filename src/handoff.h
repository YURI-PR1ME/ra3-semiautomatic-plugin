#pragma once
#include "selection.h"

// Pure match / selection policy. No Win32, global hooks or engine writes here.
namespace handoff {
using sel::U;
constexpr U entry = ra3build::entry, objectVt = ra3build::objectVt;
enum class Action { None, Take, Give };
struct Keys {
    bool primed=false, held=false;
    Action update(bool foreground, bool j, bool f1, bool f2) {
        if (!foreground) { primed=false; return Action::None; }
        bool down=j && (f1 || f2), edge=primed && !held && down;
        primed=true; held=down;
        if (!edge || !j || f1==f2) return Action::None;
        return f1 ? Action::Take : Action::Give;
    }
};

// Native S (stop) and X (scatter) can reach the local command group either
// side of the 25 ms hotkey poll. Match only a chord and its queued event.
struct Chord {
    U when=0;
    bool stop=false,scatter=false;
    void latch(U now,bool x,bool s) {
        when=now; stop=s; scatter=x;
    }
    bool consume(U kind,U now,bool z,bool x,bool a,bool s) {
        if (kind!=0x21a && kind!=0x21b) return false;
        bool &waiting=kind==0x21a ? stop : scatter;
        const bool down=(z!=x) && (a!=s) && (kind==0x21a ? s : x);
        const bool single=kind==0x21a ? (s && !z && !x) : (x && !a && !s);
        const bool match=down || (waiting && !single && U(now-when)<=140);
        waiting=false;
        return match;
    }
};

struct Match { U serial, player, ai, manager; };
struct Teams { U manual, automatic; };
enum class Role : U { Unit, Factory, Yard, Unknown };
struct Ref { U id, object; Role role=Role::Unit; };
struct Result { U changed=0, skipped=0, failed=0; bool expired=false; };

template<class Read>
bool word(Read read,U addr,U &out) { return read(addr,&out,sizeof out); }

template<class Read>
bool nativeBuild(Read read) {
    // Check both destination branches, not just a PE timestamp.
    const unsigned char prologue[]={0x8b,0x81,0x8c,0,0,0,0x85,0xc0,0x74,0x4f};
    unsigned char code[sizeof prologue];
    if (!sel::supported(read) || !read(entry,code,sizeof code) ||
        std::memcmp(code,prologue,sizeof code)) return false;
    auto calls=[&](U at,U target) {
        unsigned char op=0; U rel=0;
        return read(at,&op,1) && op==0xe8 && word(read,at+1,rel) && at+5+rel==target;
    };
    return calls(ra3build::entryExternalCall,entry) &&
           calls(entry+0x2a,ra3build::helper7EC5A0) && calls(entry+0x46,ra3build::helper7EC5A0) &&
           calls(entry+0x36,ra3build::helper916310) && calls(entry+0x52,ra3build::helper90B050);
}
template<class Read>
bool current(Read read, const Match &m) {
    U pl=0,player=0,ai=0,mgr=0;
    return m.serial && sel::valid(m.player) && sel::valid(m.ai) && sel::valid(m.manager) &&
           word(read,sel::players,pl) && sel::valid(pl) &&
           word(read,pl+0x28,player) && player==m.player &&
           word(read,player+0x8c,ai) && ai==m.ai &&
           word(read,player+0x90,mgr) && mgr==m.manager;
}
template<class Read>
bool ownedTeam(Read read, U team, U player) {
    U proto=0, owner=0;
    return sel::valid(team) && word(read,team+4,proto) && sel::valid(proto) &&
           word(read,proto+8,owner) && owner==player;
}
template<class Read>
bool teams(Read read, const Match &m, Teams &out) {
    return current(read,m) && word(read,m.ai+0x10,out.manual) &&
           word(read,m.player+0xac,out.automatic) && out.manual!=out.automatic &&
           ownedTeam(read,out.manual,m.player) && ownedTeam(read,out.automatic,m.player);
}
template<class Read>
bool objectTeam(Read read, const Ref &ref, U player, U &team) {
    U vt=0,id=0,owner=0,flags=0;
    return sel::valid(ref.object) && ref.id && ref.id!=0xffffffffu &&
           word(read,ref.object,vt) && vt==objectVt &&
           word(read,ref.object+0xdc,id) && id==ref.id &&
           word(read,ref.object+0x418,owner) && owner==player &&
           word(read,ref.object+0xcc,flags) && !(flags & 0x400) &&
           word(read,ref.object+0x414,team) && sel::valid(team);
}
// Short-lived, revalidated batch. Never persist the UI snapshot between keys.
struct Box {
    U local=0, count=0;
    sel::Item rows[sel::limit]{};
    bool invalid=false;
};

template<class Read>
sel::State selected(Read read,U player,Box &out) {
    out.count=0; out.local=0; out.invalid=true;
    sel::Snapshot s{};
    auto state=sel::sample(read,s);
    if (state!=sel::ready) return state;
    if (!player || s.local!=player) return sel::unstable;
    out.local=player; out.invalid=false;
    for (U i=0;i<s.count;++i) {
        const auto &x=s.rows[i];
        if (x.marked && x.object && x.owner==player) out.rows[out.count++]=x;
    }
    return sel::ready;
}

template<class Read>
bool eligible(Read read,const sel::Item &x,U player,U &team,bool requireUpdate=true) {
    U back=0,object=0,update=0;
    return x.owner==player && x.vtable==objectVt &&
           sel::valid(x.drawable) && x.back==x.drawable &&
           objectTeam(read,{x.id,x.object},player,team) && team==x.team &&
           ownedTeam(read,team,player) &&
           word(read,x.object+0xf4,back) && back==x.drawable &&
           word(read,x.drawable+0x138,object) && object==x.object &&
           (!requireUpdate || (word(read,x.object+0x374,update) && sel::valid(update)));
}

struct List {
    // Addresses here are passive identity checks only. Native calls always use
    // a freshly sampled and revalidated selection on the setup thread.
    Ref tracked[sel::limit]{};
    U count=0;
    void clear() { count=0; }
    void erase(U pos) { tracked[pos]=tracked[--count]; }
    void forget(U id) {
        for (U i=0;i<count;++i) if (tracked[i].id==id) { erase(i); break; }
    }
    const Ref *find(U id) const {
        for (U i=0;i<count;++i)
            if (tracked[i].id==id) return &tracked[i];
        return nullptr;
    }
    bool has(Ref r) const {
        const Ref *row=find(r.id);
        return row && row->object==r.object;
    }
    U buildings() const {
        U total=0;
        for (U i=0;i<count;++i) if (tracked[i].role!=Role::Unit) ++total;
        return total;
    }
};

    // 1.12 ThingTemplate::KindOf. Recheck when dispatching, e.g. after
// deployment into a structure. Ignore unknown types and incomplete reads.
template<class Read>
Role roleOf(Read read,U object,bool buildings=true) {
    U type=0,bits=0,high=0;
    if (!sel::valid(object) || !word(read,object+4,type) || !sel::valid(type) ||
        !word(read,type+0xc0,bits)) return Role::Unknown;
    constexpr U immobile=1u<<4,structure=1u<<9,commandCenter=1u<<18;
    constexpr U infantry=1u<<10,aircraft=1u<<14,vehicle=1u<<(204-192);
    constexpr U yard=1u<<(207-192);
    if (bits&structure) {
        if (!buildings) return Role::Unknown;
        // Mirror the production lookup's two prerequisites (0x755EB0).
        // Structures without a production interface get no permissions.
        U modules=0,queues=0;
        if (!word(read,type+0xd8,high) || !word(read,object+0x310,modules) || !modules ||
            !word(read,object+0x3c0,queues) || !queues) return Role::Unknown;
        return high&yard ? Role::Yard : Role::Factory;
    }
    if (bits&(immobile|commandCenter)) return Role::Unknown;
    if (bits&(infantry|aircraft)) return Role::Unit;
    if (!word(read,type+0xd8,high) || !(high&vehicle)) return Role::Unknown;
    return Role::Unit;
}

struct Delegated : List {
    template<class Read>
    bool alive(Read read,U player,Ref r) const {
        U team=0;
        return objectTeam(read,r,player,team) && ownedTeam(read,team,player) &&
               r.role!=Role::Unknown && roleOf(read,r.object)==r.role;
    }
    template<class Read>
    bool permits(Read read,U player,Ref r) const {
        const Ref *row=find(r.id);
        return row && row->object==r.object && row->role==Role::Unit && alive(read,player,*row);
    }
    template<class Read>
    bool permitsProduction(Read read,U player,U producer,bool construction) const {
        const Ref *row=find(producer);
        return row && (row->role==Role::Yard || (!construction && row->role==Role::Factory)) &&
               alive(read,player,*row);
    }
    template<class Read>
    void prune(Read read,U player) {
        for (U i=0;i<count;) {
            if (!alive(read,player,tracked[i])) erase(i);
            else ++i;
        }
    }
    // Resolve current() and teams() for the supplied match type. Online
    // matches validate the sender's slot, even on the other client.
    template<class Read,class Invoke,class MatchT=Match>
    Result apply(Read read,const MatchT &m,const Box &s,Action action,Invoke invoke,bool buildings=true) {
        Result result{};
        if (action==Action::None || s.invalid || s.count>sel::limit || s.local!=m.player ||
            !current(read,m)) {
            result.expired=true; return result;
        }
        prune(read,m.player);
        for (U i=0;i<s.count;++i) {
            const auto &x=s.rows[i];
            Ref ref{x.id,x.object};
            U before=0;
            if (!current(read,m)) { result.expired=true; break; }
            if (action==Action::Take) {
                // Revocation does not depend on being able to change native teams.
                if (has(ref)) { forget(ref.id); ++result.changed; }
                else ++result.skipped;
                continue;
            }
            ref.role=roleOf(read,x.object,buildings);
            if (count>=sel::limit || find(ref.id) || ref.role==Role::Unknown ||
                !eligible(read,x,m.player,before,ref.role==Role::Unit)) {
                ++result.skipped; continue;
            }
            // Production is addressed to the producer's ID. Never move a
            // building into a unit team or add it to a mobile command group.
            if (ref.role!=Role::Unit) {
                tracked[count++]=ref;
                ++result.changed;
                continue;
            }
            Teams dest{};
            if (!teams(read,m,dest)) { ++result.failed; continue; }
            // Ordinary units already belong to the AI pool. A unit explicitly
            // placed in the native manual team must be returned to it first.
            if (before==dest.manual) {
                Teams now{};
                if (!teams(read,m,now) || dest.manual!=now.manual ||
                    dest.automatic!=now.automatic) { result.expired=true; break; }
                invoke(m.player,x.object,true,x.id,before,dest.automatic);
                U team=0;
                if (!current(read,m)) { ++result.failed; result.expired=true; break; }
                if (!objectTeam(read,ref,m.player,team) || team!=dest.automatic ||
                    !alive(read,m.player,ref)) { ++result.failed; continue; }
            }
            tracked[count++]=ref;
            ++result.changed;
        }
        return result;
    }
};

struct Control : List {
    template<class Read>
    bool manualProducer(Read read,U player,U id) const {
        const Ref *row=find(id);
        U team=0;
        return row && row->role!=Role::Unit && objectTeam(read,*row,player,team) &&
               ownedTeam(read,team,player) && roleOf(read,row->object)==row->role;
    }
    template<class Read>
    void prune(Read read,const Match &m,const Teams &dest) {
        for (U i=0;i<count;) {
            U team=0;
            const Ref &ref=tracked[i];
            if (!objectTeam(read,ref,m.player,team) ||
                (ref.role==Role::Unit ? team!=dest.manual :
                 !ownedTeam(read,team,m.player) || roleOf(read,ref.object)!=ref.role)) erase(i);
            else ++i;
        }
    }
    template<class Read,class Invoke>
    Result apply(Read read, const Match &m, const Box &s,
                 Action action, Invoke invoke) {
        Result result{};
        Teams dest{};
        if (action==Action::None || s.invalid || s.count>sel::limit || s.local!=m.player ||
            !teams(read,m,dest)) { result.expired=true; return result; }
        prune(read,m,dest);
        const bool give=action==Action::Give;
        U target=give ? dest.automatic : dest.manual;
        for (U i=0;i<s.count;++i) {
            const auto &x=s.rows[i];
            bool duplicate=false;
            for (U j=0;j<i;++j)
                if (s.rows[j].id==x.id || s.rows[j].object==x.object) { duplicate=true; break; }
            U before=0;
            const Role role=roleOf(read,x.object);
            if (role==Role::Factory || role==Role::Yard) {
                // In full mode the list records exclusions. A producer stays
                // on its original team, even when its queue is reserved.
                const Ref ref{x.id,x.object,role};
                if (!current(read,m)) { result.expired=true; break; }
                if (duplicate || !eligible(read,x,m.player,before,false) ||
                    (give ? !has(ref) : has(ref) || count>=sel::limit)) {
                    ++result.skipped; continue;
                }
                if (give) forget(x.id);
                else tracked[count++]=ref;
                ++result.changed;
                continue;
            }
            if (duplicate || !eligible(read,x,m.player,before) ||
                (give ? before!=dest.manual : before==dest.manual) ||
                (!give && count>=sel::limit)) { ++result.skipped; continue; }
            Teams now{};
            if (!teams(read,m,now) || now.manual!=dest.manual ||
                now.automatic!=dest.automatic) { result.expired=true; break; }
            // Never call the whole-team or whole-player script action.
            const Ref ref{x.id,x.object};
            invoke(m.player,x.object,give,x.id,before,target);
            U after=0;
            if (!current(read,m)) { ++result.failed; result.expired=true; break; }
            if (!objectTeam(read,ref,m.player,after) || after!=target) {
                ++result.failed; continue;
            }
            forget(x.id);
            if (!give) tracked[count++]=ref;
            ++result.changed;
        }
        return result;
    }
};

// A newly produced unit inherits the control side of its production building.
// Selected mode: a delegated building adds the unit to the AI list.
// Full mode: a reserved/player-held building adds the unit to the control
// list. The native team change is deferred to the game-thread timer.
struct Born {
    bool assigned=false;
    bool needTransfer=false;
    bool toAI=false;
    U team=0;
    U producer=0;
    Ref unit{};
};
template<class Read,class MatchT=Match>
Born inheritProduction(Read read,const MatchT &m,bool limited,
                       U producerObject,U unitObject,
                       Delegated &delegated,Control &control) {
    Born result{};
    if (!current(read,m) || !sel::valid(producerObject) || !sel::valid(unitObject))
        return result;
    U producerId=0,unitId=0;
    if (!word(read,producerObject+0xdc,producerId) || !producerId ||
        !word(read,unitObject+0xdc,unitId) || !unitId || unitId==producerId)
        return result;
    List &active=limited ? static_cast<List&>(delegated) : static_cast<List&>(control);
    const Ref *producer=active.find(producerId);
    if (!producer || producer->object!=producerObject ||
        producer->role==Role::Unit || producer->role==Role::Unknown) return result;
    const Role producerRole=roleOf(read,producerObject);
    if (producerRole==Role::Unit || producerRole==Role::Unknown ||
        producerRole!=producer->role) return result;
    if (limited) {
        if (!delegated.alive(read,m.player,*producer)) return result;
    } else if (!control.manualProducer(read,m.player,producerId)) {
        return result;
    }
    Ref unit{unitId,unitObject,Role::Unit};
    if (roleOf(read,unitObject)!=Role::Unit) return result;
    if (delegated.find(unitId) || control.find(unitId)) return result;
    Teams sides{};
    U team=0;
    if (!teams(read,m,sides) || !objectTeam(read,unit,m.player,team)) return result;
    if (active.count>=sel::limit) return result;
    active.tracked[active.count++]=unit;
    result.assigned=true;
    result.toAI=limited;
    result.team=team;
    result.producer=producerId;
    result.unit=unit;
    result.needTransfer=limited ? team==sides.manual : team!=sides.manual;
    return result;
}
} // namespace handoff
