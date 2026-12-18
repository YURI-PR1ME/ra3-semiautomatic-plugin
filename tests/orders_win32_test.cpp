// Simulate the two x86 call sites in this test process, without loading RA3.
#define RA3_ORDERS_TEST
#include "../src/control.h"
#include "../src/orders.h"
#include <cassert>
#include <cstdio>
#include <cstdarg>
#include <initializer_list>

using sel::U;
static CtrlBlock ctrl{};
static CtrlBlock *g_ctrl=&ctrl;
static LONG g_inTeamHook=0;
static U localPlayer=0;
static U LocalPlayer() { return localPlayer; }
static void Log(const char *format,...) {
    va_list args;
    va_start(args,format); std::vprintf(format,args); va_end(args);
    std::puts("");
}
static bool SafeRead(const void *a,void *b,size_t n) {
    SIZE_T count=0;
    return ReadProcessMemory(GetCurrentProcess(),a,b,n,&count) && count==n;
}
template<class T> static bool SafeRead(const void *a,T *b) { return SafeRead(a,b,sizeof(T)); }
namespace hotkeys {
static handoff::Match match{};
static U playerList[32]{},game[64]{};
static bool focused=true,esc=false;
static bool foregroundGame() {return focused;}
static bool pressed(int code) {return code==VK_ESCAPE && esc;}
static handoff::Control control{};
static handoff::Delegated delegated{};
static handoff::Chord chord{};
static bool chordOrder(U kind) { return chord.consume(kind,120,false,false,false,false); }
static bool readGame(U a,void *out,size_t n) {
    if (a==ra3build::aiQueue && n==4) { *static_cast<U*>(out)=2; return true; }
    if (a==ra3build::humanQueue && n==4) { *static_cast<U*>(out)=1; return true; }
    if (a==sel::players && n==4) { *static_cast<U*>(out)=U(playerList); return true; }
    if (a==ra3build::gameLogic && n==4) { *static_cast<U*>(out)=U(game); return true; }
    if (a==sel::global) return false;
    return SafeRead((void*)a,out,n);
}
}
#include "../src/orders_win32.h"

