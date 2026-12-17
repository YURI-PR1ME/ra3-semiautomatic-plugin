#pragma once
#include "../src/handoff.h"
#include <cassert>
#include <cstdio>
#include <map>

using namespace handoff;
constexpr U pl=0x10000, player=0x20000, ai=0x30000, mgr=0x40000, manual=0x50000;
constexpr U automatic=0x60000, squad=0x70000, squad2=0x80000, proto=0x90000;
constexpr Match match={1,player,ai,mgr};
struct World {
    std::map<U,unsigned char> mem;
    unsigned calls=0;
    void put(U a,U d) {
        for (U i=0;i<4;++i) mem[a+i]=static_cast<unsigned char>(d>>(i*8));
    }
    void call(U a,U d) { mem[a]=0xe8; put(a+1,d-a-5); }
    bool get(U a,void *out,size_t n) const {
        for(size_t i=0;i<n;++i) {
            auto it=mem.find(a+i);
            if (it==mem.end()) return false;
            static_cast<unsigned char*>(out)[i]=it->second;
        }
        return true;
    }
    World() {
        put(sel::base+60,0x100); put(sel::base+0x100,0x4550);
        put(sel::base+0x108,ra3build::stamp); put(ra3build::selectionCheck,sel::global);
        put(entry,0x008c818b); put(entry+4,0xc0850000); put(entry+8,0x4f74);
        call(ra3build::entryExternalCall,entry);
        call(entry+0x2a,ra3build::helper7EC5A0);
        call(entry+0x46,ra3build::helper7EC5A0);
        call(entry+0x36,ra3build::helper916310);
        call(entry+0x52,ra3build::helper90B050);
        put(sel::players,pl); put(pl+0x28,player); put(player+0x8c,ai); put(player+0x90,mgr);
        put(ai+0x10,manual); put(player+0xac,automatic);
        put(manual+4,proto); put(automatic+4,proto); put(squad+4,proto); put(squad2+4,proto);
        put(proto+8,player);
    }
    sel::Item unit(U i,U team,U owner=player) {
        U d=0x100000+i*0x1000, o=0x200000+i*0x1000;
        put(d+0x138,o); put(d+0x13c,0x4000);
        put(o,objectVt); put(o+0xdc,776+i); put(o+0xf4,d);
        put(o+0x414,team); put(o+0x418,owner); put(o+0xcc,0); put(o+0x374,0xa0000);
        return {d,o,776+i,team,owner,objectVt,d,1};
    }
};
