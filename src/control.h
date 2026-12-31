#pragma once
#include <windows.h>
#include <cstring>
#include <cstddef>
#include "corona.h"

// RA3 AI 副官 v2.7.1（Steam / 零售 1.12，原版 / 日冕自动识别）
//
// The test uses its own name and never touches the game's channel.
#ifdef EXIT_TEST
static char kCtrlName[96];
#else
static constexpr char kCtrlName[] = "Local\\RA3AdjutantCtrl";
#endif

// Keep the v17 prefix for version detection. The mode is latched at match setup.
enum : LONG {
    CTRL_MAGIC = 0x52413341,
    SOLO_VERSION = 32, MERGE_VERSION = 49,
#if defined(RA3_ONLINE_MERGE)
    STATUS_VERSION = MERGE_VERSION,
#elif defined(RA3_ONLINE_TIMING)
    STATUS_VERSION = 46,
#elif defined(RA3_ONLINE_RECEIVER)
    STATUS_VERSION = 45,
#elif defined(RA3_ONLINE_PRESET)
    STATUS_VERSION = 44,
#elif defined(RA3_ONLINE_BETA)
    STATUS_VERSION = 43,
#elif defined(RA3_ONLINE_ALPHA)
    STATUS_VERSION = 41,
#else
    STATUS_VERSION = SOLO_VERSION,
#endif
    SETUP_NONE = 0, SETUP_STARTED, SETUP_DISABLED, SETUP_EXISTING,
    SETUP_UNAVAILABLE, SETUP_FAILED, SETUP_READY, SETUP_ISOLATION_FAILED,
    SETUP_SYNC, SETUP_SYNC_FAILED,
    SETUP_PRESET_SKIPPED, SETUP_CHECK_TEAMS, SETUP_TEAMS_MISSING,
    SETUP_TIMING_WAIT, SETUP_TIMING_SKIPPED, SETUP_MERGE_SKIPPED
};

// Runtime environment detected by the DLL from the game's command line.
enum : LONG { ENV_UNKNOWN = 0, ENV_STOCK = 1, ENV_CORONA = 2 };
// Game executable build. The launcher selects the matching DLL.
enum : LONG { BUILD_UNKNOWN = 0, BUILD_STEAM = 1, BUILD_RETAIL = 2 };

// Difficulty values match Player::createAI's difficulty switch:
//   0=EASY("EASY") 1=MEDIUM("MEDM") 2=HARD("HARD") 3=BRUTAL("BRUT")
enum : LONG { DIFF_EASY = 0, DIFF_MEDIUM = 1, DIFF_HARD = 2, DIFF_BRUTAL = 3 };
enum : LONG { MODE_FULL = 0, MODE_SELECTED = 1 };
static inline const wchar_t* ModeName(LONG mode) {
    return mode==MODE_SELECTED ? L"指定托管" : L"全局托管";
}

// cmd values (launcher -> DLL)
enum : LONG {
    CMD_NONE = 0,
    CMD_TOGGLE_PANEL = 1,
    CMD_PAUSE_AI = 2,
    CMD_RESUME_AI = 3
};

