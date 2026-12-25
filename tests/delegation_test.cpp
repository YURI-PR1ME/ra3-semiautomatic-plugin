#include "world.h"
#include "../src/fairplay.h"
#include <fstream>
#include <vector>

static void checkImage(const char *path) {
    std::ifstream input(path,std::ios::binary);
    assert(input.good());
    std::vector<char> bytes((std::istreambuf_iterator<char>(input)),{});
    auto read=[&](U addr,void *dest,size_t size) {
        if (addr<sel::base || addr-sel::base+size>bytes.size()) return false;
        std::memcpy(dest,bytes.data()+addr-sel::base,size);
        return true;
    };
    auto at=[&](U a){U n=0; assert(word(read,a,n)); return n;};
    assert(nativeBuild(read));
    assert(at(handoff::objectVt)==ra3build::objectVtFirst);
    for (auto kind : {std::pair<U,const char*>{4,"IMMOBILE"}, {9,"STRUCTURE"},
                     {10,"INFANTRY"},{14,"AIRCRAFT"},{18,"COMMANDCENTER"},{204,"VEHICLE"},
                     {207,"CONSTRUCTION_YARD"}}) {
        U field=ra3build::kindTable+kind.first*8;
        char name[32]{};
        assert(at(field+4)==kind.first && read(at(field),name,strlen(kind.second)+1));
        assert(!std::strcmp(name,kind.second));
    }
    assert(at(ra3build::displayFunc+0x2f6)==0x8b04578b &&
           at(ra3build::displayFunc+0x2fb)==0xc0);
    // The stock renderer consults the player's AI state before testing
    // each object's visibility. These are read-only checks of the game file.
    assert(at(ra3build::fogFunc+0x2d9)+(ra3build::fogFunc+0x2dd)==ra3build::fogDecideFunc &&
           at(ra3build::fogDecideFunc+0x17)==0x008cbe83);
    assert(at(ra3build::fogDecideFunc+0x31)==0x002c7e83 &&
           at(ra3build::fogDataSlot)==ra3build::revisionFunc);
    assert((at(ra3build::revisionFunc)&0xffffff)==0xc301b0);
    assert(at(ra3build::fogFunc+0x31d)==0x15247c80 &&
           at(ra3build::fogFunc+0x32c)+(ra3build::fogFunc+0x330)==ra3build::fogCallTarget);
    // Player::createAI writes the player type (0 for a human, its AI type for
    // an AI) at Player+0x2C. The faction guard relies on that field.
    unsigned char typeWrite[3]{};
    assert(read(ra3build::createAI+0x10,typeWrite,sizeof typeWrite) &&
           typeWrite[0]==0x89 && typeWrite[1]==0x7e && typeWrite[2]==0x2c);
    puts("PASS: 1.12 selection, handoff, KindOf table and stock fog decision sites");
}

