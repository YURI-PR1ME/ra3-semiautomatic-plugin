// Alpha-1b keeps its fixed setup. Beta2 waits for dispatched slot settings
// and a matching confirmation from every participant before creating any AI.
// Merge1 consumes the room table before TeamSetup, at the Beta3 creation point.
#include "control.h"
#if defined(RA3_ONLINE_PRESET) || defined(RA3_ONLINE_MERGE)
#define RA3_PRETEAM 1
#endif
#include "selection.h"
#include "version.h"
#include "orders.h"
#include "orders_build.h"
#if defined(RA3_ONLINE_RECEIVER) || defined(RA3_ONLINE_MERGE)
#include "online_room_sync.h"
#endif
#include "online_beta.h"
#ifdef RA3_ONLINE_MERGE
#include "online_tactics.h"
namespace orders {
#include "tactics_native.h"
static volatile LONG taskClick=0, taskView=0, taskPending=0, taskError=0;
}
static volatile LONG g_cancelAim=0;
static sel::U g_clickSerial=0, g_pendingAt=0;
static void publishTactics();
#endif
#ifdef RA3_ONLINE_BETA
#include "online_sync.h"
#ifdef RA3_PRETEAM
#include "online_preset.h"
#ifdef RA3_ONLINE_TIMING
#include "online_timing.h"
#endif
#endif
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

using U = sel::U;

// ------------------------------------------------------------------ logging
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CtrlBlock* g_ctrl = nullptr;
static HANDLE g_ctrlMap = nullptr;
static SRWLOCK g_logLock = SRWLOCK_INIT;
static bool g_corona = false;
static volatile LONG g_inTeamHook = 0;
static volatile LONG g_ready = 0;

static void Log(const char* fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    size_t n = std::strlen(buf);
    if (n > sizeof buf - 3) n = sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';
    AcquireSRWLockExclusive(&g_logLock);
    DWORD written = 0;
    WriteFile(g_log, buf, DWORD(n), &written, nullptr);
    ReleaseSRWLockExclusive(&g_logLock);
}

// ------------------------------------------------------- safe memory access
static bool SafeRead(const void* addr, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), addr, out, size, &got) &&
           got == size;
}
template<class T>
static bool SafeRead(const void* addr, T* out) {
    return SafeRead(addr, out, sizeof(T));
}
static bool SafeWrite(U addr, const void* data, size_t size) {
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(),
                              reinterpret_cast<void*>(uintptr_t(addr)),
                              data, size, &written) && written == size;
}
static bool readGame(U addr, void* out, size_t size) {
    return SafeRead(reinterpret_cast<const void*>(uintptr_t(addr)), out, size);
}
template<class T>
static bool wordGame(U addr, T* out) {
    return readGame(addr, out, sizeof(T));
}

static bool readGameFrame(U& frame) {
    U logic = 0;
    return wordGame(ra3build::gameLogic, &logic) && sel::valid(logic) &&
           wordGame(logic + 0x50, &frame);
}
static U gameFrame() {
    U frame=0;
    return readGameFrame(frame) ? frame : 0;
}

static U localPlayerObject() {
    U list = 0, local = 0;
    if (!wordGame(ra3build::players, &list) || !sel::valid(list) ||
        !wordGame(list + 0x28, &local)) return 0;
    return sel::valid(local) ? local : 0;
}

static U playerAt(U index) {
    if (index < 2 || index >= 20) return 0;
    U list = 0, player = 0, got = 0;
    if (!wordGame(ra3build::players, &list) || !sel::valid(list) ||
        !wordGame(list + 0x30 + 4 * index, &player) ||
        !sel::valid(player) ||
        !wordGame(player + 0x20, &got) || got != index) return 0;
    return player;
}

static bool foregroundGame() {
    HWND active = GetForegroundWindow();
    DWORD pid = 0;
    return active && GetWindowThreadProcessId(active, &pid) &&
           pid == GetCurrentProcessId();
}
static bool pressed(int code) {
    return (GetAsyncKeyState(code) & 0x8000) != 0;
}

// ---------------------------------------------------------------- live state
static constexpr U kMaxSlots = 20;
#ifdef RA3_ONLINE_MERGE
static_assert(kMaxSlots==merge1::limit);
static merge1::Table g_bound{};
static std::atomic<const char*> g_skipReason{nullptr};
#endif
static constexpr LONG kDifficulty = DIFF_HARD;
#ifdef RA3_ONLINE_BETA
#ifndef RA3_PRETEAM
using Exchange=online::ConfigExchange;
static_assert(kMaxSlots==Exchange::limit);
static Exchange g_sync{};
static U g_players[kMaxSlots]{};
static void tickExchange(U frame);
#elif defined(RA3_ONLINE_TIMING)
static U g_players[kMaxSlots]{};
static timing::Schedule g_timing{};
static bool g_firstTick=false;
static timing::Observation g_initial[kMaxSlots]{};
static timing::Names g_referenceNames{};
static bool rosterCurrent();
static void createPlayers(const U* targets);
#endif
static std::atomic<U> g_uiCode[kMaxSlots]{};
static U g_pauseRequestedAt=0;
#endif
static constexpr U kPendingMax = 4;
static constexpr U kAiLogLimit = 256;
static constexpr U kFillLogLimit = 256;
static constexpr U kBornLogLimit = 128;
static constexpr U kTransferLogLimit = 256;

struct BornPending { U id = 0, object = 0, tries = 0; };
struct Slot {
    bool active = false, selected = false;
#ifdef RA3_PRETEAM
    preset::Status teamStatus=preset::Status::Unchecked;
#endif
#ifdef RA3_ONLINE_MERGE
    onlineTask::State task{};
#endif
    online::Match match{};
    bool paused = false;
    handoff::Control control{};
    handoff::Delegated delegated{};
    const handoff::List& records() const {
        if (selected) return delegated;
        return control;
    }
    orders::Selection selection{};
    BornPending born[sel::limit]{};
    U bornCount = 0;
#ifdef RA3_ONLINE_BETA
    // Cumulative diagnostics continue beyond the per-line trace cap.
    U aiCount=0, fillCount=0, audit=0;
    void record(U word) { audit=audit*16777619u+word; }
#endif
    U aiLog = 0;
    U fillLog = 0;
    U bornLog = 0;
    U bornMiss = 0;
    U transferLog = 0;
};
static Slot g_slots[kMaxSlots];
static U g_slotCount = 0;
static U g_localIndex = 0, g_localPlayer = 0;
static U g_matchSerial = 0;
static DWORD g_gameThread = 0;
static U g_aiForward = ra3build::dispatch;
static void* g_inFlightMsg = nullptr;
static Slot* g_inFlightSlot = nullptr;

struct PendingInput {
    U group = 0;
    U count = 0;
    U ids[sel::limit]{};
};
static PendingInput g_pending[kPendingMax];
static U g_pendingCount = 0;
static SRWLOCK g_pendingLock = SRWLOCK_INIT;
static handoff::Keys g_keysZ{}, g_keysX{};
static UINT_PTR g_timer = 0;
static DWORD g_timerThread = 0;
static U g_lastTickFrame = 0;
static U g_fogNextFrame = 0;
static volatile LONG g_birthCalls = 0, g_birthAssigned = 0;
static volatile LONG g_birthProbe = 0, g_bornCtx = 0;
static volatile LONG g_lastBirthThread = 0;

// Panel snapshots. The game thread writes only these atomics; the panel
// thread never dereferences a game object.
static std::atomic<int> g_uiReady{0}, g_uiSlots{0}, g_uiLocal{0};
static std::atomic<int> g_uiPaused{0}, g_uiUnits{0}, g_uiBuildings{0};
static std::atomic<U> g_uiMask{0}, g_uiEvents{0}, g_uiLastSlot{0};
static std::atomic<U> g_uiLastGroup{0}, g_uiLastFrame{0};

static const wchar_t* eventName(U group) {
#ifdef RA3_ONLINE_MERGE
    if (group>=256 && group<=261) {
        static const wchar_t* names[]={L"取消选点",L"计划进攻",L"立刻进攻",L"打击目标",L"驻守地点",L"自主指挥"};
        return names[group-256];
    }
#endif
#ifdef RA3_ONLINE_BETA
    const U slot=g_uiLastSlot.load();
    if (slot<kMaxSlots && (g_uiCode[slot].load()/10)%10==1 &&
        group==online::groupReleaseAll) return L"全部收回";
#endif
    switch (group) {
        case online::groupReserve: return L"收回所选";
        case online::groupRelease: return L"托管所选";
        case online::groupReleaseAll: return L"全部交还";
        case online::groupPause: return L"暂停/恢复";
        default: return L"未知";
    }
}

static void publishLocal() {
    int units = 0, buildings = 0, paused = 0;
    U mask = 0;
    for (U i = 2; i < kMaxSlots; ++i) {
        if (g_slots[i].active) mask |= (1u << i);
    }
    if (g_localIndex >= 2 && g_localIndex < kMaxSlots &&
        g_slots[g_localIndex].active) {
        const Slot &s = g_slots[g_localIndex];
        const U b = s.records().buildings();
        units = int(s.records().count - b);
        buildings = int(b);
        paused = s.paused ? 1 : 0;
    }
    g_uiReady.store(g_ready ? 1 : 0);
    g_uiSlots.store(int(g_slotCount));
    g_uiLocal.store(int(g_localIndex));
    g_uiPaused.store(paused);
    g_uiUnits.store(units);
    g_uiBuildings.store(buildings);
#ifdef RA3_ONLINE_MERGE
    g_uiMask.store(g_bound.mask);
#else
    g_uiMask.store(mask);
#endif
    if (g_ctrl && g_localIndex >= 2 && g_localIndex < kMaxSlots &&
        g_slots[g_localIndex].active) {
        const Slot &s = g_slots[g_localIndex];
        InterlockedExchange(&g_ctrl->player, LONG(s.match.player));
        InterlockedExchange(&g_ctrl->ai, LONG(s.match.ai));
        InterlockedExchange(&g_ctrl->mgr, LONG(s.match.manager));
        InterlockedExchange(&g_ctrl->aiPaused, s.paused ? 1 : 0);
    }
}

static void clearPanelSnapshot() {
    g_uiReady.store(0);
    g_uiSlots.store(0);
    g_uiLocal.store(0);
    g_uiPaused.store(0);
    g_uiUnits.store(0);
    g_uiBuildings.store(0);
    g_uiMask.store(0);
    g_uiEvents.store(0);
    g_uiLastSlot.store(0);
    g_uiLastGroup.store(0);
    g_uiLastFrame.store(0);
}

static void resetMatchState() {
    InterlockedExchange(&g_ready,0);
#ifdef RA3_ONLINE_MERGE
    g_bound={}; g_skipReason.store(nullptr);
    InterlockedExchange(&orders::taskView,0);
    InterlockedExchange(&orders::taskClick,0);
    InterlockedExchange(&orders::taskPending,0);
    InterlockedExchange(&orders::taskError,0);
    InterlockedExchange(&g_cancelAim,0);
    g_clickSerial=g_pendingAt=0;
#endif
#ifdef RA3_ONLINE_BETA
#ifndef RA3_PRETEAM
    g_sync={};
    for (auto &player:g_players) player=0;
#elif defined(RA3_ONLINE_TIMING)
    g_timing={};
    g_firstTick=false;
    for (auto &player:g_players) player=0;
    for (auto &p:g_initial) p={};
    if (g_ctrl) InterlockedExchange(&g_ctrl->timingCurrent,-1);
#endif
    for (auto &code:g_uiCode) code.store(0);
    g_pauseRequestedAt=0;
    if (g_ctrl) {
        InterlockedExchange(&g_ctrl->state,SETUP_NONE);
        InterlockedExchange(&g_ctrl->player,0);
        InterlockedExchange(&g_ctrl->ai,0);
        InterlockedExchange(&g_ctrl->mgr,0);
        InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,CMD_PAUSE_AI);
        InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,CMD_RESUME_AI);
    }
#endif
    const DWORD self = GetCurrentThreadId();
    if (g_timer && g_timerThread == self) KillTimer(nullptr, g_timer);
    g_timer = 0;
    g_timerThread = 0;
    {
        AcquireSRWLockExclusive(&g_pendingLock);
        g_pendingCount = 0;
        ReleaseSRWLockExclusive(&g_pendingLock);
    }
    g_keysZ = handoff::Keys{};
    g_keysX = handoff::Keys{};
    for (U i = 0; i < kMaxSlots; ++i) g_slots[i] = Slot{};
    g_slotCount = 0;
    g_localIndex = 0;
    g_localPlayer = 0;
    g_matchSerial = 0;
    g_gameThread = 0;
    g_lastTickFrame = 0;
    g_fogNextFrame = 0;
    InterlockedExchange(&g_birthCalls, 0);
    InterlockedExchange(&g_birthAssigned, 0);
    InterlockedExchange(&g_birthProbe, 0);
    InterlockedExchange(&g_bornCtx, 0);
    InterlockedExchange(&g_lastBirthThread, 0);
    g_inFlightMsg = nullptr;
    g_inFlightSlot = nullptr;
    InterlockedExchange(&g_ready, 0);
    clearPanelSnapshot();
    if (g_ctrl) {
        InterlockedExchange(&g_ctrl->aiPaused, 0);
        InterlockedExchange(&g_ctrl->queue, 0);
    }
}

// ------------------------------------------------------------------- panel
#if defined(RA3_ONLINE_RECEIVER) || defined(RA3_ONLINE_MERGE)
static const int PANEL_W = roomsync::kPanelWidth;
static const int PANEL_H = roomsync::kPanelHeight;
#else
static const int PANEL_W = 620, PANEL_H = 252;
#endif
static volatile LONG g_panelVisible = 1;
static HWND g_panel = nullptr;
#ifdef RA3_ONLINE_MERGE
static HWND g_buttons=nullptr;
#include "tactics_panel.h"
#include "tactics_buttons.h"
#endif

static void panelText(HDC dc, int x, int y, const wchar_t* s, COLORREF color) {
#ifdef RA3_ONLINE_MERGE
    // Reserve the first row after the heading for the bar and its hint.
    if (y>=37 && y<125) y+=68;
    else if (y>=125) y+=58;
#endif
    RECT box{x, y, PANEL_W - 10, y + 22};
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &box, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                               DT_NOPREFIX | DT_END_ELLIPSIS);
}