struct CtrlBlock {
    volatile LONG magic, cmd, issue;        // +0x00 .. +0x08
    volatile LONG state, queue;             // +0x0C setup state, +0x10 queue non-empty
    volatile LONG player, ai, mgr;          // +0x14 .. +0x1C
    volatile LONG tick;                     // +0x20 setup sequence counter
    volatile LONG nextEnabled;              // +0x24 next-match enable (1/0)
    volatile LONG nextDifficulty;           // +0x28 next-match difficulty 0..3
    volatile LONG curDifficulty;            // +0x2C difficulty used by the last setup
    volatile LONG version, process, installed, aiPaused;  // +0x30 .. +0x3C
    volatile LONG nextMode, curMode, env, build;         // +0x40 .. +0x4C
#ifdef RA3_ONLINE_TIMING
    volatile LONG timingPlan, timingCurrent;
#elif defined(RA3_ONLINE_MERGE)
    // Optional UTF-8 fallback, local to this game process. Only the launcher
    // and room worker touch this mailbox, never the simulation thread.
    volatile LONG nameBusy;
    char fallbackName[52];
#endif
};
#ifdef RA3_ONLINE_MERGE
static_assert(sizeof(CtrlBlock)==136, "incompatible merge controller layout");
static inline bool SetFallbackName(CtrlBlock* b,DWORD pid,const char* text) {
    if (!b || b->magic!=CTRL_MAGIC || b->version!=STATUS_VERSION || !pid ||
        b->process!=LONG(pid) || b->installed!=1 || !text || std::strlen(text)>48 ||
        InterlockedCompareExchange(&b->nameBusy,1,0)!=0) return false;
    std::memset(b->fallbackName,0,sizeof b->fallbackName);
    std::memcpy(b->fallbackName,text,std::strlen(text));
    InterlockedExchange(&b->nameBusy,0);
    return true;
}
static inline bool ReadFallbackName(CtrlBlock* b,char (&out)[52]) {
    if (!b || b->magic!=CTRL_MAGIC || b->version!=STATUS_VERSION ||
        InterlockedCompareExchange(&b->nameBusy,1,0)!=0) return false;
    std::memcpy(out,b->fallbackName,sizeof out);
    InterlockedExchange(&b->nameBusy,0);
    out[51]=0;
    return true;
}
#elif defined(RA3_ONLINE_TIMING)
static_assert(sizeof(CtrlBlock) == 88, "incompatible timing controller layout");
#else
static_assert(sizeof(CtrlBlock) == 80, "incompatible controller layout");
#endif

#ifdef RA3_ONLINE_BETA
// Each launcher advertises its own player's three-digit code.
// Local preferences are sampled once, before the first CreateAI call.
struct OnlineSettings {
    LONG enabled, mode, difficulty;
    bool valid() const {
        return (enabled==0 || enabled==1) && (mode==MODE_FULL || mode==MODE_SELECTED) &&
               difficulty>=DIFF_EASY && difficulty<=DIFF_BRUTAL;
    }
    unsigned code() const { return unsigned(100*enabled + 10*mode + difficulty); }
};
static inline OnlineSettings NextSettings(const CtrlBlock& b) {
    return {b.nextEnabled,b.nextMode,b.nextDifficulty};
}
#endif

// The two game modules retain their original ABIs. The combined launcher
// shares only the prefix through "build". The name mailbox is merge-only.
#ifdef RA3_UNIFIED_LAUNCHER
static constexpr size_t kControlBytes = offsetof(CtrlBlock, nameBusy);
static_assert(kControlBytes == 80, "unexpected single-player prefix");
#else
static constexpr size_t kControlBytes = sizeof(CtrlBlock);
#endif
static inline bool ControlVersionOk(LONG version) {
#ifdef RA3_UNIFIED_LAUNCHER
    return version == SOLO_VERSION || version == MERGE_VERSION;
#else
    return version == STATUS_VERSION;
#endif
}

#ifdef RA3_ONLINE_BETA
static inline bool PausePending(const CtrlBlock& b) {
    // In 2.7.1 queue merely indicates that the AI has work to do.
    return b.version != SOLO_VERSION && b.queue != 0;
}
#endif

static inline bool SetMode(CtrlBlock* block,DWORD pid,LONG mode) {
    if (!block || block->magic!=CTRL_MAGIC || !ControlVersionOk(block->version) ||
        !pid || block->process!=(LONG)pid || block->installed!=1 ||
        (mode!=MODE_FULL && mode!=MODE_SELECTED)) return false;
    InterlockedExchange(&block->nextMode, mode);
    return true;
}

