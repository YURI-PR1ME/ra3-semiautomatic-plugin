#pragma once
// Included after the hotkey integration. Only native game-thread code
// accesses the selection and the per-message scope. Panel counters are atomic.
#include "orders_build.h"
#include "tactics.h"

namespace orders {
using DispatchFn=void (__attribute__((thiscall)) *)(void*,void*,U);
using FillFn=void (__attribute__((thiscall)) *)(void*,void*);
using ResolveFn=void (__attribute__((thiscall)) *)(void*,void*,U);
using FreeFn=void (__cdecl *)(void*);
struct Engine {
    DispatchFn process;
    FillFn original;
    ResolveFn objects;
    FillFn add;
    FreeFn dispose;
};
#ifdef RA3_ORDERS_TEST
static Engine native{};
#else
static Engine native{
    reinterpret_cast<DispatchFn>(dispatch), reinterpret_cast<FillFn>(playerFill),
    reinterpret_cast<ResolveFn>(resolve), reinterpret_cast<FillFn>(addObject),
    reinterpret_cast<FreeFn>(release)
};
#endif

struct Session {
    U player=0, index=0, serial=0;
    Selection ai{};
    void *inFlight=nullptr;
    U rejected=0, logged=0, aiLogged=0;
    U productionLogged[3][2]{};
};
static Session local;
static volatile LONG gameThread=0, changes=0, commands=0, errors=0, blocked=0;
static volatile LONG productionSent=0, productionDenied=0;
static volatile LONG dbgProc=0, dbgRej=0;
static void resetTactics();
static void enableTactics();
static void pauseTactics(bool);

static void reset() {
    InterlockedExchange(&gameThread,0);
    resetTactics();
    local={};
    InterlockedExchange(&changes,0);
    InterlockedExchange(&commands,0);
    InterlockedExchange(&errors,0);
    InterlockedExchange(&blocked,0);
    InterlockedExchange(&productionSent,0);
    InterlockedExchange(&productionDenied,0);
    InterlockedExchange(&dbgProc,0);
    InterlockedExchange(&dbgRej,0);
    if (g_ctrl) {
        InterlockedExchange(&g_ctrl->aiPaused,0);
        InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,CMD_PAUSE_AI);
        InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,CMD_RESUME_AI);
    }
}
static void begin(U p,U index,U serial) {
    local.player=p; local.index=index; local.serial=serial;
    enableTactics();
    InterlockedExchange(&gameThread,LONG(GetCurrentThreadId()));
    Log("orders: ready match=%u localIndex=%u thread=%lu selectedOnly=%d",
        serial,index,GetCurrentThreadId(),int(g_ctrl->curMode==MODE_SELECTED));
}
static bool active() {
    return DWORD(gameThread)==GetCurrentThreadId() && !g_inTeamHook &&
           g_ctrl && g_ctrl->state==SETUP_READY && U(g_ctrl->tick)==local.serial;
}
// Only called on the game thread. The hybrid Player must keep its AI and
// manager installed for the engine's normal fog-of-war visibility decision.
static void setPaused(bool pause) {
    if (!active() || (g_ctrl->aiPaused!=0)==pause) return;
    local.ai.clear();
    pauseTactics(pause);
    InterlockedExchange(&g_ctrl->aiPaused,pause?1:0);
    Log("ai: %s match=%u (command filter)",pause?"paused":"resumed",local.serial);
}
static void reject(U kind,const char *why) {
    local.ai.invalidate();
    InterlockedIncrement(&errors);
    if (local.rejected++<12)
        Log("orders: rejected match=%u msg=%03X reason=%s",local.serial,kind,why);
}
static bool copyTeam(U slot,Ids &out) {
    auto lock=reinterpret_cast<CRITICAL_SECTION*>(local.player+teamLock);
    EnterCriticalSection(lock);
    bool ok=teamIds(hotkeys::readGame,local.player,slot,out);
    LeaveCriticalSection(lock);
    return ok;
}

#include "tactics_win32.h"

// Full mode: exclude only the explicitly reserved building. The native
// cancellation and direct-sale variants also identify it in argument zero.
static bool reserved(const Header &h) {
    Arg source{};
    return hotkeys::control.count && h.count && h.count<=h.capacity &&
           sel::valid(h.args) && hotkeys::readGame(h.args,&source,sizeof source) &&
           source.type==4 &&
           hotkeys::control.manualProducer(hotkeys::readGame,local.player,source.value);
}