namespace sim {
using namespace orders;
struct Message {
    U next=0,prev=0;
    Header h{1,0,2,0,5,0};
    Arg args[5]{};
};
static_assert(offsetof(Message,h)==8 && offsetof(Message,args)==0x20);
struct Node { U next,prev,object; };
struct Group {
    U pad;
    Node head;
    Node nodes[5];
    U count;
    Group():pad(0),head{U(&head),U(&head),0},nodes{},count(0) {}
};
struct Object {
    U raw[0x420/4]{};
    U& id(){return raw[0xdc/4];}
    U& owner(){return raw[0x418/4];}
};
static Object a,b,c,foreign;
static U player[0x1300/4]{}, enemy[0x1300/4]{};
static Object *human=nullptr;
static Object *secondHuman=nullptr;
static U nativeReads=0,dispatched=0,released=0,resolves=0;
static Ids result{};
static U resolved[5];
static bool nested=false;
static void __attribute__((thiscall)) add(void *raw,void *unit) {
    Group &group=*static_cast<Group*>(raw);
    assert(group.count<5);
    auto *p=&group.nodes[group.count++];
    *p={U(&group.head),group.head.prev,U(unit)};
    reinterpret_cast<Node*>(p->prev)->next=U(p);
    group.head.prev=U(p);
    result.add(static_cast<Object*>(unit)->id());
}
static void __attribute__((thiscall)) original(void *p,void *g) {
    ++nativeReads;
    if (p==enemy) add(g,&foreign);
    else if (human) {
        add(g,human);
        if (secondHuman) add(g,secondHuman);
    }
}
static void __attribute__((thiscall)) objects(void *raw,void *dst,U cached) {
    assert(!cached);
    ++resolves;
    auto &view=*static_cast<Borrowed*>(raw);
    U n=0;
    for (auto it=view.first;it!=view.last;++it)
        for (Object *o:{&a,&b,&c,&foreign})
            if (*it==o->id()) resolved[n++]=U(o);
    *static_cast<Resolved*>(dst)={resolved,resolved+n,resolved+5};
}
static void __cdecl dispose(void *memory) {assert(memory==resolved); ++released;}

// Reproduce ECX, ESI and the stack argument of the game's actual group call.
// A missing ret 4 or a clobbered callee-saved register also fails this test.
static void __attribute__((naked,noinline)) __cdecl callGroup(void*,void*,void*,void(*)()) {
    __asm__("pushl %esi\n\t movl 8(%esp),%ecx\n\t movl 12(%esp),%esi\n\t"
            "pushl 16(%esp)\n\t call *24(%esp)\n\t popl %esi\n\t ret");
}
static void __attribute__((thiscall)) process(void *logic,void *raw,U flag) {
    assert(logic==&ctrl && !flag);
    ++dispatched;
    Message &msg=*static_cast<Message*>(raw);
    Group group;
    if (nested) {
        nested=false;
        Message other; other.h.kind=0x21a;
        Group child;
        callGroup(player,&other,&child,groupEntry);
        assert(result.size==1 && result.data[0]==a.id());
        result.size=0;
    }
    callGroup(msg.h.index==2?player:enemy,raw,&group,groupEntry);
}
static void send(Message &msg,bool fromAi) {
    result.size=0;
    msg.h.queue=fromAi?2:1;
    msg.h.args=U(msg.args);
    // A queue's dispatch site identifies the source, independent of UI changes.
    if (fromAi) {
        volatile DispatchFn call=reinterpret_cast<DispatchFn>(U(&aiEntry));
        call(&ctrl,&msg,0);
    } else process(&ctrl,&msg,0);
    assert(!local.inFlight && player[groupOffset/4]==0x12345678);
}
static void select(U id,bool replace=true) {
    Message msg;
    msg.h.kind=create;
    msg.h.count=3;
    msg.args[0]={2,U(replace),0,0};
    msg.args[1]={2,0,0,0};
    msg.args[2]={4,id,0,0};
    U before=dispatched;
    send(msg,true);
    assert(before==dispatched);
}
static void order(bool fromAi,U kind,U expected,U index=2) {
    Message msg;
    msg.h.kind=kind; msg.h.index=index;
    send(msg,fromAi);
    assert(result.size==U(expected!=0) && (!expected || result.data[0]==expected));
}
static Message posted;
static void *simulatePost(U kind,const tactics::Target &target) {
    posted={};
    posted.h.kind=kind;
    posted.h.count=kind==tactics::guard ? 2 : kind==tactics::stop ? 0 : 1;
    if (kind==tactics::attack) posted.args[0]={4,target.id,0,0};
    else {
        posted.args[0].type=7;
        std::memcpy(&posted.args[0].value,&target.point,12);
    }
    return &posted;
}
static void missions() {
    using namespace tactics;
    reset();
    ctrl.state=SETUP_READY; ctrl.tick=3; ctrl.curMode=MODE_SELECTED;
    begin(localPlayer,2,3);
    hotkeys::match={3,localPlayer,player[0x8c/4],player[0x90/4]};
    hotkeys::playerList[0x28/4]=localPlayer;
    U &frame=hotkeys::game[0x50/4]; frame=100;
    U proto[3]={0,0,localPlayer}, teamData[2]={0,U(proto)};
    U type[0xf0/4]={};
    type[0xc0/4]=(1<<5)|(1<<10);
    for (auto o:{&a,&b,&c}) {
        o->raw[0]=handoff::objectVt; o->raw[1]=U(type);
        o->raw[0x374/4]=0x70000; o->raw[0x414/4]=U(teamData);
    }
    human=&a;
    auto &list=hotkeys::delegated;
    list.clear(); hotkeys::control.clear();
    list.tracked[list.count++]={b.id(),U(&b)};
    task.enabled=true;
    testPost=simulatePost;
    auto click=[&](Command op) {
        taskClick=LONG((U(ctrl.tick)<<4)|U(op));
        tacticalPulse();
    };
    Message ground{},enemyTarget{};
    ground.h.kind=move; ground.h.count=1; ground.args[0].type=7;
    Point dest{100.f,200.f,4.f};
    std::memcpy(&ground.args[0].value,&dest,12);
    enemyTarget.h.kind=attack; enemyTarget.h.count=1;
    enemyTarget.args[0]={4,foreign.id(),0,0};
    auto tick=[&] { ++frame; tacticalPulse(); };
    auto deliver=[&](U kind,U id) {
        assert(task.queued==&posted && posted.h.kind==kind);
        send(posted,true);
        assert(result.size==1 && result.contains(id) && !task.queued && !task.delivering);
    };
    select(c.id()); // AI selection is C, human selection A, assigned squad B.
    click(Command::Guard);
    order(true,move,0); // no AI/other-player order can consume the human target
    order(true,move,foreign.id(),3);
    assert(task.mission.waiting==Command::Guard);
    U reads=nativeReads;
    send(ground,false);
    assert(!result.size && nativeReads==reads && task.mission.target.point.y==200);
    tick(); deliver(guard,b.id());
    assert(local.ai.ids.size==1 && local.ai.ids.contains(c.id()));
    send(ground,false); assert(result.size==1 && result.contains(a.id()));
    select(b.id()); order(true,move,0);
    click(Command::Free); tick(); deliver(stop,b.id());
    assert(task.mission.phase==Phase::Idle);
    order(true,move,b.id());
    click(Command::Strike); send(enemyTarget,false); tick();
    assert(posted.args[0].value==foreign.id());
    deliver(attack,b.id());
    click(Command::Assault); send(ground,false); tick();
    deliver(advance,b.id());
    click(Command::Immediate); send(ground,false); tick();
    assert(task.mission.phase==Phase::Immediate);
    deliver(advance,b.id());
    click(Command::Guard); send(ground,false); tick();
    list.clear(); send(posted,true);
    assert(!result.size && task.mission.phase==Phase::Idle);
    click(Command::Guard); send(ground,false); tick();
    assert(!task.queued && task.mission.notice==Notice::Empty);
    list.tracked[list.count++]={b.id(),U(&b)};
    click(Command::Strike); send(ground,false);
    assert(!result.size && task.mission.notice==Notice::Invalid);
    click(Command::Guard); hotkeys::esc=true; send(ground,false); hotkeys::esc=false;
    assert(result.contains(a.id()) && task.mission.waiting==Command::None);
    click(Command::Assault); hotkeys::focused=false; tick(); hotkeys::focused=true;
    assert(task.mission.waiting==Command::None);
    click(Command::Guard); send(ground,false); tick(); assert(task.queued);
    setPaused(true); frame+=900; setPaused(false); send(posted,true);
    assert(!result.size && !task.queued);
    tick(); deliver(guard,b.id());
    click(Command::Free); tick(); deliver(stop,b.id());
    taskClick=(2<<4)|LONG(Command::Strike); tick();
    assert(task.mission.waiting==Command::None);
    ctrl.curMode=MODE_FULL; list.clear();
    select(b.id()); order(true,move,b.id());
    select(c.id()); order(true,move,c.id());
    hotkeys::control.tracked[hotkeys::control.count++]={c.id(),U(&c)};
    click(Command::Guard); send(ground,false); tick();
    deliver(guard,b.id());
    reset(); assert(!taskView && !taskClick && !task.observed.count && !task.mission.squad.count);
    puts("PASS: mission queue, player A as pointer, B squad, AI C, one-shot target, guard, strike, immediate attack, attack-move, release, expiry, ungrant, pause, stale click and full-mode exclusion");
}
// Reproduce the 3.259 skirmish sample with a two-unit human selection.
// Selecting the pair and reserving it with Z+A are separate operations.
static void coronaSelection() {
    a.id()=834; b.id()=835; c.id()=832;
    human=&b; secondHuman=&a;
    Message movement;
    movement.h.kind=0x214;
    auto playerMove=[&] {
        send(movement,false);
        assert(result.size==2 && result.contains(834) && result.contains(835));
    };
    for (U id:{832,830,830,830,830,832,828,828,828,828,828,828,828,828,832}) {
        c.id()=id;
        select(id);
        order(true,0x214,id);
        playerMove();
    }
    select(a.id()); order(true,0x214,a.id());
    auto &manual=hotkeys::control;
    manual.tracked[manual.count++]={a.id(),U(&a)};
    manual.tracked[manual.count++]={b.id(),U(&b)};
    select(b.id(),false); select(c.id(),false);
    order(true,0x214,c.id());
    playerMove();
    manual.clear();
    secondHuman=nullptr;
    puts("PASS: Corona 3.259 pair survives interleaved AI orders, Z+A protects both recipients");
}
static void test() {
    native={process,original,objects,add,dispose};
    localPlayer=U(player);
    player[groupOffset/4]=0x12345678;
    auto *lock=reinterpret_cast<CRITICAL_SECTION*>(localPlayer+teamLock);
    InitializeCriticalSection(lock);
    foreign.id()=104;
    a.owner()=b.owner()=c.owner()=localPlayer; foreign.owner()=U(enemy);
    ctrl.state=SETUP_READY;
    ctrl.tick=1;
    reset(); begin(localPlayer,2,1);
    coronaSelection();
    nativeReads=0;
    reset(); begin(localPlayer,2,1);
    a.id()=101; b.id()=102; c.id()=103;
    human=&a;
    hotkeys::control.count=2;
    hotkeys::control.tracked[0]={a.id(),U(&a)};
    hotkeys::control.tracked[1]={c.id(),U(&c)};
    order(true,0x214,0);
    select(b.id());
    order(true,0x214,b.id());
    assert(nativeReads==0);
    order(false,0x214,a.id());
    select(c.id(),false);
    select(foreign.id(),false);
    nested=true;
    order(true,0x20d,b.id());
    order(false,0x21a,a.id());
    order(true,0x214,foreign.id(),3);
    player[0x8c/4]=0x987654; player[0x90/4]=0x654320;
    setPaused(true);
    U prior=dispatched;
    assert(ctrl.aiPaused && !local.ai.ids.size);
    select(b.id());
    order(true,0x214,0); order(true,0x205,0); order(true,0x207,0);
    assert(dispatched==prior && !local.ai.ids.size);
    order(false,0x215,a.id());
    order(true,0x214,foreign.id(),3);
    setPaused(false);
    assert(!ctrl.aiPaused && player[0x8c/4]==0x987654 && player[0x90/4]==0x654320);
    order(true,0x214,0);
    human=&c;
    order(false,0x201,c.id());
    human=nullptr;
    order(false,0x214,0);
    // Team IDs are copied, not borrowed across commands.
    U members[]={a.id(),b.id()};
    U *slot=player+(teamBase+teamStride*12+8)/4;
    slot[0]=U(members);slot[1]=slot[2]=U(members+2);
    Message team;
    team.h.kind=selectTeam;team.h.count=1;
    team.args[0]={0,12,0,0};
    human=&a;
    send(team,true); members[1]=c.id();
    order(true,0x22c,b.id()); order(false,0x214,a.id());
    b.id()=999;
    order(true,0x214,0);
    select(c.id());
    order(true,0x21a,0);
    hotkeys::control.forget(c.id());
    order(true,0x21a,c.id());
    team.args[0].value=85;
    send(team,true);
    order(true,0x214,0);
    order(false,0x214,a.id());
    assert(errors==1 && resolves==released && changes>0 && commands>0);
    Message orphan;
    orphan.h.queue=2; orphan.h.kind=0x214;
    Group stray;
    U before=nativeReads;
    callGroup(player,&orphan,&stray,groupEntry);
    assert(!stray.count && nativeReads==before && errors==2);
    select(c.id());
    reset();
    ctrl.tick=2; begin(localPlayer,2,2);
    order(true,0x214,0);
    order(false,0x214,a.id());
    ctrl.magic=CTRL_MAGIC; ctrl.version=STATUS_VERSION; ctrl.process=42; ctrl.installed=1;
    assert(!SetMode(&ctrl,43,MODE_SELECTED) && !SetMode(&ctrl,42,2));
    assert(SetMode(&ctrl,42,MODE_SELECTED) && ctrl.curMode==MODE_FULL);
    ctrl.curMode=ctrl.nextMode;
    hotkeys::control.clear();
    auto &list=hotkeys::delegated;
    U proto[3]={0,0,localPlayer}, teamData[2]={0,U(proto)};
    U type[0xe0/4]={};
    type[0xc0/4]=1<<10;
    for (auto o:{&a,&b,&c}) {
        o->raw[0]=handoff::objectVt; o->raw[1]=U(type);
        o->raw[0x414/4]=U(teamData);
    }
    select(b.id()); select(a.id(),false); select(c.id(),false);
    prior=dispatched;
    order(true,0x214,0);
    assert(dispatched==prior);
    list.tracked[list.count++]={b.id(),U(&b)};
    for (U k:{0x1fa,0x1fd,0x1fe,0x200,0x205,0x207,0x209,0x20a,0x228,0x24e,0x777})
        order(true,k,0);
    assert(dispatched==prior);
    for (U k:{0x214,0x20d,0x210,0x22c,0x21a}) order(true,k,b.id());
    order(true,0x214,foreign.id(),3);
    order(false,0x214,a.id());
    order(false,0x205,a.id());
    hotkeys::chord.latch(100,true,true);
    order(true,0x21a,b.id());
    order(false,0x21b,0); order(false,0x21a,0);
    order(false,0x21b,a.id()); order(false,0x21a,a.id());
    b.owner()=U(enemy); order(true,0x214,0); b.owner()=localPlayer;
    type[0xc0/4]|=1<<9; order(true,0x214,0); type[0xc0/4]=1<<10;
    list.tracked[0]={b.id(),U(&c)}; order(true,0x214,0);
    list.clear(); order(true,0x214,0);
    U factoryType[0xe0/4]={},yardType[0xe0/4]={};
    factoryType[0xc0/4]=yardType[0xc0/4]=1<<9;
    yardType[0xd8/4]=1<<15;
    for (auto o:{&a,&b,&c}) {
        o->raw[1]=o==&c ? U(yardType) : U(factoryType);
        o->raw[0x310/4]=0x54000; o->raw[0x3c0/4]=1;
    }
    list.tracked[list.count++]={a.id(),U(&a),handoff::Role::Factory};
    list.tracked[list.count++]={c.id(),U(&c),handoff::Role::Yard};
    local.ai.clear();
    auto makeOrder=[](U kind,U producer){
        Message m;
        m.h.kind=kind;
        m.h.count=kind==queueUnit?4:kind==queueStructure?3:5;
        m.args[0]={4,producer,0,0}; m.args[1]={0,0xaabaab22,0,0};
        m.args[2]={kind==queueUnit?2u:0u,kind==placeStructure?1u:0u,0,0};
        m.args[3]={kind==placeStructure?7u:0u,0,0,0};
        m.args[4]={1,0,0,0};
        return m;
    };
    auto expect=[&](Message m,bool pass,bool aiSource=true) {
        U calls=dispatched;
        send(m,aiSource);
        assert(dispatched==calls+U(pass));
        if (aiSource && m.h.index==2) assert(!result.size);
    };
    const auto unit=makeOrder(queueUnit,a.id()),build=makeOrder(queueStructure,c.id()),
               place=makeOrder(placeStructure,c.id());
    // Simulate incompatible production, even with valid producer records.
    // Only this player's local AI must be prevented from issuing the orders.
    ctrl.issue=corona::Production;
    expect(unit,false); expect(build,false); expect(place,false);
    expect(unit,true,false); expect(build,true,false); expect(place,true,false);
    expect(makeOrder(cancelUnit,a.id()),false); expect(makeOrder(sell,c.id()),false);
    Message guest=unit; guest.h.index=3; expect(guest,true);
    ctrl.issue=corona::Ok;
    puts("PASS: Corona unit-only fallback denies local AI production but preserves player and opponent");
    LONG sent=productionSent;
    expect(unit,true); expect(build,true); expect(place,true);
    assert(productionSent==sent+3 && !local.ai.ids.size);
    select(b.id()); // unassigned factory in AI selection must never receive A's order
    expect(unit,true); expect(makeOrder(queueUnit,b.id()),false);
    expect(makeOrder(queueStructure,a.id()),false); expect(makeOrder(placeStructure,a.id()),false);
    select(a.id());
    order(true,0x214,0); // a producer is not a mobile recipient
    expect(makeOrder(queueUnit,b.id()),true,false);
    Message other=makeOrder(queueUnit,foreign.id()); other.h.index=3; expect(other,true);
    for (U kind:{0x203,0x204,0x206,0x208,0x20a,0x24e}) expect(makeOrder(kind,a.id()),false);
    Message bad=unit; bad.args[0].type=0; expect(bad,false);
    bad=unit; bad.h.count=3; expect(bad,false);
    bad=place; bad.args[2].value=0x80000001u; expect(bad,false);
    bad=place; bad.args[3].type=4; expect(bad,false);
    bad=place; bad.h.capacity=3; expect(bad,false);
    bad=build; bad.args[0].value=0; expect(bad,false);
    setPaused(true);
    expect(unit,false); expect(place,false); expect(build,false); expect(unit,true,false);
    setPaused(false); expect(unit,true);
    a.owner()=U(enemy); expect(unit,false); a.owner()=localPlayer;
    c.raw[0xcc/4]=0x400; expect(place,false); c.raw[0xcc/4]=0;
    list.forget(a.id()); expect(unit,false); expect(place,true);
    list.clear(); expect(place,false); expect(build,false);
    ctrl.curMode=MODE_FULL;
    expect(build,true); expect(unit,true);
    auto &manual=hotkeys::control;
    manual.tracked[manual.count++]={a.id(),U(&a),handoff::Role::Factory};
    manual.tracked[manual.count++]={c.id(),U(&c),handoff::Role::Yard};
    expect(unit,false); expect(build,false); expect(place,false);
    expect(makeOrder(queueUnit,b.id()),true);
    expect(unit,true,false); expect(build,true,false); expect(place,true,false);
    for (U kind:{cancelUnit,cancelStructure,sell}) {
        expect(makeOrder(kind,a.id()),false);
        expect(makeOrder(kind,b.id()),true);
    }
    manual.clear(); expect(unit,true); expect(build,true);
    puts("PASS: full mode manual producer exclusion, player queue, sale, cancellation and restoration");
    assert(productionDenied>0);
    puts("PASS: direct producer routing independent of selection, two factories, yard, player, opponent, pause, invalid args, cancellation and revocation");
    setPaused(true);
    ctrl.cmd=CMD_RESUME_AI;
    reset();
    assert(!ctrl.aiPaused && !ctrl.cmd && !local.ai.ids.size && resolves==released);
    assert(!productionSent && !productionDenied);
    puts("PASS: pause without player writes, foreign queue, next mode, restricted recipients and production, deployment, revoke and reset");
    missions();
    reset(); ctrl.state=SETUP_DISABLED;
    order(true,0x214,a.id());
    DeleteCriticalSection(lock);
    puts("PASS: x86 dispatcher, move/stop/attack, player A and AI B, mixed team, stale object, nested order, pause, empty, disabled and next match");
}
}
int main(){sim::test();}
