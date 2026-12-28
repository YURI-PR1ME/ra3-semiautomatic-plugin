#include "online_world.h"
#include "../src/online_tactics.h"
#include <vector>
#include <array>
#include <cmath>

using namespace onlineTask;
struct Player {
    online::Match match{};
    bool paused=false,selected=false;
    handoff::Control control{};
    handoff::Delegated delegated{};
    State task{};
};

static void point(OnlineWorld& w,U at,float x,float y=0,float z=0) {
    auto put=[&](U addr,float f) { U u; std::memcpy(&u,&f,4); w.put(addr,u); };
    put(at,x); put(at+4,y); put(at+8,z);
}
static void wireTests() {
    OnlineWorld w;
    auto read=[&](U a,void* p,size_t n){return w.read(a,p,n);};
    constexpr U base=0x450000;
    orders::Header h{0,orders::saveTeam,3,2,255,base};
    auto arg=[&](U i,U type,U val) {
        U p=base+i*16;
        w.put(p,type); w.put(p+4,val); w.put(p+8,0); w.put(p+12,0);
    };
    Click c;
    arg(0,0,group);
    arg(1,4,0x62000001);
    assert(parse(read,h,c)==Parse::Other);
    for (U i=0;i<=5;++i) {
        const auto op=Command(i);
        arg(1,4,tag(17,op));
        assert(parse(read,h,c)==Parse::Valid && c.command()==op && !c.extra.size);
    }
    arg(1,4,tag(17,Command(6)));
    assert(parse(read,h,c)==Parse::Invalid);
    arg(1,4,tag(0,Command::Strike));
    assert(parse(read,h,c)==Parse::Invalid);
    arg(1,4,tag(1,Command::Free));
    arg(2,4,99); h.count=3;
    assert(parse(read,h,c)==Parse::Invalid);
    arg(1,4,tag(65535,Command::Assault));
    assert(parse(read,h,c)==Parse::Valid && c.extra.size==1 && c.extra.contains(99));
    arg(3,4,99); h.count=4;
    assert(parse(read,h,c)==Parse::Invalid);
    arg(3,0,100); assert(parse(read,h,c)==Parse::Invalid);
    arg(3,4,0); assert(parse(read,h,c)==Parse::Invalid);
    for (U j=2;j<255;++j) arg(j,4,100+j);
    h.count=255; assert(parse(read,h,c)==Parse::Valid && c.extra.size==253);
    h.count=h.capacity=256; assert(parse(read,h,c)==Parse::Invalid);
    h.count=2; arg(0,0,1);
    assert(parse(read,h,c)==Parse::Other);
}