static void drawPanel(HDC dc) {
#ifdef RA3_ONLINE_MERGE
    if (roomsync::ShowRoom()) {
        roomsync::DrawPanel(dc,PANEL_W,PANEL_H);
        return;
    }
#endif
#ifdef RA3_ONLINE_RECEIVER
    roomsync::DrawPanel(dc, PANEL_W, PANEL_H);
    return;
#endif
    RECT rc{0, 0, PANEL_W, PANEL_H};
    HBRUSH bg = CreateSolidBrush(RGB(13, 23, 34));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    HBRUSH trim = CreateSolidBrush(RGB(57, 92, 121));
    FrameRect(dc, &rc, trim);
    DeleteObject(trim);
    SetBkMode(dc, TRANSPARENT);
    HFONT font = CreateFontW(-15, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    wchar_t line[512]{};
    wchar_t slots[128]{};
    size_t used = 0;
    const U mask = g_uiMask.load();
    for (U i = 2; i < kMaxSlots && used + 10 < 128; ++i) {
        if (!(mask & (1u << i))) continue;
#ifdef RA3_ONLINE_BETA
        const int n = swprintf(slots + used, 128 - used, L"%ls%u=%03u",
                               used ? L"  " : L"", i,g_uiCode[i].load());
#else
        const int n = swprintf(slots + used, 128 - used, L"%ls%u",
                               used ? L"," : L"", i);
#endif
        if (n < 0 || size_t(n) >= 128 - used) break;
        used += size_t(n);
    }
#ifdef RA3_ONLINE_BETA
    const bool live=g_uiReady.load()!=0;
    const LONG state=g_ctrl ? g_ctrl->state : SETUP_NONE;
    const auto next=g_ctrl ? NextSettings(*g_ctrl) : OnlineSettings{1,MODE_FULL,DIFF_HARD};
    const bool localOff=state==SETUP_DISABLED;
    const LONG mode=live && g_ctrl ? g_ctrl->curMode : next.mode;
    const LONG difficulty=live && g_ctrl ? g_ctrl->curDifficulty : next.difficulty;
    const bool limited=mode==MODE_SELECTED;
#if defined(RA3_PRETEAM) && !defined(RA3_ONLINE_MERGE)
    if (!live)
        swprintf(line,512,L"%ls  /  联机副官 " ADJUTANT_VERSION_WIDE L"   双人预设",
                 g_corona?L"日冕":ra3build::label);
    else
#endif
        swprintf(line,512,L"%ls  /  联机副官 " ADJUTANT_VERSION_WIDE L"     %ls · %ls",
                 g_corona?L"日冕":ra3build::label,ModeName(mode),DifficultyName(difficulty));
    panelText(dc,12,8,line,RGB(136,206,255));
    const wchar_t* phase=
#ifdef RA3_ONLINE_MERGE
        state==SETUP_MERGE_SKIPPED ? L"配置校验未通过，本局跳过" :
#endif
#ifdef RA3_ONLINE_TIMING
        state==SETUP_TIMING_WAIT ? L"等待目标帧" :
        state==SETUP_TIMING_SKIPPED ? L"时机测试无效，请查看日志" :
#endif
#ifdef RA3_PRETEAM
        state==SETUP_PRESET_SKIPPED ? L"需要参战真人槽位 2 和 3，本局跳过" :
        state==SETUP_CHECK_TEAMS ? L"正在检查队伍" :
        state==SETUP_TEAMS_MISSING ? L"队伍未就绪，请保留日志" :
#endif
        state==SETUP_SYNC ? L"正在同步各槽设置" :
        state==SETUP_SYNC_FAILED ? L"配置未对齐，本局跳过" :
        localOff ? L"本槽停用" : live ? L"对局就绪" :
        state==SETUP_FAILED || state==SETUP_ISOLATION_FAILED ? L"启动失败，请检查日志" :
        state==SETUP_STARTED ? L"正在创建" : L"等待开局";
    if (live || (localOff && mask)) swprintf(line,512,L"%ls    本机槽位 %d    副官槽位 [%ls]",phase,g_uiLocal.load(),slots);
#ifdef RA3_PRETEAM
    else swprintf(line,512,L"%ls",phase);
#else
    else swprintf(line,512,L"%ls    下局 %ls    本槽码 %03u",phase,next.enabled?L"启用":L"停用",next.code());
#endif
    panelText(dc,12,37,line,live && state==SETUP_READY?RGB(138,235,183):RGB(255,209,129));
    swprintf(line,512,L"%ls    单位 %d    建筑 %d       本槽 AI  %ls",
        limited?L"已托管":L"已收回",g_uiUnits.load(),g_uiBuildings.load(),
        (!live || localOff || state!=SETUP_READY)?L"未就绪":g_ctrl->queue?L"等待分发":g_uiPaused.load()?L"已暂停":L"运行中");
    panelText(dc,12,63,line,RGB(214,226,240));
#else
    swprintf(line, 512, L"%ls  /  联机副官 " ADJUTANT_VERSION_WIDE
             L"    固定：全局托管 / 困难",
             g_corona ? L"日冕" : ra3build::label);
    panelText(dc, 12, 8, line, RGB(136, 206, 255));
    swprintf(line, 512, L"%ls   本机槽位 %d   副官槽位 [%ls]",
             g_uiReady.load() ? L"对局就绪" : L"等待开局",
             g_uiLocal.load(), slots);
    panelText(dc, 12, 37, line, g_uiReady.load() ? RGB(138, 235, 183)
                                                 : RGB(255, 209, 129));
    swprintf(line, 512, L"本机控制：单位 %d   建筑 %d   AI：%ls",
             g_uiUnits.load(), g_uiBuildings.load(),
             g_uiPaused.load() ? L"已暂停" : L"运行中");
    panelText(dc, 12, 63, line, RGB(163, 182, 204));
#endif
    if (g_uiEvents.load()) {
        swprintf(line, 512, L"最近事件：槽位 %u   %ls   帧 %u",
                 g_uiLastSlot.load(), eventName(g_uiLastGroup.load()),
                 g_uiLastFrame.load());
    } else {
        swprintf(line, 512, L"最近事件：无");
    }
    panelText(dc, 12, 89, line, RGB(163, 182, 204));
#ifdef RA3_ONLINE_BETA
    panelText(dc,12,125,limited?
        L"Z+S 托管所选     Z+A 收回所选     X+S 全部收回     X+A 暂停或恢复":
        L"Z+S 交还所选     Z+A 收回所选     X+S 全部交还     X+A 暂停或恢复",
        RGB(193,214,235));
    panelText(dc,12,151,limited?
        L"只托管名单内的单位和生产建筑。建筑生产的新单位自动交给副官。":
        L"默认由副官控制。手控生产建筑产出的单位会自动交给玩家。",RGB(163,182,204));
#if defined(RA3_ONLINE_MERGE)
    if (const char* why=g_skipReason.load()) {
        swprintf(line,512,L"未创建    %hs    请全员退出房间并重新确认设置",why);
    } else {
        swprintf(line,512,L"建队前按昵称匹配      下局设置码 %03u      房间内自动同步",next.code());
    }
#elif defined(RA3_PRETEAM)
#ifdef RA3_ONLINE_TIMING
    wchar_t activeTime[32]{},nextTime[32]{};
    timing::describe(g_ctrl ? g_ctrl->timingCurrent : -1,activeTime);
    timing::describe(g_ctrl ? timing::target(g_ctrl->timingPlan) : -1,nextTime);
    swprintf(line,512,L"创建时机    本局 %ls      下局 %ls      槽 2=102    槽 3=113",activeTime,nextTime);
#else
    swprintf(line,512,L"预设 1    槽 2 全局困难 102        预设 2    槽 3 指定残酷 113");
#endif
#else
    swprintf(line,512,L"下局 %ls · %ls · %ls    本槽码 %03u    开局自动同步",
        next.enabled?L"启用":L"停用",ModeName(next.mode),DifficultyName(next.difficulty),next.code());
#endif
    panelText(dc,12,177,line,RGB(255,209,129));
    panelText(dc,12,203,L"移交与暂停在分发帧生效。组合键仍可能触发原生停止或散开。",RGB(163,182,204));
#else
    panelText(dc, 12, 125, L"Z+A 收回所选    Z+S 托管所选    X+A 暂停/恢复    X+S 全部交还",
              RGB(193, 214, 235));
    panelText(dc, 12, 151, L"事件只在两端同一分发帧生效；所有客户端必须使用同一版本。",
              RGB(163, 182, 204));
    panelText(dc, 12, 177, L"0-9 号编队保持原游戏用途；生产归属继承已启用。",
              RGB(255, 209, 129));
    panelText(dc, 12, 203, L"Alpha-1b 暂不提供战术按钮。Z/X+A/S 的原生停止/散开副作用尚未屏蔽。",
              RGB(163, 182, 204));
#endif
#ifdef RA3_ONLINE_MERGE
    commandbar::draw(dc);
#else
    panelText(dc, 12, 229, L"日志写入启动器目录的 adjutant.log。", RGB(138, 235, 183));
#endif
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

static void paintPanel(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC window = BeginPaint(hwnd, &ps);
    HDC dc = CreateCompatibleDC(window);
    HBITMAP buffer = CreateCompatibleBitmap(window, PANEL_W, PANEL_H);
    if (dc && buffer) {
        HGDIOBJ old = SelectObject(dc, buffer);
        drawPanel(dc);
        BitBlt(window, 0, 0, PANEL_W, PANEL_H, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(buffer);
        DeleteDC(dc);
    }
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: paintPanel(hwnd); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static bool createPanelWindow() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = panelProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Ra3OnlineAdjutantPanel";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                     WS_EX_LAYERED | WS_EX_TRANSPARENT;
    g_panel = CreateWindowExW(ex, wc.lpszClassName, L"online-adjutant-panel",
                              WS_POPUP, 40, 40, PANEL_W, PANEL_H,
                              nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_panel) return false;
    if (!SetLayeredWindowAttributes(g_panel, 0, 225, LWA_ALPHA)) {
        DestroyWindow(g_panel);
        g_panel = nullptr;
        return false;
    }
#ifdef RA3_ONLINE_MERGE
    wc.lpfnWndProc=ButtonProc;
    wc.lpszClassName=L"Ra3OnlineTacticsButtons";
    wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);
    if (RegisterClassExW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS) {
        g_buttons=CreateWindowExW(ex&~WS_EX_TRANSPARENT,wc.lpszClassName,L"",WS_POPUP,
                                 40,40,PANEL_W,PANEL_H,g_panel,nullptr,wc.hInstance,nullptr);
    }
    HRGN region=commandbar::buttonRegion();
    if (!g_buttons || !region || !SetLayeredWindowAttributes(g_buttons,0,1,LWA_ALPHA) ||
        !SetWindowRgn(g_buttons,region,FALSE)) {
        if (region) DeleteObject(region);
        if (g_buttons) DestroyWindow(g_buttons);
        g_buttons=nullptr;
        Log("online: task-ui-fail seq=%u",g_matchSerial);
    }
#endif
    return true;
}

static DWORD WINAPI panelThread(LPVOID) {
    if (!createPanelWindow()) {
        Log("online: panel window setup failed error=%lu", GetLastError());
        return 0;
    }
    LONG shown = -1;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_ctrl &&
            InterlockedCompareExchange(&g_ctrl->cmd, CMD_NONE,
                                       CMD_TOGGLE_PANEL) == CMD_TOGGLE_PANEL) {
            InterlockedExchange(&g_panelVisible, g_panelVisible ? 0 : 1);
        }
        const LONG visible = g_panelVisible;
        if (visible != shown) {
            if (visible) {
                SetWindowPos(g_panel, HWND_TOPMOST, 40, 40, 0, 0,
                             SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                InvalidateRect(g_panel, nullptr, FALSE);
                UpdateWindow(g_panel);
            } else {
                ShowWindow(g_panel, SW_HIDE);
            }
            shown = visible;
        } else if (visible) {
            InvalidateRect(g_panel, nullptr, FALSE);
            UpdateWindow(g_panel);
        }
#ifdef RA3_ONLINE_MERGE
        if (g_buttons) {
            if (visible && commandbar::enabled()) {
                if (!IsWindowVisible(g_buttons))
                    SetWindowPos(g_buttons,HWND_TOPMOST,40,40,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
            } else {
                if (GetCapture()==g_buttons) ReleaseCapture();
                commandbar::down=commandbar::hover=0;
                if (IsWindowVisible(g_buttons)) ShowWindow(g_buttons,SW_HIDE);
            }
        }
#endif
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 120, QS_ALLINPUT);
    }
}

// --------------------------------------------------------- engine callbacks
using CreateAiFn = void (__attribute__((thiscall)) *)(void*, int, char, int);
using DispatchFn = void (__attribute__((thiscall)) *)(void*, void*, U);
using FillFn = void (__attribute__((thiscall)) *)(void*, void*);
using ResolveFn = void (__attribute__((thiscall)) *)(void*, void*, U);
using AddObjectFn = void (__attribute__((thiscall)) *)(void*, void*);
using ReleaseFn = void (__cdecl *)(void*);
using TransferFn = void (__attribute__((thiscall)) *)(void*, void*, int);
using MakeOrderFn = void* (__attribute__((thiscall)) *)(void*, U);
using AddArgFn = void (__attribute__((thiscall)) *)(void*, U);
// 0x7B0420 takes (producer, new unit) on the stack and ignores ECX; the
// producer's ProductionUpdate object is left in ECX at the call site. Capture
// and forward that register unchanged so the hook has the same ABI.
using BornFn = void (__attribute__((thiscall)) *)(void*, void*, void*);
using AiManagerLookupFn = U (__attribute__((thiscall)) *)(U, const U*);

// CreateAI resolves Player+0x24 through this map before allocating an
// AIPlayerManager. Do the same read-only lookup first: commentator and
// observer slots can look like human Players but have no map entry, and
// calling CreateAI on them leaves Player+0x8C set with Player+0x90 empty.
static bool aiManagerLookupReady(U& map) {
    static const unsigned char head[8] = {
        0x8b, 0x44, 0x24, 0x04, 0x56, 0x8b, 0xf1, 0x50};
    unsigned char bytes[sizeof head]{};
    U value = 0;
    if (!readGame(ra3build::aiManagerLookup, bytes, sizeof bytes) ||
        std::memcmp(bytes, head, sizeof head) != 0) return false;
    if (!wordGame(ra3build::aiManagerMap, &value) || !sel::valid(value))
        return false;
    map = value;
    return true;
}

static U aiManagerLookupPlayer(U map, U player) {
    auto fn = reinterpret_cast<AiManagerLookupFn>(
        uintptr_t(ra3build::aiManagerLookup));
    return fn(map, reinterpret_cast<const U*>(uintptr_t(player + 0x24)));
}

struct BorrowedIds {
    U reserved[2]{};
    const U* first = nullptr;
    const U* last = nullptr;
    const U* end = nullptr;
    U padding[7]{};
};
struct ResolvedObjects { U* first = nullptr; U* last = nullptr; U* end = nullptr; };
static_assert(sizeof(BorrowedIds) == 0x30, "borrowed layout");
static_assert(sizeof(ResolvedObjects) == 12, "resolved layout");

static const U g_playerFill = ra3build::playerFill;

static bool resolvedRange(const ResolvedObjects& out, U inputCount) {
    const U begin = U(uintptr_t(out.first));
    const U end = U(uintptr_t(out.last));
    const U cap = U(uintptr_t(out.end));
    return end >= begin && end <= cap && ((end - begin) & 3) == 0 &&
           (end - begin) / 4 <= inputCount &&
           (begin == end || sel::valid(begin));
}

static bool formatIds(char* out, size_t cap, const U* ids, U count) {
    if (!out || !cap) return false;
    out[0] = 0;
    size_t used = 0;
    const U shown = count < 16 ? count : 16;
    for (U i = 0; i < shown; ++i) {
        const int n = std::snprintf(out + used, cap - used, "%s%u",
                                    i ? "," : "", ids[i]);
        if (n < 0 || size_t(n) >= cap - used) return false;
        used += size_t(n);
    }
    if (shown < count) {
        const int n = std::snprintf(out + used, cap - used, ",...");
        if (n < 0 || size_t(n) >= cap - used) return false;
    }
    return true;
}

static void logControlList(const Slot& s, const char* why) {
    U ids[sel::limit];
    U n = 0;
    for (U i = 0; i < s.records().count && n < sel::limit; ++i) {
        const U id = s.records().tracked[i].id;
        if (id) ids[n++] = id;
    }
    std::sort(ids, ids + n);
    U checksum = 0, sum = 0;
    for (U i = 0; i < n; ++i) {
        checksum ^= ids[i];
        sum += ids[i];
    }
    char text[256]{};
    formatIds(text, sizeof text, ids, n);
    Log("online: control seq=%u frame=%u slot=%u why=%s paused=%d count=%u buildings=%u xor=%08X sum=%08X ids=[%s]",
        g_matchSerial, gameFrame(), s.match.index, why, s.paused ? 1 : 0,
        s.records().count, s.records().buildings(), checksum, sum, text);
}

static void transferNative(U slotIndex, U player, U object, bool give, U id,
                           U before, U target) {
    auto fn = reinterpret_cast<TransferFn>(uintptr_t(ra3build::entry));
    fn(reinterpret_cast<void*>(uintptr_t(player)),
       reinterpret_cast<void*>(uintptr_t(object)), give ? 1 : 0);
    U actual = 0;
    const bool readOk = wordGame(object + 0x414, &actual);
    Slot &s = g_slots[slotIndex];
    if (s.transferLog < kTransferLogLimit) {
        ++s.transferLog;
        Log("online: transfer seq=%u frame=%u slot=%u id=%u give=%d before=%08X target=%08X actual=%08X ok=%d",
            g_matchSerial, gameFrame(), slotIndex, id, give ? 1 : 0,
            before, target, actual, readOk && actual == target ? 1 : 0);
    }
}

static U resolveSelection(const U* ids, U count, U player, handoff::Box& box) {
    box = {};
    box.local = player;
    if (!count || count > sel::limit) return 0;
    orders::Ids wanted{};
    for (U i = 0; i < count; ++i)
        if (!ids[i] || !wanted.add(ids[i])) return 0;
    BorrowedIds view{};
    view.first = ids;
    view.last = ids + count;
    view.end = ids + count;
    ResolvedObjects out{};
    auto resolve = reinterpret_cast<ResolveFn>(uintptr_t(ra3build::resolve));
    resolve(&view, &out, 0);
    auto release = reinterpret_cast<ReleaseFn>(uintptr_t(ra3build::release));
    if (!resolvedRange(out, count)) {
        if (out.first) release(out.first);
        return 0;
    }
    U n = 0;
    for (U* it = out.first; it && it != out.last && n < sel::limit; ++it) {
        const U o = *it;
        if (!sel::valid(o)) continue;
        U vt = 0, id = 0, owner = 0, team = 0, drawable = 0, object = 0;
        if (!wordGame(o, &vt) || vt != handoff::objectVt ||
            !wordGame(o + 0xdc, &id) || !wanted.contains(id) ||
            !wordGame(o + 0x418, &owner) || owner != player ||
            !wordGame(o + 0x414, &team) ||
            !wordGame(o + 0xf4, &drawable) || !sel::valid(drawable) ||
            !wordGame(drawable + 0x138, &object) || object != o) continue;
        auto &x = box.rows[n++];
        x.drawable = drawable;
        x.object = o;
        x.id = id;
        x.team = team;
        x.owner = owner;
        x.vtable = vt;
        x.back = drawable;
        x.marked = 1;
    }
    if (out.first) release(out.first);
    box.count = n;
    return n;
}

static void cancelBorn(Slot& s, U id) {
    for (U i = 0; i < s.bornCount;) {
        if (s.born[i].id == id) s.born[i] = s.born[--s.bornCount];
        else ++i;
    }
}

static void cancelBornIds(Slot& s, const U* ids, U count, const handoff::Box* box = nullptr) {
    if (box) {
        for (U i = 0; i < box->count; ++i) cancelBorn(s, box->rows[i].id);
    } else {
        for (U i = 0; i < count; ++i) cancelBorn(s, ids[i]);
    }
}

static void pruneBornToControlList(Slot& s) {
    for (U i = 0; i < s.bornCount;) {
        const BornPending& b = s.born[i];
        if (!s.records().has({b.id, b.object})) {
            s.born[i] = s.born[--s.bornCount];
        } else {
            ++i;
        }
    }
}

#ifdef RA3_PRETEAM
static void publishControlState(LONG state);
#ifdef RA3_ONLINE_TIMING
static void logTimingPlayer(const char* stage,U frame,U index,U player) {
    const auto o=timing::observe(readGame,player);
    auto& first=g_initial[index];
    if (!std::strcmp(stage,"pre-team")) first=o;
    const bool comparable=first.nameRead && first.name && o.nameRead && o.name;
    const auto match=g_referenceNames.identify(readGame,o.nameRead?o.name:0);
    Log("online: timing-player seq=%u stage=%s frame=%u slot=%u indexOk=%d nameField=%s sameField=%s automatic=%s nameMatch=%s prefixBytes=%d",
        g_matchSerial,stage,frame,index,int(o.indexRead && o.index==index),
        !o.nameRead?"unreadable":o.name?"present":"empty",
        !comparable?"unknown":first.name==o.name?"yes":"no",o.automatic,match.label,match.prefix);
}
#endif
static void checkPresetTeams(U frame) {
    bool ok=true;
#ifdef RA3_ONLINE_MERGE
    const U stop=kMaxSlots;
#else
    const U stop=4;
#endif
    for (U i=2;i<stop;++i) {
        Slot &slot=g_slots[i];
#ifdef RA3_ONLINE_MERGE
        if (!slot.active) continue;
#endif
        const auto health=preset::check(readGame,slot.match);
#ifdef RA3_ONLINE_TIMING
        if (frame==g_timing.goal+30)
            logTimingPlayer("check",frame,i,slot.match.player);
        if (health!=slot.teamStatus || g_timing.sample(frame))
#else
        if (health!=slot.teamStatus || frame==30 || frame%300==0)
#endif
            Log("online: team-check seq=%u frame=%u slot=%u status=%s",
                g_matchSerial,frame,i,preset::reason(health));
        slot.teamStatus=health;
        if (health!=preset::Status::Ready) ok=false;
    }
    // This reports status only. Do not delay the AI filter or change any team.
#ifdef RA3_ONLINE_TIMING
    const U deadline=g_timing.goal+30;
#else
    const U deadline=30;
#endif
    const LONG state=ok ? (g_slots[g_localIndex].active ? SETUP_READY : SETUP_DISABLED) :
        (frame<deadline ? SETUP_CHECK_TEAMS : SETUP_TEAMS_MISSING);
    if (g_ctrl && g_ctrl->state!=state) publishControlState(state);
}
#endif

static void applyEvent(Slot& s, U group, const U* ids, U count, U frame) {
#ifdef RA3_PRETEAM
    if (frame) checkPresetTeams(frame);
#endif
    const char* action = s.selected && group==online::groupReserve ? "recall" :
                         s.selected && group==online::groupRelease ? "delegate" :
                         s.selected && group==online::groupReleaseAll ? "recall-all" :
                         group == online::groupReserve ? "reserve" :
                         group == online::groupRelease ? "release" :
                         group == online::groupReleaseAll ? "release-all" : "pause";
    Log("online: event seq=%u frame=%u slot=%u group=%u action=%s idCount=%u",
        g_matchSerial, frame, s.match.index, group, action, count);
    g_uiEvents.fetch_add(1);
    g_uiLastSlot.store(s.match.index);
    g_uiLastGroup.store(group);
    g_uiLastFrame.store(frame);
    if (!online::current(readGame, s.match)) {
        Log("online: event-expired seq=%u slot=%u", g_matchSerial, s.match.index);
        return;
    }
    if (group == online::groupPause) {
        s.paused = !s.paused;
#ifdef RA3_ONLINE_MERGE
        s.task.pause(s.paused,frame,[&](handoff::Ref r){return onlineTask::member(readGame,s,r);});
        if (s.match.index==g_localIndex) {
            InterlockedExchange(&orders::taskClick,0);
            InterlockedExchange(&g_cancelAim,0);
        }
        publishTactics();
#endif
#ifdef RA3_ONLINE_BETA
        if (s.match.index==g_localIndex) {
            g_pauseRequestedAt=0;
            InterlockedExchange(&g_ctrl->aiPaused,s.paused?1:0);
            InterlockedExchange(&g_ctrl->queue,0);
        }
#endif
        s.selection.clear();
        Log("online: apply seq=%u slot=%u paused=%d", g_matchSerial,
            s.match.index, s.paused ? 1 : 0);
        publishLocal();
        logControlList(s, "pause");
        return;
    }
    auto invoke = [&](U player, U object, bool give, U id, U before, U target) {
        transferNative(s.match.index, player, object, give, id, before, target);
    };
    handoff::Result result{};
    if (s.selected && group==online::groupReleaseAll) {
        result=online::recallAll(readGame,s.match,s.delegated,invoke);
        pruneBornToControlList(s);
    } else if (group == online::groupReleaseAll) {
        handoff::Box box{};
        if (!online::boxFromList(readGame, s.match, s.control, box)) {
            Log("online: apply seq=%u slot=%u action=release-all empty", g_matchSerial,
                s.match.index);
            return;
        }
        cancelBornIds(s, nullptr, 0, &box);
        result = online::apply(readGame, s.match, box, handoff::Action::Give,
                               s.control, invoke);
        pruneBornToControlList(s);
    } else if (group == online::groupReserve || group == online::groupRelease) {
        if (!count) {
            Log("online: apply seq=%u slot=%u action=%s empty",
                g_matchSerial, s.match.index, action);
            return;
        }
        handoff::Box box{};
        if (!resolveSelection(ids, count, s.match.player, box)) {
            Log("online: apply seq=%u slot=%u action=%s unresolved",
                g_matchSerial, s.match.index, action);
            return;
        }
        const auto op=group==online::groupReserve ? handoff::Action::Take : handoff::Action::Give;
        result=s.selected
            ? online::selectedApply(readGame,s.match,box,op,s.delegated,invoke)
            : online::apply(readGame,s.match,box,op,s.control,invoke);
        // A repeated grant must not cancel a newborn's pending transfer.
        if (!s.selected || op==handoff::Action::Take) cancelBornIds(s,nullptr,0,&box);
        pruneBornToControlList(s);
    }
#ifdef RA3_ONLINE_MERGE
    s.task.prune([&](handoff::Ref r){return onlineTask::member(readGame,s,r);});
    publishTactics();
#endif
    Log("online: apply seq=%u slot=%u action=%s changed=%u skipped=%u failed=%u expired=%d",
        g_matchSerial, s.match.index, action, result.changed, result.skipped,
        result.failed, result.expired ? 1 : 0);
    publishLocal();
    logControlList(s, action);
}

// ------------------------------------------------------------ input events
static bool enqueuePending(U group, const U* ids, U count) {
    bool dropped = false;
    AcquireSRWLockExclusive(&g_pendingLock);
    if (g_pendingCount < kPendingMax) {
        PendingInput& p = g_pending[g_pendingCount++];
        p.group = group;
        p.count = count;
        if (count) std::memcpy(p.ids, ids, count * sizeof(U));
    } else {
        dropped = true;
    }
    ReleaseSRWLockExclusive(&g_pendingLock);
    if (dropped)
        Log("online: input-drop seq=%u slot=%u group=%u", g_matchSerial,
            g_localIndex, group);
    return !dropped;
}

static bool localSlotCurrent() {
    return g_ready && g_localIndex >= 2 && g_localIndex < kMaxSlots &&
           g_slots[g_localIndex].active &&
           online::current(readGame, g_slots[g_localIndex].match);
}

#ifdef RA3_ONLINE_MERGE
#include "online_tactics_win32.inl"
#endif

static U activeSlotForPlayer(U player) {
    for (U i = 2; i < kMaxSlots; ++i) {
        if (g_slots[i].active && g_slots[i].match.player == player)
            return i;
    }
    return 0;
}

// Temporary alpha-1b production diagnostics. A human-produced unit has been
// reported without inheritance; these read-only lines establish whether the
// production notification fires, on which thread, and with which objects.
static void logBornSample(const char* tag, U slot, void* context,
                          void* producer, void* unit, DWORD tid,
                          const handoff::Ref* tracked) {
    U pid = 0, uid = 0, producerOwner = 0, producerTeam = 0;
    U owner = 0, team = 0, vt = 0, flags = 0;
    wordGame(U(uintptr_t(producer)) + 0xdc, &pid);
    wordGame(U(uintptr_t(producer)) + 0x418, &producerOwner);
    wordGame(U(uintptr_t(producer)) + 0x414, &producerTeam);
    wordGame(U(uintptr_t(unit)) + 0xdc, &uid);
    wordGame(U(uintptr_t(unit)) + 0x418, &owner);
    wordGame(U(uintptr_t(unit)) + 0x414, &team);
    wordGame(U(uintptr_t(unit)), &vt);
    wordGame(U(uintptr_t(unit)) + 0xcc, &flags);
    if (!slot) slot = activeSlotForPlayer(owner);
    Log("online: %s seq=%u frame=%u slot=%u tid=%lu gameThread=%lu "
        "ctx=%08X producer=%08X pid=%u producerOwner=%08X "
        "producerTeam=%08X tracked=%08X unit=%08X uid=%u owner=%08X team=%08X "
        "vt=%08X flags=%08X",
        tag, g_matchSerial, gameFrame(), slot, (unsigned long)tid,
        (unsigned long)g_gameThread, U(uintptr_t(context)),
        U(uintptr_t(producer)), pid, producerOwner, producerTeam,
        tracked ? tracked->object : 0, U(uintptr_t(unit)), uid, owner, team,
        vt, flags);
}

// Temporary alpha-1b fog diagnostic. The engine chooses the fog/visibility
// Player from Player+0x106, Player+0x123c and PlayerList+0x80 when the local
// player is an observer; with its own AI installed, +0x8c also takes the
// engine's normal per-object visibility path. Log these read-only values every
// 300 frames so a fog report can be tied to the actual engine state.
static void logFogState() {
    if (g_localIndex < 2 || g_localIndex >= kMaxSlots || !g_localPlayer) return;
    const Slot& s = g_slots[g_localIndex];
    U type = 0, ai = 0, mgr = 0, list = 0, localList = 0, view = 0, viewIndex = 0;
    U templatePtr = 0, templateVt = 0, templateFlag = 0;
    U aiVt = 0, aiVirt = 0, viewType = 0, viewAi = 0, viewMgr = 0;
    U logic = 0, logic170 = 0, logic15c = 0;
    unsigned char f106 = 0, f107 = 0, f123c = 0;
    unsigned char viewF106 = 0, viewF107 = 0, viewF123c = 0;
    wordGame(g_localPlayer + 0x2c, &type);
    wordGame(g_localPlayer + 0x8c, &ai);
    wordGame(g_localPlayer + 0x90, &mgr);
    wordGame(g_localPlayer + 0x10, &templatePtr);
    if (templatePtr) {
        wordGame(templatePtr, &templateVt);
        if (templateVt) wordGame(templateVt + 4, &templateFlag);
    }
    if (ai) {
        wordGame(ai, &aiVt);
        if (aiVt) wordGame(aiVt + 0x2c, &aiVirt);
    }
    if (wordGame(ra3build::gameLogic, &logic) && sel::valid(logic)) {
        wordGame(logic + 0x170, &logic170);
        wordGame(logic + 0x15c, &logic15c);
    }
    readGame(g_localPlayer + 0x106, &f106, 1);
    readGame(g_localPlayer + 0x107, &f107, 1);
    readGame(g_localPlayer + 0x123c, &f123c, 1);
    if (wordGame(ra3build::players, &list) && sel::valid(list)) {
        wordGame(list + 0x28, &localList);
        wordGame(list + 0x80, &view);
    }
    if (view && sel::valid(view)) {
        wordGame(view + 0x20, &viewIndex);
        wordGame(view + 0x2c, &viewType);
        wordGame(view + 0x8c, &viewAi);
        wordGame(view + 0x90, &viewMgr);
        readGame(view + 0x106, &viewF106, 1);
        readGame(view + 0x107, &viewF107, 1);
        readGame(view + 0x123c, &viewF123c, 1);
    }
    Log("online: fog seq=%u frame=%u slot=%u local=%08X type=%u ai=%08X "
        "mgr=%08X flag106=%u flag107=%u flag123c=%u list=%08X listLocal=%08X "
        "view=%08X viewIndex=%u viewType=%u viewAi=%08X viewMgr=%08X "
        "viewFlag106=%u viewFlag107=%u viewFlag123c=%u tpl=%08X tplFlag=%u "
        "aiVt=%08X aiVirt=%08X logic170=%08X logic15c=%08X births=%u born=%u "
        "birthThread=%lu",
        g_matchSerial, gameFrame(), s.match.index, g_localPlayer, type, ai, mgr,
        U(f106), U(f107), U(f123c), list, localList, view, viewIndex,
        viewType, viewAi, viewMgr, U(viewF106), U(viewF107), U(viewF123c),
        templatePtr, templateFlag, aiVt, aiVirt, logic170, logic15c,
        U(g_birthCalls), U(g_birthAssigned), (unsigned long)g_lastBirthThread);
}

static void queueSelection(U group) {
    if (!localSlotCurrent()) return;
    handoff::Box box{};
    const sel::State state = handoff::selected(readGame, g_localPlayer, box);
    if (state != sel::ready || !box.count) {
        Log("online: input-skip seq=%u slot=%u group=%u state=%d count=%u",
            g_matchSerial, g_localIndex, group, int(state), box.count);
        return;
    }
    U ids[sel::limit]{};
    const U n = box.count < sel::limit ? box.count : sel::limit;
    for (U i = 0; i < n; ++i) ids[i] = box.rows[i].id;
    enqueuePending(group, ids, n);
}

static U firstPlayerObjectId() {
    if (!localSlotCurrent()) return 0;
    const Slot& s = g_slots[g_localIndex];
    if (s.records().count && s.records().tracked[0].id)
        return s.records().tracked[0].id;
    if (s.selection.valid && s.selection.ids.size && s.selection.ids.data[0])
        return s.selection.ids.data[0];
    handoff::Box box{};
    if (handoff::selected(readGame, g_localPlayer, box) == sel::ready &&
        box.count && box.rows[0].id)
        return box.rows[0].id;
    auto lock = reinterpret_cast<CRITICAL_SECTION*>(
        uintptr_t(s.match.player + orders::teamLock));
    for (U teamSlot = 0; teamSlot <= orders::maxTeam; ++teamSlot) {
        orders::Ids ids{};
        EnterCriticalSection(lock);
        const bool ok = orders::teamIds(readGame, s.match.player, teamSlot, ids);
        LeaveCriticalSection(lock);
        if (ok && ids.size && ids.data[0]) return ids.data[0];
    }
    return 0;
}

static void queueSimple(U group) {
    if (!localSlotCurrent()) return;
    if (group==online::groupReleaseAll) {
        const auto& list=g_slots[g_localIndex].records();
        if (list.count && list.tracked[0].id)
            enqueuePending(group,&list.tracked[0].id,1);
        return;
    }
    if (group!=online::groupPause) return;
#ifdef RA3_ONLINE_BETA
    // One outstanding toggle per local human. Waiting never changes AI state.
    if (!g_ctrl || g_ctrl->queue) return;
#endif
    const U id=firstPlayerObjectId();
    if (!enqueuePending(group,id?&id:nullptr,id?1:0)) return;
#ifdef RA3_ONLINE_BETA
    g_pauseRequestedAt=gameFrame();
    InterlockedExchange(&g_ctrl->queue,1);
#endif
}

#ifdef RA3_ONLINE_BETA
static void handlePauseRequest(U frame) {
    if (g_ctrl->queue && frame-g_pauseRequestedAt>=150) {
        InterlockedExchange(&g_ctrl->queue,0);
        Log("online: pause-timeout seq=%u slot=%u frame=%u",g_matchSerial,g_localIndex,frame);
    }
    // Only the game thread queues the native event. The panel thread owns
    // CMD_TOGGLE_PANEL. Never toggle state on the launcher or on enqueue.
    const LONG cmd=g_ctrl->cmd;
    if (cmd!=CMD_PAUSE_AI && cmd!=CMD_RESUME_AI) return;
    if (InterlockedCompareExchange(&g_ctrl->cmd,CMD_NONE,cmd)!=cmd) return;
    if (g_slots[g_localIndex].paused!=(cmd==CMD_PAUSE_AI))
        queueSimple(online::groupPause);
}
#endif

static VOID CALLBACK onInputTimer(HWND, UINT, UINT_PTR, DWORD) {
    if (!localSlotCurrent()) {
        g_keysZ.update(false, false, false, false);
        g_keysX.update(false, false, false, false);
        return;
    }
    const bool fg = foregroundGame() && !pressed(VK_ESCAPE);
#ifdef RA3_ONLINE_MERGE
    if ((!fg || !g_panelVisible) && (orders::taskPending || orders::taskClick || (orders::taskView&14)))
        InterlockedExchange(&g_cancelAim,1);
#endif
    const bool z = fg && pressed('Z'), x = fg && pressed('X');
    const bool a = fg && pressed('A'), s = fg && pressed('S');
    handoff::Action zop = g_keysZ.update(fg, z, a, s);
    handoff::Action xop = g_keysX.update(fg, x, a, s);
    if (x && z) zop = xop = handoff::Action::None;
    if (xop == handoff::Action::Take)
        queueSimple(online::groupPause);
    else if (xop == handoff::Action::Give)
        queueSimple(online::groupReleaseAll);
    else if (zop == handoff::Action::Take)
        queueSelection(online::groupReserve);
    else if (zop == handoff::Action::Give)
        queueSelection(online::groupRelease);
}

static bool injectEvent(U group, const U* ids, U count) {
    const char *failLabel="inject-fail";
#if defined(RA3_ONLINE_BETA) && !defined(RA3_PRETEAM)
    if (group==online::groupSettings) failLabel="config-send-fail";
#endif
    U queue = 0;
    if (!wordGame(ra3build::uiQueue, &queue) || !sel::valid(queue)) {
        Log("online: %s seq=%u slot=%u group=%u reason=queue",
            failLabel, g_matchSerial, g_localIndex, group);
        return false;
    }
    auto make = reinterpret_cast<MakeOrderFn>(uintptr_t(ra3build::makeUiOrder));
    void* msg = make(reinterpret_cast<void*>(uintptr_t(queue)), U(orders::saveTeam));
    if (!msg) {
        Log("online: %s seq=%u slot=%u group=%u reason=create",
            failLabel, g_matchSerial, g_localIndex, group);
        return false;
    }
    auto addInt = reinterpret_cast<AddArgFn>(uintptr_t(orders::addInt));
    auto addId = reinterpret_cast<AddArgFn>(uintptr_t(orders::addId));
    addInt(msg, group);
    for (U i = 0; i < count; ++i) addId(msg, ids[i]);
    U index = 0;
    wordGame(U(uintptr_t(msg)) + 0x10, &index);
    char text[256]{};
    formatIds(text, sizeof text, ids, count);
    const char *label="inject";
#if defined(RA3_ONLINE_BETA) && !defined(RA3_PRETEAM)
    if (group==online::groupSettings) label="config-send";
#endif
    Log("online: %s seq=%u frame=%u slot=%u index=%u group=%u count=%u ids=[%s]",
        label, g_matchSerial, gameFrame(), g_localIndex, index, group, count, text);
    return true;
}

static void flushPendingInputs() {
    PendingInput item;
    AcquireSRWLockExclusive(&g_pendingLock);
    if (!g_pendingCount) {
        ReleaseSRWLockExclusive(&g_pendingLock);
        return;
    }
    item = g_pending[0];
    for (U i = 1; i < g_pendingCount; ++i) g_pending[i - 1] = g_pending[i];
    --g_pendingCount;
    ReleaseSRWLockExclusive(&g_pendingLock);
    if (!injectEvent(item.group,item.ids,item.count)) {
        if (item.group==online::groupPause) InterlockedExchange(&g_ctrl->queue,0);
#ifdef RA3_ONLINE_MERGE
        if (item.group==onlineTask::group) {
            InterlockedExchange(&orders::taskPending,0);
            InterlockedExchange(&orders::taskError,1);
        }
#endif
    }
    publishLocal();
}

// ------------------------------------------------------- production birth
static void settleBorn() {
    for (U si = 2; si < kMaxSlots; ++si) {
        Slot& s = g_slots[si];
        if (!s.active || !s.bornCount) continue;
        if (!online::current(readGame, s.match)) continue;
        handoff::Teams teams{};
        if (!online::teams(readGame, s.match, teams)) continue;
        bool changedPerSlot = false;
        for (U i = 0; i < s.bornCount;) {
            BornPending& b = s.born[i];
            if (!s.records().has({b.id, b.object})) {
                Log("online: born-cancel seq=%u slot=%u id=%u", g_matchSerial, si,
                    b.id);
                changedPerSlot = true;
                b = s.born[--s.bornCount];
                continue;
            }
            U id = 0, owner = 0, team = 0;
            const bool valid = b.object && sel::valid(b.object) &&
                wordGame(b.object + 0xdc, &id) && id == b.id &&
                wordGame(b.object + 0x418, &owner) && owner == s.match.player &&
                wordGame(b.object + 0x414, &team) &&
                handoff::roleOf(readGame, b.object) == handoff::Role::Unit;
            if (!valid || id == 0) {
                if (b.tries++ < 4) {
                    ++i;
                } else {
                    Log("online: settle-drop seq=%u slot=%u id=%u", g_matchSerial,
                        si, b.id);
                    changedPerSlot = true;
                    b = s.born[--s.bornCount];
                }
                continue;
            }
            // A selected-mode unit may already be in an AI task team.
            const U target=s.selected ? teams.automatic : teams.manual;
            if (s.selected ? team!=teams.manual : team==teams.manual) {
                changedPerSlot = true;
                b = s.born[--s.bornCount];
                continue;
            }
            auto fn = reinterpret_cast<TransferFn>(uintptr_t(ra3build::entry));
            fn(reinterpret_cast<void*>(uintptr_t(s.match.player)),
               reinterpret_cast<void*>(uintptr_t(b.object)), s.selected ? 1 : 0);
            U after = 0;
            const bool moved = wordGame(b.object + 0x414, &after) &&
                               after == target;
            if (moved) {
                if (s.bornLog < kBornLogLimit) {
                    ++s.bornLog;
                    Log("online: born-settled seq=%u frame=%u slot=%u id=%u",
                        g_matchSerial, gameFrame(), si, b.id);
                }
                changedPerSlot = true;
                b = s.born[--s.bornCount];
            } else if (b.tries++ < 4) {
                ++i;
            } else {
                Log("online: born-failed seq=%u slot=%u id=%u tries=%u",
                    g_matchSerial, si, b.id, b.tries);
                changedPerSlot = true;
                b = s.born[--s.bornCount];
            }
        }
        if (changedPerSlot) logControlList(s, "settle");
    }
}

static void __attribute__((force_align_arg_pointer)) onTickEntry() {
    if (g_inTeamHook || !g_ctrl) return;
#ifdef RA3_ONLINE_BETA
    if (GetCurrentThreadId()!=g_gameThread) return;
#ifdef RA3_ONLINE_TIMING
    if (g_firstTick || g_timing.pending) {
        U now=0;
        if (!readGameFrame(now)) return;
        if (g_firstTick) {
            g_firstTick=false;
            Log("online: timing-first-tick seq=%u frame=%u",g_matchSerial,now);
        }
        if (g_timing.pending) {
            const auto step=g_timing.tick(now);
            if (step==timing::Step::None) return;
            if (step==timing::Step::Missed || !rosterCurrent()) {
                Log("online: timing-skip seq=%u target=%u frame=%u reason=%s",
                    g_matchSerial,g_timing.goal,now,
                    step==timing::Step::Missed?"missed-frame":"roster-changed");
                publishControlState(SETUP_TIMING_SKIPPED);
                return;
            }
            createPlayers(g_players);
            // Continue into the usual per-frame work, including the first
            // team check. The schedule has already disarmed itself.
        }
    }
#endif
#ifndef RA3_PRETEAM
    if (g_sync.waiting) {
        const U now=gameFrame();
        if (now && now!=g_lastTickFrame) {
            g_lastTickFrame=now;
            tickExchange(now);
        }
        return;
    }
#endif
#endif
    if (!g_ready) return;
    const U frame = gameFrame();
    if (!frame || frame == g_lastTickFrame) return;
    g_lastTickFrame = frame;
#ifdef RA3_PRETEAM
#ifdef RA3_ONLINE_TIMING
    if (g_timing.sample(frame) || frame%30==0 || g_ctrl->state==SETUP_CHECK_TEAMS)
#else
    if (frame<=30 || frame%30==0 || g_ctrl->state==SETUP_CHECK_TEAMS)
#endif
        checkPresetTeams(frame);
#endif
    if (frame >= g_fogNextFrame) {
        g_fogNextFrame = frame + 300;
        logFogState();
    }
#ifdef RA3_ONLINE_BETA
    // Local eligibility only gates input. Every peer must still settle all
    // pending births, including when the local player is already defeated.
    if (localSlotCurrent()) {
        handlePauseRequest(frame);
#ifdef RA3_ONLINE_MERGE
        requestTactics(frame);
#endif
        flushPendingInputs();
    }
    settleBorn();
#ifdef RA3_ONLINE_MERGE
    tickTactics(frame);
#endif
    if (frame%30==0) {
        for (U index=2;index<kMaxSlots;++index) {
            Slot &s=g_slots[index];
            if (!s.active || !online::current(readGame,s.match)) continue;
            const U before=s.records().count;
            if (s.selected) s.delegated.prune(readGame,s.match.player);
            else if (!s.bornCount) {
                handoff::Teams sides{};
                if (online::teams(readGame,s.match,sides))
                    online::prune(readGame,s.control,s.match,sides);
            }
            if (s.records().count!=before) logControlList(s,"prune");
            if (frame%300==0) {
                Log("online: audit seq=%u frame=%u slot=%u messages=%u groups=%u trace=%08X",
                    g_matchSerial,frame,index,s.aiCount,s.fillCount,s.audit);
                logControlList(s,"audit");
            }
        }
    }
#else
    if (!localSlotCurrent()) return;
    flushPendingInputs();
    settleBorn();
#endif
    publishLocal();
}

// ------------------------------------------------------------- AI messages
static bool reservedProducer(Slot& s, const orders::Header& h) {
    if (!s.records().count || !h.count || h.count > h.capacity ||
        !sel::valid(h.args)) return false;
    orders::Arg a{};
    return wordGame(h.args, &a) && a.type == 4 && a.value &&
           s.control.manualProducer(readGame, s.match.player, a.value);
}

static void onlineProcessAi(void* logic, void* msg, U flag) {
    auto forward = [&]() {
        if (g_aiForward)
            reinterpret_cast<DispatchFn>(uintptr_t(g_aiForward))(logic, msg, flag);
    };
    if (!g_ready || g_inTeamHook || GetCurrentThreadId() != g_gameThread ||
        !msg || !sel::valid(U(uintptr_t(msg)))) {
        forward();
        return;
    }
    orders::Header h{};
    if (!SafeRead(reinterpret_cast<const uint8_t*>(msg) + 8, &h)) {
        forward();
        return;
    }
#ifdef RA3_ONLINE_MERGE
    // Never let a stale mission fall through to a player's ordinary AI selection.
    if (merge1::tacticalSupport) for (U i=2;i<kMaxSlots;++i) {
        auto& owner=g_slots[i];
        if (owner.task.queued!=msg) continue;
        if (i!=h.index || !owner.active || !online::current(readGame,owner.match)) {
            owner.task.queued=nullptr;
            owner.task.mission.end(tactics::Notice::Failed);
            Log("online: task-invalid seq=%u frame=%u slot=%u reason=owner",g_matchSerial,gameFrame(),i);
            publishTactics();
        } else {
            dispatchTactics(owner,msg,h,forward);
        }
        return;
    }
#endif
    if (h.index < 2 || h.index >= kMaxSlots) { forward(); return; }
    Slot& s = g_slots[h.index];
    if (!s.active || !online::current(readGame, s.match)) {
        forward();
        return;
    }
    const U frame = gameFrame();
    auto note = [&](int allow, const char* why) {
#ifdef RA3_ONLINE_BETA
        ++s.aiCount;
        s.record(frame); s.record(h.kind); s.record(U(allow));
#endif
        if (s.aiLog >= kAiLogLimit) return;
        ++s.aiLog;
        Log("online: ai seq=%u frame=%u slot=%u kind=%03X allow=%d%s%s",
            g_matchSerial, frame, s.match.index, h.kind, allow,
            why ? " why=" : "", why ? why : "");
    };
    if (s.paused) { note(0, "paused"); return; }
    if (orders::writesSelection(h.kind)) {
        auto team = [&](U slot, orders::Ids& out) {
            auto lock = reinterpret_cast<CRITICAL_SECTION*>(
                uintptr_t(s.match.player + orders::teamLock));
            EnterCriticalSection(lock);
            const bool ok = orders::teamIds(readGame, s.match.player, slot, out);
            LeaveCriticalSection(lock);
            return ok;
        };
        const auto result = s.selection.accept(h, readGame, team);
        note(result == orders::Result::Invalid ? 0 : 2,
             result == orders::Result::Invalid ? "selection-invalid" : "selection");
        return;
    }
    if (s.selected) {
        if (!online::selectedOrder(readGame,s.match,s.delegated,s.selection,h)) {
            note(0, "not-delegated");
            return;
        }
    } else if (orders::productionOrder(h.kind) || h.kind == orders::cancelUnit ||
        h.kind == orders::cancelStructure || h.kind == orders::sell) {
        if (reservedProducer(s, h)) {
            note(0, "reserved-producer");
            return;
        }
    }
    note(1, nullptr);
    void* previousMsg = g_inFlightMsg;
    Slot* previousSlot = g_inFlightSlot;
    g_inFlightMsg = msg;
    g_inFlightSlot = &s;
    forward();
    g_inFlightMsg = previousMsg;
    g_inFlightSlot = previousSlot;
}

static void onlineFillAi(Slot& s, U kind, void* group) {
    if (!group || s.paused) return;
#ifdef RA3_ONLINE_MERGE
    const bool special=s.task.delivering && s.task.delivering==g_inFlightMsg;
    const orders::Ids& ids=special?s.task.recipients:s.selection.ids;
    if ((!special && !s.selection.valid) || !ids.size) return;
#else
    const orders::Ids& ids=s.selection.ids;
    if (!s.selection.valid || !ids.size) return;
#endif
    auto resolve = reinterpret_cast<ResolveFn>(uintptr_t(ra3build::resolve));
    auto add = reinterpret_cast<AddObjectFn>(uintptr_t(ra3build::addObject));
    auto release = reinterpret_cast<ReleaseFn>(uintptr_t(ra3build::release));
    BorrowedIds view{};
    view.first = ids.data;
    view.last = ids.data + ids.size;
    view.end = view.last;
    ResolvedObjects out{};
    resolve(&view, &out, 0);
    if (!resolvedRange(out, ids.size)) {
        if (out.first) release(out.first);
        return;
    }
    U added = 0;
    U addedIds[16]{};
#ifdef RA3_ONLINE_BETA
    ++s.fillCount;
    s.record(gameFrame()); s.record(kind);
#endif
    for (U* it = out.first; it && it != out.last; ++it) {
        const U o = *it;
        U oid = 0, own = 0;
        if (!sel::valid(o) || !wordGame(o + 0xdc, &oid) ||
            !wordGame(o + 0x418, &own) ||
            oid == 0 || own != s.match.player ||
            !ids.contains(oid) ||
            (s.selected ? !s.delegated.permits(readGame,s.match.player,{oid,o})
                        : s.control.has({oid, o}))) continue;
#ifdef RA3_ONLINE_MERGE
        if (merge1::tacticalSupport) {
            const handoff::Ref ref{oid,o};
            if (special) {
                if (!s.task.mission.squad.has(ref) || !onlineTask::member(readGame,s,ref)) continue;
                s.task.delivered.add(oid);
            } else if (orders::unitOrder(kind)) {
                if (!s.selected) s.task.observed.remember(ref);
            }
            if (!special && s.task.mission.squad.has(ref) && onlineTask::member(readGame,s,ref)) continue;
        }
#endif
        add(group, reinterpret_cast<void*>(uintptr_t(o)));
#ifdef RA3_ONLINE_BETA
        s.record(oid);
#endif
        if (added < 16) addedIds[added] = oid;
        ++added;
    }
    if (out.first) release(out.first);
#ifdef RA3_ONLINE_BETA
    s.record(added);
#endif
    if (s.fillLog < kFillLogLimit) {
        ++s.fillLog;
        char text[192]{};
        formatIds(text, sizeof text, addedIds, added < 16 ? added : 16);
        Log("online: fill seq=%u frame=%u slot=%u kind=%03X count=%u ids=[%s]",
            g_matchSerial, gameFrame(), s.match.index, kind, added, text);
    }
}

static void onlineBuildGroup(void* playerPtr, void* msg, void* group) {
    auto original = reinterpret_cast<FillFn>(uintptr_t(g_playerFill));
    if (!g_ready || g_inTeamHook || GetCurrentThreadId() != g_gameThread ||
        !msg || !sel::valid(U(uintptr_t(msg)))) {
        if (original) original(playerPtr, group);
        return;
    }
    U fields[3]{}, aiQueueObject = 0;
    const bool readable = readGame(U(uintptr_t(msg)) + 8, fields, sizeof fields);
    const bool aiMessage = msg == g_inFlightMsg;
    Slot* slot = aiMessage ? g_inFlightSlot : nullptr;
    if (!aiMessage) {
#ifdef RA3_ONLINE_MERGE
        if (readable && fields[2]>=2 && fields[2]<kMaxSlots) {
            auto& actor=g_slots[fields[2]];
            if (actor.active && actor.match.player==U(uintptr_t(playerPtr)) &&
                captureTactics(actor,msg,fields[0],fields[1])) return;
        }
#endif
        bool managedPlayer = false;
        for (U i = 2; i < kMaxSlots; ++i) {
            if (g_slots[i].active &&
                g_slots[i].match.player == U(uintptr_t(playerPtr))) {
                managedPlayer = true;
                break;
            }
        }
        if (!managedPlayer) {
            if (original) original(playerPtr, group);
            return;
        }
        if (readable && fields[0] &&
            wordGame(ra3build::aiQueue, &aiQueueObject) && aiQueueObject &&
            fields[0] == aiQueueObject) {
            Log("online: unscoped-ai seq=%u slot=%u kind=%03X", g_matchSerial,
                fields[2], fields[1]);
            return;
        }
        if (original) original(playerPtr, group);
        return;
    }
    if (!slot || !slot->active ||
        slot->match.player != U(uintptr_t(playerPtr)) ||
        !readable) {
        return;
    }
    onlineFillAi(*slot, fields[1], group);
}

static void __attribute__((fastcall, force_align_arg_pointer))
onlineAiEntry(void* logic, void*, void* msg, U flag) {
    onlineProcessAi(logic, msg, flag);
}

extern "C" void __attribute__((fastcall, force_align_arg_pointer, used))
    onlineRouteGroup(void*, void*, void*) asm("online_route_group");
extern "C" void __attribute__((fastcall, force_align_arg_pointer, used))
    onlineRouteGroup(void* player, void* msg, void* group) {
    onlineBuildGroup(player, msg, group);
}
static void __attribute__((naked, noinline)) onlineGroupEntry() {
    __asm__("movl %esi, %edx\n\tjmp online_route_group");
}

static void __attribute__((thiscall))
onlineBornHook(void* context, void* producer, void* unit) {
    const DWORD tid = GetCurrentThreadId();
    InterlockedIncrement(&g_birthCalls);
    InterlockedExchange(&g_lastBirthThread, LONG(tid));
    online::Born result{};
    U si = 0;
    if (g_ready && tid == g_gameThread && !g_inTeamHook) {
        const U factory=U(uintptr_t(producer)), child=U(uintptr_t(unit));
        si=online::inheritBySlot(readGame,g_slots,kMaxSlots,factory,child,result);
    }
    if (si >= 2 && si < kMaxSlots) {
        Slot& s = g_slots[si];
        InterlockedIncrement(&g_birthAssigned);
        if (s.bornLog < kBornLogLimit) {
            ++s.bornLog;
            Log("online: born seq=%u frame=%u slot=%u producer=%u unit=%u team=%08X transfer=%d",
                g_matchSerial, gameFrame(), si, result.producer,
                result.unit.id, result.team, result.needTransfer ? 1 : 0);
        }
        if (result.needTransfer) {
            if (s.bornCount < sel::limit) {
                s.born[s.bornCount++] = {result.unit.id, result.unit.object, 0};
            } else {
                Log("online: born-overflow seq=%u slot=%u id=%u",
                    g_matchSerial, si, result.unit.id);
            }
        }
        if (InterlockedIncrement(&g_bornCtx) <= 8)
            logBornSample("born-ctx", si, context, producer, unit, tid, nullptr);
    } else if (g_ready) {
        U pid = 0;
        if (wordGame(U(uintptr_t(producer)) + 0xdc, &pid) && pid) {
            for (U x = 2; x < kMaxSlots; ++x) {
                Slot& s = g_slots[x];
                if (!s.active) continue;
                const handoff::Ref* row = s.records().find(pid);
                if (!row) continue;
                if (s.bornMiss < 8) {
                    ++s.bornMiss;
                    logBornSample("born-miss", x, context, producer, unit, tid,
                                  row);
                }
                break;
            }
        }
    }
    if (g_ready && InterlockedIncrement(&g_birthProbe) <= 8)
        logBornSample("born-probe", 0, context, producer, unit, tid, nullptr);
    auto original = reinterpret_cast<BornFn>(uintptr_t(ra3build::bornTarget));
    original(context, producer, unit);
}

// --------------------------------------------------------- native hooks
static bool onlineOrderHooksPresent() {
    unsigned char op = 0;
    U rel = 0;
    if (!readGame(orders::aiDispatchCall, &op, 1) || op != 0xe8 ||
        !readGame(orders::aiDispatchCall + 1, &rel, 4) ||
        U(orders::aiDispatchCall + 5 + rel) != U(&onlineAiEntry))
        return false;
    if (!readGame(orders::fillCall, &op, 1) || op != 0xe8 ||
        !readGame(orders::fillCall + 1, &rel, 4) ||
        U(orders::fillCall + 5 + rel) != U(&onlineGroupEntry))
        return false;
    return true;
}

static bool installOrderHooks() {
    auto owns = [](U target) { return battle::client.owns(target); };
    U consumer = 0;
    const auto status = orders::matchConsumer(readGame, owns, U(&onlineAiEntry),
                                              g_aiForward, consumer);
    if (status != corona::Ok) {
        Log("online: ai-route-fail seq=%u reason=%s", g_matchSerial,
            corona::name(status));
        return false;
    }
    if (onlineOrderHooksPresent()) {
        g_aiForward = consumer;
        Log("online: hooks-present seq=%u ai-forward=%08X", g_matchSerial,
            g_aiForward);
        return true;
    }
    if (!orders::supported(readGame, consumer)) {
        const auto issue = orders::checkIsolation(
            readGame, consumer, orders::playerFill, corona::owner,
            !orders::coronaMode);
        Log("online: compatibility-fail seq=%u reason=%s", g_matchSerial,
            corona::name(issue));
        return false;
    }
    const U ai = U(&onlineAiEntry), fill = U(&onlineGroupEntry);
    struct Site { U pc, target, original; DWORD protection; };
    Site sites[] = {{orders::fillCall, fill, orders::playerFill, 0},
                    {orders::aiDispatchCall, ai, consumer, 0}};
    unsigned ready = 0;
    for (auto& s : sites) {
        if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(s.pc)), 5,
                            PAGE_EXECUTE_READWRITE, &s.protection)) break;
        ++ready;
    }
    auto write = [&](bool install) {
        for (auto& s : sites) {
            U rel = (install ? s.target : s.original) - s.pc - 5;
            std::memcpy(reinterpret_cast<void*>(uintptr_t(s.pc + 1)), &rel,
                        sizeof rel);
            FlushInstructionCache(GetCurrentProcess(),
                                  reinterpret_cast<void*>(uintptr_t(s.pc)), 5);
        }
    };
    bool ok = ready == 2 && orders::supported(readGame, consumer);
    if (ok) {
        write(true);
        ok = orders::supported(readGame, ai, fill);
        if (!ok) write(false);
    }
    while (ready) {
        Site& s = sites[--ready];
        DWORD ignored = 0;
        VirtualProtect(reinterpret_cast<void*>(uintptr_t(s.pc)), 5,
                       s.protection, &ignored);
    }
    if (ok) {
        g_aiForward = consumer;
        Log("online: hooks-installed seq=%u ai=%08X fill=%08X ai-forward=%08X",
            g_matchSerial, ai, fill, g_aiForward);
    } else if (!ok) {
        Log("online: hooks-install-fail seq=%u", g_matchSerial);
    }
    return ok;
}