// The launcher changes only a preference in shared memory, not an engine object.
static inline bool SetNext(CtrlBlock* block, DWORD pid, bool enabled) {
    if (!block || block->magic != CTRL_MAGIC || !ControlVersionOk(block->version) ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
    InterlockedExchange(&block->nextEnabled, enabled ? 1 : 0);
    return true;
}

static inline bool SetDifficulty(CtrlBlock* block, DWORD pid, LONG difficulty) {
    if (!block || block->magic != CTRL_MAGIC || !ControlVersionOk(block->version) ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
    if (difficulty < DIFF_EASY || difficulty > DIFF_BRUTAL) return false;
    InterlockedExchange(&block->nextDifficulty, difficulty);
    return true;
}

static inline bool SetCmd(CtrlBlock* block, DWORD pid, LONG cmd) {
    if (!block || block->magic != CTRL_MAGIC || !ControlVersionOk(block->version) ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
#ifdef RA3_ONLINE_BETA
    // Beta uses queue as a local pause-pending indicator, not a game queue.
    if (cmd==CMD_PAUSE_AI || cmd==CMD_RESUME_AI) {
        if (block->state!=SETUP_READY || PausePending(*block) ||
            (cmd==CMD_PAUSE_AI)==bool(block->aiPaused)) return false;
    } else if (cmd!=CMD_TOGGLE_PANEL) return false;
    return InterlockedCompareExchange(&block->cmd,cmd,CMD_NONE)==CMD_NONE;
#else
    InterlockedExchange(&block->cmd, cmd);
    return true;
#endif
}

// Clients open and close their own handle each time. The owner keeps its
// handle until shutdown, including periods when no launcher is running.
static inline DWORD ReadCtrl(CtrlBlock* out) {
    ZeroMemory(out, sizeof(*out));
    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, kCtrlName);
    if (!h) return GetLastError();
    const void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, kControlBytes);
    DWORD result = p ? ERROR_SUCCESS : GetLastError();
    if (p) {
        std::memcpy(out, p, kControlBytes);
        UnmapViewOfFile(p);
        if (out->magic != CTRL_MAGIC) result = ERROR_INVALID_DATA;
    }
    CloseHandle(h);
    return result;
}

static inline bool WriteCtrl(DWORD pid, bool (*mutate)(CtrlBlock*, DWORD, LONG), LONG value,
                             size_t bytes = kControlBytes) {
    HANDLE h = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kCtrlName);
    if (!h) return false;
    auto block = static_cast<CtrlBlock*>(
        MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, bytes));
    const bool ok = block ? mutate(block, pid, value) : false;
    if (block) UnmapViewOfFile(block);
    CloseHandle(h);
    return ok;
}

static inline bool NextSetter(CtrlBlock* b, DWORD pid, LONG v) {
    return SetNext(b, pid, v != 0);
}
static inline bool DiffSetter(CtrlBlock* b, DWORD pid, LONG v) {
    return SetDifficulty(b, pid, v);
}
static inline bool CmdSetter(CtrlBlock* b, DWORD pid, LONG v) {
    return SetCmd(b, pid, v);
}

static inline bool WriteNext(DWORD pid, bool enabled) {
    return WriteCtrl(pid, NextSetter, enabled ? 1 : 0);
}
static inline bool WriteDifficulty(DWORD pid, LONG difficulty) {
    return WriteCtrl(pid, DiffSetter, difficulty);
}
static inline bool WriteCmd(DWORD pid, LONG cmd) {
    return WriteCtrl(pid, CmdSetter, cmd);
}

enum class Link {
    NoGame, NotLoaded, Missing, Denied, Invalid, ReadFailed,
    WrongVersion, WrongGame, Starting, SetupFailed, Ready
};

