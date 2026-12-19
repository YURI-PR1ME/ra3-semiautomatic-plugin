#include "world.h"
#include "../src/orders_build.h"
#include <fstream>
#include <vector>
using namespace orders;

static void checkImage(const char *path) {
    std::ifstream input(path,std::ios::binary);
    assert(input.good());
    std::vector<char> bytes((std::istreambuf_iterator<char>(input)),{});
    auto read=[&](U addr,void *dest,size_t size) {
        if (addr<sel::base || addr-sel::base+size>bytes.size()) return false;
        std::memcpy(dest,bytes.data()+addr-sel::base,size);
        return true;
    };
    auto at=[&](U a){U v=0; assert(read(a,&v,4)); return v;};
    // Addresses used by the match setup and player lookup must still point at
    // the expected functions and data in this build.
    assert(at(dispatch+0x29)==sel::players);
    assert(at(ra3build::createAI)==0x8bf18b56u);
    assert(at(ra3build::createAI+4)==0x00008c8eu);
    assert(at(ra3build::teamSetup)==0x530cec83u);
    using corona::Provider;
    const auto provider=[](U) { return Provider::Enhancer; };
    orders::coronaMode=false;
    assert(orders::stockSupported(read));
    assert(orders::supported(read));
    assert(orders::bornSupported(read));
    // Simulated consumer identities, no client or game is loaded.
    {
        constexpr U next=0x00a20000u,self=0x00a30000u;
        const auto owned=[](U address){return address==0x00a10000u || address==next;};
        const auto unknown=[](U){return false;};
        const U owner=0x00a10000u;
        U q1=0x81000,q2=0x82000,route=next,consumer=0;
        bool badSource=false;
        auto alt=[&](U address,void *out,size_t n) {
            if (n==4) {
                auto word=[&](U value){std::memcpy(out,&value,4);return true;};
                if (address==queueBlock+2 && badSource) return word(aiQueue);
                if (address==queueBlock+0x13) return word(owner-(queueBlock+0x17));
                if (address==aiDispatchCall+1) return word(route-(aiDispatchCall+5));
                if (address==humanQueue) return word(q1);
                if (address==aiQueue) return word(q2);
            }
            return read(address,out,n);
        };
        assert(playerRoute(read,unknown)==corona::Ok);
        assert(playerRoute(alt,unknown)==corona::HumanRoute);
        assert(playerRoute(alt,owned)==corona::Ok);
        assert(matchConsumer(read,unknown,self,dispatch,consumer)==corona::Ok && consumer==dispatch);
        assert(matchConsumer(alt,owned,self,dispatch,consumer)==corona::Ok && consumer==next);
        assert(selectConsumer(dispatch,next,self,dispatch,owned,consumer)==corona::AiRoute && !consumer);
        route=self;
        assert(matchConsumer(alt,owned,self,next,consumer)==corona::Ok && consumer==next);
        assert(matchConsumer(alt,owned,self,self,consumer)==corona::AiRoute && !consumer);
        route=0x00a40000u;
        assert(matchConsumer(alt,owned,self,next,consumer)==corona::AiRoute && !consumer);
        route=next;
        assert(matchConsumer(alt,unknown,self,next,consumer)==corona::HumanRoute && !consumer);
        puts("PASS: separate AI receiver preserved, repeat match, no recursive or unknown consumer");
        q2=q1;
        assert(playerRoute(alt,owned)==corona::QueueIdentity);
        q2=0;
        assert(playerRoute(alt,owned)==corona::QueueIdentity);
        badSource=true;
        assert(playerRoute(alt,owned)==corona::HumanQueue);
        puts("PASS: player route requires original source, verified owner and separate queues");
    }
    assert(tacticalBuild(read));
    struct Sample { U address; corona::Reason reason; };
    const Sample samples[]={
        {queueBlock+2,corona::HumanQueue},{aiDispatchCall,corona::AiQueue},
        {dispatch,corona::Dispatch},{fillCall,corona::Recipients},
        {playerFill+2,corona::PlayerGroup},{ra3build::teamDataFunc+0x2f,corona::TeamData},
        {ra3build::aiSelect1+0x16,corona::AiSelection},
        {ra3build::teamSelectFunc+0x58,corona::TeamSelect},
        {resolve,corona::Resolve},{addObject,corona::AddGroup},
        {messageTable+4*(0x214-0x1f8),corona::Commands}
    };
    for (const auto &sample:samples) {
        auto &byte=bytes[sample.address-sel::base];
        byte^=1;
        assert(checkIsolation(read,dispatch,playerFill,provider)==sample.reason &&
               !orders::supported(read));
        assert(checkIsolation(read,dispatch,playerFill,provider,true)==sample.reason);
        byte^=1;
    }
    assert(checkIsolation(read,dispatch,playerFill,provider)==corona::Ok);
    printf("PASS: %s stock and Corona images, 11 isolation checks and reasons\n",ra3build::tag);
    // A supported Corona entry must leave the downstream queue, message,
    // group and return contracts intact. No running game is involved.
    auto &entry=bytes[dispatch-sel::base];
    const auto original=entry;
    entry=char(0xe9);
    orders::coronaMode=true;
    assert(checkIsolation(read,dispatch,playerFill,provider)==corona::Ok);
    assert(orders::supported(read,dispatch,playerFill,provider));
    // The stock path must never accept a hooked dispatcher.
    orders::coronaMode=false;
    assert(!orders::supported(read));
    orders::coronaMode=true;
    assert(checkIsolation(read,dispatch,playerFill,[](U){return Provider::Unknown;})==corona::Dispatch);
    for (const Sample sample : {Sample{dispatch+9,corona::DispatchArgs},
                                Sample{dispatch+0x386e,corona::DispatchReturn},
                                Sample{fillCall,corona::Recipients},
                                Sample{aiDispatchCall,corona::AiQueue}}) {
        bytes[sample.address-sel::base]^=1;
        assert(checkIsolation(read,dispatch,playerFill,provider)==sample.reason);
        bytes[sample.address-sel::base]^=1;
    }
    entry=original;
    orders::coronaMode=false;
    assert(orders::supported(read));
    puts("PASS: Corona provider, foreign provider rejection, arguments, return, group and AI queue; stock mode rejects the hook");
    for (U address:{makeAiOrder,addPoint,addInt,addId,makeAiOrder+0x36,
                    ra3build::gameLogicSite+4,dispatch+0x1707,dispatch+0x133f,
                    dispatch+0x1f17,ra3build::commandFunc+0x2fe}) {
        bytes[address-sel::base]^=1;
        assert(!tacticalBuild(read));
        bytes[address-sel::base]^=1;
    }
    puts("PASS: stock 1.12 tactical queue, typed arguments, ground, object, guard, stop and frame clock");
    assert(productionBuild(read));
    for (U address:{dispatch+0x21b5,dispatch+0x252d,dispatch+0x2702,dispatch+0x2258,
                    dispatch+0x25bd,dispatch+0x27c2,ra3build::producerCheck+6,
                    ra3build::producerCheck+0xf,dispatch+0x27a4,
                    ra3build::prodCall1+0xa1,ra3build::prodCall3+0x3ee}) {
        bytes[address-sel::base]^=1;
        assert(!productionBuild(read));
        assert(orders::supported(read));
        bytes[address-sel::base]^=1;
    }
    puts("PASS: stock 1.12 production, construction and placement producer IDs and queue checks");
    for (U kind=0x1f8;kind<=0x24e;++kind) if (unitOrder(kind)) {
        U branch=0,op=0;
        assert(word(read,messageTable+4*(kind-0x1f8),branch));
        // EBX holds the command group. The formation order first reads arguments.
        assert(word(read,branch+(kind==0x22c ? 0x5f : 0),op));
        assert((op&0xffff)==0xdb85);
    }
    for (U address:{aiDispatchCall,fillCall+2,playerFill+2,resolve,addObject,
                   release,dispatch+0x24,ra3build::teamDataFunc+0x2f,queueBlock+0x2c}) {
        bytes[address-sel::base]^=1;
        assert(!orders::supported(read));
        bytes[address-sel::base]^=1;
    }
    assert(orders::supported(read));
    puts("PASS: stock 1.12 command queues, dispatcher, player group, team, resolver and changed signatures");
}