static bool installBornHook() {
    if (orders::bornSupported(readGame, U(&onlineBornHook))) return true;
    if (!orders::bornSupported(readGame)) {
        Log("online: born-site-fail seq=%u", g_matchSerial);
        return false;
    }
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(ra3build::bornCall)),
                        5, PAGE_EXECUTE_READWRITE, &old)) {
        Log("online: born-protect-fail seq=%u error=%lu", g_matchSerial,
            GetLastError());
        return false;
    }
    U rel = U(&onlineBornHook) - ra3build::bornCall - 5;
    std::memcpy(reinterpret_cast<void*>(uintptr_t(ra3build::bornCall + 1)), &rel,
                sizeof rel);
    FlushInstructionCache(GetCurrentProcess(),
                          reinterpret_cast<void*>(uintptr_t(ra3build::bornCall)), 5);
    const bool ok = orders::bornSupported(readGame, U(&onlineBornHook));
    if (!ok) {
        rel = ra3build::bornTarget - ra3build::bornCall - 5;
        std::memcpy(reinterpret_cast<void*>(uintptr_t(ra3build::bornCall + 1)),
                    &rel, sizeof rel);
        FlushInstructionCache(GetCurrentProcess(),
                              reinterpret_cast<void*>(uintptr_t(ra3build::bornCall)), 5);
    }
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(uintptr_t(ra3build::bornCall)), 5,
                   old, &ignored);
    return ok;
}

