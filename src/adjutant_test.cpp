// RA3 AI 副官 · 2.7.1（Steam 1.12 / 零售 1.12，原版 / 日冕自动识别）
//   * ExitFix 1.2 的稳定结构（无每帧钩子、无自动挂载/detach、只通过游戏原生的
//     开局建队入口创建 AI、控制通道带版本/进程号并保留映射句柄）
//   * 完整版的游戏内悬浮面板
//   * AI 难度控制（简单/普通/困难/残酷，来自启动器写入的 nextDifficulty）
//
// 仅为单机遭遇战。支持 Steam 1.12（0x50185C01）与零售 1.12（0x4A53BB67）。

#include "control.h"
#include "selection.h"
#include "version.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// ---------------------------------------------------------------- addresses
// One of the two 1.12 executable builds is selected at compile time; the PE
// timestamp and all code addresses come from build_profile.h.
static const uintptr_t A_CREATE_AI   = ra3build::createAI;
static const uintptr_t G_PLAYERLIST  = ra3build::players;
// Only observe the original match setup. Never repeat or patch its reset.
static const uintptr_t A_TEAM_SETUP  = ra3build::teamSetup;
static const unsigned char TEAM_SETUP_PROLOGUE[8] = {
    0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56, 0x8B, 0xD9};

// ------------------------------------------------------------------- logging
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CtrlBlock* g_ctrl = nullptr;
static HANDLE g_ctrlMap = nullptr;
static bool g_corona = false;

static void Log(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_log != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        // The panel and the observers can write concurrently.
        size_t n=strlen(buf);
        if (n>sizeof(buf)-2) n=sizeof(buf)-2;
        buf[n++]='\r'; buf[n++]='\n';
        WriteFile(g_log,buf,DWORD(n),&w,nullptr);
    }
}

// ------------------------------------------------------- safe memory access
static bool SafeRead(const void* addr, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), addr, out, size, &got) &&
           got == size;
}

template <typename T>
static bool SafeRead(const void* addr, T* out) {
    return SafeRead(addr, out, sizeof(T));
}

#ifdef RA3_LINK_PROBE
#include "link_probe.h"
#endif

static uintptr_t LocalPlayer() {
    uintptr_t list = 0;
    if (!SafeRead((const void*)G_PLAYERLIST, &list) || !list) return 0;
    uint32_t local = 0;
    if (!SafeRead((const void*)(list + 0x28), &local)) return 0;
    return local;
}

typedef void (__attribute__((thiscall)) *CreateAiFn)(void*, int, char, int);

// --------------- team-setup hook (catch the match-start team setup) ----------
// FUN_008931C0 fills TeamBuildQueue for every player that already has an AI
// manager. Hook its entry, attach the local player's AI *before* it runs, and
// the game's own (clean, match-start) setup then creates our TeamPrototypes.
static uint8_t* g_tramp2 = nullptr;
static volatile LONG g_inTeamHook = 0;

namespace orders { static void reset(); static void setPaused(bool pause); }
#include "handoff_win32.h"
#include "orders_win32.h"

static void SetupStatus(LONG state) {
    if (g_ctrl) InterlockedExchange(&g_ctrl->state, state);
    Log("setup: sequence=%ld outcome=%ld thread=%lu", g_ctrl ? g_ctrl->tick : 0L,
        state, GetCurrentThreadId());
}

static void RejectSetup(corona::Reason reason) {
    InterlockedExchange(&g_ctrl->issue,reason);
    Log("compat: phase=match seq=%ld reason=%s",g_ctrl->tick,corona::name(reason));
    SetupStatus(SETUP_ISOLATION_FAILED);
}

template<class Read>
static corona::Reason CheckLocalPlayer(Read read, uint32_t player, uint32_t &index) {
    uint32_t list=0, indexed=0;
    if (!read(player+0x20,&index,4) || index>=20) return corona::PlayerIndex;
    if (!read(G_PLAYERLIST,&list,4) || !sel::valid(list) ||
        !read(list+0x30+4*index,&indexed,4)) return corona::PlayerList;
    return indexed==player ? corona::Ok : corona::PlayerMismatch;
}

// Both editions use the same local ownership test and the same fallback.
// Never create an AI on a failed isolation/ownership check.
static bool AcceptMatch(CtrlBlock &ctrl,corona::Reason issue,bool production) {
    if (issue!=corona::Ok) {
        InterlockedExchange(&ctrl.issue,issue);
        return false;
    }
    if (!production) InterlockedExchange(&ctrl.curMode,MODE_SELECTED);
    InterlockedExchange(&ctrl.issue,production ? corona::Ok : corona::Production);
    return true;
}