static std::vector<U> play(U bias) {
    OnlineWorld w;
    auto read=[&](U a,void* p,size_t n){return w.read(a,p,n);};
    Player a,b;
    a.match={1,2,w.a,w.aiA,w.mgrA};
    b.match={1,3,w.b,w.aiB,w.mgrB}; b.selected=true;
    const U args=0x88000;
    auto make=[&](U id,U owner,U team,float x) {
        auto row=w.unit(id,bias+id*0x2000,owner,team);
        w.put(w.unitType+0xc0,(1u<<10)|(1u<<5));
        w.put(w.unitType+0xd0,0); w.put(w.unitType+0xe0,0);
        point(w,row.object+0x38,x);
        return Ref{id,row.object};
    };
    auto a1=make(10,w.a,w.autoA,0),a2=make(11,w.a,w.autoA,800);
    auto hand=make(12,w.a,w.manualA,0),b1=make(13,w.b,w.autoB,0);
    auto b2=make(14,w.b,w.autoB,0);
    auto mine=[&](Ref r){return member(read,a,r);};
    auto theirs=[&](Ref r){return member(read,b,r);};
    a.control.tracked[a.control.count++]=hand;
    b.delegated.tracked[b.delegated.count++]=b1;
    assert(mine(a1) && !mine(hand) && !mine(b1));
    assert(theirs(b1) && !theirs(b2) && !theirs(a1));
    std::vector<U> history;
    auto ground=[&](U index) {
        w.put(args,7); point(w,args+4,326,910,-8);
        return orders::Header{0,tactics::move,index,1,1,args};
    };
    auto enemy=[&](U index) {
        w.put(args,4); w.put(args+4,12345);
        return orders::Header{0,tactics::attack,index,1,1,args};
    };
    auto send=[&](Player& p,U frame,U kind,U expected) {
        auto& t=p.task;
        auto allow=[&](Ref r){return member(read,p,r);};
        auto post=[&](U op,const tactics::Target& aim) {
            assert(op==kind);
            if (op==tactics::attack) assert(aim.id==12345);
            if (op==tactics::guard || op==tactics::advance) assert(aim.point.y==910);
            history.insert(history.end(),{frame,p.match.index,op,hash(t.mission.squad)});
            return static_cast<void*>(&p);
        };
        assert(t.pulse(read,allow,frame,post));
        assert(t.queued==&p && t.validDelivery(kind));
        t.queued=nullptr;
        t.prepare(allow);
        assert(t.recipients.size==expected && !t.recipients.contains(hand.id));
        t.delivered=t.recipients;
        t.finish();
    };
    auto& x=a.task; auto& y=b.task;
    x.observed.remember(a1); x.observed.remember(hand); x.observed.remember(b1);
    x.click(Command::Assault,80); x.picked.remember(a2);
    y.click(Command::Strike,80);
    assert(!x.capture(read,a,ground(3),81) && x.aiming());
    assert(y.capture(read,b,enemy(3),82) && x.aiming());
    assert(x.capture(read,a,ground(2),83) && !x.aiming());
    assert(!x.capture(read,a,ground(2),84));
    send(a,84,tactics::move,2); send(b,84,tactics::attack,1);
    assert(x.mission.phase==Phase::Rally && y.mission.phase==Phase::Strike);
    point(w,a2.object+0x38,10);
    send(a,97,tactics::advance,2);
    x.click(Command::Guard,100);
    assert(x.capture(read,a,enemy(2),101) && x.mission.phase==Phase::Assault &&
           x.mission.notice==Notice::Invalid && !x.aiming());
    x.click(Command::Immediate,102); x.picked.remember(a2);
    point(w,a2.object+0x38,820);
    assert(x.capture(read,a,ground(2),103));
    send(a,104,tactics::advance,2);
    assert(x.mission.phase==Phase::Immediate);
    y.click(Command::Guard,110);
    assert(y.capture(read,b,ground(3),114));
    send(b,115,tactics::guard,1);
    assert(y.mission.phase==Phase::Guard);
    x.click(Command::Strike,120); x.click(Command::None,121);
    assert(!x.aiming() && x.mission.phase==Phase::Immediate);
    x.click(Command::Assault,122);
    assert(!x.expire(122+aimFrames-1) && x.expire(122+aimFrames));
    assert(!x.capture(read,a,ground(2),350));
    x.pause(true,360,mine); x.pause(false,510,mine);
    assert(x.mission.started==253);
    a.control.tracked[a.control.count++]=a1;
    x.prune(mine);
    assert(!x.mission.squad.has(a1) && x.mission.squad.count==1);
    y.click(Command::Free,520);
    send(b,521,tactics::stop,1);
    assert(y.mission.phase==Phase::Idle && x.mission.phase==Phase::Immediate);
    y.click(Command::Free,522); assert(!y.mission.send);
    y.click(Command::Guard,523);
    assert(y.capture(read,b,ground(3),524));
    auto dummy=[&](U,const tactics::Target&){return static_cast<void*>(&b);};
    assert(y.pulse(read,theirs,525,dummy) && y.validDelivery(tactics::guard));
    y.pause(true,526,theirs); y.pause(false,550,theirs);
    assert(!y.validDelivery(tactics::guard) && y.mission.send);
    y.queued=nullptr; send(b,551,tactics::guard,1);
    b.delegated.clear(); y.prune(theirs);
    assert(y.mission.phase==Phase::Idle);
    y.click(Command::Guard,570);
    assert(y.capture(read,b,ground(3),571) && y.mission.notice==Notice::Empty);
    x.mission.step(read,mine,1160);
    assert(x.mission.phase==Phase::Idle);
    x.click(Command::Guard,1170);
    x.picked.remember(a2);
    assert(x.capture(read,a,ground(2),1171));
    assert(x.pulse(read,mine,1172,dummy));
    x.click(Command::Free,1173);
    assert(!x.validDelivery(tactics::guard));
    x.queued=nullptr;
    w.put(a2.object+0x418,w.b);
    x.prune(mine);
    assert(!x.mission.send && x.mission.phase==Phase::Idle);
    x=State{};
    assert(!x.queued && !x.aiming() && !x.observed.count);
    return history;
}
int main() {
    wireTests();
    const auto left=play(0x100000), right=play(0x200000);
    assert(!left.empty() && left==right);
    puts("PASS: online five tactics, two simultaneous slots, independent addresses, aim, pause, expiry, recall and obsolete commands");
}
