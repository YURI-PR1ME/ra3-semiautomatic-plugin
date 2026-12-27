// Test both the launcher contract and the per-slot game rules without a game.
#define RA3_ONLINE_BETA 1
#include "../src/online_adjutant.cpp"
#include "online_world.h"

static void preferences() {
    static_assert(STATUS_VERSION==43);
    CtrlBlock b{};
    const DWORD pid=GetCurrentProcessId();
    b.magic=CTRL_MAGIC; b.version=STATUS_VERSION;
    b.process=LONG(pid); b.installed=1;
    bool seen[200]{};
    for (int e=0;e<2;++e) for (int m=0;m<2;++m) for (int d=0;d<4;++d) {
        assert(SetNext(&b,pid,e!=0) && SetMode(&b,pid,m) && SetDifficulty(&b,pid,d));
        auto cfg=NextSettings(b);
        assert(cfg.valid() && !seen[cfg.code()]);
        seen[cfg.code()]=true;
    }
    assert(!SetMode(&b,pid,2) && !SetDifficulty(&b,pid,4));
    assert(!SetNext(&b,pid+1,false));
    assert(!SetCmd(&b,pid,CMD_PAUSE_AI));
    b.state=SETUP_READY;
    assert(SetCmd(&b,pid,CMD_PAUSE_AI));
    assert(!b.aiPaused && !SetCmd(&b,pid,CMD_TOGGLE_PANEL));
    b.cmd=CMD_NONE; b.queue=1;
    assert(!SetCmd(&b,pid,CMD_PAUSE_AI));
    b.queue=0; b.aiPaused=1;
    assert(!SetCmd(&b,pid,CMD_PAUSE_AI));
    assert(SetCmd(&b,pid,CMD_RESUME_AI) && b.aiPaused);
    // Even a disabled local slot participates. A new match must clear the
    // previous exchange, control lists and any pending toggle.
    b.nextEnabled=0; b.nextMode=MODE_SELECTED; b.nextDifficulty=DIFF_MEDIUM;
    g_ctrl=&b;
    g_ready=1; g_slots[2].active=true; g_slots[2].delegated.count=3;
    g_slots[2].paused=true; g_slots[2].bornCount=1;
    g_pendingCount=1;
    assert(g_sync.start(12,2,NextSettings(b)));
    g_slots[2].selected=true;
    resetMatchState();
    assert(!g_sync.waiting && !g_sync.received && !g_slots[2].selected);
    assert(!g_ready && !g_slots[2].active && !g_slots[2].delegated.count &&
           !g_slots[2].bornCount && !g_slots[2].paused && !g_pendingCount);
    assert(b.state==SETUP_NONE && !b.aiPaused && !b.queue && !b.cmd);
    const auto snapshot=NextSettings(b);
    assert(SetNext(&b,pid,true) && SetMode(&b,pid,MODE_FULL) && SetDifficulty(&b,pid,DIFF_HARD));
    assert(NextSettings(b).code()==102 && snapshot.code()==11);
    b.nextDifficulty=-1;
    StartMatch();
    assert(b.state==SETUP_FAILED && !g_ready);
    g_ctrl=nullptr;
}

