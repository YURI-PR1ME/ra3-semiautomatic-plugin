#pragma once
// Included only by the game module, after SafeRead, Log and g_ctrl.
#include "handoff.h"
namespace orders { static void tacticalPulse(); }

namespace hotkeys {
using namespace handoff;
static_assert(sizeof(void*)==4, "RA3 1.12 requires an x86 DLL");
static SRWLOCK lock=SRWLOCK_INIT;
static Match match{};
static Keys keys{};
static Keys keys2{};
static handoff::Chord chord{};
static Delegated delegated{};
static bool limited() { return g_ctrl && g_ctrl->curMode==MODE_SELECTED; }
static Control control{};
static const List &recordsForMode() {
    if (limited()) return delegated;
    return control;
}
static UINT_PTR timer=0;
static DWORD thread=0, armedAt=0, lastPulse=0, lastSweep=0;
static bool received=false;
static wchar_t status[128]=L"等待本局副官";
// Units whose control side was inherited at production time, waiting for
// the next game-thread tick to change their native team.
struct BornPending { U id=0, object=0, tries=0; bool toAI=false; };
static BornPending bornPending[sel::limit]{};
static U bornCount=0, bornLogged=0;
static bool readGame(U a,void *dst,size_t n) {
    return SafeRead(reinterpret_cast<const void*>(uintptr_t(a)),dst,n);
}
static void message(const wchar_t *s) {
    swprintf(status,128,L"%ls",s);
}
static void endMatch(const wchar_t *reason) {
    if (timer && thread==GetCurrentThreadId()) KillTimer(nullptr,timer);
    timer=0; thread=0; match={}; keys={}; keys2={}; chord={};
    delegated.clear(); control.clear(); received=false;
    bornCount=0; bornLogged=0;
    message(reason);
}
static void reset() {
    AcquireSRWLockExclusive(&lock);
    endMatch(L"等待本局副官");
    ReleaseSRWLockExclusive(&lock);
}

using TransferFn = void (__attribute__((thiscall)) *)(void*,void*,int);
#ifdef RA3_ORDERS_TEST
static void (*testTransfer)(U,U,bool,U,U,U)=nullptr;
#endif
static void moveUnit(U player,U object,bool give,U id,U before,U target) {
    Log("handoff: call match=%u tid=%lu action=%s id=%u old=%08X expected=%08X",
        match.serial,GetCurrentThreadId(),give?"give":"take",id,before,target);
#ifdef RA3_ORDERS_TEST
    if (testTransfer) testTransfer(player,object,give,id,before,target);
    else
#endif
    {
        auto transfer=reinterpret_cast<TransferFn>(uintptr_t(entry));
        transfer(reinterpret_cast<void*>(uintptr_t(player)),
                 reinterpret_cast<void*>(uintptr_t(object)),give ? 1 : 0);
    }
    U actual=0;
    word(readGame,object+0x414,actual);
    Log("handoff: return id=%u actual=%08X",id,actual);
}
// Any explicit handoff releases a pending automatic production transfer for
// that object. The player's key must win over a delayed inheritance step.
static void cancelBorn(U id,U object) {
    for (U i=0;i<bornCount;) {
        if (bornPending[i].id==id || bornPending[i].object==object)
            bornPending[i]=bornPending[--bornCount];
        else ++i;
    }
}
static void cancelBorn(const Box &sample) {
    for (U i=0;i<sample.count;++i)
        cancelBorn(sample.rows[i].id,sample.rows[i].object);
}
// X+A is a command filter; Z+A/X+S must also return units from the native AI
// teams so the game AI cannot keep reshuffling/ordering them after revocation.
static bool recallUnit(U id,U object,U &moved,U &failed) {
    if (!current(readGame,match) || !sel::valid(object)) return false;
    if (roleOf(readGame,object)!=Role::Unit) return false;
    const Ref ref{id,object};
    U before=0;
    if (!objectTeam(readGame,ref,match.player,before)) return false;
    Teams sides{};
    if (!teams(readGame,match,sides) || before==sides.manual) return false;
    moveUnit(match.player,object,false,id,before,sides.manual);
    U after=0;
    if (current(readGame,match) && objectTeam(readGame,ref,match.player,after) &&
        after==sides.manual) {
        ++moved;
        return true;
    }
    ++failed;
    return false;
}
static void recallBox(const Box &sample,U &moved,U &failed) {
    for (U i=0;i<sample.count && current(readGame,match);++i)
        recallUnit(sample.rows[i].id,sample.rows[i].object,moved,failed);
}

// Called synchronously from the production update hook. Add the new unit to
// the side that owns its producer now, but leave the native team change for
// the game-thread timer (never re-enter the engine team code from inside the
// production update).
static void unitBorn(void *producerObject,void *unitObject) {
    AcquireSRWLockExclusive(&lock);
    if (g_ctrl && g_ctrl->state==SETUP_READY && match.serial &&
        U(g_ctrl->tick)==match.serial &&
        current(readGame,match)) {
        Born born=inheritProduction(readGame,match,limited(),
                                    U(producerObject),U(unitObject),delegated,control);
        if (born.assigned) {
            if (born.needTransfer) {
                if (bornCount<sel::limit) {
                    bornPending[bornCount++]={born.unit.id,born.unit.object,0,born.toAI};
                } else if (bornLogged<32) {
                    Log("handoff: born queue full unit=%u producer=%u",
                        born.unit.id,born.producer);
                }
            }
            if (bornLogged<32) {
                ++bornLogged;
                Log("handoff: born %s unit=%u producer=%u team=%08X transfer=%d",
                    born.toAI?"ai":"player",born.unit.id,born.producer,
                    born.team,int(born.needTransfer));
            }
        }
    }
    ReleaseSRWLockExclusive(&lock);
}

// Run under the holder of lock from the game-thread timer.
static void settleBorn() {
    if (!bornCount) return;
    if (!g_ctrl || g_ctrl->state!=SETUP_READY || !timer || !match.serial ||
        U(g_ctrl->tick)!=match.serial ||
        !current(readGame,match)) return;
    Teams sides{};
    if (!teams(readGame,match,sides)) return;
    U out=0;
    for (U i=0;i<bornCount;++i) {
        BornPending p=bornPending[i];
        U id=0,team=0,owner=0;
        const bool readable=sel::valid(p.object) &&
            word(readGame,p.object+0xdc,id) && id==p.id &&
            word(readGame,p.object+0x418,owner) && owner==match.player &&
            word(readGame,p.object+0x414,team) &&
            roleOf(readGame,p.object)==Role::Unit;
        if (!readable) {
            if (p.tries++<4) bornPending[out++]=p;
            else Log("handoff: born stale unit=%u",p.id);
            continue;
        }
        if (p.toAI) {
            if (team==sides.automatic) continue;
            if (team!=sides.manual) continue;
            moveUnit(match.player,p.object,true,p.id,team,sides.automatic);
            U after=0;
            if (word(readGame,p.object+0x414,after) && after==sides.automatic) continue;
        } else {
            if (team==sides.manual) continue;
            moveUnit(match.player,p.object,false,p.id,team,sides.manual);
            U after=0;
            if (word(readGame,p.object+0x414,after) && after==sides.manual) continue;
        }
        if (p.tries++<4) bornPending[out++]=p;
        else Log("handoff: born transfer failed unit=%u",p.id);
    }
    bornCount=out;
}
static void execute(Action action,const Box &sample) {
    if (!nativeBuild(readGame)) {
        Log("handoff: native signature changed, disabled");
        endMatch(L"版本校验失败，移交已停用"); return;
    }
    auto result=limited() ? delegated.apply(readGame,match,sample,action,moveUnit,
                                            g_ctrl->issue!=corona::Production)
                          : control.apply(readGame,match,sample,action,moveUnit);
    Log("handoff: %s selected=%u changed=%u skipped=%u failed=%u tracked=%u invalid=%u",
        action==Action::Give?"give":"take",sample.count,result.changed,
        result.skipped,result.failed,limited()?delegated.count:control.count,unsigned(result.expired));
    if (result.expired) {
        message(L"队伍未就绪或对局已切换"); return;
    }
    cancelBorn(sample);
    U moved=0,recallFailed=0;
    if (action==Action::Take && limited()) recallBox(sample,moved,recallFailed);
    if (moved || recallFailed)
        Log("handoff: recall selected=%u moved=%u failed=%u",sample.count,moved,recallFailed);
    if (limited() ? action==Action::Give : action==Action::Take) {
        const List &records=recordsForMode();
        for (U i=0;i<sample.count;++i) {
            const Ref *row=records.find(sample.rows[i].id);
            if (row && row->object==sample.rows[i].object && row->role!=Role::Unit)
                Log("handoff: producer=%u role=%s control=%s",row->id,
                    row->role==Role::Yard?"yard":"factory",limited()?"ai":"player");
        }
    }
    if (limited() && action==Action::Take)
        swprintf(status,128,L"收回 换队 %u   撤销托管 %u   失败 %u",
                 moved,result.changed,result.failed+recallFailed);
    else
        swprintf(status,128,L"%ls %u   跳过 %u   未确认 %u",
                 action==Action::Give?L"托管":L"接管",result.changed,result.skipped,result.failed);
}
// X + S: build a Box from the tracked manual units and hand them all back.
static void giveAll() {
    if (!match.serial || !current(readGame,match)) { message(L"对局已切换"); return; }
    Box box{}; box.local=match.player;
    for (U i=0;i<control.count && box.count<sel::limit;++i) {
        const Ref &r=control.tracked[i];
        U vt=0,back=0,team=0,owner=0;
        if (r.id && sel::valid(r.object) &&
            word(readGame,r.object,vt) && word(readGame,r.object+0xf4,back) &&
            word(readGame,r.object+0x414,team) && word(readGame,r.object+0x418,owner)) {
            auto &x=box.rows[box.count++];
            x.id=r.id; x.object=r.object; x.vtable=vt;
            x.drawable=back; x.back=back;
            x.team=team; x.owner=owner; x.marked=0;
        }
    }
    if (!box.count) { message(L"没有手控单位"); return; }
    auto result=control.apply(readGame,match,box,Action::Give,moveUnit);
    Log("handoff: give-all checked=%u changed=%u skipped=%u failed=%u tracked=%u expired=%u",
        box.count,result.changed,result.skipped,result.failed,control.count,
        unsigned(result.expired));
    if (result.expired) { message(L"队伍未就绪或对局已切换"); return; }
    swprintf(status,128,L"全部交还 %u   跳过 %u   未确认 %u",
             result.changed,result.skipped,result.failed);
}
static bool pressed(int code) { return (GetAsyncKeyState(code)&0x8000)!=0; }

static bool foregroundGame() {
    DWORD pid=0;
    HWND active=GetForegroundWindow();
    return active && GetWindowThreadProcessId(active,&pid) && pid==GetCurrentProcessId();
}
static bool chordOrder(U kind) {
    return (kind==0x21a || kind==0x21b) && timer && foregroundGame() &&
           !pressed(VK_ESCAPE) && chord.consume(kind,GetTickCount(),pressed('Z'),
                                              pressed('X'),pressed('A'),pressed('S'));
}
static void handoffSelection(Action op) {
    if (pressed(VK_LBUTTON)) { message(L"请先完成选择并松开鼠标"); return; }
    Box box{};
    sel::State state=selected(readGame,match.player,box);
    if (state!=sel::ready) {
        message(state==sel::overLimit ? L"选择超过 512 个对象" : L"选择变化中，请重新按键");
        return;
    }
    if (!box.count) { message(L"请选择己方单位或生产建筑"); return; }
    execute(op,box);
}
static void all() {
    if (!limited()) { giveAll(); return; }
    const U n=delegated.count;
    U moved=0,failed=0;
    for (U i=0;i<delegated.count;++i) {
        const Ref r=delegated.tracked[i];
        cancelBorn(r.id,r.object);
        recallUnit(r.id,r.object,moved,failed);
    }
    delegated.clear();
    Log("handoff: recalled all delegated units count=%u moved=%u failed=%u",n,moved,failed);
    swprintf(status,128,L"全部收回 %u   换队 %u   失败 %u",n,moved,failed);
}
static void pause(bool value) {
    orders::setPaused(value);
    message(g_ctrl->aiPaused ? L"已暂停副官新指令" : L"副官已恢复");
}
// Only consume launcher requests on the game thread. A panel toggle may be
// pending on the same channel and must be left for the overlay.
static void pulse() {
    const DWORD now=GetTickCount();
    if (!received) {
        received=true;
        message(L"热键已就绪");
        Log("handoff: game timer active tid=%lu",GetCurrentThreadId());
    }
    lastPulse=now;
    settleBorn();
    const bool bornPending=bornCount!=0;
    const bool fg=foregroundGame() && !pressed(VK_ESCAPE);
    const bool z=fg && pressed('Z'), x=fg && pressed('X');
    const bool a=fg && pressed('A'), s=fg && pressed('S');
    Action op=keys.update(fg,z,a,s);
    Action xop=keys2.update(fg,x,a,s);
    if (x && z) op=xop=Action::None;
    if (op!=Action::None || xop!=Action::None) chord.latch(now,x,s);
    if (!fg) chord={};
    const LONG cmd=g_ctrl ? g_ctrl->cmd : LONG(CMD_NONE);
    const bool request=cmd==CMD_PAUSE_AI || cmd==CMD_RESUME_AI;
    const bool sweep=now-lastSweep>=500;
    if (!sweep && !request && op==Action::None && xop==Action::None && !bornPending) return;
    if (!g_ctrl || g_ctrl->state!=SETUP_READY || U(g_ctrl->tick)!=match.serial) {
        endMatch(L"等待下一局副官"); return;
    }
    if (!current(readGame,match)) {
        // A transient read failure must not silently turn off delegation.
        U players=0,p=0;
        if (!word(readGame,sel::players,players) ||
            (players && (!sel::valid(players) || !word(readGame,players+0x28,p) ||
                         p==match.player))) {
            lastSweep=now;
            message(L"暂时无法核对本局，已跳过操作"); return;
        }
        Log("handoff: match ended, cleared");
        orders::reset();
        InterlockedExchange(&g_ctrl->state,SETUP_NONE);
        endMatch(L"等待下一局副官"); return;
    }
    if (sweep) {
        lastSweep=now;
        Teams t{};
        const U old=limited()?delegated.count:control.count;
        if (limited()) delegated.prune(readGame,match.player);
        else if (!bornPending && teams(readGame,match,t)) control.prune(readGame,match,t);
        const U left=limited()?delegated.count:control.count;
        if (old!=left) {
            Log("handoff: tracked %u -> %u",old,left);
            message(limited()?L"已更新托管名单":L"已更新手控名单");
        }
    }
    if (request && InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,cmd)==cmd)
        pause(cmd==CMD_PAUSE_AI);
    else if (xop==Action::Take) pause(!g_ctrl->aiPaused);
    else if (xop==Action::Give) all();
    else if (op!=Action::None) handoffSelection(op);
}
static VOID CALLBACK onTimer(HWND,UINT,UINT_PTR token,DWORD) {
    if (g_inTeamHook || !TryAcquireSRWLockExclusive(&lock)) return;
    if (token && token==timer && thread==GetCurrentThreadId()) {
        pulse();
        if (timer) orders::tacticalPulse();
    }
    ReleaseSRWLockExclusive(&lock);
}
static void arm(U player,U ai,U manager,U round) {
    AcquireSRWLockExclusive(&lock);
    if (nativeBuild(readGame)) {
        match={round,player,ai,manager};
        bornCount=0; bornLogged=0;
        thread=GetCurrentThreadId();
        armedAt=lastSweep=GetTickCount();
        timer=SetTimer(nullptr,0,25,onTimer);
        if (timer) {
            message(L"等待游戏线程响应");
            Log("handoff: armed match=%u tid=%lu",round,thread);
        } else {
            Log("handoff: timer failed error=%lu",GetLastError());
            endMatch(L"游戏计时器不可用");
        }
    } else {
        Log("handoff: game version check failed");
        endMatch(L"移交入口校验失败");
    }
    ReleaseSRWLockExclusive(&lock);
}
// Refresh even if the selected drawable has not changed since the hotkey.
// Only inspect a single locally owned producer and the current match's list.
static bool describeProducer(const sel::Snapshot &s,wchar_t *line,size_t cap) {
    if (!g_ctrl || g_ctrl->state!=SETUP_READY || g_ctrl->issue==corona::Production ||
        !s.local || s.count!=1) return false;
    const auto &x=s.rows[0];
    if (!x.marked || x.owner!=s.local || x.vtable!=objectVt || x.back!=x.drawable) return false;
    const Role kind=roleOf(readGame,x.object);
    if (kind!=Role::Factory && kind!=Role::Yard) return false;
    AcquireSRWLockShared(&lock);
    const bool ready=timer && match.serial==U(g_ctrl->tick) && match.player==s.local;
    const Ref *record=recordsForMode().find(x.id);
    const bool listed=record && record->object==x.object && record->role==kind;
    const bool automatic=limited()?listed:!listed;
    ReleaseSRWLockShared(&lock);
    if (!ready) return false;
    swprintf(line,cap,L"%ls  ID %u    %ls    %ls",
             kind==Role::Yard?L"建造基地":L"生产建筑",x.id,
             automatic?L"AI 托管":L"玩家手控",automatic?L"Z+A 收回":L"Z+S 托管");
    return true;
}
static void panel(wchar_t *line,size_t cap) {
    AcquireSRWLockShared(&lock);
    const bool stalled=timer && GetTickCount()-(received?lastPulse:armedAt)>4000;
    const wchar_t *info=stalled?L"游戏线程未响应，移交不可用":status;
    const List &records=recordsForMode();
    const U buildings=records.buildings();
    swprintf(line,cap,L"%ls  单位 %u  建筑 %u    %ls",limited()?L"托管":L"手控",
             records.count-buildings,buildings,info);
    ReleaseSRWLockShared(&lock);
}
} // namespace hotkeys