static void StartMatch() {
    if (!g_ctrl || g_ctrl->magic != CTRL_MAGIC || g_ctrl->version != STATUS_VERSION ||
        g_ctrl->process != (LONG)GetCurrentProcessId() || g_ctrl->installed != 1) return;
    orders::reset();
    hotkeys::reset();
    InterlockedExchange(&g_ctrl->issue,corona::Ok);
    InterlockedIncrement(&g_ctrl->tick);
    Log("compat: phase=match seq=%ld env=%s",g_ctrl->tick,
        g_corona?"corona-3.259":"stock-1.12");
#ifdef RA3_LINK_PROBE
    InterlockedExchange(&g_ctrl->state,SETUP_NONE);
    battle::client.refresh();
    uintptr_t probePlayer=LocalPlayer();
    int probeIndex=-1;
    if (probePlayer) {
        uint32_t index=0;
        if (CheckLocalPlayer(hotkeys::readGame,uint32_t(probePlayer),index)==corona::Ok)
            probeIndex=int(index);
    }
    linkprobe::beginMatch(uint32_t(g_ctrl->tick),probeIndex);
    const uint32_t installed=linkprobe::install();
    Log("link-probe: match seq=%ld client=%s installed=%u/%u player=0x%08X index=%d",
        g_ctrl->tick,battle::client.label(),installed,unsigned(linkprobe::siteCount),
        uint32_t(probePlayer),probeIndex);
    SetupStatus(!installed ? SETUP_FAILED :
                installed==linkprobe::siteCount ? SETUP_LINK_PROBE : SETUP_LINK_PARTIAL);
    return;
#else
    InterlockedExchange(&g_ctrl->curMode,g_ctrl->nextMode==MODE_SELECTED ? MODE_SELECTED : MODE_FULL);
    if (g_ctrl->nextEnabled != 1) {
        SetupStatus(SETUP_DISABLED);
        return;
    }
    uintptr_t p = LocalPlayer();
    uint32_t ai = 0, mgr = 0;
    if (!p || !SafeRead((const void*)(p + 0x8C), &ai) ||
        !SafeRead((const void*)(p + 0x90), &mgr)) {
        SetupStatus(SETUP_UNAVAILABLE);
        return;
    }
    if (ai || mgr) {
        SetupStatus(SETUP_EXISTING);
        return;
    }
    uint32_t index=0;
    const auto playerCheck=CheckLocalPlayer(hotkeys::readGame,uint32_t(p),index);
    if (playerCheck!=corona::Ok) return RejectSetup(playerCheck);
    battle::client.refresh();
    const auto native=orders::playerRoute(hotkeys::readGame,[](uint32_t){return false;});
    const auto client=orders::playerRoute(hotkeys::readGame,[](uint32_t dest){
        return battle::client.owns(dest);
    });
    Log("compat: phase=match seq=%ld client=%s native=%s player-route=%s",g_ctrl->tick,
        battle::client.label(),corona::name(native),corona::name(client));
    const bool production=orders::productionBuild(hotkeys::readGame);
    Log("compat: phase=match seq=%ld build=%s player=ok production=%d",g_ctrl->tick,
        ra3build::tag,int(production));
    const auto isolation=orders::connectStatus();
    if (!AcceptMatch(*g_ctrl,isolation,production)) return RejectSetup(isolation);
    if (!production)
        Log("compat: phase=match seq=%ld reason=production mode=units-only",g_ctrl->tick);
    LONG diff = g_ctrl->nextDifficulty;
    if (diff < DIFF_EASY || diff > DIFF_BRUTAL) diff = DIFF_HARD;
    SetupStatus(SETUP_STARTED);
    ((CreateAiFn)A_CREATE_AI)((void*)p, 1, 1, (int)diff);
    if (!SafeRead((const void*)(p + 0x8C), &ai) || !ai ||
        !SafeRead((const void*)(p + 0x90), &mgr) || !mgr) {
        SetupStatus(SETUP_FAILED);
        return;
    }
    InterlockedExchange(&g_ctrl->curDifficulty, diff);
    InterlockedExchange(&g_ctrl->player, (LONG)p);
    InterlockedExchange(&g_ctrl->ai, (LONG)ai);
    InterlockedExchange(&g_ctrl->mgr, (LONG)mgr);
    orders::begin(p,index,static_cast<uint32_t>(g_ctrl->tick));
    SetupStatus(SETUP_READY);
    Log("setup: createAI difficulty=%ld", diff);
    hotkeys::arm(p,ai,mgr,static_cast<uint32_t>(g_ctrl->tick));
#endif
}

static void OnTeamSetupHook() {
    if (InterlockedExchange(&g_inTeamHook, 1) != 0) return;
    StartMatch();
    InterlockedExchange(&g_inTeamHook, 0);
}