struct EntryHook {
    U target = 0, stub = 0, forward = 0;
};
static EntryHook g_dispatchHook, g_tickHook, g_teamSetupHook;

static bool relocatedTo(U target, U stub) {
    if (!stub) return false;
    unsigned char op = 0;
    U rel = 0;
    return readGame(target, &op, 1) && op == 0xe9 &&
           readGame(target + 1, &rel, 4) &&
           U(target + 5 + rel) == stub;
}

static bool parseForward(U target, U& forward) {
    unsigned char head[6]{};
    if (!readGame(target, head, sizeof head)) return false;
    if (head[0] == 0xe9) {
        U rel = 0;
        std::memcpy(&rel, head + 1, 4);
        forward = target + 5 + rel;
        return forward != 0 && forward != target;
    }
    if (head[0] == 0xff && head[1] == 0x25) {
        U slot = 0, dest = 0;
        std::memcpy(&slot, head + 2, 4);
        if (!wordGame(slot, &dest) || !dest || dest == target) return false;
        forward = dest;
        return true;
    }
    return false;
}

static bool buildEntryHook(EntryHook& hook, U target, U copyLen,
                           const unsigned char* originalBytes, bool passMessage,
                           void* handler) {
    if (relocatedTo(target, hook.stub)) return true;
    unsigned char bytes[16]{};
    if (!readGame(target, bytes, sizeof bytes)) return false;
    U forward = 0;
    U trampoline = 0;
    bool chained = false;
    if (parseForward(target, forward)) {
        chained = true;
    } else if (std::memcmp(bytes, originalBytes, copyLen) == 0) {
        trampoline = U(uintptr_t(VirtualAlloc(nullptr, copyLen + 16,
            MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)));
        if (!trampoline) return false;
        std::memcpy(reinterpret_cast<void*>(uintptr_t(trampoline)), bytes, copyLen);
        auto* p = reinterpret_cast<uint8_t*>(uintptr_t(trampoline + copyLen));
        p[0] = 0x68;
        U back = target + copyLen;
        std::memcpy(p + 1, &back, 4);
        p[5] = 0xc3;
        forward = trampoline;
        FlushInstructionCache(GetCurrentProcess(),
                              reinterpret_cast<void*>(uintptr_t(trampoline)),
                              copyLen + 6);
    } else {
        Log("online: entry-fail seq=%u target=%08X unknown prologue",
            g_matchSerial, target);
        return false;
    }
    const U stub = U(uintptr_t(VirtualAlloc(nullptr, 64,
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)));
    if (!stub) return false;
    auto* code = reinterpret_cast<uint8_t*>(uintptr_t(stub));
    size_t n = 0;
    code[n++] = 0x9c; // pushfd
    code[n++] = 0x60; // pushad
    if (passMessage) {
        code[n++] = 0x8b; code[n++] = 0x44; code[n++] = 0x24; code[n++] = 0x28;
        code[n++] = 0x50; // push message
    }
    const U fn = U(uintptr_t(handler));
    code[n++] = 0xb8; std::memcpy(code + n, &fn, 4); n += 4;
    code[n++] = 0xff; code[n++] = 0xd0; // call eax
    if (passMessage) { code[n++] = 0x83; code[n++] = 0xc4; code[n++] = 0x04; }
    code[n++] = 0x61; // popad
    code[n++] = 0x9d; // popfd
    code[n++] = 0x68; std::memcpy(code + n, &forward, 4); n += 4;
    code[n++] = 0xc3; // push forward; ret
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(target)), 5,
                        PAGE_EXECUTE_READWRITE, &old)) return false;
    unsigned char patch[5]{0xe9};
    U rel = stub - target - 5;
    std::memcpy(patch + 1, &rel, 4);
    std::memcpy(reinterpret_cast<void*>(uintptr_t(target)), patch, 5);
    FlushInstructionCache(GetCurrentProcess(),
                          reinterpret_cast<void*>(uintptr_t(target)), 5);
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(uintptr_t(target)), 5, old, &ignored);
    hook.target = target;
    hook.stub = stub;
    hook.forward = forward;
    Log("online: hook-installed seq=%u target=%08X stub=%08X forward=%08X chain=%d",
        g_matchSerial, target, stub, forward, chained ? 1 : 0);
    return true;
}

