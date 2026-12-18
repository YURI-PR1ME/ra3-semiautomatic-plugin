// Exercise the DLL's game-thread timer callback with simulated input and a
// sparse model of the selection list. No game or window; team transfers are
// simulated through the test callback in handoff_win32.h.
#define RA3_ORDERS_TEST
#include "../src/control.h"
#include "world.h"
#include <cwchar>

static CtrlBlock block{};
static CtrlBlock *g_ctrl=&block;
static LONG g_inTeamHook=0;
static World w;
static bool fg=true;
static bool down[256]{};
static U LocalPlayer() { return player; }
static void SimTransfer(U player,U object,bool,U,U,U target) {
    assert(player==LocalPlayer());
    w.put(object+0x414,target);
}
static void Log(const char*,...) {}
static bool SafeRead(const void *a,void *b,size_t n) { return w.get(U(a),b,n); }
template<class T> static bool SafeRead(const void *a,T *b) { return SafeRead(a,b,sizeof(T)); }
namespace orders { static void reset(); static void setPaused(bool); }

#define GetForegroundWindow() (fg ? HWND(1) : nullptr)
#define GetWindowThreadProcessId(hwnd,out) (*(out)=GetCurrentProcessId(),DWORD(1))
#define GetAsyncKeyState(code) (down[code] ? 0x8000 : 0)
#include "../src/handoff_win32.h"
#undef GetForegroundWindow
#undef GetWindowThreadProcessId
#undef GetAsyncKeyState
#include "../src/orders_win32.h"

int main() {
    const U ui=0xb0000,head=ui+0x50,node=0xb1000,type=0xb2000;
    auto a=w.unit(0,squad),b=w.unit(1,squad2);
    w.put(a.object+4,type); w.put(b.object+4,type);
    auto c=w.unit(3,squad);
    w.put(c.object+4,type);
    w.put(type+0xc0,1<<10);
    w.put(sel::global,ui);
    auto choose=[&](U drawable) {
        w.put(head,drawable?node:head); w.put(head+4,drawable?node:head);
        w.put(head+8,0); w.put(head+12,drawable?1:0);
        w.put(node,head); w.put(node+4,head); w.put(node+8,drawable);
    };
    block.state=SETUP_READY;
    block.curMode=MODE_SELECTED; block.tick=1;
    orders::begin(player,2,1);
    hotkeys::arm(player,ai,mgr,1);
    hotkeys::testTransfer=SimTransfer;
    assert(hotkeys::timer);
    auto pulse=[](const char *keys=""){
        std::memset(down,0,sizeof down);
        while (*keys) down[unsigned(*keys++)]=true;
        hotkeys::onTimer(nullptr,WM_TIMER,hotkeys::timer,0);
    };
    auto &list=hotkeys::delegated;
    choose(0); pulse(); pulse("ZS"); pulse();
    choose(a.drawable); pulse(); assert(!list.count);
    pulse("ZS"); assert(list.count==1 && list.has({a.id,a.object}));
    choose(b.drawable); pulse("ZS"); assert(list.count==1);
    pulse(); pulse("ZS"); pulse(); assert(list.count==2);
    pulse("ZA"); pulse(); assert(list.count==1 && list.has({a.id,a.object}));
    U tb=0; w.get(b.object+0x414,&tb,sizeof tb); assert(tb==manual);
    // A selected unit outside the grant must still leave the AI team, and an
    // in-flight production transfer must be cancelled by the player's Z+A.
    choose(c.drawable);
    hotkeys::bornPending[hotkeys::bornCount++]={c.id,c.object,0,true};
    pulse("ZA"); pulse();
    U tc=0; w.get(c.object+0x414,&tc,sizeof tc);
    assert(tc==manual && hotkeys::bornCount==0);
    pulse("XZA"); pulse(); assert(list.count==1 && !block.aiPaused);
    choose(a.drawable); pulse("XA"); pulse();
    assert(block.aiPaused && current(hotkeys::readGame,match));
    pulse("ZA"); pulse(); assert(!list.count);
    U ta=0; w.get(a.object+0x414,&ta,sizeof ta); assert(ta==manual);
    pulse("ZS"); pulse(); assert(list.count==1 && block.aiPaused);
    w.get(a.object+0x414,&ta,sizeof ta); assert(ta==automatic);
    auto barracks=w.unit(2,manual);
    w.put(barracks.object+4,type+0x200);
    w.put(type+0x200+0xc0,1<<9); w.put(type+0x200+0xd8,0);
    w.put(barracks.object+0x310,0xb0000); w.put(barracks.object+0x3c0,1);
    w.put(barracks.object+0x374,0);
    choose(barracks.drawable);
    sel::Snapshot selection{};
    assert(sel::sample(hotkeys::readGame,selection)==sel::ready);
    wchar_t label[128]{};
    auto checkHint=[&](const wchar_t *hint){
        assert(hotkeys::describeProducer(selection,label,128));
        assert(std::wcsstr(label,hint));
    };
    checkHint(L"Z+S");
    pulse("ZS"); pulse();
    checkHint(L"Z+A");
    assert(list.count==2 && list.buildings()==1);
    assert(list.permitsProduction(hotkeys::readGame,player,barracks.id,false));
    pulse("ZA"); pulse(); assert(list.count==1 && !list.buildings());
    checkHint(L"Z+S");
    pulse("ZS"); pulse(); assert(list.count==2);
    pulse("XS"); pulse(); assert(!list.count);
    w.get(a.object+0x414,&ta,sizeof ta); assert(ta==manual);
    block.curMode=MODE_FULL;
    checkHint(L"Z+A");
    pulse("ZA"); pulse();
    checkHint(L"Z+S");
    auto &manualList=hotkeys::control;
    assert(manualList.buildings()==1 && manualList.manualProducer(hotkeys::readGame,player,barracks.id));
    pulse("ZS"); pulse(); assert(!manualList.count);
    checkHint(L"Z+A");
    pulse("ZA"); pulse(); assert(manualList.count==1);
    pulse("XS"); pulse(); assert(!manualList.count);
    block.curMode=MODE_SELECTED;
    choose(a.drawable);
    fg=false; block.cmd=CMD_RESUME_AI; pulse("ZS");
    assert(!block.aiPaused && block.cmd==CMD_NONE && !list.count);
    fg=true; pulse("ZS"); pulse(); assert(!list.count);
    pulse("ZS"); pulse(); assert(list.count==1);
    block.cmd=CMD_TOGGLE_PANEL; pulse(); assert(block.cmd==CMD_TOGGLE_PANEL);
    block.cmd=CMD_PAUSE_AI; pulse();
    assert(block.aiPaused && current(hotkeys::readGame,match));
    w.put(player+0x90,0);
    hotkeys::lastSweep=GetTickCount()-600; pulse();
    assert(block.aiPaused && list.count==1 && block.state==SETUP_READY);
    w.put(player+0x90,mgr);
    w.put(pl+0x28,0);
    hotkeys::lastSweep=GetTickCount()-600; pulse();
    assert(!list.count && !block.aiPaused && !hotkeys::timer && !orders::gameThread);
    assert(block.state==SETUP_NONE);
    std::puts("PASS: game-thread keys, current selection, hold/focus, paused transfer, launcher pause, recall all and exit while paused");
}
