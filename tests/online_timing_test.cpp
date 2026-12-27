#define RA3_ONLINE_BETA 1
#define RA3_ONLINE_PRESET 1
#define RA3_ONLINE_TIMING 1
#include "../src/online_adjutant.cpp"
#include "online_world.h"
#include <cassert>

int main() {
    using timing::Step;
    static_assert(STATUS_VERSION==46);
    OnlineWorld w;
    auto read=[&](U p,void* data,size_t n){return w.read(p,data,n);};
    timing::Names names;
    const U address=0x11000;
    assert(!std::strcmp(names.identify(read,address).label,"off"));
    assert(!names.parse("A\nA",3) && !names.parse("A\nB\nC",5));
    assert(!names.parse("A\n",2) && !names.parse("A\nBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB",35));
    const char pair[]="Alpha1\r\nAlpha\r\n";
    assert(names.parse(pair,sizeof(pair)-1));
    assert(!std::strcmp(names.identify(read,address).label,"none"));
    auto putName=[&](unsigned header,const wchar_t* name) {
        for (unsigned i=0;i<40;++i) w.mem.erase(address+i);
        const auto bytes=reinterpret_cast<const unsigned char*>(name);
        for (unsigned i=0;i<2*(std::wcslen(name)+1);++i) w.mem[address+header+i]=bytes[i];
    };
    for (int offset : {0,2,4,8}) {
        putName(offset,L"Alpha1");
        auto result=names.identify(read,address);
        assert(result.prefix==offset && !std::strcmp(result.label,"A"));
        putName(offset,L"Alpha");
        assert(!std::strcmp(names.identify(read,address).label,"B"));
        putName(offset,L"Alpha12");
        assert(!std::strcmp(names.identify(read,address).label,"none"));
    }
    assert(names.parse("yx\nx",4));
    putName(0,L"yx");
    assert(!std::strcmp(names.identify(read,address).label,"ambiguous"));
    auto o=timing::observe(read,w.a);
    assert(o.indexRead && o.index==2 && !o.nameRead && !std::strcmp(o.automatic,"owned"));
    w.put(w.a+0x14,0); w.put(w.a+0xac,0);
    o=timing::observe(read,w.a);
    assert(o.nameRead && !o.name && !std::strcmp(o.automatic,"absent"));
    w.put(w.a+0x14,0x10100); w.put(w.a+0xac,w.autoB);
    o=timing::observe(read,w.a);
    assert(o.nameRead && o.name==0x10100 && !std::strcmp(o.automatic,"unconfirmed"));
    CtrlBlock b{};
    b.magic=CTRL_MAGIC; b.version=STATUS_VERSION;
    b.process=42; b.installed=1;
    assert(!timing::choose(&b,41,1));
    assert(!timing::choose(&b,42,61));
    assert(!timing::choose(&b,42,-1));
    assert(timing::choose(&b,42,timing::advance));
    // Independent peers can observe duplicate callbacks and different
    // counts of frame-zero callbacks without scheduling extra creations.
    for (int k=0;k<=60;++k) {
        const LONG plan=timing::latch(b);
        assert(timing::target(plan)==k && b.timingCurrent==k);
        assert(timing::target(b.timingPlan)==(k==60 ? 60 : k+1));
        timing::Schedule timer;
        unsigned starts=timer.arm(k)==Step::Create ? 1 : 0;
        for (unsigned f=0;f<=63;++f) {
            if (timer.tick(f)==Step::Create) {
                assert(f==unsigned(k) && k>0);
                ++starts;
            }
            assert(timer.tick(f)==Step::None);
        }
        assert(starts==1 && !timer.pending);
        assert(timer.sample(k) && timer.sample(k+1) && timer.sample(k+30) && timer.sample(k+300));
    }
    assert(timing::choose(&b,42,1));
    assert(timing::latch(b)==1 && timing::latch(b)==1);
    assert(timing::choose(&b,42,6));
    assert(b.timingCurrent==1 && b.timingPlan==6);
    timing::Schedule skipped;
    assert(skipped.arm(1)==Step::None && skipped.tick(2)==Step::Missed);
    assert(skipped.tick(1)==Step::None && skipped.tick(3)==Step::None);
    assert(skipped.arm(30)==Step::None && skipped.tick(1)==Step::None);
    assert(skipped.arm(0)==Step::Create && skipped.tick(30)==Step::None);
    b.timingPlan=999;
    assert(timing::latch(b)==-1);
    g_ctrl=&b; g_firstTick=true; g_timing.arm(3); g_players[2]=42;
    resetMatchState();
    assert(!g_timing.pending && !g_firstTick && !g_players[2] && b.timingCurrent==-1);
    g_ctrl=nullptr;
    puts("PASS: timing baseline, frames 1..60, fixed/advance, skipped and duplicate ticks, reset");
}