// Production permissions grant only the addressed queue, never the player's
// selection, orders to the resulting units, cancellation, sales or upgrades.
static bool allowProduction(const Header &h) {
    if (g_ctrl->issue==corona::Production) {
        InterlockedIncrement(&productionDenied);
        return false;
    }
    Production request{};
    const bool decoded=productionArgs(h,hotkeys::readGame,request);
    const bool limited=g_ctrl->curMode==MODE_SELECTED;
    const bool allowed=limited ?
        decoded && hotkeys::delegated.permitsProduction(
            hotkeys::readGame,local.player,request.producer,h.kind!=queueUnit) :
        !reserved(h);
    InterlockedIncrement(allowed ? &productionSent : &productionDenied);
    const U slot=h.kind==queueUnit?0:h.kind==queueStructure?1:2;
    if (local.productionLogged[slot][allowed?1:0]++<64)
        Log("production: %s msg=%03X producer=%u product=%08X args=%u decoded=%d",
            allowed?"allow":"deny",h.kind,request.producer,request.product,h.count,int(decoded));
    return allowed;
}

// The AI queue has its own dispatch call. Divert its local selection changes
// before the engine can clear the player group or toggle per-object flags.
static void processAi(const Engine &e,void *logic,void *msg,U flag) {
    if (!active() || !msg) { e.process(logic,msg,flag); return; }
    Header h{};
    if (!SafeRead(static_cast<char*>(msg)+8,&h)) { reject(0,"header"); return; }
    if (h.index!=local.index) {
        if (InterlockedIncrement(&dbgProc)<=40)
            Log("orders: dbg other-index msg=%p kind=%03X index=%u localIndex=%u",
                msg,h.kind,h.index,local.index);
        e.process(logic,msg,flag);
        return;
    }
    U current=LocalPlayer();
    if (!current) { reject(h.kind,"player"); return; }
    if (current!=local.player) { e.process(logic,msg,flag); return; }
    if (dispatchTask(e,logic,msg,flag,h)) return;
    const bool ws=writesSelection(h.kind);
    bool denied=g_ctrl->aiPaused!=0;
    if (!denied && !ws) {
        if (productionOrder(h.kind)) denied=!allowProduction(h);
        else if (g_ctrl->curMode==MODE_SELECTED)
            denied=!unitOrder(h.kind) || !hotkeys::delegated.count ||
                   !local.ai.valid || !local.ai.ids.size;
        else if (h.kind==cancelUnit || h.kind==cancelStructure || h.kind==sell)
            denied=reserved(h);
    }
    if (denied) {
        if (InterlockedIncrement(&blocked)<=20)
            Log("orders: blocked ai msg=%03X paused=%ld delegated=%u",
                h.kind,g_ctrl->aiPaused,hotkeys::delegated.count);
        return;
    }
    if (InterlockedIncrement(&dbgProc)<=80)
        Log("orders: dbg proc msg=%p kind=%03X index=%u ws=%d",msg,h.kind,h.index,int(ws));
    if (!ws) {
        void *previous=local.inFlight;
        local.inFlight=msg;
        e.process(logic,msg,flag);
        local.inFlight=previous;
        return;
    }
    Result result=local.ai.accept(h,hotkeys::readGame,copyTeam);
    if (result==Result::Invalid) { reject(h.kind,"selection"); return; }
    InterlockedIncrement(&changes);
    if (changes<=12)
        Log("orders: select source=ai msg=%03X count=%u first=%u",h.kind,
            local.ai.ids.size,local.ai.ids.size?local.ai.ids.data[0]:0);
}

