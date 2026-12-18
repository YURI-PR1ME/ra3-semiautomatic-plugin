#include "world.h"
#include "../src/tactics.h"
#include <limits>

int main(){
    using namespace tactics;
    World w;
    auto read=[&](U a,void *dst,size_t n){return w.get(a,dst,n);};
    auto scalar=[&](U addr,float f){U bits;std::memcpy(&bits,&f,4);w.put(addr,bits);};
    auto make=[&](U i,float x){
        auto r=w.unit(i,squad);
        U type=0x300000+i*0x200;
        w.put(r.object+4,type); w.put(type+0xc0,(1<<5)|(1<<10));
        w.put(type+0xd0,0); w.put(type+0xe0,0);
        scalar(r.object+0x38,x); scalar(r.object+0x3c,50); scalar(r.object+0x40,10);
        return Ref{r.id,r.object};
    };
    auto a=make(0,0),b=make(1,500),c=make(2,1200);
    auto allow=[&](Ref r){return fighter(read,player,r);};
    assert(allow(a));
    for (U flag:{17,158,260}) {
        U address=0x300000+0xc0+4*(flag/32), old=0;
        assert(word(read,address,old));
        w.put(address,old|(1u<<(flag%32)));
        assert(!allow(a)); w.put(address,old);
    }
    Squad members{};
    members.remember(a); members.remember(b); members.remember(c); members.remember(c);
    assert(members.count==3);
    Mission m{};
    m.click(Command::Guard,0);
    m.expire(true,inputTimeout); assert(m.waiting==Command::None);
    m.click(Command::Strike,20); m.expire(false,30); assert(m.waiting==Command::None);
    m.click(Command::Guard,0); m.click(Command::Guard,3); assert(m.waiting==Command::None);
    m.click(Command::Assault,40);
    Target aim{{600,1800,0},0};
    assert(m.start(read,members,aim,100));
    assert(m.kind()==move && m.rally.x==500 && m.send); m.send=false;
    m.step(read,allow,140); assert(m.kind()==move && !m.send);
    scalar(a.object+0x38,460);
    m.step(read,allow,150); assert(m.kind()==advance && m.send && m.target.point.y==1800);
    m.send=false; m.step(read,allow,150+assaultFrames); assert(m.phase==Phase::Idle);
    scalar(a.object+0x38,0);
    m.click(Command::Assault,45); assert(m.start(read,members,aim,1600)); m.send=false;
    m.step(read,allow,1600+rallyFrames); assert(m.kind()==advance && m.send);
    m.click(Command::Strike,50); assert(m.start(read,members,{{},80},2000));
    assert(m.kind()==attack && m.target.id==80); m.send=false;
    m.click(Command::Guard,60);
    m.step(read,allow,2000+strikeFrames); assert(m.phase==Phase::Idle && m.waiting==Command::Guard);
    assert(m.start(read,members,aim,3000)); m.send=false;
    w.put(c.object+0x418,0x88000); w.put(b.object+0xcc,0x400);
    m.step(read,allow,60000); assert(m.kind()==guard && m.squad.count==1 && !m.send);
    m.click(Command::Free,90); assert(m.kind()==stop && m.send);
    // Immediate attack skips the rally phase and keeps the same assault hold.
    Mission quick{};
    Squad single{};
    single.remember(a);
    quick.click(Command::Immediate,70);
    assert(quick.start(read,single,aim,7000));
    assert(quick.phase==Phase::Immediate && quick.kind()==advance && quick.send);
    quick.send=false;
    quick.step(read,allow,7000+assaultFrames);
    assert(quick.phase==Phase::Idle);
    w.put(a.object+0xdc,999); m.step(read,allow,61000);
    assert(m.phase==Phase::Idle && !m.squad.count);
    constexpr U args=0x97000;
    orders::Header h{1,move,2,1,1,args};
    w.put(args,7); scalar(args+4,56);scalar(args+8,102);scalar(args+12,20);
    assert(decode(read,h,Command::Guard,aim) && aim.point.x==56);
    assert(decode(read,h,Command::Immediate,aim) && aim.point.x==56);
    scalar(args+4,std::numeric_limits<float>::infinity());
    assert(!decode(read,h,Command::Guard,aim));
    h.kind=attack; w.put(args,4); w.put(args+4,65);
    assert(decode(read,h,Command::Strike,aim) && aim.id==65);
    assert(!decode(read,h,Command::Guard,aim));
    assert(!decode(read,h,Command::Immediate,aim));
    w.put(args,5); assert(!decode(read,h,Command::Strike,aim));
    puts("PASS: tactical eligibility, rally threshold and timeout, assault, immediate attack, strike, guard, release, focus and malformed targets");
}
