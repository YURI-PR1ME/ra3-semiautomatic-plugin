// Exercise the preset build and the actual mixed-mode policy offline.
#define RA3_ONLINE_BETA 1
#define RA3_ONLINE_PRESET 1
#include "../src/online_adjutant.cpp"
#include "online_world.h"

static void playerView(U local) {
    OnlineWorld w;
    auto read=[&](U p,void* out,size_t n){return w.read(p,out,n);};
    w.put(w.list+0x28,local==2?w.a:w.b);
    assert(preset::supports(12,local));
    assert(preset::settings(local).code()==(local==2 ? 102u : 113u));
    Slot slots[2]{};
    auto &full=slots[0], &selected=slots[1];
    full.match={1,2,w.a,w.aiA,w.mgrA};
    selected.match={1,3,w.b,w.aiB,w.mgrB};
    for (Slot &s:slots) {
        const auto cfg=preset::settings(s.match.index);
        s.active=cfg.enabled;
        s.selected=cfg.mode==MODE_SELECTED;
        assert(s.active && cfg.valid());
        assert(preset::check(read,s.match)==preset::Status::Ready);
    }
    assert(!full.selected && selected.selected);
    auto f=w.building(694,0x110000,w.a,w.autoA);
    auto d=w.building(696,0x120000,w.b,w.autoB);
    w.put(w.buildingType+0xd8,0);
    auto u=w.unit(697,0x130000,w.a,w.autoA);
    auto v=w.unit(704,0x140000,w.b,w.manualB);
    auto noMove=[](U,U,bool,U,U,U){assert(false);};
    const auto take=handoff::Action::Take, give=handoff::Action::Give;
    const auto fBox=boxOf(&f,1,w.a), dBox=boxOf(&d,1,w.b);
    assert(online::apply(read,full.match,fBox,take,full.control,noMove).changed==1);
    assert(full.control.manualProducer(read,w.a,694));
    assert(online::selectedApply(read,selected.match,dBox,give,selected.delegated,noMove).changed==1);
    assert(selected.delegated.permitsProduction(read,w.b,696,false));
    online::Born born{};
    assert(online::inheritBySlot(read,slots,2,f.object,u.object,born)==2 && born.needTransfer);
    assert(online::inheritBySlot(read,slots,2,d.object,v.object,born)==3 && born.needTransfer);
    assert(full.records().find(697) && !full.records().find(704));
    assert(selected.records().find(704) && !selected.records().find(697));
    assert(online::apply(read,full.match,fBox,give,full.control,noMove).changed==1);
    assert(!full.control.manualProducer(read,w.a,694));
    assert(online::selectedApply(read,selected.match,dBox,take,selected.delegated,noMove).changed==1);
    assert(!selected.delegated.permitsProduction(read,w.b,696,false));
    // Reproduce the previous log's symptoms when team identity is invalid.
    auto expect=[&](preset::Status state) {
        assert(preset::check(read,full.match)==state);
        handoff::Teams dest{};
        assert(online::teams(read,full.match,dest)==(state==preset::Status::Ready));
    };
    w.put(w.aiA+0x10,0); expect(preset::Status::NoManual);
    assert(online::apply(read,full.match,fBox,take,full.control,noMove).expired);
    w.put(w.aiA+0x10,w.autoA); expect(preset::Status::Same);
    w.put(w.aiA+0x10,w.manualA); w.put(w.a+0xac,0); expect(preset::Status::NoAutomatic);
    w.put(w.a+0xac,w.autoB); expect(preset::Status::AutomaticOwner);
    w.put(w.a+0xac,w.autoA); w.put(w.aiA+0x10,w.manualB); expect(preset::Status::ManualOwner);
    w.put(w.aiA+0x10,w.manualA); expect(preset::Status::Ready);
    w.put(w.a+0x90,0); expect(preset::Status::Stale);
}
int main() {
    static_assert(STATUS_VERSION==44);
    static_assert(!preset::supports(12,4) && !preset::supports(28,2) &&
                  !preset::supports(4,2) && !preset::supports(0,3));
    for (U i=0;i<kMaxSlots;++i) {
        const auto p=preset::settings(i);
        assert(p.valid());
        assert(p.enabled==(i==2 || i==3));
        if (i==2) assert(p.code()==102);
        if (i==3) assert(p.code()==113);
    }
    playerView(2); playerView(3);
    g_slots[2].active=true;
    g_slots[3].selected=true;
    g_slots[2].teamStatus=preset::Status::Ready;
    g_uiCode[3].store(113);
    resetMatchState();
    assert(!g_slots[2].active && !g_slots[3].selected && g_uiCode[3].load()==0);
    assert(g_slots[2].teamStatus==preset::Status::Unchecked);
    std::puts("PASS: Beta3 preset, both local views, 2=102 3=113, mixed production, team health, roster and reset");
}