// ------------------------------------------------------------ match setup
static void __attribute__((force_align_arg_pointer)) onDispatchEntry(void* raw);

static void publishControlState(LONG state) {
    if (g_ctrl) InterlockedExchange(&g_ctrl->state, state);
    Log("online: setup seq=%u outcome=%ld thread=%lu",
        g_matchSerial, state, GetCurrentThreadId());
}

static void rejectMatch(corona::Reason reason, const char* where) {
    if (g_ctrl) InterlockedExchange(&g_ctrl->issue, reason);
    Log("online: reject seq=%u where=%s reason=%s", g_matchSerial, where,
        corona::name(reason));
    publishControlState(SETUP_ISOLATION_FAILED);
}

static void createPlayers(const U* targets);

#ifdef RA3_ONLINE_MERGE
static void skipMerge(const char* reason) {
    g_skipReason.store(reason);
    Log("online: merge-skip seq=%u reason=%s",g_matchSerial,reason);
    publishControlState(SETUP_MERGE_SKIPPED);
}
#endif

static void StartMatch() {
    if (!g_ctrl || g_ctrl->magic != CTRL_MAGIC ||
        g_ctrl->version != STATUS_VERSION ||
        g_ctrl->process != LONG(GetCurrentProcessId()) ||
        g_ctrl->installed != 1) return;
    resetMatchState();
    InterlockedExchange(&g_ctrl->issue, corona::Ok);
    g_matchSerial = U(InterlockedIncrement(&g_ctrl->tick));
#ifdef RA3_ONLINE_MERGE
    merge1::Snapshot snapshot;
    const auto consumeIssue=roomsync::Consume(snapshot);
    Log("online: merge-begin seq=%u env=%s",g_matchSerial,g_corona?"corona-3.259":"stock-1.12");
    if (consumeIssue) { skipMerge(consumeIssue); return; }
#endif
#if defined(RA3_ONLINE_BETA) && !defined(RA3_PRETEAM)
    const OnlineSettings cfg=NextSettings(*g_ctrl);
    if (!cfg.valid()) {
        Log("online: config-invalid seq=%u",g_matchSerial);
        publishControlState(SETUP_FAILED);
        return;
    }
#endif
    const U local = localPlayerObject();
    U localIndex = 0;
    if (!local || !wordGame(local + 0x20, &localIndex) ||
        localIndex < 2 || localIndex >= kMaxSlots ||
        playerAt(localIndex) != local) {
        rejectMatch(corona::PlayerIndex, "local");
        return;
    }
    g_localPlayer = local;
    g_localIndex = localIndex;
#ifndef RA3_ONLINE_MERGE
#ifdef RA3_ONLINE_BETA
#ifdef RA3_PRETEAM
    const OnlineSettings cfg=preset::settings(localIndex);
#endif
    InterlockedExchange(&g_ctrl->curMode,cfg.mode);
    InterlockedExchange(&g_ctrl->curDifficulty,cfg.difficulty);
    Log("online: match-begin seq=%u env=%s enabled=%ld mode=%s difficulty=%ld code=%03u",
        g_matchSerial,g_corona?"corona-3.259":"stock-1.12",cfg.enabled,
        cfg.mode==MODE_SELECTED?"selected":"full",cfg.difficulty,cfg.code());
#else
    InterlockedExchange(&g_ctrl->nextEnabled, 1);
    InterlockedExchange(&g_ctrl->nextMode, MODE_FULL);
    InterlockedExchange(&g_ctrl->nextDifficulty, kDifficulty);
    InterlockedExchange(&g_ctrl->curMode, MODE_FULL);
    InterlockedExchange(&g_ctrl->curDifficulty, kDifficulty);
    Log("online: match-begin seq=%u env=%s mode=full difficulty=hard",
        g_matchSerial, g_corona ? "corona-3.259" : "stock-1.12");
#endif
#endif
    U aiMap = 0;
    if (!aiManagerLookupReady(aiMap)) {
        rejectMatch(corona::Connection, "ai-manager-map");
        return;
    }
    U targets[kMaxSlots]{};
    U targetCount = 0;
    for (U index = 2; index < kMaxSlots; ++index) {
        const U p = playerAt(index);
        if (!p) continue;
        U type = 0, templ = 0, ai = 0, mgr = 0;
        if (!wordGame(p + 0x2c, &type) || !wordGame(p + 0x10, &templ) ||
            !wordGame(p + 0x8c, &ai) || !wordGame(p + 0x90, &mgr)) {
            rejectMatch(corona::PlayerList, "player-fields");
            return;
        }
        if (type != 0) continue;
        if (!templ) {
            Log("online: reject-human slot=%u no-template", index);
            publishControlState(SETUP_UNAVAILABLE);
            return;
        }
        if (ai || mgr) {
            Log("online: reject-human slot=%u existing-ai ai=%08X mgr=%08X",
                index, ai, mgr);
            publishControlState(SETUP_EXISTING);
            return;
        }
        U key = 0;
        if (!wordGame(p + 0x24, &key)) {
            rejectMatch(corona::PlayerList, "player-key");
            return;
        }
        const U mapped = aiManagerLookupPlayer(aiMap, p);
        Log("online: player-lookup seq=%u slot=%u key=%08X ok=%d",
            g_matchSerial, index, key, mapped ? 1 : 0);
        if (!mapped) {
            Log("online: skip-nonplayer seq=%u slot=%u", g_matchSerial, index);
            continue;
        }
        targets[index] = p;
        ++targetCount;
    }
    if (!targetCount || !targets[localIndex]) {
        rejectMatch(corona::PlayerMismatch, "targets");
        return;
    }
    char slotList[128]{};
    size_t used = 0;
    for (U index = 2; index < kMaxSlots; ++index) {
        if (!targets[index]) continue;
        const int n = std::snprintf(slotList + used, sizeof slotList - used,
                                    "%s%u", used ? "," : "", index);
        if (n < 0 || size_t(n) >= sizeof slotList - used) break;
        used += size_t(n);
    }
#ifdef RA3_ONLINE_MERGE
    std::vector<merge1::Seat> seats;
    for (U i=2;i<kMaxSlots;++i) if (targets[i]) {
        std::wstring nick;
        if (!merge1::readName(readGame,targets[i],i,nick)) {
            Log("online: merge-name-error seq=%u slot=%u",g_matchSerial,i);
            skipMerge("name-unavailable"); return;
        }
        seats.push_back({i,nick});
    }
    if (const char* reason=merge1::bindTable(snapshot,seats,localIndex,g_bound)) {
        Log("online: merge-roster seq=%u local=%u slots=[%s] profiles=%u tag=%s",
            g_matchSerial,localIndex,slotList,unsigned(snapshot.players.size()),snapshot.tag.c_str());
        skipMerge(reason); return;
    }
    const auto cfg=g_bound.cfg[localIndex];
    InterlockedExchange(&g_ctrl->curMode,cfg.mode);
    InterlockedExchange(&g_ctrl->curDifficulty,cfg.difficulty);
    Log("online: match-begin seq=%u env=%s enabled=%ld mode=%s difficulty=%ld code=%03u",
        g_matchSerial,g_corona?"corona-3.259":"stock-1.12",cfg.enabled,
        cfg.mode==MODE_SELECTED?"selected":"full",cfg.difficulty,cfg.code());
#endif
    Log("online: targets seq=%u local=%u slots=[%s] count=%u",
        g_matchSerial, localIndex, slotList, targetCount);
#ifdef RA3_ONLINE_PRESET
    U participants=0;
    for (U i=2;i<kMaxSlots;++i) if (targets[i]) participants|=1u<<i;
    if (!preset::supports(participants,localIndex)) {
        Log("online: preset-skip seq=%u local=%u slots=[%s]",g_matchSerial,localIndex,slotList);
        publishControlState(SETUP_PRESET_SKIPPED);
        return;
    }
#endif
    battle::client.refresh();
    const auto native = orders::playerRoute(readGame,
        [](U) { return false; });
    const auto client = orders::playerRoute(readGame,
        [](U dest) { return battle::client.owns(dest); });
    Log("online: route seq=%u client=%s native=%s player-route=%s",
        g_matchSerial, battle::client.label(), corona::name(native),
        corona::name(client));
    if (!sel::supported(readGame)) {
        rejectMatch(corona::Selection, "selection");
        return;
    }
    const bool production = orders::productionBuild(readGame);
    Log("online: production seq=%u supported=%d", g_matchSerial,
        production ? 1 : 0);
    if (!production) {
        rejectMatch(corona::Production, "production");
        return;
    }
    if (!handoff::nativeBuild(readGame)) {
        rejectMatch(corona::Connection, "handoff");
        return;
    }
    if (!installOrderHooks()) {
        rejectMatch(corona::Connection, "order-hooks");
        return;
    }
    if (!installBornHook()) {
        rejectMatch(corona::Connection, "born-hook");
        return;
    }
    Log("online: born-hook seq=%u call=%08X hook=%08X target=%08X",
        g_matchSerial, ra3build::bornCall, U(&onlineBornHook),
        ra3build::bornTarget);
    static const unsigned char dispatchBytes[6] = {
        0x81, 0xec, 0x98, 0x02, 0x00, 0x00};
    if (!buildEntryHook(g_dispatchHook, ra3build::dispatch, 6,
                        dispatchBytes, true, reinterpret_cast<void*>(&onDispatchEntry))) {
        rejectMatch(corona::Dispatch, "dispatch-hook");
        return;
    }
    static const unsigned char tickBytes[] = {
        0xa1, 0x84, 0xde, 0xcd, 0x00};
    static const unsigned char tickBytesRetail[] = {
        0xa1, 0xe4, 0x8c, 0xcd, 0x00};
    if (!buildEntryHook(g_tickHook, ra3build::tickEntry, 5,
                        ra3build::retail ? tickBytesRetail : tickBytes, false,
                        reinterpret_cast<void*>(&onTickEntry))) {
        rejectMatch(corona::Dispatch, "tick-hook");
        return;
    }
    g_gameThread=GetCurrentThreadId();
#ifdef RA3_ONLINE_MERGE
    U actual=0;
    const bool validFrame=readGameFrame(actual);
    Log("online: merge-commit seq=%u stage=pre-team frame=%u frameValid=%d tag=%s generation=%u closed=%d mask=%05X enabled=%05X",
        g_matchSerial,actual,int(validFrame),snapshot.tag.c_str(),snapshot.generation,
        int(snapshot.closed!=0),g_bound.mask,g_bound.enabled);
    for (U i=2;i<kMaxSlots;++i) if (targets[i]) {
        const auto& p=snapshot.players.at(g_bound.ids[i]);
        g_uiCode[i].store(g_bound.cfg[i].code());
        Log("online: config-slot seq=%u stage=pre-team slot=%u code=%03u",g_matchSerial,i,g_bound.cfg[i].code());
        Log("online: merge-slot seq=%u slot=%u version=%u identity=%s",g_matchSerial,i,p.version,
            roomproto::RosterRoundId({p.id,p.round}).c_str());
    }
    createPlayers(targets);
#elif defined(RA3_PRETEAM)
    // The fixed table is always committed before TeamSetup.
    for (U i=2;i<=3;++i) {
        const auto p=preset::settings(i);
        g_uiCode[i].store(p.code());
        Log("online: config-slot seq=%u stage=pre-team slot=%u code=%03u",
            g_matchSerial,i,p.code());
    }
    Log("online: preset-commit seq=%u stage=pre-team slots=[2,3]",g_matchSerial);
#ifdef RA3_ONLINE_TIMING
    const LONG plan=timing::latch(*g_ctrl);
    if (plan<0) {
        Log("online: timing-skip seq=%u reason=bad-plan",g_matchSerial);
        publishControlState(SETUP_TIMING_SKIPPED);
        return;
    }
    const U goal=U(timing::target(plan));
    U observed=0;
    const bool readable=readGameFrame(observed);
    Log("online: timing-plan seq=%u stage=%s target=%u preFrame=%u frameValid=%d auto=%d next=%ld",
        g_matchSerial,goal?"tick":"pre-team",goal,observed,int(readable),
        int((plan & timing::advance)!=0),timing::target(timing::following(plan)));
    g_firstTick=true;
    for (U i=2;i<=3;++i) logTimingPlayer("pre-team",observed,i,targets[i]);
    if (g_timing.arm(goal)!=timing::Step::Create) {
        for (U i=2;i<kMaxSlots;++i) g_players[i]=targets[i];
        publishControlState(SETUP_TIMING_WAIT);
        return;
    }
#endif
    createPlayers(targets);
#elif defined(RA3_ONLINE_BETA)
    U mask=0;
    for (U i=2;i<kMaxSlots;++i) {
        g_players[i]=targets[i];
        if (targets[i]) mask|=1u<<i;
    }
    if (!g_sync.start(mask,localIndex,cfg)) {
        publishControlState(SETUP_SYNC_FAILED);
        return;
    }
    publishControlState(SETUP_SYNC);
    Log("online: config-wait seq=%u local=%u mask=%05X commit=%u",
        g_matchSerial,localIndex,mask,Exchange::commitFrame);
#else
    createPlayers(targets);
#endif
}

