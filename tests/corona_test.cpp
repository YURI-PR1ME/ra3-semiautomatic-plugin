#include "../src/adjutant_test.cpp"
#include "../src/launcher_state.h"
#include <cassert>

int main() {
    using namespace corona;
    RecentConnection recent;
    assert(!recent.closing(12,100));
    recent.remember(12,100);
    recent.remember(0,150);
    assert(recent.closing(12,300) && !recent.closing(0,300));
    assert(!recent.closing(13,300) && !recent.closing(12,15100));
    recent.remember(13,0xffffff00u);
    assert(recent.closing(13,0x100) && !recent.closing(12,0x100));
    puts("PASS: stale game at shutdown, temporary zero, new game and timer wrap");
    assert(component(L"EnhancerCorona.dll",1792757126u,4907008u)==Provider::Enhancer);
    assert(component(L"RA3LuaBridge.dll",1783081865u,1540096u)==Provider::LuaBridge);
    assert(component(L"OTHER.dll",1792757126u,4907008u)==Provider::Unknown);
    assert(component(L"EnhancerCorona.dll",1792757125u,4907008u)==Provider::Unknown);
    assert(component(L"RA3LuaBridge.dll",1783081865u,1540095u)==Provider::Unknown);
    // A launch without -modConfig is the stock game.
    assert(detect(L"")==Edition::Stock);
    assert(detect(L"RA3_1.12.game")==Edition::Stock);
    assert(detect(L"\"C:\\Red Alert 3\\RA3_1.12.game\" -xres 1920")==Edition::Stock);
    assert(detect(L"-config corona_3.259.skudef")==Edition::Stock);
    // Only the tested Corona client configuration selects Corona mode.
    assert(detect(L"RA3_1.12.game -modConfig C:\\Mods\\Corona\\corona_3.259.skudef -config abc")==Edition::Corona);
    assert(detect(L"\"C:\\Red Alert 3\\RA3_1.12.game\" -xres 1920 -modconfig \"D:\\My Mods\\Corona_3.259.SkuDef\"")==Edition::Corona);
    assert(detect(L"RA3_1.12.game -MODCONFIG D:/Test Mods/corona_3.259.skudef  -config a")==Edition::Corona);
    // Other, malformed, quoted-away or duplicate mod options are refused.
    for (auto invalid:{L"-modConfig notcorona_3.259.skudef",
         L"-modConfig C:\\corona_3.259.skudef.old",L"-modConfig corona_3.258.skudef",
         L"-modConfig \"corona_3.259.skudef",L"-modConfig corona_3.259.skudef -modConfig other.skudef",
         L"\"-modConfig corona_3.259.skudef\"",L"-modConfigfile corona_3.259.skudef"})
        assert(detect(invalid)==Edition::Unsupported);
    // launch() remains the exact tested-Corona predicate used by provider owner
    // checks; stock mode never relies on it.
    assert(launch(L"RA3_1.12.game -modConfig C:\\Mods\\Corona\\corona_3.259.skudef -config abc"));
    assert(!launch(L"RA3_1.12.game"));
    assert(!launch(L"-modConfig corona_3.258.skudef"));
    uint32_t p=0xb0000,list=0x81000,slot=3,actual=p,index=0;
    auto read=[&](uint32_t addr,void *out,size_t n) {
        assert(n==4);
        auto &val=*static_cast<uint32_t*>(out);
        if (addr==G_PLAYERLIST) val=list;
        else if (addr==p+0x20) val=slot;
        else if (addr==list+0x30+slot*4) val=actual;
        else return false;
        return true;
    };
    assert(CheckLocalPlayer(read,p,index)==Ok && index==slot);
    actual=p+4;
    assert(CheckLocalPlayer(read,p,index)==PlayerMismatch);
    list=0;
    assert(CheckLocalPlayer(read,p,index)==PlayerList);
    slot=20;
    assert(CheckLocalPlayer(read,p,index)==PlayerIndex);
    // Synthetic campaign roster. Local player may be outside the usual
    // skirmish pair. The scripted co-commander is never queried.
    static_assert(STATUS_VERSION==32 && sizeof(CtrlBlock)==80);
    list=0x81000; actual=p;
    uint32_t ai=0,mgr=0;
    auto mission=[&](uint32_t addr,void* out,size_t n) {
        assert(n==4);
        if (addr==p+0x8c || addr==p+0x90) {
            *static_cast<uint32_t*>(out)=addr==p+0x8c ? ai : mgr;
            return true;
        }
        return read(addr,out,n);
    };
    Reason reason=Ok;
    for (uint32_t local:{2u,3u,8u,19u}) {
        slot=local;
        assert(SoloEligibility(mission,p,index,reason)==SETUP_STARTED && index==slot && reason==Ok);
    }
    assert(SoloEligibility(mission,0,index,reason)==SETUP_UNAVAILABLE);
    assert(SoloEligibility(read,p,index,reason)==SETUP_UNAVAILABLE);
    for (unsigned mask:{1u,2u,3u}) {
        ai=mask&1?0x400000:0; mgr=mask&2?0x410000:0;
        assert(SoloEligibility(mission,p,index,reason)==SETUP_EXISTING);
    }
    ai=mgr=0; actual=p+4;
    assert(SoloEligibility(mission,p,index,reason)==SETUP_ISOLATION_FAILED && reason==PlayerMismatch);
    puts("PASS: solo eligibility, local campaign slots, existing mission controller and missing player");
    CtrlBlock c{};
    c.nextMode=MODE_FULL;
    for (auto env:{ENV_STOCK,ENV_CORONA}) {
        c.env=env;
        for (auto mode:{MODE_FULL,MODE_SELECTED}) {
            c.curMode=mode;
            for (bool production:{true,false}) {
                for (auto fault:{PlayerIndex,PlayerList,PlayerMismatch,Selection,
                                 HumanQueue,AiQueue,Dispatch,DispatchArgs,DispatchReturn,
                                 Recipients,PlayerGroup,TeamData,AiSelection,TeamSelect,
                                 Resolve,AddGroup,Commands,Connection,HumanRoute,QueueIdentity,AiRoute}) {
                    assert(!AcceptMatch(c,fault,production));
                    assert(c.issue==fault && c.curMode==mode && c.nextMode==MODE_FULL);
                }
            }
            assert(AcceptMatch(c,Ok,true) && c.issue==Ok && c.curMode==mode);
            assert(AcceptMatch(c,Ok,false) && c.issue==Production);
            assert(c.curMode==MODE_SELECTED && c.nextMode==MODE_FULL);
            c.curMode=c.nextMode;
            assert(AcceptMatch(c,Ok,true) && c.issue==Ok && c.curMode==MODE_FULL);
        }
    }
    unsigned char invalid[32]{};
    assert(!battle::knownFile(battle::imageBytes,invalid,sizeof invalid));
    assert(!battle::knownFile(battle::imageBytes,invalid,31));
    battle::Client unknownClient;
    assert(!unknownClient.owns(0) && !unknownClient.owns(1));
    wchar_t local[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr,local,MAX_PATH));
    assert(!battle::verifyFile(local));
    wchar_t candidate[1024]{};
    DWORD n=GetEnvironmentVariableW(L"RA3_TEST_CONTENT",candidate,1024);
    if (n>0 && n<1024) {
        assert(battle::verifyFile(candidate));
        puts("PASS: RA3BattleNet 2.0.0.4 local content digest");
    }
    printf("PASS: %s stock and Corona setup, isolation failure priority, production-only downgrade and recovery\n",ra3build::tag);
    puts("PASS: stock/Corona/unsupported launch detection, Corona components, local player identity");
}