static bool InstallTeamSetupHook() {
    const int len = 5;
    uint8_t* target = (uint8_t*)A_TEAM_SETUP;
    unsigned char probe[5] = {0};
    if (!SafeRead(target, probe, len) ||
        memcmp(probe, TEAM_SETUP_PROLOGUE, len) != 0) {
        Log("team-hook: prologue mismatch at 0x%08X", (uint32_t)A_TEAM_SETUP);
        return false;
    }
    uint8_t* stub = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE,
                                           PAGE_EXECUTE_READWRITE);
    g_tramp2 = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_EXECUTE_READWRITE);
    if (!stub || !g_tramp2) return false;
    size_t n = 0;
    stub[n++] = 0x9C;                                   // pushfd
    stub[n++] = 0x60;                                   // pushad
    stub[n++] = 0xE8;                                   // call OnTeamSetupHook
    int32_t rel = (int32_t)((uint8_t*)&OnTeamSetupHook - (stub + n + 4));
    memcpy(stub + n, &rel, 4);
    n += 4;
    stub[n++] = 0x61;                                   // popad
    stub[n++] = 0x9D;                                   // popfd
    stub[n++] = 0xFF;                                   // jmp dword ptr [&g_tramp2]
    stub[n++] = 0x25;
    uint32_t slot = (uint32_t)&g_tramp2;
    memcpy(stub + n, &slot, 4);
    n += 4;

    memcpy(g_tramp2, target, len);
    g_tramp2[len] = 0xE9;
    *(int32_t*)(g_tramp2 + len + 1) =
        (int32_t)((target + len) - (g_tramp2 + len + 5));

    DWORD old = 0;
    if (!VirtualProtect(target, len, PAGE_EXECUTE_READWRITE, &old)) return false;
    target[0] = 0xE9;
    *(int32_t*)(target + 1) = (int32_t)(stub - (target + 5));
    VirtualProtect(target, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, len);
    Log("team-hook installed at 0x%08X (stub=0x%08X tramp=0x%08X)",
        (uint32_t)A_TEAM_SETUP, (uint32_t)stub, (uint32_t)g_tramp2);
    return true;
}

// ------------------------------------------------------------------- panel
static const int PANEL_W = 528;
static const int PANEL_H = 274;
#include "tactics_panel.h"
static wchar_t selected[128] = L"选中  ·  等待游戏";

// Panel thread only. Never write to the game or retain live object references.
static void ReadSelection() {
    auto read=[](uint32_t a, void* dst, size_t n) {
        return SafeRead(reinterpret_cast<const void*>(uintptr_t(a)),dst,n);
    };
    static const bool supported=sel::supported(read);
    static sel::Snapshot last{};
    static int previous=-1;
    sel::Snapshot s{};
    auto state=supported ? sel::sample(read,s) : sel::unsupported;
    const bool same=state==previous && sel::equal(s,last);
    if (same && state!=sel::ready) return;
    previous=state;
    last=s;
    if (state!=sel::ready) {
        const wchar_t* msg=state==sel::waiting ? L"等待界面" :
            state==sel::unsupported ? L"游戏版本不符" :
            state==sel::overLimit ? L"超出读取上限" : L"选择变化中，等待重读";
        swprintf(selected,128,L"选中  ·  %ls",msg);
        Log("selection: state=%d",int(state));
        return;
    }
    swprintf(selected,128,L"选中 %u    有效对象 %u    己方 %u",s.count,s.objects,s.owned);
    if (s.count && s.rows[0].object) {
        size_t used=wcslen(selected);
        swprintf(selected+used,128-used,L"    首个 ID %u",s.rows[0].id);
    }
    hotkeys::describeProducer(s,selected,128);
    if (same) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    Log("selection: %02u:%02u:%02u.%03u mgr=%08X local=%08X count=%u objects=%u own=%u",
        now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,s.manager,s.local,s.count,s.objects,s.owned);
    for (unsigned i=0;i<s.count;++i) {
        const auto &x=s.rows[i];
        Log("  #%u id=%u object=%08X drawable=%08X team=%08X owner=%08X vt=%08X back=%u selected=%u",
            i+1,x.id,x.object,x.drawable,x.team,x.owner,x.vtable,x.back==x.drawable,x.marked);
    }
}
static volatile LONG g_panelVisible = 1;
static HWND g_panel = nullptr;
static HWND g_buttons = nullptr;

static const wchar_t* StateName(LONG s) {
    switch (s) {
        case SETUP_STARTED:     return L"正在创建副官";
        case SETUP_READY:       return g_ctrl && g_ctrl->issue==corona::Production ?
                                      L"仅托管指定单位 · 建筑手控" : L"副官已创建";
        case SETUP_DISABLED:    return L"本局已停用";
        case SETUP_EXISTING:    return L"已有 AI，跳过";
        case SETUP_UNAVAILABLE: return L"本地玩家未就绪";
#ifdef RA3_LINK_PROBE
        case SETUP_FAILED:      return L"探针未安装";
        case SETUP_LINK_PARTIAL:return L"探针部分可用";
#else
        case SETUP_FAILED:      return L"副官未完整创建";
#endif
        case SETUP_ISOLATION_FAILED: return corona::message(g_ctrl->issue);
        case SETUP_LINK_PROBE:  return L"链路测试运行中";
        default:                return L"等待开局";
    }
}