// 0x873360's uncached branch borrows only [begin,end) at +8/+C and
// resolves live, selectable objects into an engine-allocated vector.
struct Borrowed { U unused[2]; const U *first,*last,*end; U padding[7]; };
struct Resolved { U *first,*last,*end; };
static_assert(sizeof(Borrowed)==0x30 && offsetof(Borrowed,first)==8);
static_assert(sizeof(Resolved)==12);
static void fillAi(const Engine &e,U kind,void *group) {
    const bool special=task.delivering && task.delivering==local.inFlight;
    if (!group || g_ctrl->aiPaused || (!special && (!local.ai.valid || !local.ai.ids.size))) return;
    const bool limited=g_ctrl->curMode==MODE_SELECTED;
    if (!special && limited && !unitOrder(kind)) return;
    const Ids &ids=special?task.recipients:local.ai.ids;
    if (!ids.size) return;
    Borrowed view{{},ids.data,ids.data+ids.size,ids.data+ids.size,{}};
    Resolved out{};
    e.objects(&view,&out,0);
    const U begin=U(out.first),end=U(out.last);
    if (end<begin || end>U(out.end) || (end-begin)%4 ||
        (end-begin)/4>ids.size || (begin!=end && !sel::valid(begin))) {
        reject(kind,"resolve");
    } else {
        for (U *it=out.first;it!=out.last;++it) {
            U o=*it,id=0,owner=0;
            if (sel::valid(o) && handoff::word(hotkeys::readGame,o+0xdc,id) &&
                handoff::word(hotkeys::readGame,o+0x418,owner) &&
                recipient(ids,hotkeys::control,local.player,o,id,owner) &&
                (!limited || hotkeys::delegated.permits(hotkeys::readGame,local.player,{id,o}))) {
                if (special) {
                    if (!task.mission.squad.has({id,o}) || !taskMember({id,o})) continue;
                    task.delivered.add(id);
                } else if (task.enabled) {
                    if (!limited && unitOrder(kind)) task.observed.remember({id,o});
                    if (task.mission.squad.has({id,o}) && taskMember({id,o})) continue;
                }
                e.add(group,reinterpret_cast<void*>(o));
            }
        }
    }
    if (out.first) e.dispose(out.first);
}

// Sample the real command group's list immediately after it is populated.
// Limit game-thread logging. A later native filter can still drop a unit.
static void trace(bool ai,U kind,void *group) {
    if (!traceOrder(kind) || !group) return;
    if (ai ? local.aiLogged++>=100 : local.logged++>=250) return;
    U head=U(group)+4, node=0, id=0, obj=0, next=0;
    char ids[128]{};
    size_t used=0;
    if (!handoff::word(hotkeys::readGame,head,node)) return;
    for (U i=0;i<8 && node!=head;++i) {
        if (!sel::valid(node) || !handoff::word(hotkeys::readGame,node+8,obj) ||
            !sel::valid(obj) || !handoff::word(hotkeys::readGame,obj+0xdc,id) ||
            !handoff::word(hotkeys::readGame,node,next)) return;
        used+=std::snprintf(ids+used,sizeof(ids)-used,"%s%u",i?",":"",id);
        node=next;
    }
    Log("orders: source=%s msg=%03X ids=[%s%s] aiChanges=%ld aiReads=%ld",
        ai?"ai":"player",kind,ids,node==head?"":",...",changes,commands);
}
static void buildGroup(const Engine &e,void *player,void *msg,void *group) {
    if (!active() || !msg || U(player)!=local.player)
        return e.original(player,group);
    // The queue pointer is an independent source check. A missing scope on
    // the AI queue must never route the order through the human selection.
    U fields[3]{},queue=0;
    bool readable=hotkeys::readGame(U(msg)+8,fields,sizeof fields);
    U kind=fields[1];
    bool ai=msg==local.inFlight;
    if (!ai && readable && fields[0] && handoff::word(hotkeys::readGame,aiQueue,queue)
        && fields[0]==queue) {
        if (InterlockedIncrement(&dbgRej)<=40)
            Log("orders: dbg unscoped msg=%p kind=%03X index=%u inFlight=%p tid=%lu player=%08X local=%08X",
                msg,kind,fields[2],local.inFlight,GetCurrentThreadId(),U(player),local.player);
        reject(kind,"unscoped-ai");
        return;
    }
    if (ai) {
        InterlockedIncrement(&commands);
        fillAi(e,kind,group);
    } else {
        if (readable && fields[2]==local.index && captureTarget(msg,kind,fields[0])) return;
        if (readable && fields[2]==local.index && hotkeys::chordOrder(kind)) {
            Log("orders: skipped shortcut side effect msg=%03X",kind);
            return;
        }
        e.original(player,group);
    }
    trace(ai,kind,group);
}

static void __attribute__((fastcall,force_align_arg_pointer)) aiEntry(
        void *logic,void*,void *msg,U flag) {
    processAi(native,logic,msg,flag);
}
// At the validated group call ECX=Player, ESI=Message and [ESP+4]=Group.
// Supply the message in EDX; fastcall pops the same one stack argument.
extern "C" void __attribute__((fastcall,force_align_arg_pointer,used))
    routeGroup(void*,void*,void*) asm("ra3_route_group");
extern "C" void __attribute__((fastcall,force_align_arg_pointer,used))
    routeGroup(void *player,void *msg,void *group) {
    buildGroup(native,player,msg,group);
}
static void __attribute__((naked,noinline)) groupEntry() {
    __asm__("movl %esi, %edx\n\tjmp ra3_route_group");
}

