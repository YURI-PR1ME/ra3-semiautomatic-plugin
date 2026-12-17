#include "../src/selection.h"
#include <map>
#include <cassert>
#include <cstdio>
using sel::U;
int main() {
    constexpr U m=0x20000, head=m+0x50, pl=0x30000, me=0x40000;
    constexpr U n=0x50000, d=0x60000, t=0x70000;
    std::map<U,U> mem{
        {sel::base+60,0x100},{sel::base+0x100,0x4550},{sel::base+0x108,ra3build::stamp},
        {ra3build::selectionCheck,sel::global},{sel::global,m},{sel::players,pl},{pl+0x28,me},
        {head,head},{head+4,head},{head+8,0},{head+12,0}
    };
    auto read=[&](U a,void* dst,size_t size){
        for(size_t i=0;i<size;i+=4) {
            auto it=mem.find(a+i);
            if (it==mem.end()) return false;
            std::memcpy((char*)dst+i,&it->second,4);
        }
        return true;
    };
    sel::Snapshot s{};
    assert(sel::supported(read));
    mem[sel::base+0x108]++;
    assert(!sel::supported(read));
    assert(sel::sample(read,s)==sel::ready && s.count==0);
    for(U i=0;i<2;++i) {
        U node=n+16*i, dr=d+0x400*i, obj=t+0x500*i;
        U prev=mem[head+4];
        mem[prev]=node; mem[node]=head; mem[node+4]=prev; mem[node+8]=dr;
        mem[head+4]=node; ++mem[head+12];
        mem[dr+0x138]=obj; mem[dr+0x13c]=0x4000;
        mem[obj]=ra3build::objectVt; mem[obj+0xdc]=77+i; mem[obj+0xf4]=dr;
        mem[obj+0x414]=0x90000; mem[obj+0x418]=me+0x100*i;
        assert(sel::sample(read,s)==sel::ready && s.count==i+1 && s.objects==i+1);
        assert(s.owned==1 && s.rows[i].id==77+i && s.rows[i].marked==1);
    }
    mem[pl+0x28]=0;
    assert(sel::sample(read,s)==sel::ready && !s.owned);
    mem[pl+0x28]=me;
    mem[d+0x138]=0;
    assert(sel::sample(read,s)==sel::ready && s.count==2 && s.objects==1 && !s.owned);
    mem[d+0x138]=t;
    int passes=0;
    auto change=[&](U a,void* dst,size_t size) {
        if(a==t+0xdc && ++passes==2) ++mem[a];
        return read(a,dst,size);
    };
    assert(sel::sample(change,s)==sel::unstable && !s.count);
    mem[n]=n; // cycle
    assert(sel::sample(read,s)==sel::unstable && !s.owned);
    mem[n]=n+16; mem[head+4]=n;
    assert(sel::sample(read,s)==sel::unstable);
    mem[head+4]=n+16; mem[head+12]=1;
    assert(sel::sample(read,s)==sel::unstable);
    mem[head+12]=sel::limit+1;
    assert(sel::sample(read,s)==sel::overLimit);
    mem[head+12]=2; mem.erase(t+0xdc);
    assert(sel::sample(read,s)==sel::unstable && !s.count);
    mem[sel::global]=0;
    assert(sel::sample(read,s)==sel::waiting && !s.count);
    puts("PASS: build, empty, single, mixed, no local, null object, changed ID, cycle, tail, length, limit, missing read, teardown");
}
