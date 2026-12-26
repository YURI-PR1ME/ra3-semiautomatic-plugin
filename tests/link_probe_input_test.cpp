#include "../src/link_probe_input.h"
#include <cassert>
#include <cstdio>

#ifdef RA3_LINK_CLASSIC
#include "../src/link_probe_classic.h"
static void testClassic() {
    using namespace probeinput;
    sel::Snapshot sample{};
    sample.local=2;
    sample.count=sample.objects=sample.owned=2;
    sample.rows[0].id=10; sample.rows[1].id=11;
    const Group own=Group::capture(sel::ready,sample);
    sample.rows[1].id=12;
    const Group other=Group::capture(sel::ready,sample);
    assert(!own.same(other) && own.same(own));
    assert(!Group::capture(sel::unstable,sample).known);
    sample.owned=1;
    const Group empty=Group::capture(sel::ready,sample);
    assert(empty.known && !empty.count);
    Classic c;
    Sampler taps;
    U n=0,reads=0,seq=1,ms=0;
    Choice last=Choice::Unknown;
    auto step=[&](const Group& group,bool down=false,bool active=true,U delay=50){
        ms+=delay;
        const Stamp now{1+ms/66,ms};
        auto result=taps.step(seq,active,down,now);
        c.observe(taps,result,now,[&](){++reads;return group;},[&](U id,Choice what){
            assert(id==n+1);
            n=id; last=what;
        });
    };
    auto settle=[&](const Group& group){ for(int i=0;i<3;++i) step(group); };
    step(empty,false,false);
    step(empty,true);
    assert(!reads);
    step(empty); step(own,true); step(own); settle(own);
    assert(n==1 && last==Choice::Changed && !c.ready(ms));
    for (int i=0;i<60;++i) step(own);
    assert(c.ready(ms));
    step(own,true); step(own); settle(own);
    assert(n==2 && last==Choice::Stable && c.stable==1 && !c.ready(ms));
    step(own,true); step(own); settle(other);
    assert(n==3 && last==Choice::Changed && c.excluded==2);
    step(other,true); step(other); step(other,true);
    assert(n==4 && last==Choice::Rapid);
    step(other); step(other,false,false);
    assert(n==5 && last==Choice::Unknown && c.uncertain==2);
    auto saved=reads;
    step(other,true,false); step(other,false,false);
    assert(reads==saved);
    step(empty); step(empty,true); step(empty); settle(empty);
    assert(n==6 && last==Choice::Empty);
    step(empty,true); step(Group{}); settle(own);
    assert(n==7 && last==Choice::Unknown);
    step(own,true); step(own); step(own,false,true,81);
    assert(n==8 && last==Choice::Unknown && !c.ready(ms));
    step(own); step(own,true); step(own);
    assert(c.pending);
    ++seq; ms=0; n=0;
    step(own); settle(own);
    assert(!n && !c.pending && !c.stable && !c.excluded && !c.uncertain);
    puts("PASS: left click, group identity, late selection change, unowned, rapid, lost focus, gap, cooldown and new match");
}
#endif

int main() {
#ifdef RA3_LINK_CLASSIC
    testClassic();
#endif
    using namespace probeinput;
    Sampler s;
    auto test=[&](bool active,bool down,U frame,U ms,Result expected=Result::None,U seq=1) {
        assert(s.step(seq,active,down,{frame,ms})==expected);
    };
    test(false,true,1,0);
    test(true,true,1,6);
    test(true,false,1,9);
    assert(!s.accepted && !s.held);
    test(true,true,2,23);
    test(true,true,2,39);
    test(true,false,3,50,Result::Complete);
    test(true,false,3,60);
    assert(s.accepted==1 && s.current.down.ms==23 && s.current.up.ms==50 &&
           s.current.gap==16 && s.current.prior.frame==1 && s.current.down.frame==2);
    test(true,true,4,70);
    test(false,true,4,80,Result::Cancelled);
    test(true,true,4,90);
    test(true,false,4,95);
    assert(s.accepted==1 && s.rejected==1);
    test(true,true,5,105);
    test(true,false,5,500,Result::Cancelled);
    test(true,false,7,510);
    test(true,true,7,520);
    test(true,false,6,530,Result::Cancelled);
    test(true,false,9,540);
    test(true,true,9,550);
    for (U t=600;t<=1000;t+=50) test(true,true,9,t);
    test(true,false,9,1010,Result::Cancelled);
    test(true,false,10,1020);
    test(true,true,10,1030);
    test(true,false,0,1040,Result::Cancelled);
    assert(s.rejected==5 && s.accepted==1);
    test(true,false,11,1050);
    test(true,true,11,1060);
    test(true,false,1,4,Result::None,2);
    assert(!s.held && !s.accepted && !s.rejected);
    test(true,true,1,7,Result::None,2);
    test(true,false,1,80,Result::Complete,2);
    assert(s.accepted==1 && s.current.gap==73);
    s.accepted=maxTaps;
    test(true,true,1,96,Result::None,2);
    test(true,false,1,104,Result::Limit,2);
    test(true,true,1,108,Result::None,2);
    test(true,false,1,120,Result::None,2);
    assert(s.accepted==maxTaps+1);
    puts("PASS: timing samples, focus, startup hold, missing frames, stall, limits and round changes");
}