static void DrawPanel(HDC dc) {
    RECT rc{0,0,PANEL_W,PANEL_H};
    HBRUSH bg=CreateSolidBrush(RGB(13,23,34));
    FillRect(dc,&rc,bg); DeleteObject(bg);
    HBRUSH trim=CreateSolidBrush(RGB(57,92,121));
    FrameRect(dc,&rc,trim);
    RECT rule{12,105,PANEL_W-12,106};
    FillRect(dc,&rule,trim); DeleteObject(trim);
    SetBkMode(dc,TRANSPARENT);
    HFONT font=CreateFontW(-15,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    auto oldFont=SelectObject(dc,font);
    wchar_t line[256]{};
    using commandbar::paintText;
    swprintf(line,256,L"%ls  /  副官 " ADJUTANT_VERSION_WIDE L"     %ls%ls",
             g_corona?L"日冕":ra3build::label,
             StateName(g_ctrl?g_ctrl->state:SETUP_NONE),
             g_ctrl && g_ctrl->aiPaused ? L"   ·   已暂停":L"");
    paintText(dc,12,8,line,RGB(136,206,255));
#ifdef RA3_LINK_PROBE
    using namespace linkprobe;
    const auto muted=RGB(163,182,204);
#ifdef RA3_LINK_PING
    const auto green=RGB(138,235,183),gold=RGB(255,209,129);
    const int local=g_localIndex.load();
    const bool ready=installedCount()==siteCount && local>=2 && local<20 && g_log!=INVALID_HANDLE_VALUE;
    swprintf(line,256,L"探针 %u/%u     本机槽位 %d     逻辑帧 %u     %ls",
        installedCount(),unsigned(siteCount),local,frameNumber(),
        g_log==INVALID_HANDLE_VALUE?L"日志不可写":ready?L"就绪":L"等待完整探针和槽位");
    paintText(dc,12,33,line,ready?green:gold);
    swprintf(line,256,L"ADJ_PING     本机发起 %u 次     收到对方 %u 次",ping.local.load(),ping.peer.load());
    paintText(dc,12,57,line,ping.peer.load()?green:gold);
    if (ping.events.load())
        swprintf(line,256,L"最近一次     发送槽位 %u     分发帧 %u",ping.lastSender.load(),ping.lastFrame.load());
    else swprintf(line,256,L"等待游戏分发 9 号编队指令");
    paintText(dc,12,81,line,muted);
    if (ping.saves.load())
        swprintf(line,256,L"已分发编队保存 %u 次     最近编号 %u     异常 %u",
            ping.saves.load(),ping.lastGroup.load(),ping.invalid.load());
    else swprintf(line,256,L"尚未识别到保存编队指令     异常 %u",ping.invalid.load());
    paintText(dc,12,113,line,ping.invalid.load()?gold:muted);
    paintText(dc,12,139,L"选中一个己方单位，轮流各按一次 Ctrl+9，间隔 3 秒。",muted);
    paintText(dc,12,164,L"会覆盖 9 号编队。改键后请用游戏的设置 9 号编队键。",gold);
    paintText(dc,12,189,L"两边都应看到本机 1 次、对方 1 次，核对各次分发帧。",muted);
    paintText(dc,12,214,L"这里只显示本机看到的事件。测试期间副官 AI 已关闭。",muted);
    paintText(dc,12,239,L"结束前等 5 秒，双方各自保存 adjutant.log。",green);
#elif defined(RA3_LINK_TIMING)
    const bool writable=g_log!=INVALID_HANDLE_VALUE;
    const bool live=taps.enabled && taps.round==g_match.load();
    const auto green=RGB(138,235,183),gold=RGB(255,209,129);
    swprintf(line,256,L"探针 %u/%u     本机槽位 %d     逻辑帧 %u     %ls",
        installedCount(),unsigned(siteCount),g_localIndex.load(),frameNumber(),
        !writable?L"日志不可写":live?L"正在采样":L"等待前台对局");
    paintText(dc,12,33,line,writable && live ? green : gold);
#ifdef RA3_LINK_CLASSIC
    const bool ready=live && writable && classic.ready(roundMs());
    swprintf(line,256,L"本机左键短按 %u     选择不变 %u     本机普通移动 %u",
        taps.accepted,classic.stable,g_localGround.load());
    paintText(dc,12,57,line,classic.stable>=5 && g_localGround.load()>=5?green:gold);
    const wchar_t* hint=!writable?L"请检查日志目录权限":
        !live?L"等待前台对局":
        !classic.idleValid || !classic.idle.known?L"暂时读不到选择，请先选中一个己方单位":
        !classic.idle.count?L"选中一支己方地面部队，保持选中":
        ready?L"轮到你时，左键点一处新的可达空地":L"请稍等，保持选中，间隔 3 秒再点";
    paintText(dc,12,81,hint,ready?green:gold);
    swprintf(line,256,L"选择变化或无己方 %u     待核实 %u     中止 %u",
        classic.excluded,classic.uncertain,taps.rejected);
    paintText(dc,12,113,line,muted);
    swprintf(line,256,L"双方移动    入队 %ld    采集 %ld    路由 %ld    分发 %ld",
        samples(linktrace::Append),samples(linktrace::Collect),
        samples(linktrace::Route),samples(linktrace::Dispatch));
    paintText(dc,12,138,line,muted);
    paintText(dc,12,168,L"经典操作模式 · 双方轮流，每人点 6 处不同空地。",muted);
    paintText(dc,12,192,L"每次应看到“选择不变”和“本机普通移动”都增加。",muted);
    paintText(dc,12,218,L"副官 AI 已关闭。最终配对以双端日志为准。",muted);
#else
    swprintf(line,256,L"本机右键短按 %u       本机普通移动 %u / 5       忽略 %u",
        taps.accepted,g_localGround.load(),taps.rejected);
    paintText(dc,12,57,line,g_localGround.load()>=5?green:gold);
    paintText(dc,12,81,L"双方轮流右键点 5 处不同空地，每次间隔 2 秒。",muted);
    swprintf(line,256,L"全部移动    入队 %ld     采集 %ld     路由 %ld     分发 %ld",
        samples(linktrace::Append),samples(linktrace::Collect),
        samples(linktrace::Route),samples(linktrace::Dispatch));
    paintText(dc,12,113,line,muted);
    swprintf(line,256,L"本机链表移动 %u     总链表移动 %ld     通道 1 发送 %ld",
        g_localChain.load(),samples(linktrace::Chain),count(CTR_SEND_CALL));
    paintText(dc,12,138,line,muted);
    paintText(dc,12,168,L"本机普通移动只统计本槽位，攻击移动另行记录。",muted);
    paintText(dc,12,192,L"右键长按、切出游戏或长时间卡顿的样本会被忽略。",muted);
    paintText(dc,12,218,L"副官 AI 已关闭。双端对照结果以日志为准。",muted);
#endif
    paintText(dc,12,243,L"结束前等 5 秒，双方各自保存 adjutant.log。",green);
#else
    swprintf(line,256,L"链路测试版 · 探针 %u/%u · 不启用副官",
             linkprobe::installedCount(),unsigned(linkprobe::siteCount));
    paintText(dc,12,32,line,muted);
    swprintf(line,256,L"移动指令    玩家队列 %ld    采集入口 %ld    玩家路由 %ld    分发 %ld",
             samples(linktrace::Append)+samples(linktrace::Chain),samples(linktrace::Collect),
             samples(linktrace::Route),samples(linktrace::Dispatch));
    paintText(dc,12,56,line,RGB(138,235,183));
    paintText(dc,12,80,L"双方轮流移动到不同空地，结束后各自保留 adjutant.log",muted);
    swprintf(line,256,L"逻辑帧 %u    本机槽位 %d    %ls",
        frameNumber(),g_localIndex.load(),
        g_log==INVALID_HANDLE_VALUE?L"日志不可写":L"只记录原生操作");
    paintText(dc,12,111,line,muted);
    swprintf(line,256,L"回顾仪 state=%ld mode=%ld flag=%ld  队列 %u/%u",
             linkprobe::recorderState(),linkprobe::recorderMode(),linkprobe::recorderFlag(),
             linkprobe::queueDepth(linkprobe_sites::humanQueue),
             linkprobe::queueDepth(linkprobe_sites::aiQueue));
    paintText(dc,12,133,line,muted);
    swprintf(line,256,L"采集 调/尾/入 %ld/%ld/%ld   通道 调/入 %ld/%ld",
             linkprobe::count(CTR_COLLECT_CALL),linkprobe::count(CTR_COLLECT_TAIL),
             linkprobe::count(CTR_COLLECT_ENTRY),linkprobe::count(CTR_CHANNEL_CALL),
             linkprobe::count(CTR_CHANNEL1_ENTRY));
    paintText(dc,12,156,line,RGB(138,235,183));
    swprintf(line,256,L"发送 调/入 %ld/%ld  备用 %ld  服务 %ld",
             linkprobe::count(CTR_SEND_CALL),linkprobe::count(CTR_PERMSG_ENTRY),
             linkprobe::count(CTR_ALTSEND_ENTRY),linkprobe::count(CTR_GAMESPY_ENTRY));
    paintText(dc,12,178,line,RGB(255,209,129));
    swprintf(line,256,L"接收 回调=%ld 包调/入=%ld/%ld 批调/入=%ld/%ld",
             linkprobe::count(CTR_CALLBACK_ENTRY),linkprobe::count(CTR_PKT_CALL),
             linkprobe::count(CTR_PKT_ENTRY),linkprobe::count(CTR_BATCH_CALL),
             linkprobe::count(CTR_BATCH_ENTRY));
    paintText(dc,12,200,line,muted);
    swprintf(line,256,L"路由 玩家/AI=%ld/%ld 分发=%ld 入队=%ld/%ld",
             linkprobe::count(CTR_PLAYER_ROUTE),linkprobe::count(CTR_AI_ROUTE),
             linkprobe::count(CTR_DISPATCH_ENTRY),linkprobe::count(CTR_ENQUEUE_ENTRY),
             linkprobe::count(CTR_OTHERCH_ENTRY));
    paintText(dc,12,222,line,muted);
    swprintf(line,256,L"追加 玩家/AI/其他=%ld/%ld/%ld   日志 link-probe:",
             linkprobe::count(CTR_APPEND_HQ),linkprobe::count(CTR_APPEND_AI),
             linkprobe::count(CTR_APPEND_OTHER));
    paintText(dc,12,245,line,muted);
#endif
#else
    commandbar::draw(dc);
    const auto muted=RGB(163,182,204);
    if (g_ctrl) {
        swprintf(line,256,L"本局  %ls  ·  %ls    X+S %ls    队列%ls",
            ModeName(g_ctrl->curMode),DifficultyName(g_ctrl->curDifficulty),
            g_ctrl->curMode==MODE_SELECTED?L"全部收回":L"全部交还",
            g_ctrl->queue?L"非空":L"空");
        paintText(dc,12,111,line,muted);
        swprintf(line,256,L"下局  %ls  ·  %ls  ·  %ls     开局 %ld",
            g_ctrl->nextEnabled?L"启用":L"停用",ModeName(g_ctrl->nextMode),
            DifficultyName(g_ctrl->nextDifficulty),g_ctrl->tick);
        paintText(dc,12,133,line,muted);
    }
    paintText(dc,12,156,selected,RGB(138,235,183));
    hotkeys::panel(line,256);
    paintText(dc,12,178,line,RGB(255,209,129));
    swprintf(line,256,L"AI 选组 %ld    取组 %ld    已拦截 %ld    异常 %ld",
        orders::changes,orders::commands,orders::blocked,orders::errors);
    paintText(dc,12,200,line,muted);
    swprintf(line,256,L"生产与建造指令    已放行 %ld    已拦截 %ld",
             orders::productionSent,orders::productionDenied);
    paintText(dc,12,222,line,muted);
    paintText(dc,12,245,L"Z+S 托管     Z+A 收回     X+A 暂停 / 恢复",RGB(193,214,235));
#endif
    SelectObject(dc,oldFont); DeleteObject(font);
}
static void PaintPanel(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC window=BeginPaint(hwnd,&ps);
    HDC dc=CreateCompatibleDC(window);
    HBITMAP buffer=CreateCompatibleBitmap(window,PANEL_W,PANEL_H);
    auto oldBitmap=SelectObject(dc,buffer);
    DrawPanel(dc);
    BitBlt(window,0,0,PANEL_W,PANEL_H,dc,0,0,SRCCOPY);
    SelectObject(dc,oldBitmap); DeleteObject(buffer); DeleteDC(dc);
    EndPaint(hwnd,&ps);
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
            PaintPanel(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        default: return DefWindowProcW(hwnd,msg,wp,lp);
    }
}

static LRESULT CALLBACK ButtonProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    using namespace commandbar;
    auto hitAt=[&] { return hit(short(LOWORD(lp)),short(HIWORD(lp))); };
    switch (msg) {
        case WM_NCHITTEST: {
            POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
            ScreenToClient(hwnd,&p);
            return enabled() && hit(p.x,p.y) ? HTCLIENT : HTTRANSPARENT;
        }
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr,MAKEINTRESOURCEW(32649)));
            return TRUE;
        case WM_MOUSEMOVE: {
            const int item=hitAt();
            if (hover!=item) {
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&track); hover=item;
                InvalidateRect(g_panel,nullptr,FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            hover=0; InvalidateRect(g_panel,nullptr,FALSE); return 0;
        case WM_LBUTTONDOWN:
            if (enabled() && (down=hitAt())) {
                downSerial=g_ctrl->tick; SetCapture(hwnd); InvalidateRect(g_panel,nullptr,FALSE);
            }
            return 0;
        case WM_LBUTTONUP: {
            const int item=down;
            down=0;
            if (GetCapture()==hwnd) ReleaseCapture();
            if (item && item==hitAt()) submit(item,downSerial);
            InvalidateRect(g_panel,nullptr,FALSE); return 0;
        }
        case WM_CAPTURECHANGED:
            down=0; InvalidateRect(g_panel,nullptr,FALSE); return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static bool CreatePanelWindows() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Ra3AdjutantPanelW";
    if (!RegisterClassW(&wc)) return false;
    wc.lpfnWndProc = ButtonProc;
    wc.lpszClassName = L"Ra3AdjutantButtonsW";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (!RegisterClassW(&wc)) return false;

    // HTTRANSPARENT alone only searches the same thread. Let Windows skip
    // the entire visual layer, including text, when routing input to RA3.
    const DWORD style=WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;
    g_panel=CreateWindowExW(style | WS_EX_TRANSPARENT,L"Ra3AdjutantPanelW",L"adjutant",
        WS_POPUP,40,40,PANEL_W,PANEL_H,nullptr,nullptr,wc.hInstance,nullptr);
    if (!g_panel) return false;
    // Alpha 1 keeps the owned window hit-testable without redrawing the UI.
    // Never show an unshaped input window if setup fails.
    g_buttons=CreateWindowExW(style,wc.lpszClassName,L"",WS_POPUP,
        40,40,PANEL_W,PANEL_H,g_panel,nullptr,wc.hInstance,nullptr);
    HRGN region=commandbar::buttonRegion();
    if (!g_buttons || !region || !SetLayeredWindowAttributes(g_panel,0,225,LWA_ALPHA) ||
        !SetLayeredWindowAttributes(g_buttons,0,1,LWA_ALPHA) ||
        !SetWindowRgn(g_buttons,region,FALSE)) {
        if (region) DeleteObject(region);
        DestroyWindow(g_panel); // also destroys the owned input window
        g_panel=g_buttons=nullptr;
        return false;
    }
    return true; // Windows owns region after SetWindowRgn succeeds.
}

static void RefreshPanel(bool visible) {
    const bool interactive=visible && commandbar::enabled();
    if (!interactive) {
        if (GetCapture()==g_buttons) ReleaseCapture();
        commandbar::down=commandbar::hover=0;
        ShowWindow(g_buttons,SW_HIDE);
    }
    if (!visible) {
        ShowWindow(g_panel,SW_HIDE);
        return;
    }
    const UINT flags=SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
    SetWindowPos(g_panel,HWND_TOPMOST,40,40,0,0,flags);
    InvalidateRect(g_panel,nullptr,FALSE);
    UpdateWindow(g_panel);
    if (interactive) SetWindowPos(g_buttons,HWND_TOPMOST,40,40,0,0,flags);
}

static DWORD WINAPI PanelThread(LPVOID) {
    if (!CreatePanelWindows()) {
        Log("panel: window setup failed");
        return 0;
    }

    DWORD refreshed=GetTickCount()-120;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
#ifdef RA3_LINK_TIMING
        const LONG status=g_ctrl ? g_ctrl->state : SETUP_NONE;
        const bool sampling=linkprobe::sampleTap(
            status==SETUP_LINK_PROBE || status==SETUP_LINK_PARTIAL,
#ifdef RA3_LINK_CLASSIC
            hotkeys::foregroundGame,[](){return hotkeys::pressed(VK_LBUTTON);});
#else
            hotkeys::foregroundGame,[](){return hotkeys::pressed(VK_RBUTTON);});
#endif
        const DWORD waitMs=sampling?8u:120u;
#else
        const DWORD waitMs=120;
#endif
        DWORD elapsed=GetTickCount()-refreshed;
        if (elapsed<120) {
            MsgWaitForMultipleObjects(0,nullptr,FALSE,elapsed+waitMs<120?waitMs:120-elapsed,QS_ALLINPUT);
            continue;
        }
        refreshed=GetTickCount();
        if (g_ctrl) {
            // Only consume panel requests here. The setup thread owns pause
            // transitions, private selections and handoffs.
            if (InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,CMD_TOGGLE_PANEL)==CMD_TOGGLE_PANEL) {
                if (g_panelVisible) commandbar::submit(0,g_ctrl->tick);
                InterlockedExchange(&g_panelVisible, g_panelVisible ? 0 : 1);
            }
            uintptr_t p = LocalPlayer();
            if (p) {
                uint32_t ai = 0, mgr = 0, q = 0;
                SafeRead((const void*)(p + 0x8C), &ai);
                SafeRead((const void*)(p + 0x90), &mgr);
                if (ai) {
                    uint32_t qh = 0;
                    SafeRead((const void*)(ai + 0x14), &qh);
                    q = (qh == ai + 0x14) ? 0 : 1;
                }
                InterlockedExchange(&g_ctrl->player, (LONG)p);
                InterlockedExchange(&g_ctrl->ai, (LONG)ai);
                InterlockedExchange(&g_ctrl->mgr, (LONG)mgr);
                InterlockedExchange(&g_ctrl->queue, (LONG)q);
            }
        }