int main(int argc,char **argv) {
    if (argc==2) checkImage(argv[1]);
    World w;
    constexpr U params=0xb1000,base=0xb3000;
    auto read=[&](U a,void *out,size_t n) {
        assert(a!=sel::global && a!=player+groupOffset);
        return w.get(a,out,n);
    };
    auto team=[&](U slot,Ids &out){return teamIds(read,player,slot,out);};
    Selection aiSet;
    Header h{1,create,0,3,5,params};
    auto arg=[&](U i,U type,U id){
        U addr=params+i*16;
        w.put(addr,type);w.put(addr+4,id);w.put(addr+8,0);w.put(addr+12,0);
    };
    auto handle=[&](U kind,U n) {
        h.kind=kind; h.count=n;
        return aiSet.accept(h,read,team);
    };
    auto set=[&](bool replace,U id){
        arg(0,2,0x12340000u+replace); arg(1,2,0); arg(2,4,id);
        return handle(create,3);
    };
    const auto ok=orders::Result::Consumed,bad=orders::Result::Invalid;
    Ids &s=aiSet.ids;
    assert(set(true,88)==ok && s.size==1 && s.data[0]==88);
    assert(set(false,89)==ok && set(false,89)==ok && s.size==2);
    assert(handle(0x214,1)==orders::Result::Forward && s.size==2);
    arg(0,4,88);
    assert(handle(removeIds,1)==ok && s.size==1 && s.data[0]==89);
    assert(handle(destroy,0)==ok && s.size==0);
    assert(set(true,91)==ok);
    arg(2,3,92);
    assert(handle(create,3)==bad && s.size==0);
    assert(set(false,93)==bad && !s.size);
    assert(set(true,94)==ok && s.size==1);
    assert(handle(create,2)==ok && !s.size);
    assert(handle(selectAll,0)==bad && !s.size);
    assert(set(true,95)==ok);
    assert(handle(create,6)==bad && !s.size);
    assert(set(true,0)==bad && set(true,0xffffffff)==bad);
    auto slotRange=[&](U slot,U length){
        U addr=player+teamBase+slot*teamStride+8;
        w.put(addr,base); w.put(addr+4,base+4*length); w.put(addr+8,base+4*length);
    };
    slotRange(maxTeam,3);
    w.put(base,21); w.put(base+4,22); w.put(base+8,21);
    arg(0,0,maxTeam);
    assert(handle(selectTeam,1)==ok && s.size==2 && s.contains(22));
    assert(set(false,23)==ok && s.size==3);
    arg(0,0,maxTeam);
    assert(handle(addTeam,1)==ok && s.size==3);
    slotRange(maxTeam,0);
    assert(handle(selectTeam,1)==ok && !s.size);
    slotRange(maxTeam,sel::limit+1);
    assert(handle(selectTeam,1)==bad && !s.size);
    arg(0,0,maxTeam+1);
    assert(handle(selectTeam,1)==bad);
    arg(0,4,1);
    assert(handle(selectTeam,1)==bad);
    h.capacity=260;
    assert(handle(create,256)==bad);
    for (U i=0;i<sel::limit;++i) assert(set(i==0,i+1)==ok);
    assert(s.size==sel::limit && set(false,513)==bad && !s.size);
    assert(set(true,22)==ok);
    Control c{};
    c.tracked[0]={22,0x80000}; c.count=1;
    assert(!recipient(s,c,player,0x80000,22,player));
    assert(!recipient(s,c,player,0x81000,22,0x33000));
    assert(!recipient(s,c,player,0x81000,21,player));
    c.forget(22);
    assert(recipient(s,c,player,0x80000,22,player));
    puts("PASS: private IDs, append, duplicate, remove, empty, team recall, invalid and oversized groups, ownership and handoff");
}
