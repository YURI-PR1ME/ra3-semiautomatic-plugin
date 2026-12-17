#include "../src/adjutant_test.cpp"
#include <cassert>

int main() {
    using namespace corona;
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
    puts("PASS: stock/Corona/unsupported launch detection, Corona components, local player identity");
}