#if defined(RA3_ONLINE_BETA) && (!defined(RA3_PRETEAM) || defined(RA3_ONLINE_TIMING))
static bool rosterCurrent() {
    U map=0;
    if (localPlayerObject()!=g_localPlayer || !aiManagerLookupReady(map)) return false;
    // Preflight every participant again before making any changes.
    for (U i=2;i<kMaxSlots;++i) {
        const U p=g_players[i];
        if (!p) continue;
        U type=0,ai=0,mgr=0;
        if (playerAt(i)!=p || !wordGame(p+0x2c,&type) || type ||
            !wordGame(p+0x8c,&ai) || ai || !wordGame(p+0x90,&mgr) || mgr ||
            !aiManagerLookupPlayer(map,p)) return false;
    }
    return true;
}

#ifndef RA3_ONLINE_TIMING
static void tickExchange(U frame) {
    const auto state=g_sync.tick(frame);
    if (state==Exchange::Decision::Waiting) {
        const auto m=g_sync.outgoing(frame);
        if (m.count) injectEvent(online::groupSettings,m.data,m.count);
        return;
    }
    if (state==Exchange::Decision::Closed) return;
    if (state==Exchange::Decision::Abort || !rosterCurrent()) {
        Log("online: config-abort seq=%u frame=%u reason=%s targets=%05X offers=%05X confirmations=%05X",
            g_matchSerial,frame,g_sync.failure?g_sync.failure:"roster-changed",
            g_sync.targets,g_sync.received,g_sync.confirmed);
        publishControlState(SETUP_SYNC_FAILED);
        return;
    }
    for (U i=2;i<kMaxSlots;++i) if (g_sync.member(i)) {
        const auto &cfg=g_sync.table[i];
        g_uiCode[i].store(cfg.code());
        Log("online: config-slot seq=%u frame=%u slot=%u code=%03u",
            g_matchSerial,frame,i,cfg.code());
    }
    Log("online: config-commit seq=%u frame=%u targets=%05X offers=%05X confirmations=%05X",
        g_matchSerial,frame,g_sync.targets,g_sync.received,g_sync.confirmed);
    createPlayers(g_players);
}
#endif
#endif