#ifdef RA3_LINK_PROBE
        if (g_ctrl) {
            linkprobe::update(GetTickCount());
            if (linkprobe::installedCount()<linkprobe::siteCount)
                InterlockedCompareExchange(&g_ctrl->state,SETUP_LINK_PARTIAL,SETUP_LINK_PROBE);
        }
#else
        ReadSelection();
#endif
        RefreshPanel(g_panelVisible!=0);
        MsgWaitForMultipleObjects(0,nullptr,FALSE,waitMs,QS_ALLINPUT);
    }
    return 0;
}

// -------------------------------------------------------------------- DllMain
static void OpenLog(HMODULE self) {
    std::wstring path;
    wchar_t launcherDir[MAX_PATH] = {0};
    if (ReadRuntimeDirectory(launcherDir, MAX_PATH)) {
        path = launcherDir;
        path += L"adjutant.log";
    } else {
        wchar_t module[MAX_PATH] = {0};
        GetModuleFileNameW(self, module, MAX_PATH);
        path = module;
        const size_t slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos) path.resize(slash + 1);
        else path.clear();
        path += L"adjutant.log";
    }
    if (path.size() < MAX_PATH)
        g_log = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_log == INVALID_HANDLE_VALUE) {
        wchar_t tmp[MAX_PATH] = {0};
        GetTempPathW(MAX_PATH, tmp);
        std::wstring fallback = tmp;
        fallback += L"ra3_adjutant.log";
        if (fallback.size() < MAX_PATH)
            g_log = CreateFileW(fallback.c_str(), FILE_APPEND_DATA,
                                FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
}

// Keep both the view and the named handle. A view alone does not let a
// new launcher open the mapping by name after the last handle closes.
static void CloseCtrlBlock() {
    if (g_ctrl) {
        UnmapViewOfFile(g_ctrl);
        g_ctrl = nullptr;
    }
    if (g_ctrlMap) {
        CloseHandle(g_ctrlMap);
        g_ctrlMap = nullptr;
    }
}

static void OpenCtrlBlock() {
    if (g_ctrlMap) return;
    HANDLE hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                     0, sizeof(CtrlBlock), kCtrlName);
    const DWORD err = GetLastError();
    if (!hMap) {
        Log("control: create failed, error=%lu", err);
        return;
    }
    if (err == ERROR_ALREADY_EXISTS) {
        Log("control: channel already in use; leaving its owner unchanged");
        CloseHandle(hMap);
        return;
    }
    g_ctrlMap = hMap;
    g_ctrl = static_cast<CtrlBlock*>(MapViewOfFile(
        g_ctrlMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CtrlBlock)));
    if (!g_ctrl) {
        Log("control: map failed, error=%lu", GetLastError());
        CloseCtrlBlock();
        return;
    }
    ZeroMemory(g_ctrl, sizeof(*g_ctrl));
    g_ctrl->nextMode = MODE_FULL;
    g_ctrl->nextEnabled = 1;
    g_ctrl->nextDifficulty = DIFF_HARD;
    g_ctrl->process = (LONG)GetCurrentProcessId();
    g_ctrl->version = STATUS_VERSION;
    InterlockedExchange(&g_ctrl->magic, CTRL_MAGIC);
    Log("control: online, version=%ld pid=%ld", g_ctrl->version, g_ctrl->process);
}