#ifndef RA3_ORDERS_TEST
using BornFn=void (__attribute__((thiscall)) *)(void*,void*,void*);
// Keep the engine's production notification intact; this call site is the
// only one that passes both the producer building and the new unit.
static void __attribute__((thiscall)) bornHook(void *player,void *producer,void *unit) {
    hotkeys::unitBorn(producer,unit);
    reinterpret_cast<BornFn>(uintptr_t(ra3build::bornTarget))(player,producer,unit);
}
static bool connectBorn() {
    auto read=hotkeys::readGame;
    if (bornSupported(read,U(&bornHook))) return true;
    if (!bornSupported(read)) {
        Log("orders: production notification site changed, auto inheritance disabled");
        return false;
    }
    DWORD old=0;
    if (!VirtualProtect(reinterpret_cast<void*>(ra3build::bornCall),5,
                        PAGE_EXECUTE_READWRITE,&old)) {
        Log("orders: auto inheritance VirtualProtect failed error=%lu",GetLastError());
        return false;
    }
    U rel=U(&bornHook)-ra3build::bornCall-5;
    std::memcpy(reinterpret_cast<void*>(ra3build::bornCall+1),&rel,sizeof rel);
    FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(ra3build::bornCall),5);
    const bool ok=bornSupported(read,U(&bornHook));
    if (!ok) {
        rel=ra3build::bornTarget-ra3build::bornCall-5;
        std::memcpy(reinterpret_cast<void*>(ra3build::bornCall+1),&rel,sizeof rel);
        FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(ra3build::bornCall),5);
    }
    DWORD ignored=0;
    VirtualProtect(reinterpret_cast<void*>(ra3build::bornCall),5,old,&ignored);
    if (ok) Log("orders: auto inheritance hook installed");
    return ok;
}
#else
static bool connectBorn() { return true; }
#endif

// Install only at match setup, before the local AI is created. Both calls
// must validate and both pages must be writable before changing either.
[[maybe_unused]] static bool connect(U previous) {
    const U ai=U(&aiEntry),fill=U(&groupEntry);
    auto read=hotkeys::readGame;
    if (supported(read,ai,fill)) {
        connectBorn();
        return true;
    }
    if (!supported(read,previous)) return false;
    struct Site { U pc, target, original; DWORD protection; };
    Site sites[]={{fillCall,fill,playerFill,0},{aiDispatchCall,ai,previous,0}};
    unsigned ready=0;
    for (auto &s:sites) {
        if (!VirtualProtect(reinterpret_cast<void*>(s.pc),5,PAGE_EXECUTE_READWRITE,
                            &s.protection)) break;
        ++ready;
    }
    auto write=[&](bool install) {
        for (auto &s:sites) {
            U rel=(install?s.target:s.original)-s.pc-5;
            std::memcpy(reinterpret_cast<void*>(s.pc+1),&rel,sizeof rel);
            FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(s.pc),5);
        }
    };
    bool ok=ready==2 && supported(read,previous);
    if (ok) {
        write(true);
        ok=supported(read,ai,fill);
        if (!ok) write(false);
    }
    while (ready) {
        Site &s=sites[--ready];
        DWORD ignored=0;
        VirtualProtect(reinterpret_cast<void*>(s.pc),5,s.protection,&ignored);
    }
    if (ok) connectBorn();
    return ok;
}

// Keep forwarding to the verified AI consumer across matches. This includes
// nonlocal and out-of-match traffic. The player consumer is never substituted.
[[maybe_unused]] static corona::Reason connectStatus() {
    U previous=0;
    const auto status=matchConsumer(hotkeys::readGame,
        [](U target){return battle::client.owns(target);},U(&aiEntry),
        U(native.process),previous);
    if (status!=corona::Ok) return status;
    if (connect(previous)) {
        native.process=reinterpret_cast<DispatchFn>(uintptr_t(previous));
        Log("compat: phase=match seq=%ld ai-route=%s",g_ctrl->tick,
            previous==dispatch?"game":"ra3bn");
        return corona::Ok;
    }
    const auto review=[](U queue,U group) {
        return checkIsolation(hotkeys::readGame,queue,group,corona::owner,!coronaMode);
    };
    auto issue=review(previous,playerFill);
    if (issue==corona::AiQueue) {
        auto repeat=review(U(&aiEntry),U(&groupEntry));
        if (repeat!=corona::AiQueue) issue=repeat;
    }
    return issue==corona::Ok ? corona::Connection : issue;
}
} // namespace orders