static void twoSlots() {
    OnlineWorld w;
    auto read=[&](U a,void *p,size_t n){return w.read(a,p,n);};
    Slot slots[2]{};
    auto &a=slots[0], &b=slots[1];
    a.selected=b.selected=true;
    a.match={1,2,w.a,w.aiA,w.mgrA};
    b.match={1,3,w.b,w.aiB,w.mgrB};
    a.active=b.active=true;
    auto u=w.unit(11,0x100000,w.a,w.autoA);
    auto v=w.unit(12,0x110000,w.a,w.manualA);
    auto enemy=w.unit(13,0x120000,w.b,w.autoB);
    auto yard=w.building(14,0x130000,w.a,w.autoA);
    auto other=w.building(15,0x140000,w.b,w.autoB);
    U moves=0;
    auto invoke=[&](U player,U object,bool give,U id,U before,U target){
        assert(w.get(object+0x418)==player && id==w.get(object+0xdc) && before==w.get(object+0x414));
        assert(object!=yard.object && object!=other.object);
        assert(target==(player==w.a ? (give?w.autoA:w.manualA) : (give?w.autoB:w.manualB)));
        w.put(object+0x414,target); ++moves;
    };
    auto act=[&](Slot &s,const sel::Item &x,bool take) {
        auto box=boxOf(&x,1,s.match.player);
        return online::selectedApply(read,s.match,box,take?handoff::Action::Take:handoff::Action::Give,
                                      s.delegated,invoke);
    };
    orders::Header h{0,0x214,2,0,0,0};
    a.selection.ids.add(u.id);
    auto allow=[&](){return online::selectedOrder(read,a.match,a.delegated,a.selection,h);};
    assert(!allow());
    assert(act(a,enemy,false).skipped==1 && !a.records().count);
    assert(act(a,u,false).changed==1 && !moves && allow());
    assert(!a.delegated.permits(read,w.a,{v.id,v.object}));
    assert(act(a,u,false).skipped==1 && a.records().count==1);
    h.index=3; assert(!allow()); h.index=2;
    assert(act(b,enemy,false).changed==1 && b.records().count==1);
    assert(act(a,v,false).changed==1 && moves==1 && w.get(v.object+0x414)==w.autoA);
    assert(act(a,yard,false).changed==1 && moves==1);
    assert(act(b,other,false).changed==1 && b.records().buildings()==1);
    assert(!a.delegated.permits(read,w.a,{yard.id,yard.object}));
    h.kind=orders::sell; assert(!allow());
    h.kind=orders::cancelUnit; assert(!allow());
    h.kind=orders::saveTeam; assert(!allow());
    h.kind=orders::queueUnit; h.count=4; h.capacity=4; h.args=0x190000;
    for (U i=0;i<16;++i) w.put(h.args+4*i,0);
    w.put(h.args,4); w.put(h.args+4,yard.id); w.put(h.args+32,2);
    assert(allow());
    w.put(h.args+4,other.id); assert(!allow());
    w.put(h.args+4,yard.id); h.kind=orders::queueStructure; h.count=3;
    assert(!allow()); w.put(h.args+32,0); assert(allow());
    w.put(w.buildingType+0xd8,0);
    assert(!allow()); // yard transformed into a factory
    w.put(w.buildingType+0xd8,1u<<15);
    auto child=w.unit(16,0x150000,w.b,w.manualB);
    auto unowned=w.unit(17,0x160000,w.a,w.autoA);
    online::Born born{};
    auto birth=[&](U producer,U unit) {
        return online::inheritBySlot(read,slots,2,producer,unit,born);
    };
    assert(!birth(other.object,unowned.object));
    assert(birth(other.object,child.object)==3 && born.needTransfer && born.unit.id==16);
    assert(b.delegated.permits(read,w.b,{child.id,child.object}) && !birth(other.object,child.object));
    assert(birth(yard.object,unowned.object)==2 && !born.needTransfer);
    assert(act(a,yard,true).changed==1 && !allow() && moves==1);
    assert(a.delegated.permits(read,w.a,{unowned.id,unowned.object}));
    assert(act(a,u,true).changed==1 && w.get(u.object+0x414)==w.manualA);
    const auto outsider=w.unit(18,0x170000,w.a,w.autoA);
    assert(act(a,outsider,true).changed==1 && w.get(outsider.object+0x414)==w.manualA);
    h.kind=0x214; assert(!allow());
    assert(online::recallAll(read,a.match,a.delegated,invoke).changed==2);
    assert(w.get(v.object+0x414)==w.manualA && w.get(unowned.object+0x414)==w.manualA);
    assert(!a.records().count && b.records().count==3);
    assert(online::recallAll(read,b.match,b.delegated,invoke).changed==3);
    assert(!b.records().count && w.get(enemy.object+0x414)==w.manualB);
    assert(!a.control.count && !b.control.count);
    // Simultaneous, opposite ownership policies. The local view must not
    // affect which list receives a child or which team it should join.
    a.selected=false;
    w.put(unowned.object+0x414,w.autoA);
    w.put(child.object+0x414,w.manualB);
    a.control.tracked[a.control.count++]={yard.id,yard.object,handoff::Role::Yard};
    assert(act(b,other,false).changed==1);
    assert(a.records().count==1 && b.records().count==1);
    assert(!birth(other.object,unowned.object));
    assert(birth(yard.object,unowned.object)==2 && born.needTransfer);
    assert(birth(other.object,child.object)==3 && born.needTransfer);
    assert(a.control.find(unowned.id) && !a.delegated.count);
    assert(b.delegated.find(child.id) && !b.control.count);
    w.put(w.b+0x90,0);
    assert(act(b,other,false).expired);
}
static void exchangeCases() {
    using Decision=Exchange::Decision;
    Exchange a,b;
    // Exhaust all combinations, including either or both disabled, and
    // reverse delivery order. No local preference is applied on send.
    for (U x=0;x<16;++x) for (U y=0;y<16;++y) {
        assert(a.start(12,2,Exchange::unpack(x)));
        assert(b.start(12,3,Exchange::unpack(y)));
        auto ha=a.outgoing(1),hb=b.outgoing(9);
        assert(!a.received && !b.received && !a.outgoing(14).count);
        assert(ha.count==1 && hb.count==1 && ha.same(a.outgoing(9)));
        a.accept(4,2,ha); a.accept(12,3,hb); a.accept(12,3,hb);
        b.accept(4,3,hb); b.accept(12,2,ha); b.accept(12,2,ha);
        assert(a.received==12 && b.received==12 && !a.confirmed);
        auto ca=a.outgoing(14), cb=b.outgoing(21);
        assert(ca.count==2 && ca.same(cb));
        for (auto *peer:{&a,&b}) {
            peer->accept(17,2,ca);
            peer->accept(24,3,cb); peer->accept(24,3,cb);
            assert(peer->tick(29)==Decision::Waiting);
            assert(peer->tick(30)==Decision::Commit);
            assert(peer->tick(31)==Decision::Closed);
            peer->accept(32,2,hb);
            assert(Exchange::bits(peer->table[2])==x && Exchange::bits(peer->table[3])==y);
            assert(!peer->failure);
        }
    }
    const OnlineSettings full{1,0,2}, specific{1,1,3};
    assert(!a.start(12,4,full) && !a.start(12,2,{1,0,4}));
    assert(!a.start(13,2,full) && !a.start(12|(1u<<20),2,full));
    auto begin=[&]() {
        assert(a.start(12,2,full) && b.start(12,3,specific));
        a.accept(4,2,a.offer());
        a.accept(4,3,b.offer());
        assert(a.table[2].code()==102 && a.table[3].code()==113);
    };
    begin();
    a.accept(9,2,b.offer());
    assert(a.tick(30)==Decision::Abort);
    begin();
    a.accept(18,2,a.confirmation());
    assert(a.tick(30)==Decision::Abort); // missing peer confirmation
    begin();
    auto wrong=a.confirmation(); wrong.data[1]^=1;
    a.accept(18,3,wrong);
    assert(a.tick(30)==Decision::Abort);
    begin();
    a.accept(17,2,a.confirmation()); a.accept(17,3,a.confirmation());
    assert(a.tick(31)==Decision::Abort);
    begin();
    a.accept(10,4,b.offer());
    assert(a.tick(30)==Decision::Abort);
    begin();
    assert(b.start(28,3,specific));
    a.accept(10,3,b.offer());
    assert(a.tick(30)==Decision::Abort);
    begin();
    Exchange::Message invalid{}; invalid.count=5;
    a.accept(19,3,invalid);
    assert(a.tick(30)==Decision::Abort);
    assert(a.start(12,2,full));
    a.accept(3,2,a.offer());
    assert(a.tick(30)==Decision::Abort && a.received==4);
    // Sparse, single-human and maximum rosters, with all confirmation words.
    for (U mask:{4u,0x80084u,Exchange::validSlots}) {
        assert(a.start(mask,2,full));
        for (U i=2;i<Exchange::limit;++i) if (a.member(i)) {
            assert(b.start(mask,i,i==2?full:Exchange::unpack(i&15)));
            a.accept(3,i,b.offer());
        }
        auto confirm=a.outgoing(14);
        assert(confirm.count==(mask==Exchange::validSlots?4u:2u));
        for (U i=2;i<Exchange::limit;++i) if (a.member(i)) a.accept(17,i,confirm);
        assert(a.tick(30)==Decision::Commit);
    }
    // No native engine calls after a missing configuration deadline.
    CtrlBlock ctrl{};
    g_ctrl=&ctrl;
    assert(g_sync.start(12,2,full));
    tickExchange(Exchange::commitFrame);
    assert(!g_ready && !g_slotCount && ctrl.state==SETUP_SYNC_FAILED);
    resetMatchState();
    g_ctrl=nullptr;
}
int main() {
    exchangeCases();
    preferences();
    twoSlots();
    std::puts("PASS: Beta2 256 pairs, retries, conflicts, missing/late settings, multi-slot confirmation, reset, pause and mixed production");
}
