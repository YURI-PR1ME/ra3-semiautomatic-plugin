#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "build_profile.h"

// Steam RA3 1.12. All addresses and pointers refer to the 32-bit game.
// Reader signature: bool read(uint32_t address, void* dst, size_t length).
namespace sel {
using U = std::uint32_t;
constexpr U base = 0x00400000, global = ra3build::selectionGlobal, players = ra3build::players;
constexpr U limit = 512;
struct Item {
    U drawable, object, id, team, owner, vtable, back, marked;
};
struct Snapshot {
    U manager, local, count, objects, owned;
    Item rows[limit];
};
enum State { waiting, ready, unstable, unsupported, overLimit };

template<class Read>
bool supported(Read read) {
    U pe = 0, stamp = 0, sig = 0;
    return read(base+0x3c,&pe,4) && pe>=64 && pe<=4096 &&
           read(base+pe,&sig,4) && sig==0x4550 &&
           read(base+pe+8,&stamp,4) && stamp==ra3build::stamp &&
           read(ra3build::selectionCheck,&sig,4) && sig==global;
}
inline bool valid(U p) { return p>=0x10000 && p<=0xffffefff && !(p&3); }
template<class Read>
State once(Read read, Snapshot &s) {
    auto word=[&](U a,U &v){ return read(a,&v,4); };
    U list=0;
    if (!word(global,s.manager) || !word(players,list)) return unstable;
    if (!s.manager) return waiting;
    if (!valid(s.manager) || (list && !valid(list))) return unstable;
    if (list && !word(list+0x28,s.local)) return unstable;
    const U head=s.manager+0x50;
    U start[4],end[4];
    if (!read(head,start,sizeof start)) return unstable;
    s.count=start[3];
    if (s.count>limit) return overLimit;
    U node=start[0], prev=head;
    for (U i=0;i<s.count;++i) {
        U link[3];
        if (!valid(node) || node==head || !read(node,link,sizeof link) ||
            link[1]!=prev || !valid(link[2])) return unstable;
        Item &x=s.rows[i];
        x.drawable=link[2];
        U fields[2];
        if (!read(x.drawable+0x138,fields,sizeof fields)) return unstable;
        x.object=fields[0];
        x.marked=(fields[1]>>14)&1;
        if (x.object) {
            U pair[2];
            if (!valid(x.object) || !word(x.object,x.vtable) ||
                !word(x.object+0xdc,x.id) || !word(x.object+0xf4,x.back) ||
                !read(x.object+0x414,pair,sizeof pair)) return unstable;
            x.team=pair[0]; x.owner=pair[1];
            ++s.objects;
            if (s.local && x.owner==s.local) ++s.owned;
        }
        prev=node; node=link[0];
    }
    U again=0, finalList=0, local=0;
    if (node!=head || prev!=start[1] || !read(head,end,sizeof end) ||
        std::memcmp(start,end,sizeof start) || !word(global,again) || again!=s.manager ||
        !word(players,finalList) || list!=finalList ||
        (list && (!word(list+0x28,local) || local!=s.local))) return unstable;
    return ready;
}
inline bool equal(const Snapshot &a,const Snapshot &b) {
    return a.count<=limit && a.count==b.count && a.manager==b.manager &&
           a.local==b.local && !std::memcmp(a.rows,b.rows,a.count*sizeof(Item));
}
// Two passes also catch equal-count changes where the middle node was replaced.
template<class Read>
State sample(Read read, Snapshot &out) {
    Snapshot a{},b{};
    auto state=once(read,a);
    if (state==ready && (once(read,b)!=ready || !equal(a,b))) state=unstable;
    if (state==ready) out=a;
    else out=Snapshot{};
    return state;
}
}