// SetWindowsHookEx injection support.
static bool IsGameProcess() {
    char p[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    for (char* q = p; *q; ++q)
        if (*q >= 'A' && *q <= 'Z') *q += 32;
    const char *leaf=strrchr(p,'\\');
    return std::strcmp(leaf ? leaf+1 : p,"ra3_1.12.game")==0;
}

extern "C" __declspec(dllexport) LRESULT CALLBACK AdjHookProc(int code, WPARAM wp, LPARAM lp) {
    static bool once = false;
    if (!once) {
        once = true;
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)&AdjHookProc, &hm) && hm) {
            char p[MAX_PATH] = {0};
            if (GetModuleFileNameA(hm, p, MAX_PATH)) LoadLibraryA(p);
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (!IsGameProcess()) return TRUE;   // loaded only for the hook export
        OpenLog(hModule);
        Log("");
        Log("================================================");
        Log("RA3 Adjutant v" ADJUTANT_VERSION " (%s) loaded  (build %s %s)",
            ra3build::tag, __DATE__, __TIME__);
        Log("  control via adjutant_launcher.exe (shared memory)");
        Log("================================================");
        OpenCtrlBlock();
        if (g_ctrl) {
            InterlockedExchange(&g_ctrl->build, ra3build::retail ? BUILD_RETAIL : BUILD_STEAM);
            const auto edition=corona::detect(GetCommandLineW());
            if (edition==corona::Edition::Unsupported) {
                Log("compat: phase=menu env=unsupported reason=mod");
                InterlockedExchange(&g_ctrl->issue,corona::UnsupportedMod);
                InterlockedExchange(&g_ctrl->installed,-1);
                return TRUE;
            }
            g_corona=edition==corona::Edition::Corona;
            orders::coronaMode=g_corona;
            InterlockedExchange(&g_ctrl->env, g_corona ? ENV_CORONA : ENV_STOCK);
            if (g_corona) {
                Log("compat: phase=menu env=corona-3.259");
                const bool supported=sel::supported(hotkeys::readGame);
                const auto provider=corona::provider(hotkeys::readGame,orders::dispatch,corona::owner);
                Log("compat: phase=menu dispatcher=%s",corona::providerName(provider));
                const auto issue=orders::checkIsolation(hotkeys::readGame);
                Log("compat: phase=menu reason=%s production=%d tactics=%d handoff=%d",
                    corona::name(issue), int(orders::productionBuild(hotkeys::readGame)),
                    int(orders::tacticalBuild(hotkeys::readGame)),
                    int(handoff::nativeBuild(hotkeys::readGame)));
                InterlockedExchange(&g_ctrl->issue,issue);
                if (!supported) Log("setup: unsupported game build");
                InterlockedExchange(&g_ctrl->installed, supported && InstallTeamSetupHook() ? 1 : -1);
            } else {
                Log("compat: phase=menu env=stock-1.12");
                const bool supported=sel::supported(hotkeys::readGame);
                const auto issue=orders::checkIsolation(hotkeys::readGame,orders::dispatch,
                    orders::playerFill,corona::owner,true);
                Log("compat: phase=menu reason=%s production=%d tactics=%d handoff=%d",
                    corona::name(issue), int(orders::productionBuild(hotkeys::readGame)),
                    int(orders::tacticalBuild(hotkeys::readGame)),
                    int(handoff::nativeBuild(hotkeys::readGame)));
                InterlockedExchange(&g_ctrl->issue,issue);
                if (!supported) Log("setup: unsupported game build");
                InterlockedExchange(&g_ctrl->installed, supported && InstallTeamSetupHook() ? 1 : -1);
            }
        }
#ifdef RA3_LINK_PROBE
        if (g_ctrl && g_ctrl->env) {
            Log("link-probe: armed env=%ld; hooks install at match start", g_ctrl->env);
            linkprobe::preflight();
        }
#endif
        HANDLE th = CreateThread(nullptr, 0, PanelThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    } else if (reason == DLL_PROCESS_DETACH) {
        CloseCtrlBlock();
        if (g_log != INVALID_HANDLE_VALUE) {
            CloseHandle(g_log);
            g_log = INVALID_HANDLE_VALUE;
        }
    }
    return TRUE;
}