static inline Link GetLink(DWORD pid, DWORD result, const CtrlBlock& status, bool module) {
    if (!pid) return Link::NoGame;
    if (result == ERROR_FILE_NOT_FOUND) return module ? Link::Missing : Link::NotLoaded;
    if (result == ERROR_ACCESS_DENIED) return Link::Denied;
    if (result == ERROR_INVALID_DATA) return Link::Invalid;
    if (result != ERROR_SUCCESS) return Link::ReadFailed;
    if (status.magic != CTRL_MAGIC) return Link::Invalid;
    if (!ControlVersionOk(status.version)) return Link::WrongVersion;
    if (status.process != (LONG)pid) return Link::WrongGame;
    if (status.installed < 0) return Link::SetupFailed;
    return status.installed == 1 ? Link::Ready : Link::Starting;
}

// difficulty name, for the panel / launcher text
static inline const wchar_t* DifficultyName(LONG d) {
    switch (d) {
        case DIFF_EASY:   return L"简单";
        case DIFF_MEDIUM: return L"普通";
        case DIFF_HARD:   return L"困难";
        case DIFF_BRUTAL: return L"残酷";
        default:          return L"?";
    }
}

static inline const wchar_t* EnvName(LONG env) {
    switch (env) {
        case ENV_STOCK:  return L"原版 1.12";
        case ENV_CORONA: return L"日冕 3.259";
        default:         return L"未确认环境";
    }
}

static inline const wchar_t* BuildName(LONG build) {
    switch (build) {
        case BUILD_STEAM:  return L"Steam 1.12";
        case BUILD_RETAIL: return L"零售 1.12";
        default:           return L"未确认构建";
    }
}

// ------------------------------------------------------- launcher directory
// The one-file launcher publishes its own directory before injecting a built-in
// DLL, so the DLL log stays beside the launcher instead of in %TEMP%. This is
// optional: without the mapping the DLL keeps logging next to its module.
static constexpr wchar_t kRuntimeShareName[] = L"Local\\RA3AdjutantRuntime";
enum : LONG { RUNTIME_SHARE_MAGIC = 0x52413352, RUNTIME_SHARE_VERSION = 1 };
enum : LONG { RUNTIME_DIRECTORY_CHARS = 260 };
struct RuntimeShare {
    volatile LONG magic, version, chars;
    wchar_t directory[RUNTIME_DIRECTORY_CHARS];
};

// The caller keeps the returned mapping handle open until the launcher exits.
static inline HANDLE PublishRuntimeDirectory(const wchar_t* directory) {
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                  0, sizeof(RuntimeShare), kRuntimeShareName);
    if (!h) return nullptr;
    RuntimeShare* share = static_cast<RuntimeShare*>(
        MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(RuntimeShare)));
    if (!share) { CloseHandle(h); return nullptr; }
    size_t n = 0;
    if (directory) {
        while (n + 1 < RUNTIME_DIRECTORY_CHARS && directory[n]) ++n;
        if (n) std::memcpy(share->directory, directory, n * sizeof(wchar_t));
    }
    share->directory[n] = 0;
    InterlockedExchange(&share->chars, (LONG)n);
    InterlockedExchange(&share->version, RUNTIME_SHARE_VERSION);
    InterlockedExchange(&share->magic, RUNTIME_SHARE_MAGIC);
    UnmapViewOfFile(share);
    return h;
}

static inline bool ReadRuntimeDirectory(wchar_t* out, size_t capacity) {
    if (!out || capacity < 2) return false;
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, kRuntimeShareName);
    if (!h) return false;
    const RuntimeShare* share = static_cast<const RuntimeShare*>(
        MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(RuntimeShare)));
    bool ok = false;
    if (share && share->magic == RUNTIME_SHARE_MAGIC &&
        share->version == RUNTIME_SHARE_VERSION) {
        const LONG n = share->chars;
        if (n > 0 && static_cast<size_t>(n) < capacity) {
            std::memcpy(out, share->directory, static_cast<size_t>(n) * sizeof(wchar_t));
            out[n] = 0;
            ok = true;
        }
    }
    if (share) UnmapViewOfFile(share);
    CloseHandle(h);
    return ok;
}