static void createPlayers(const U* targets) {
    publishControlState(SETUP_STARTED);
    char slotList[128]{};
    U used=0;
    auto create = reinterpret_cast<CreateAiFn>(uintptr_t(ra3build::createAI));
    for (U index = 2; index < kMaxSlots; ++index) {
        const U p = targets[index];
        if (!p) continue;
        Slot& s = g_slots[index];
#ifdef RA3_ONLINE_BETA
#ifdef RA3_ONLINE_MERGE
        const auto& cfg=g_bound.cfg[index];
        if (!cfg.enabled) continue;
        U actualFrame=0;
        const bool validFrame=readGameFrame(actualFrame);
        Log("online: merge-create seq=%u slot=%u frame=%u frameValid=%d",
            g_matchSerial,index,actualFrame,int(validFrame));
        Log("online: create-start seq=%u stage=pre-team slot=%u code=%03u",
            g_matchSerial,index,cfg.code());
#elif defined(RA3_PRETEAM)
        const auto cfg=preset::settings(index);
#ifdef RA3_ONLINE_TIMING
        U observed=0;
        const bool readable=readGameFrame(observed);
        if (g_timing.goal) logTimingPlayer("tick",observed,index,p);
        Log("online: create-start seq=%u stage=%s slot=%u code=%03u target=%u frame=%u frameValid=%d",
            g_matchSerial,g_timing.goal?"tick":"pre-team",index,cfg.code(),
            g_timing.goal,observed,int(readable));
#else
        Log("online: create-start seq=%u stage=pre-team slot=%u code=%03u",
            g_matchSerial,index,cfg.code());
#endif
#else
        const auto &cfg=g_sync.table[index];
        if (!cfg.enabled) continue;
        Log("online: create-start seq=%u frame=%u slot=%u code=%03u",
            g_matchSerial,gameFrame(),index,cfg.code());
#endif
        s.selected=cfg.mode==MODE_SELECTED;
        const LONG difficulty=cfg.difficulty;
#else
        const LONG difficulty=kDifficulty;
#endif
        create(reinterpret_cast<void*>(uintptr_t(p)), 1, 1, int(difficulty));
        U ai = 0, mgr = 0;
        if (!wordGame(p + 0x8c, &ai) || !ai ||
            !wordGame(p + 0x90, &mgr) || !mgr) {
            Log("online: create-fail seq=%u slot=%u player=%08X ai=%08X mgr=%08X",
                g_matchSerial, index, p, ai, mgr);
            publishControlState(SETUP_FAILED);
            return;
        }
        const int n=std::snprintf(slotList+used,sizeof slotList-used,"%s%u",used?",":"",index);
        if (n>0 && U(n)<sizeof slotList-used) used+=U(n);
        s.active = true;
        s.match = {g_matchSerial, index, p, ai, mgr};
        s.paused = false;
        ++g_slotCount;
        Log("online: create seq=%u slot=%u player=%08X ai=%08X mgr=%08X difficulty=%ld",
            g_matchSerial, index, p, ai, mgr, difficulty);
    }
    const bool localActive=g_slots[g_localIndex].active;
    InterlockedExchange(&g_ctrl->aiPaused, 0);
    InterlockedExchange(&g_ready, g_slotCount ? 1 : 0);
    publishLocal();
#ifdef RA3_PRETEAM
    publishControlState(g_slotCount?SETUP_CHECK_TEAMS:SETUP_DISABLED);
#else
    publishControlState(localActive ? SETUP_READY : SETUP_DISABLED);
#endif
    if (localActive) {
        g_timerThread = GetCurrentThreadId();
        g_timer = SetTimer(nullptr, 0, 25, onInputTimer);
        if (!g_timer) Log("online: input-timer-fail seq=%u error=%lu",
                          g_matchSerial, GetLastError());
    }
    Log("online: ready seq=%u local=%u slots=[%s] count=%u",
        g_matchSerial, g_localIndex, slotList, g_slotCount);
}

