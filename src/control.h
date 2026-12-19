#pragma once
#include <windows.h>
#include <cstring>
#include "corona.h"

// RA3 AI 副官 v2.6 兼容测试 2（Steam / 零售 1.12，原版 / 日冕自动识别）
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
    STATUS_VERSION = 30,
    SETUP_NONE = 0, SETUP_STARTED, SETUP_DISABLED, SETUP_EXISTING,
    SETUP_UNAVAILABLE, SETUP_FAILED, SETUP_READY, SETUP_ISOLATION_FAILED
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
};
static_assert(sizeof(CtrlBlock) == 80, "incompatible controller layout");

static inline bool SetMode(CtrlBlock* block,DWORD pid,LONG mode) {
    if (!block || block->magic!=CTRL_MAGIC || block->version!=STATUS_VERSION ||
        !pid || block->process!=(LONG)pid || block->installed!=1 ||
        (mode!=MODE_FULL && mode!=MODE_SELECTED)) return false;
    InterlockedExchange(&block->nextMode, mode);
    return true;
}

// The launcher changes only a preference in shared memory, not an engine object.
static inline bool SetNext(CtrlBlock* block, DWORD pid, bool enabled) {
    if (!block || block->magic != CTRL_MAGIC || block->version != STATUS_VERSION ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
    InterlockedExchange(&block->nextEnabled, enabled ? 1 : 0);
    return true;
}

static inline bool SetDifficulty(CtrlBlock* block, DWORD pid, LONG difficulty) {
    if (!block || block->magic != CTRL_MAGIC || block->version != STATUS_VERSION ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
    if (difficulty < DIFF_EASY || difficulty > DIFF_BRUTAL) return false;
    InterlockedExchange(&block->nextDifficulty, difficulty);
    return true;
}

static inline bool SetCmd(CtrlBlock* block, DWORD pid, LONG cmd) {
    if (!block || block->magic != CTRL_MAGIC || block->version != STATUS_VERSION ||
        !pid || block->process != (LONG)pid || block->installed != 1) return false;
    InterlockedExchange(&block->cmd, cmd);
    return true;
}

// Clients open and close their own handle each time. The owner keeps its
// handle until shutdown, including periods when no launcher is running.
static inline DWORD ReadCtrl(CtrlBlock* out) {
    ZeroMemory(out, sizeof(*out));
    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, kCtrlName);
    if (!h) return GetLastError();
    const void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(*out));
    DWORD result = p ? ERROR_SUCCESS : GetLastError();
    if (p) {
        std::memcpy(out, p, sizeof(*out));
        UnmapViewOfFile(p);
        if (out->magic != CTRL_MAGIC) result = ERROR_INVALID_DATA;
    }
    CloseHandle(h);
    return result;
}

static inline bool WriteCtrl(DWORD pid, bool (*mutate)(CtrlBlock*, DWORD, LONG), LONG value) {
    HANDLE h = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kCtrlName);
    if (!h) return false;
    auto block = static_cast<CtrlBlock*>(
        MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(CtrlBlock)));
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
    if (status.version != STATUS_VERSION) return Link::WrongVersion;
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