int main(int argc,char **argv) {
    if (argc==2) checkImage(argv[1]);
    World w;
    auto read=[&](U addr,void *dst,size_t n){return w.get(addr,dst,n);};
    constexpr U manager=0xb0000,head=manager+0x50;
    auto choose=[&](std::initializer_list<sel::Item> items) {
        w.put(sel::global,manager);
        U prev=head,addr=0xb1000;
        for (auto &x: items) {
            w.put(prev,addr); w.put(addr+4,prev); w.put(addr+8,x.drawable);
            prev=addr; addr+=16;
        }
        w.put(prev,head); w.put(head+4,prev); w.put(head+8,0); w.put(head+12,items.size());
    };
    auto make=[&](U i,U bits,U high=0,U team=squad,U owner=player) {
        auto x=w.unit(i,team,owner);
        U type=0x300000+i*0x200;
        w.put(x.object+4,type); w.put(type+0xc0,bits); w.put(type+0xd8,high);
        return x;
    };
    auto a=make(0,1<<10), b=make(1,0,1<<12), c=make(2,1<<14,0,manual);
    auto base=make(3,1<<9,1<<12), enemy=make(4,1<<10,0,squad,0x79000);
    auto fixed=make(5,(1<<4)|(1<<10)),hq=make(6,1<<18,1<<12),unknown=make(7,0);
    auto transfer=[&](U p,U obj,bool give,U id,U before,U target) {
        assert(p==player && give && id==c.id && obj==c.object);
        assert(before==manual && target==automatic);
        ++w.calls; w.put(obj+0x414,target);
    };
    Box box{};
    Delegated list{};
    auto run=[&](Action op){
        assert(selected(read,player,box)==sel::ready);
        return list.apply(read,match,box,op,transfer);
    };
    choose({});
    assert(!run(Action::Give).changed && !list.count);
    choose({a,b,c,base,enemy,fixed,hq,unknown,a});
    auto r=run(Action::Give);
    assert(r.changed==3 && r.skipped==5 && list.count==3 && w.calls==1);
    choose({b});
    assert(!run(Action::Give).changed && run(Action::Take).changed==1);
    assert(!list.permits(read,player,{b.id,b.object}) && list.permits(read,player,{a.id,a.object}));
    w.put(a.object+0x414,squad2);
    assert(list.permits(read,player,{a.id,a.object}));
    choose({a}); w.put(a.drawable+0x13c,0);
    assert(!run(Action::Take).changed && !box.count);
    w.put(a.drawable+0x13c,0x4000);
    assert(selected(read,player,box)==sel::ready && box.count==1);
    choose({});
    assert(selected(read,player,box)==sel::ready && !box.count);
    choose({a});
    int heads=0;
    auto race=[&](U addr,void *dst,size_t n){
        if (addr==head && ++heads==3) choose({b});
        return read(addr,dst,n);
    };
    assert(selected(race,player,box)==sel::unstable && !box.count && box.invalid);
    w.put(head+12,sel::limit+1);
    assert(selected(read,player,box)==sel::overLimit && !box.count);
    w.put(a.object+4,0x300000+3*0x200); // deployed
    w.put(c.object+0x418,0x79000);
    assert(!list.permits(read,player,{a.id,a.object}) && !list.permits(read,player,{c.id,c.object}));
    list.prune(read,player); assert(!list.count);
    choose({b}); assert(run(Action::Give).changed==1);
    w.put(b.object+0xdc,42); list.prune(read,player); assert(!list.count);
    b=make(1,0,1<<12); assert(run(Action::Give).changed==1);
    w.put(b.object+0xcc,0x400); list.prune(read,player); assert(!list.count);
    // Two factories of the same type, plus a yard. Buildings need no mobile
    // update or team transition. Do not infer permissions from the template.
    auto first=make(10,(1<<9)|(1<<4),0,manual), second=make(11,1<<9);
    auto yard=make(12,(1<<9)|(1<<18),1<<15), inert=make(13,1<<9);
    w.put(second.object+4,0x300000+10*0x200);
    for (const auto &x:{first,second,yard}) {
        w.put(x.object+0x374,0);
        w.put(x.object+0x310,0x89000); w.put(x.object+0x3c0,1);
    }
    auto permits=[&](sel::Item x,bool build=false) {
        return list.permitsProduction(read,player,x.id,build);
    };
    // If only the production interface changed, a mixed box may delegate
    // mobile units but must not grant the factory or the construction yard.
    auto mobile=make(20,1<<10);
    choose({first,mobile,yard});
    assert(selected(read,player,box)==sel::ready);
    r=list.apply(read,match,box,Action::Give,transfer,false);
    assert(r.changed==1 && r.skipped==2 && !list.buildings());
    assert(list.permits(read,player,{mobile.id,mobile.object}) && !permits(first) && !permits(yard,true));
    list.clear();
    puts("PASS: Corona unit-only fallback grants no building in a mixed selection");
    choose({first,first,inert,yard});
    r=run(Action::Give);
    assert(r.changed==2 && r.skipped==2 && list.buildings()==2 && w.calls==1);
    assert(permits(first) && !permits(second) && !permits(first,true));
    assert(permits(yard,true) && permits(yard) && !permits(inert));
    assert(!list.permits(read,player,{first.id,first.object}));
    choose({first}); assert(run(Action::Take).changed==1);
    assert(!permits(first) && permits(yard,true));
    choose({second}); assert(run(Action::Give).changed==1);
    w.put(second.object+0x3c0,0);
    assert(!permits(second));
    w.put(yard.object+0x418,0x79000);
    assert(!permits(yard,true));
    list.prune(read,player);
    assert(!list.count);
    // Deployment cannot silently upgrade a unit grant to a yard grant.
    auto mcv=make(14,0,1<<12);
    choose({mcv}); assert(run(Action::Give).changed==1);
    w.put(mcv.object+4,0x300000+12*0x200); w.put(mcv.object+0x310,0x89000);
    w.put(mcv.object+0x3c0,1);
    assert(!permits(mcv,true) && !list.permits(read,player,{mcv.id,mcv.object}));
    list.prune(read,player); assert(!list.count);
    assert(run(Action::Give).changed==1 && permits(mcv,true));
    w.put(mcv.object+0xcc,0x400); assert(!permits(mcv,true));
    list.prune(read,player); assert(!list.count);
    puts("PASS: producer identity, yard permissions, no unit transfer, missing queue, capture, MCV deployment and destruction");
    puts("PASS: stable selection, mixed ownership, mobile types, structure, handoff, revoke, deployment, ownership change, death and ID reuse");

    // A produced unit inherits the side of the producer building. Selected
    // mode adds AI-side units to delegated; full mode adds player-held
    // producer output to control. Other producers and non-unit outputs are
    // ignored.
    auto factory=make(31,1<<9,0,automatic);
    w.put(factory.object+0x310,0x89000); w.put(factory.object+0x3c0,1);
    auto manualUnit=make(32,1<<10,0,manual);
    auto autoUnit=make(33,1<<10,0,automatic);
    auto enemyUnit=make(34,1<<10,0,manual,0x79000);
    Delegated aiList{};
    Control playerList{};
    aiList.tracked[aiList.count++]={factory.id,factory.object,Role::Factory};
    auto selectedBorn=inheritProduction(read,match,true,factory.object,manualUnit.object,aiList,playerList);
    assert(selectedBorn.assigned && selectedBorn.toAI && selectedBorn.needTransfer && selectedBorn.unit.id==manualUnit.id);
    assert(selectedBorn.unit.object==manualUnit.object && selectedBorn.producer==factory.id);
    assert(aiList.count==2 && aiList.has({manualUnit.id,manualUnit.object}) && !playerList.count);
    auto autoResult=inheritProduction(read,match,true,factory.object,autoUnit.object,aiList,playerList);
    assert(autoResult.assigned && autoResult.toAI && !autoResult.needTransfer);
    assert(aiList.count==3 && aiList.has({autoUnit.id,autoUnit.object}));
    // The same unit is never added twice.
    assert(!inheritProduction(read,match,true,factory.object,autoUnit.object,aiList,playerList).assigned);
    // Selected mode only looks at the delegated list.
    auto other=make(35,1<<10,0,manual);
    Delegated emptyAI{};
    Control emptyPlayer{};
    assert(!inheritProduction(read,match,true,factory.object,other.object,emptyAI,emptyPlayer).assigned);
    Control reserved{};
    reserved.tracked[reserved.count++]={factory.id,factory.object,Role::Factory};
    assert(!inheritProduction(read,match,true,factory.object,other.object,emptyAI,reserved).assigned);
    // Full mode uses control and ignores the delegated list.
    auto playerAuto=make(36,1<<10,0,automatic);
    auto playerManual=make(37,1<<10,0,manual);
    auto full=inheritProduction(read,match,false,factory.object,playerAuto.object,aiList,reserved);
    assert(full.assigned && !full.toAI && full.needTransfer);
    assert(reserved.count==2 && reserved.has({playerAuto.id,playerAuto.object}));
    auto already=inheritProduction(read,match,false,factory.object,playerManual.object,aiList,reserved);
    assert(already.assigned && !already.toAI && !already.needTransfer);
    // An untracked producer, an enemy-owned unit and a unit-as-producer
    // do not inherit anything.
    auto untracked=make(38,1<<9,0,automatic);
    w.put(untracked.object+0x310,0x89000); w.put(untracked.object+0x3c0,1);
    auto stranger=make(39,1<<10,0,automatic);
    assert(!inheritProduction(read,match,true,untracked.object,stranger.object,aiList,reserved).assigned);
    assert(!inheritProduction(read,match,true,factory.object,enemyUnit.object,aiList,reserved).assigned);
    assert(!inheritProduction(read,match,false,factory.object,other.object,aiList,emptyPlayer).assigned);
    Delegated unitAsProducer{};
    unitAsProducer.tracked[unitAsProducer.count++]={manualUnit.id,manualUnit.object,Role::Unit};
    assert(!inheritProduction(read,match,true,manualUnit.object,stranger.object,unitAsProducer,reserved).assigned);
    puts("PASS: production inherits the producer side, duplicate and non-producer cases rejected");

    // Match-entry faction guard. Only active human slots count; neutral and
    // civilian slots, AI types, the local player, and different team/colour
    // bytes are ignored. This mirrors the runtime check, without a game.
    const U fList=0x0c0000, fLocal=0x0c1000, fNeutral=0x0c2000, fCivilian=0x0c3000;
    const U fAI=0x0c4000, fHumanSame=0x0c5000, fHumanOther=0x0c6000, fHumanUnknown=0x0c7000;
    const U fHumanAI=0x0c8000;
    const U tLocal=0xaa0000, tOther=0xbb0000;
    auto slot=[&](U i,U object) { w.put(fList+0x30+4*i,object); };
    auto person=[&](U object,U index,U type,U templ,U ai=0) {
        w.put(object+0x20,index); w.put(object+0x2c,type); w.put(object+0x10,templ);
        w.put(object+0x8c,ai);
    };
    w.put(fList+0x28,fLocal);
    person(fLocal,2,0,tLocal);
    person(fNeutral,0,0,tOther);
    person(fCivilian,1,0,tOther);
    person(fAI,3,1,tOther);
    person(fHumanSame,4,0,tLocal);
    person(fHumanOther,5,0,tOther);
    person(fHumanUnknown,6,0,0);
    slot(0,fNeutral); slot(1,fCivilian); slot(2,fLocal); slot(3,fAI); slot(4,fHumanSame);
    auto guard=fairplay::inspect(read,fList,fLocal);
    assert(guard.checked && !guard.blocked && guard.localIndex==2 &&
           guard.localTemplate==tLocal && guard.humanCount==1 && guard.unknownCount==0);
    person(fHumanAI,7,0,tOther,0x0d0000);
    slot(7,fHumanAI);
    guard=fairplay::inspect(read,fList,fLocal);
    assert(guard.checked && !guard.blocked && guard.humanCount==1);
    slot(5,fHumanOther);
    guard=fairplay::inspect(read,fList,fLocal);
    assert(guard.checked && guard.blocked && guard.offenderIndex==5 &&
           guard.offenderTemplate==tOther && guard.humanCount==2);
    slot(5,0);
    slot(6,fHumanUnknown);
    guard=fairplay::inspect(read,fList,fLocal);
    assert(guard.checked && !guard.blocked && guard.humanCount==2 &&
           guard.unknownCount==1);
    w.put(fLocal+0x10,0);
    guard=fairplay::inspect(read,fList,fLocal);
    assert(!guard.checked);
    puts("PASS: other-faction human guard ignores AI, reserved slots and team/colour data");
}