static void __attribute__((force_align_arg_pointer)) OnTeamSetupHook() {
    if (InterlockedExchange(&g_inTeamHook, 1) != 0) return;
    StartMatch();
    InterlockedExchange(&g_inTeamHook, 0);
}

static bool installTeamSetupHook() {
    static const unsigned char prologue[8] = {
        0x83, 0xec, 0x0c, 0x53, 0x55, 0x56, 0x8b, 0xd9};
    if (!buildEntryHook(g_teamSetupHook, ra3build::teamSetup, 5, prologue,
                        false,
                        reinterpret_cast<void*>(&OnTeamSetupHook))) {
        Log("online: team-hook install failed");
        return false;
    }
    Log("online: team-hook installed target=%08X stub=%08X forward=%08X",
        ra3build::teamSetup, g_teamSetupHook.stub, g_teamSetupHook.forward);
    return true;
}

// The dispatch-entry stub calls this before the native dispatcher. It
// extracts a plugin event, normalizes the native save-team loop to the group
// argument only, then applies the event on every client.
static void __attribute__((force_align_arg_pointer)) onDispatchEntry(void* raw) {
    if (g_inTeamHook || GetCurrentThreadId()!=g_gameThread || !raw) return;
#if defined(RA3_ONLINE_BETA) && !defined(RA3_PRETEAM)
    if (!g_ready && !g_sync.targets) return;
#else
    if (!g_ready) return;
#endif
    const U msg = U(uintptr_t(raw));
    if (!sel::valid(msg)) return;
    U hq = 0;
    if (!wordGame(ra3build::humanQueue, &hq) || !sel::valid(hq)) return;
    orders::Header h{};
    if (!SafeRead(reinterpret_cast<const uint8_t*>(raw) + 8, &h)) return;
    if (h.queue != hq || h.kind != orders::saveTeam ||
        h.index < 2 || h.index >= kMaxSlots) return;
    if (!sel::valid(h.args) || !h.count || h.count > h.capacity ||
        h.count > sel::limit + 1) return;
    orders::Arg first{};
    if (!wordGame(h.args,&first) || first.type!=0) return;
    const U group=first.value;
#ifdef RA3_ONLINE_MERGE
    if (group==onlineTask::group && acceptTactics(msg,h)) return;
#endif
#if defined(RA3_ONLINE_BETA) && !defined(RA3_PRETEAM)
    if (group==online::groupSettings) {
        // Leave unrelated uses of the last team untouched, including clears.
        orders::Arg tag{};
        if (h.count<2 || !wordGame(h.args+sizeof(tag),&tag) || tag.type!=4 ||
            !Exchange::tagged(tag.value)) return;
        // Settings are protocol words only. Never pass them to unit lookup.
        Exchange::Message m{};
        const U frame=gameFrame(), one=1;
        const bool consumed=SafeWrite(msg+0x14,&one,sizeof one);
        if (!consumed || h.count>5) {
            g_sync.fail("invalid-envelope");
            Log("online: config-invalid seq=%u frame=%u slot=%u count=%u",
                g_matchSerial,frame,h.index,h.count);
            return;
        }
        m.data[m.count++]=tag.value;
        for (U i=2;i<h.count;++i) {
            orders::Arg a{};
            if (!wordGame(h.args+i*sizeof(a),&a) || a.type!=4) {
                g_sync.fail("invalid-argument");
                return;
            }
            m.data[m.count++]=a.value;
        }
        if (!g_sync.waiting) return;
        g_sync.accept(frame,h.index,m);
        char text[128]{};
        formatIds(text,sizeof text,m.data,m.count);
        Log("online: config-recv seq=%u frame=%u slot=%u words=[%s] offers=%05X confirmations=%05X",
            g_matchSerial,frame,h.index,text,g_sync.received,g_sync.confirmed);
        return;
    }
#endif
    if (!g_ready || !online::eventGroup(group)) return;
    Slot& s=g_slots[h.index];
    if (!s.active || !online::current(readGame,s.match)) return;
    U ids[sel::limit]{};
    U count = 0;
    bool valid = true;
    for (U i = 1; i < h.count; ++i) {
        orders::Arg a{};
        if (!wordGame(h.args + i * sizeof(a), &a) || a.type != 4 ||
            !a.value || count >= sel::limit) {
            valid = false;
            break;
        }
        ids[count++] = a.value;
    }
    const U one = 1;
    if (!SafeWrite(msg + 0x14, &one, sizeof one))
        Log("online: event-count-reset-fail seq=%u slot=%u group=%u",
            g_matchSerial, h.index, group);
    if (!valid) {
        Log("online: event-invalid seq=%u frame=%u slot=%u group=%u",
            g_matchSerial, gameFrame(), h.index, group);
        return;
    }
    char text[256]{};
    formatIds(text, sizeof text, ids, count);
    Log("online: dispatch seq=%u frame=%u slot=%u group=%u count=%u ids=[%s]",
        g_matchSerial, gameFrame(), h.index, group, count, text);
#ifdef RA3_ONLINE_BETA
    U signature=0;
    for (U i=0;i<count;++i) signature=signature*16777619u+ids[i];
    Log("online: payload seq=%u frame=%u slot=%u group=%u count=%u trace=%08X",
        g_matchSerial,gameFrame(),h.index,group,count,signature);
#endif
    applyEvent(s, group, ids, count, gameFrame());
}

// ---------------------------------------------------------- launcher setup
static bool isGameProcess() {
    char p[MAX_PATH]{};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    for (char* q = p; *q; ++q)
        if (*q >= 'A' && *q <= 'Z') *q += 32;
    const char* leaf = std::strrchr(p, '\\');
    return std::strcmp(leaf ? leaf + 1 : p, "ra3_1.12.game") == 0;
}

static void openLog(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    wchar_t dir[MAX_PATH]{};
    if (ReadRuntimeDirectory(dir, MAX_PATH)) {
#ifdef RA3_ONLINE_TIMING
        if (std::wcslen(dir)+sizeof("timing-names.txt")<=MAX_PATH) {
            wchar_t namesPath[MAX_PATH]{};
            swprintf(namesPath,MAX_PATH,L"%lstiming-names.txt",dir);
            HANDLE file=CreateFileW(namesPath,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (file!=INVALID_HANDLE_VALUE) {
                char data[72]{};
                DWORD bytes=0;
                if (ReadFile(file,data,sizeof(data),&bytes,nullptr) && bytes<sizeof(data))
                    g_referenceNames.parse(data,bytes);
                CloseHandle(file);
            }
        }
#endif
        swprintf(path, MAX_PATH, L"%lsadjutant.log", dir);
    } else {
        wchar_t module[MAX_PATH]{};
        GetModuleFileNameW(self, module, MAX_PATH);
        wchar_t* slash = std::wcsrchr(module, L'\\');
        if (!slash) slash = std::wcsrchr(module, L'/');
        if (slash) slash[1] = 0;
        swprintf(path, MAX_PATH, L"%lsadjutant.log", module);
    }
    g_log = CreateFileW(path, FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_log == INVALID_HANDLE_VALUE) {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        swprintf(path, MAX_PATH, L"%lsra3_adjutant.log", tmp);
        g_log = CreateFileW(path, FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
}

static void closeCtrlBlock();

static void openCtrlBlock() {
    if (g_ctrlMap) return;
    HANDLE hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr,
        PAGE_READWRITE, 0, sizeof(CtrlBlock), kCtrlName);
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
    g_ctrl = static_cast<CtrlBlock*>(MapViewOfFile(g_ctrlMap, FILE_MAP_ALL_ACCESS,
                                                   0, 0, sizeof(CtrlBlock)));
    if (!g_ctrl) {
        Log("control: map failed, error=%lu", GetLastError());
        closeCtrlBlock();
        return;
    }
    ZeroMemory(g_ctrl, sizeof(*g_ctrl));
    g_ctrl->nextMode = MODE_FULL;
    g_ctrl->nextEnabled = 1;
    g_ctrl->nextDifficulty = kDifficulty;
#ifdef RA3_ONLINE_TIMING
    g_ctrl->timingPlan=timing::advance;
    g_ctrl->timingCurrent=-1;
#endif
    g_ctrl->process = LONG(GetCurrentProcessId());
    g_ctrl->version = STATUS_VERSION;
    InterlockedExchange(&g_ctrl->magic, CTRL_MAGIC);
    Log("control: online, version=%ld pid=%ld", g_ctrl->version, g_ctrl->process);
}

static void closeCtrlBlock() {
    if (g_ctrl) UnmapViewOfFile(g_ctrl);
    g_ctrl = nullptr;
    if (g_ctrlMap) CloseHandle(g_ctrlMap);
    g_ctrlMap = nullptr;
}

extern "C" __declspec(dllexport) LRESULT CALLBACK AdjHookProc(int code,
        WPARAM wParam, LPARAM lParam) {
    static bool once = false;
    if (!once) {
        once = true;
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&AdjHookProc), &hm) && hm) {
            char p[MAX_PATH]{};
            if (GetModuleFileNameA(hm, p, MAX_PATH)) LoadLibraryA(p);
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (!isGameProcess()) return TRUE;
        openLog(hModule);
        Log("");
        Log("================================================");
        Log("RA3 Online Adjutant v" ADJUTANT_VERSION " (%s) loaded",
            ra3build::tag);
        Log("  control via adjutant_launcher.exe (shared memory)");
        Log("================================================");
        openCtrlBlock();
#ifdef RA3_ONLINE_RECEIVER
        if (g_ctrl) {
            InterlockedExchange(&g_ctrl->build,
                ra3build::retail ? BUILD_RETAIL : BUILD_STEAM);
            const auto edition = corona::detect(GetCommandLineW());
            g_corona = edition == corona::Edition::Corona;
            InterlockedExchange(&g_ctrl->env,
                g_corona ? ENV_CORONA : ENV_STOCK);
            Log("online: receiver mode env=%s build=%s",
                g_corona ? "corona-3.259" : "stock-1.12", ra3build::tag);
            roomsync::Start(g_ctrl, hModule);
            InterlockedExchange(&g_ctrl->installed, 1);
            HANDLE panel = CreateThread(nullptr, 0, panelThread, nullptr, 0,
                                        nullptr);
            if (panel) CloseHandle(panel);
        }
#endif
#ifndef RA3_ONLINE_RECEIVER
        if (g_ctrl) {
            InterlockedExchange(&g_ctrl->build,
                ra3build::retail ? BUILD_RETAIL : BUILD_STEAM);
            const auto edition = corona::detect(GetCommandLineW());
            if (edition == corona::Edition::Unsupported) {
                Log("online: unsupported environment");
                InterlockedExchange(&g_ctrl->issue, corona::UnsupportedMod);
                InterlockedExchange(&g_ctrl->installed, -1);
                return TRUE;
            }
            g_corona = edition == corona::Edition::Corona;
            orders::coronaMode = g_corona;
            InterlockedExchange(&g_ctrl->env,
                g_corona ? ENV_CORONA : ENV_STOCK);
            Log("online: env=%s build=%s", g_corona ? "corona-3.259" : "stock-1.12",
                ra3build::tag);
            auto read = readGame;
            const bool supported = sel::supported(read);
            if (supported) {
                corona::Provider provider = corona::Provider::Stock;
                if (g_corona) {
                    provider = corona::provider(read, orders::dispatch, corona::owner);
                    Log("online: dispatcher=%s", corona::providerName(provider));
                }
                const auto issue = g_corona ? orders::checkIsolation(read)
                    : orders::checkIsolation(read, orders::dispatch,
                                             orders::playerFill, corona::owner, true);
                Log("online: menu issue=%s production=%d handoff=%d",
                    corona::name(issue), int(orders::productionBuild(read)),
                    int(handoff::nativeBuild(read)));
                InterlockedExchange(&g_ctrl->issue, issue);
            } else {
                Log("online: unsupported game build");
                InterlockedExchange(&g_ctrl->issue, corona::Selection);
            }
            InterlockedExchange(&g_ctrl->installed,
                supported && installTeamSetupHook() ? 1 : -1);
#ifdef RA3_ONLINE_MERGE
            if (g_ctrl->installed==1) {
                merge1::tacticalSupport=orders::tacticalBuild(readGame);
                Log("online: tactical-build supported=%d",int(merge1::tacticalSupport));
                roomsync::Start(g_ctrl,hModule);
            }
#endif
            HANDLE panel = CreateThread(nullptr, 0, panelThread, nullptr, 0, nullptr);
            if (panel) CloseHandle(panel);
        }
#endif
    } else if (reason == DLL_PROCESS_DETACH) {
#ifdef RA3_ONLINE_MERGE
        roomsync::Stop();
#endif
        closeCtrlBlock();
        if (g_log != INVALID_HANDLE_VALUE) {
            CloseHandle(g_log);
            g_log = INVALID_HANDLE_VALUE;
        }
    }
    return TRUE;
}
