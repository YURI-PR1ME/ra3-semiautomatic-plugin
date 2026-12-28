// Non-AI online setup-code receiver module.
//
// The module runs in the game process next to the online adjutant. It reads
// the launcher's existing next-match settings from the shared control block,
// sends the resulting three-digit code on room chat when the local player
// enters a room, and reads ADJ1 (receiver) or ADJ2 (merge) via a UTF-16
// memory scan. No AI object is created or controlled here.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "build_profile.h"
#include "control.h"
#include "online_room_protocol.h"
#include "online_room_sync.h"

namespace roomsync {
namespace {

// ---------------------------------------------------------------- constants
constexpr ULONGLONG kUiPollMs = 200;
constexpr ULONGLONG kRoomPollMs = 500;
constexpr ULONGLONG kConfigPollMs = 500;
constexpr ULONGLONG kRoomAbsentMs = 1500;
constexpr ULONGLONG kSendGapMs = 450;
constexpr ULONGLONG kSendRetryMs = 1000;
#ifdef RA3_ONLINE_MERGE
constexpr ULONGLONG kScanIntervalMs = 1000;
#else
constexpr ULONGLONG kScanIntervalMs = 2000;
#endif
constexpr ULONGLONG kBaselineDelayMs = 1500;
constexpr ULONGLONG kHookRetryMs = 5000;
constexpr size_t kChunkBytes = 64 * 1024;
constexpr size_t kOverlapBytes = 1024;
constexpr size_t kMaxWideMessage = 192;
constexpr size_t kMaxPeers = 16;
constexpr size_t kMaxHotRegions = 32;
constexpr char kLogName[] = "online_receiver.log";

// 1.12 production build addresses. The retail pair was verified against the
// installed retail executable; both pairs are also present in BattleNet's
// NativeDll/RA3LuaBridge address tables (Steam/retail).
constexpr uintptr_t kProductionPathRva =
    ra3build::retail ? 0x008462C0 : 0x0084D3A8;
constexpr uintptr_t kAptInvokeRva =
    ra3build::retail ? 0x0065C3D0 : 0x005FA050;
constexpr uintptr_t kAptLockGlobalRva =
    ra3build::retail ? 0x008EBD54 : 0x008F0EE4;
constexpr char kChatComponentPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent";
constexpr char kChatInputPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent.chatInputBox";
#if RA3_BUILD_RETAIL
constexpr char kProductionPath[] =
    "3_QABUILD_EALA-BUILD20\\RA3\\code\\SageEngine\\source\\GameEngine\\"
    "GameLogic/Object/Contain/OpenContain.h:144";
#else
constexpr char kProductionPath[] =
    "E:\\Projects\\Ra3\\Production\\code\\SageEngine\\source\\GameEngine\\"
    "GameLogic/Object/Contain/OpenContain.h:144";
#endif
constexpr unsigned char kAptInvokeSignature[] = {
    0x81, 0xEC, 0x84, 0x00, 0x00, 0x00, 0x53, 0x8B,
    0x9C, 0x24, 0x98, 0x00, 0x00, 0x00, 0x56, 0x33,
    0xF6,
};

typedef void(__cdecl* AptInvokeFn)(const char*, char*, const char*, int, void*);

struct RegionInfo {
    uintptr_t base = 0;
    size_t size = 0;
    DWORD protect = 0;
    DWORD type = 0;
};

struct Peer {
    std::string playerId;
    std::string nicknameUtf8;
    std::string code;
    uint32_t version = 0;
};

// ---------------------------------------------------------------- log / files
CRITICAL_SECTION g_logLock;
bool g_logLockReady = false;
HANDLE g_log = INVALID_HANDLE_VALUE;
std::wstring g_runtimeDir;
std::wstring g_moduleDir;
std::wstring g_logPath;
std::wstring g_identityPath;
CtrlBlock* g_ctrl = nullptr;
HINSTANCE g_self = nullptr;
std::atomic<bool> g_started{false};
std::atomic<bool> g_stop{false};

std::string WideToUtf8(const wchar_t* text, size_t length) {
    if (!text || !length) return std::string();
    const int need = WideCharToMultiByte(CP_UTF8, 0, text, (int)length,
                                         nullptr, 0, nullptr, nullptr);
    if (need <= 0) return std::string();
    std::string out((size_t)need, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, (int)length, &out[0], need,
                        nullptr, nullptr);
    return out;
}

std::wstring ModuleDirectory(HMODULE module) {
    wchar_t path[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return std::wstring();
    std::wstring text(path, n);
    const size_t slash = text.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    return text.substr(0, slash + 1);
}

std::wstring JoinPath(const std::wstring& dir, const wchar_t* leaf) {
    if (dir.empty()) return std::wstring(leaf ? leaf : L"");
    const wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir + (leaf ? leaf : L"");
    return dir + L"\\" + (leaf ? leaf : L"");
}

bool ReadFileBytes(const std::wstring& path,
                   std::vector<unsigned char>* out) {
    if (!out) return false;
    out->clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = false;
    if (GetFileSizeEx(h, &size) && size.QuadPart >= 0 &&
        size.QuadPart <= 1024 * 1024) {
        out->resize((size_t)size.QuadPart);
        DWORD read = 0;
        ok = out->empty() ||
             (ReadFile(h, out->data(), (DWORD)out->size(), &read, nullptr) &&
              read == (DWORD)out->size());
    }
    CloseHandle(h);
    return ok;
}

bool WriteFileBytes(const std::wstring& path, const std::string& text) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = text.empty() ||
                    (WriteFile(h, text.data(), (DWORD)text.size(), &written,
                               nullptr) &&
                     written == (DWORD)text.size());
    CloseHandle(h);
    return ok;
}

std::string TrimAscii(const std::string& text) {
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' ||
                     text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' ||
                     text[b - 1] == '\r' || text[b - 1] == '\n')) --b;
    return text.substr(a, b - a);
}

void Logf(const char* fmt, ...) {
    if (!g_logLockReady || g_log == INVALID_HANDLE_VALUE) return;
    char line[2048];
    SYSTEMTIME st{};
    GetSystemTime(&st);
    int n = std::snprintf(
        line, sizeof(line), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu "
        "tid=%lu ",
        (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
        (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
        (unsigned)st.wMilliseconds, (unsigned long)GetCurrentProcessId(),
        (unsigned long)GetCurrentThreadId());
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;
    va_list args;
    va_start(args, fmt);
    int m = std::vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, args);
    va_end(args);
    if (m < 0) m = 0;
    size_t used = (size_t)n + (size_t)m;
    if (used > sizeof(line) - 3) used = sizeof(line) - 3;
    line[used++] = '\r';
    line[used++] = '\n';
    EnterCriticalSection(&g_logLock);
    DWORD written = 0;
    WriteFile(g_log, line, (DWORD)used, &written, nullptr);
    LeaveCriticalSection(&g_logLock);
}

bool OpenLog() {
    g_moduleDir = ModuleDirectory(g_self);
    wchar_t runtime[1024]{};
    if (ReadRuntimeDirectory(runtime, 1024)) {
        g_runtimeDir = runtime;
    } else {
        g_runtimeDir = g_moduleDir;
    }
    g_logPath = JoinPath(g_runtimeDir, L"online_receiver.log");
    g_log = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_log == INVALID_HANDLE_VALUE && g_runtimeDir != g_moduleDir) {
        g_logPath = JoinPath(g_moduleDir, L"online_receiver.log");
        g_log = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    return g_log != INVALID_HANDLE_VALUE;
}

bool EnsureDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return CreateDirectoryW(path.c_str(), nullptr) != 0 ||
           GetLastError() == ERROR_ALREADY_EXISTS;
}

// ---------------------------------------------------------------- identity
std::mutex g_stateLock;
bool g_settingsReady = false;
std::string g_playerId;
std::string g_nickname;
std::string g_configCode;
uint32_t g_configVersion = 0;
std::wstring g_status;
std::map<std::string, Peer> g_peers;

typedef BOOLEAN(WINAPI* RtlGenRandomFn)(PVOID, ULONG);

RtlGenRandomFn RandomFn() {
    static RtlGenRandomFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
        if (!advapi) advapi = LoadLibraryW(L"advapi32.dll");
        if (advapi) {
            fn = reinterpret_cast<RtlGenRandomFn>(
                GetProcAddress(advapi, "SystemFunction036"));
        }
    }
    return fn;
}

void RandomBytes(unsigned char* out, size_t size) {
    if (!out || !size) return;
    RtlGenRandomFn fn = RandomFn();
    if (fn && fn(out, (ULONG)size)) return;
    uint64_t x = GetTickCount64() ^ (uint64_t)(uintptr_t)&g_self ^
                 ((uint64_t)GetCurrentProcessId() << 32) ^
                 (uint64_t)GetCurrentThreadId();
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    x ^= (uint64_t)qpc.QuadPart;
    for (size_t i = 0; i < size; ++i) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        out[i] = (unsigned char)((x * 2685821657736338717ULL) >> 56);
    }
}

bool ValidPlayerId(const std::string& id) {
    std::vector<uint8_t> bytes;
    if (!roomproto::Base64UrlDecode(id, &bytes) ||
        bytes.size() != roomproto::kPlayerIdBytes) return false;
    return roomproto::Base64UrlEncode(bytes.data(), bytes.size()) == id;
}

std::string NewPlayerId() {
    unsigned char bytes[roomproto::kPlayerIdBytes]{};
    RandomBytes(bytes, sizeof(bytes));
    return roomproto::Base64UrlEncode(bytes, sizeof(bytes));
}

std::string NewRoundId() {
    unsigned char bytes[roomproto::kRoundIdBytes]{};
    RandomBytes(bytes, sizeof(bytes));
    return roomproto::Base64UrlEncode(bytes, sizeof(bytes));
}

std::string MakeNickname(const std::string& playerId) {
    // The protocol nickname is display-only. The stable player id remains the
    // identity; the short tag is only used until the AI part supplies the
    // game nickname mapping.
    return std::string("P-") + playerId.substr(0, 5);
}

bool CurrentCode(std::string* out) {
    if (out) out->clear();
    if (!out || !g_ctrl) return false;
    const LONG enabled = g_ctrl->nextEnabled;
    const LONG mode = g_ctrl->nextMode;
    const LONG difficulty = g_ctrl->nextDifficulty;
    if ((enabled != 0 && enabled != 1) || (mode != 0 && mode != 1) ||
        difficulty < 0 || difficulty > 3) return false;
    char text[4]{};
    std::snprintf(text, sizeof(text), "%03u", unsigned(enabled * 100 + mode * 10 + difficulty));
    if (!roomproto::ValidConfigCode(text)) return false;
    *out = text;
    return true;
}

void SetStatus(const wchar_t* text) {
    std::lock_guard<std::mutex> lock(g_stateLock);
    g_status = text ? text : L"";
}

std::wstring GetStatus() {
    std::lock_guard<std::mutex> lock(g_stateLock);
    return g_status;
}

struct StoredIdentity {
    std::string playerId;
    uint32_t version = 0;
    std::string code;
    bool hasVersion = false;
    bool hasCode = false;
};

bool ReadIdentity(StoredIdentity* out) {
    if (!out || g_identityPath.empty()) return false;
    *out = StoredIdentity{};
    std::vector<unsigned char> bytes;
    if (!ReadFileBytes(g_identityPath, &bytes)) return false;
    std::string text(bytes.begin(), bytes.end());
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = text.find('\n', start);
        const std::string line =
            TrimAscii(text.substr(start, end == std::string::npos
                                         ? std::string::npos
                                         : end - start));
        const size_t eq = line.find('=');
        if (eq != std::string::npos) {
            const std::string key = TrimAscii(line.substr(0, eq));
            const std::string value = TrimAscii(line.substr(eq + 1));
            if (key == "player_id" && ValidPlayerId(value)) {
                out->playerId = value;
            } else if (key == "config_version") {
                try {
                    unsigned long n = std::stoul(value);
                    if (n) {
                        out->version = (uint32_t)n;
                        out->hasVersion = true;
                    }
                } catch (...) {
                }
            } else if (key == "config_code" &&
                       roomproto::ValidConfigCode(value)) {
                out->code = value;
                out->hasCode = true;
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return !out->playerId.empty();
}

void SaveIdentityLocked() {
    if (g_identityPath.empty() || g_playerId.empty()) return;
    std::string text = "player_id=" + g_playerId + "\r\n";
    text += "config_version=" + std::to_string(g_configVersion) + "\r\n";
    text += "config_code=" + g_configCode + "\r\n";
    if (!WriteFileBytes(g_identityPath, text)) {
        Logf("ERROR IDENTITY write failed");
    }
}

bool InitializeIdentityPath() {
    wchar_t local[1024]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 1024);
    std::wstring dir;
    if (n > 0 && n < 1024) {
        dir = std::wstring(local) + L"\\RA3AdjutantOnline";
        if (EnsureDirectory(dir)) {
            g_identityPath = JoinPath(dir, L"identity.ini");
            return true;
        }
    }
    dir = g_runtimeDir.empty() ? g_moduleDir : g_runtimeDir;
    if (EnsureDirectory(dir)) {
        g_identityPath = JoinPath(dir, L"receiver_identity.ini");
        return true;
    }
    return false;
}

bool InitializeSettings() {
    std::string code;
    if (!CurrentCode(&code)) {
        SetStatus(L"本机设置码无效");
        Logf("ERROR SETTINGS invalid next control block");
        return false;
    }
    if (!InitializeIdentityPath()) {
        SetStatus(L"无法保存玩家标识");
        Logf("ERROR IDENTITY path unavailable");
        return false;
    }
    StoredIdentity stored;
    const bool hadFile = ReadIdentity(&stored);
    std::string id = stored.playerId;
    if (!ValidPlayerId(id)) id = NewPlayerId();
    uint32_t version = stored.hasVersion && stored.version ? stored.version : 1;
    if (hadFile && stored.hasCode && stored.code != code) {
        ++version;
        if (!version) version = 1;
    } else if (!hadFile) {
        version = 1;
    }
    if (!version) version = 1;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        g_playerId = id;
#ifdef RA3_ONLINE_MERGE
        g_nickname.clear();
#else
        g_nickname = MakeNickname(id);
#endif
        g_configCode = code;
        g_configVersion = version;
        g_settingsReady = true;
        SaveIdentityLocked();
    }
#ifdef RA3_ONLINE_MERGE
    Logf("SETTINGS config=%s version=%u",code.c_str(),version);
#else
    Logf("SETTINGS player=%s nickname=\"%s\" config=%s version=%u",
         id.c_str(), MakeNickname(id).c_str(), code.c_str(), version);
#endif
    return true;
}

bool SaveCurrentIdentity() {
    std::lock_guard<std::mutex> lock(g_stateLock);
    SaveIdentityLocked();
    return true;
}

bool PollConfig(ULONGLONG now) {
    (void)now;
    std::string code;
    if (!CurrentCode(&code)) return false;
    uint32_t version = 0;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        if (!g_settingsReady || g_configCode == code) return false;
        g_configCode = code;
        if (!g_configVersion) g_configVersion = 1;
        else ++g_configVersion;
        if (!g_configVersion) g_configVersion=1;
        version = g_configVersion;
        SaveIdentityLocked();
    }
    Logf("SETTINGS config=%s version=%u", code.c_str(), version);
    SetStatus(L"设置码已更新，正在发送");
    return true;
}

// ---------------------------------------------------------------- control state
bool g_inRoom = false;
bool g_chatAvailable = false;
bool g_pairQueued = false;
ULONGLONG g_lastRoomSeen = 0;
ULONGLONG g_nextRoomPoll = 0;
ULONGLONG g_nextConfigPoll = 0;
ULONGLONG g_nextSendAt = 0;
std::string g_roundId;

std::atomic<uint32_t> g_roomGeneration{0};
std::atomic<uint32_t> g_baselineGeneration{0};
std::atomic<ULONGLONG> g_roomEnteredAt{0};
std::atomic<bool> g_roomActive{false};
std::atomic<bool> g_responsePending{false};

// ---------------------------------------------------------------- APT / hook
AptInvokeFn g_aptInvoke = nullptr;
uintptr_t g_gameBase = 0;
LPCRITICAL_SECTION g_aptLock = nullptr;
HWND g_gameWindow = nullptr;
DWORD g_gameWindowTid = 0;
HHOOK g_hook = nullptr;
UINT g_tickMessage = 0;
bool g_lockFailureLogged = false;
volatile LONG g_uiEnabled = 0;
volatile LONG g_uiEntered = 0;
volatile LONG g_tickPending = 0;

struct WindowCandidate {
    HWND hwnd = nullptr;
    DWORD tid = 0;
    long long area = 0;
    std::wstring title;
    std::wstring className;
};

WindowCandidate g_bestWindow;
std::vector<WindowCandidate> g_windows;

bool ReadSelfMemory(const void* address, void* buffer, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, buffer, size, &got) &&
           got == size;
}

HMODULE FindGameModule() {
    HMODULE module = GetModuleHandleW(L"ra3_1.12.game");
    if (module) return module;
    wchar_t path[2048]{};
    const DWORD n = GetModuleFileNameW(GetModuleHandleW(nullptr), path, 2048);
    if (!n || n >= 2048) return nullptr;
    const wchar_t* leaf = wcsrchr(path, L'\\');
    leaf = leaf ? leaf + 1 : path;
    return _wcsicmp(leaf, L"ra3_1.12.game") == 0
               ? GetModuleHandleW(nullptr)
               : nullptr;
}

bool ValidateGameAndResolveTarget(HMODULE game, AptInvokeFn* fnOut) {
    if (!game) {
        Logf("ERROR game module missing");
        return false;
    }
    const uintptr_t base = (uintptr_t)game;
    g_gameBase = base;
    char marker[sizeof(kProductionPath)]{};
    if (!ReadSelfMemory((const void*)(base + kProductionPathRva), marker,
                        sizeof(kProductionPath)) ||
        std::memcmp(marker, kProductionPath, sizeof(kProductionPath)) != 0) {
        Logf("ERROR unsupported game build marker base=0x%08X",
             (unsigned)base);
        return false;
    }
    unsigned char signature[sizeof(kAptInvokeSignature)]{};
    const uintptr_t target = base + kAptInvokeRva;
    if (!ReadSelfMemory((const void*)target, signature, sizeof(signature)) ||
        std::memcmp(signature, kAptInvokeSignature,
                    sizeof(kAptInvokeSignature)) != 0) {
        Logf("ERROR APT target signature mismatch at 0x%08X",
             (unsigned)target);
        return false;
    }
    *fnOut = reinterpret_cast<AptInvokeFn>(target);
    Logf("TARGET game_base=0x%08X target=0x%08X", (unsigned)base,
         (unsigned)target);
    return true;
}

bool ResolveAptLock() {
    if (g_aptLock) return true;
    if (!g_gameBase) return false;
    const uintptr_t global = g_gameBase + kAptLockGlobalRva;
    void* object = nullptr;
    if (!ReadSelfMemory((const void*)global, &object, sizeof(object)) ||
        !object) {
        if (!g_lockFailureLogged) {
            g_lockFailureLogged = true;
            Logf("LOCK wait global=0x%08X", (unsigned)global);
        }
        return false;
    }
    LPCRITICAL_SECTION lock =
        reinterpret_cast<LPCRITICAL_SECTION>((uintptr_t)object + 0x238);
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(lock, &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & PAGE_NOACCESS)) {
        if (!g_lockFailureLogged) {
            g_lockFailureLogged = true;
            Logf("LOCK wait cs=0x%08X", (unsigned)(uintptr_t)lock);
        }
        return false;
    }
    g_aptLock = lock;
    g_lockFailureLogged = false;
    Logf("LOCK ok global=0x%08X object=0x%08X cs=0x%08X", (unsigned)global,
         (unsigned)(uintptr_t)object, (unsigned)(uintptr_t)lock);
    return true;
}

bool IsDepthResult(const std::string& value) {
    if (value.empty()) return false;
    for (char c : value) {
        if (!((c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

std::string CallAptFunction(const char* method, const char* path, int argc,
                            const char** argv) {
    if (!g_aptInvoke) return std::string();
    char out[8192]{};
    const char* dummy[1] = {"0"};
    const char** table = (argc > 0 && argv) ? argv : dummy;
    g_aptInvoke(method, out, path, argc, (void*)&table);
    out[sizeof(out) - 1] = '\0';
    return std::string(out);
}

bool SendViaChatComponent(const std::string& message, std::string* why) {
    if (why) why->clear();
    if (!g_aptLock && !ResolveAptLock()) {
        if (why) *why = "lock";
        return false;
    }
    if (!g_aptLock) {
        if (why) *why = "lock";
        return false;
    }
    const char* noArgs[1] = {"0"};
    EnterCriticalSection(g_aptLock);
    const std::string chatDepth =
        CallAptFunction("getDepth", kChatComponentPath, 0, noArgs);
    const std::string inputDepth =
        CallAptFunction("getDepth", kChatInputPath, 0, noArgs);
    if (!IsDepthResult(chatDepth) || !IsDepthResult(inputDepth)) {
        LeaveCriticalSection(g_aptLock);
        if (why) *why = "chat-not-ready";
        return false;
    }
    const std::string draft =
        CallAptFunction("getContents", kChatInputPath, 0, noArgs);
    if (!draft.empty() && draft != "0") {
        LeaveCriticalSection(g_aptLock);
        if (why) *why = "draft";
        return false;
    }
    std::string encoded;
    for (unsigned char c : message) {
        if (!encoded.empty()) encoded += ',';
        encoded += std::to_string((unsigned)c);
    }
    CallAptFunction("takeFocus", kChatInputPath, 0, noArgs);
    const char* setArgs[1] = {encoded.c_str()};
    CallAptFunction("setContents", kChatInputPath, 1, setArgs);
    const std::string contents =
        CallAptFunction("getContents", kChatInputPath, 0, noArgs);
    if (contents != encoded) {
        LeaveCriticalSection(g_aptLock);
        if (why) *why = "input-mismatch";
        return false;
    }
    CallAptFunction("sendButtonClicked", kChatComponentPath, 0, noArgs);
    const std::string after =
        CallAptFunction("getContents", kChatInputPath, 0, noArgs);
    LeaveCriticalSection(g_aptLock);
    if (!after.empty() && after != "0") {
        if (why) *why = "input-not-cleared";
        return false;
    }
    return true;
}

bool IsChatReady() {
    if (!g_aptInvoke) return false;
    if (!g_aptLock && !ResolveAptLock()) return false;
    if (!g_aptLock) return false;
    const char* noArgs[1] = {"0"};
    EnterCriticalSection(g_aptLock);
    const std::string depth =
        CallAptFunction("getDepth", kChatComponentPath, 0, noArgs);
    LeaveCriticalSection(g_aptLock);
    return IsDepthResult(depth);
}

BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lparam) {
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (pid != (DWORD)lparam) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t title[512]{};
    wchar_t className[256]{};
    GetWindowTextW(hwnd, title, 512);
    GetClassNameW(hwnd, className, 256);
    RECT rc{};
    long long area = 0;
    if (GetClientRect(hwnd, &rc)) {
        area = (long long)(rc.right - rc.left) * (long long)(rc.bottom - rc.top);
        if (area < 0) area = 0;
    }
    WindowCandidate candidate;
    candidate.hwnd = hwnd;
    candidate.tid = tid;
    candidate.area = area;
    candidate.title = title;
    candidate.className = className;
    g_windows.push_back(candidate);
    if (area > g_bestWindow.area) g_bestWindow = candidate;
    return TRUE;
}

bool DescribeGameWindow(HWND hwnd, WindowCandidate* out) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    wchar_t title[512]{};
    wchar_t className[256]{};
    GetWindowTextW(hwnd, title, 512);
    GetClassNameW(hwnd, className, 256);
    RECT rc{};
    long long area = 0;
    if (GetClientRect(hwnd, &rc)) {
        area = (long long)(rc.right - rc.left) * (long long)(rc.bottom - rc.top);
        if (area < 0) area = 0;
    }
    out->hwnd = hwnd;
    out->tid = tid;
    out->area = area;
    out->title = title;
    out->className = className;
    return true;
}

bool SelectTriggerWindow() {
    HWND foreground = GetForegroundWindow();
    WindowCandidate candidate;
    if (DescribeGameWindow(foreground, &candidate)) {
        g_bestWindow = candidate;
        return true;
    }
    g_bestWindow = WindowCandidate();
    g_windows.clear();
    EnumWindows(EnumGameWindowProc, (LPARAM)GetCurrentProcessId());
    return g_bestWindow.hwnd != nullptr;
}

void UiTick(ULONGLONG now);

bool PostUiTick() {
    if (InterlockedCompareExchange(&g_tickPending, 1, 0) != 0) return true;
    if (!g_gameWindow || !g_tickMessage ||
        !PostMessageW(g_gameWindow, g_tickMessage, 0, 0)) {
        InterlockedExchange(&g_tickPending, 0);
        return false;
    }
    return true;
}

LRESULT CALLBACK GetMessageHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam &&
        InterlockedCompareExchange(&g_uiEnabled, 0, 0) != 0) {
        MSG* msg = reinterpret_cast<MSG*>(lParam);
        if (msg->message == g_tickMessage && msg->hwnd == g_gameWindow) {
            msg->message = WM_NULL;
            InterlockedExchange(&g_tickPending, 0);
            if (InterlockedCompareExchange(&g_uiEntered, 1, 0) == 0) {
                UiTick(GetTickCount64());
                InterlockedExchange(&g_uiEntered, 0);
            }
        }
    }
    return CallNextHookEx(g_hook, code, wParam, lParam);
}

bool EnsureTriggerHook() {
    if (!SelectTriggerWindow()) return false;
    HWND target = g_bestWindow.hwnd;
    const DWORD tid = g_bestWindow.tid;
    if (g_hook && g_gameWindow == target && g_gameWindowTid == tid &&
        IsWindow(target)) {
        InterlockedExchange(&g_uiEnabled, 1);
        return true;
    }
    InterlockedExchange(&g_uiEnabled, 0);
    for (int i = 0;
         i < 100 && InterlockedCompareExchange(&g_uiEntered, 0, 0) != 0; ++i) {
        Sleep(10);
    }
    if (g_hook) {
        UnhookWindowsHookEx(g_hook);
        g_hook = nullptr;
    }
    g_gameWindow = target;
    g_gameWindowTid = tid;
    g_hook = SetWindowsHookExW(WH_GETMESSAGE, GetMessageHookProc,
                               (HINSTANCE)g_self, tid);
    if (!g_hook) {
        Logf("ERROR SetWindowsHookEx failed err=%lu hwnd=0x%X tid=%lu",
             (unsigned long)GetLastError(), (unsigned)(uintptr_t)target,
             (unsigned long)tid);
        return false;
    }
    InterlockedExchange(&g_tickPending, 0);
    InterlockedExchange(&g_uiEnabled, 1);
    Logf("HOOK installed hwnd=0x%X tid=%lu tick=0x%X",
         (unsigned)(uintptr_t)target, (unsigned long)tid,
         (unsigned)g_tickMessage);
    return true;
}

// ---------------------------------------------------------------- scanner
std::vector<RegionInfo> g_hot;
std::map<uintptr_t, std::string> g_sessionBaseline;
std::set<std::string> g_sessionProcessed;
std::set<std::string> g_sessionHello;
std::string g_workerPlayerId;

bool ReadableProtect(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                       PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                       PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool WritableProtect(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return (protect & (PAGE_READWRITE | PAGE_WRITECOPY |
                       PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool RangesOverlap(uintptr_t a, size_t an, uintptr_t b, size_t bn) {
    if (!an || !bn) return false;
    return a < b + bn && b < a + an;
}

bool QueryRegion(uintptr_t base, RegionInfo* out) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(base), &info, sizeof(info)))
        return false;
    if (info.State != MEM_COMMIT || info.Type == MEM_IMAGE ||
        !ReadableProtect(info.Protect)) return false;
    out->base = reinterpret_cast<uintptr_t>(info.BaseAddress);
    out->size = info.RegionSize;
    out->protect = info.Protect;
    out->type = info.Type;
    return true;
}

bool CurrentStackRegion(RegionInfo* out) {
    unsigned char probe = 0;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(&probe), &info, sizeof(info)))
        return false;
    out->base = reinterpret_cast<uintptr_t>(info.BaseAddress);
    out->size = info.RegionSize;
    out->protect = info.Protect;
    out->type = info.Type;
    return true;
}

bool ModuleRange(HMODULE module, uintptr_t* base, size_t* size) {
    if (!module || !base || !size) return false;
    const unsigned char* basePtr =
        reinterpret_cast<const unsigned char*>(module);
    IMAGE_DOS_HEADER header{};
    if (!ReadSelfMemory(basePtr, &header, sizeof(header)) ||
        header.e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (header.e_lfanew <= 0 || header.e_lfanew > 4096) return false;
    IMAGE_NT_HEADERS32 nt{};
    if (!ReadSelfMemory(basePtr + header.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE) return false;
    *base = reinterpret_cast<uintptr_t>(module);
    *size = nt.OptionalHeader.SizeOfImage;
    return true;
}

bool AddHotRegion(std::vector<RegionInfo>& out, const RegionInfo& region) {
    if (out.size() >= kMaxHotRegions) return false;
    for (const auto& existing : out) {
        if (RangesOverlap(existing.base, existing.size, region.base,
                          region.size)) {
            return false;
        }
    }
    out.push_back(region);
    return true;
}

void RefreshHotRegions() {
    g_hot.clear();
    std::vector<RegionInfo> large;
    std::vector<RegionInfo> medium;
    RegionInfo stack;
    const bool haveStack = CurrentStackRegion(&stack);
    uintptr_t selfBase = 0;
    size_t selfSize = 0;
    const bool haveSelf = ModuleRange(g_self, &selfBase, &selfSize);
    (void)haveSelf;
    uintptr_t address = 0;
    for (;;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(address), &info,
                          sizeof(info)))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(info.BaseAddress);
        const size_t size = info.RegionSize;
        if (!size) {
            ++address;
            continue;
        }
        const uintptr_t next = base + size;
        if (next <= address) break;
        address = next;
        if (info.State != MEM_COMMIT || info.Type != MEM_PRIVATE ||
            !WritableProtect(info.Protect)) continue;
        if (haveStack && RangesOverlap(base, size, stack.base, stack.size))
            continue;
        if (haveSelf && RangesOverlap(base, size, selfBase, selfSize)) continue;
        RegionInfo region{base, size, info.Protect, info.Type};
        if (size >= 16ull * 1024 * 1024) large.push_back(region);
        else if (size >= 1ull * 1024 * 1024) medium.push_back(region);
    }
    const auto& chosen = !large.empty() ? large : medium;
    for (const auto& region : chosen) AddHotRegion(g_hot, region);
    unsigned long long bytes = 0;
    for (const auto& region : g_hot) bytes += region.size;
    Logf("SCAN regions=%zu bytes=%llu threshold=%s", g_hot.size(),
         bytes, !large.empty() ? "16MB" : "1MB");
    if (g_hot.empty()) Logf("ERROR SCAN no hot region");
}

#ifdef RA3_ONLINE_MERGE
#include "online_merge_room.inl"
using RoomPacket=merge1::Packet;
#else
using RoomPacket=roomproto::DecodedMessage;
#endif
bool ParseMessageAt(uintptr_t address, const RegionInfo& region,
                    RoomPacket* out, std::string* wire) {
    if (!out || !wire || address < region.base) return false;
    const size_t offset = (size_t)(address - region.base);
    if (offset >= region.size) return false;
    const size_t availableChars =
        std::min<size_t>(kMaxWideMessage, (region.size - offset) / 2);
    if (availableChars < 32) return false;
    wchar_t wide[kMaxWideMessage]{};
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(),
                           reinterpret_cast<LPCVOID>(address), wide,
                           availableChars * sizeof(wchar_t), &got) ||
        got < 32 * sizeof(wchar_t)) return false;
    const size_t chars = (size_t)got / sizeof(wchar_t);
#ifdef RA3_ONLINE_MERGE
    return merge1::decode(wide,chars,*out,*wire);
#else
    roomproto::DecodedMessage decoded;
    if (!roomproto::DecodeWideMessage(wide, chars, &decoded, wire)) return false;
    *out = decoded;
    return true;
#endif
}

bool AcceptConfig(const roomproto::DecodedMessage& message) {
    bool changed = false;
    bool conflict = false;
    bool full = false;
    bool older = false;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        auto it = g_peers.find(message.playerId);
        if (it == g_peers.end()) {
            if (g_peers.size() >= kMaxPeers) {
                full = true;
            } else {
                Peer peer;
                peer.playerId = message.playerId;
                peer.nicknameUtf8 = message.nicknameUtf8;
                peer.code = message.configCode;
                peer.version = message.version;
                g_peers.emplace(message.playerId, std::move(peer));
                changed = true;
            }
        } else {
            if (message.version > it->second.version) {
                it->second.version = message.version;
                it->second.code = message.configCode;
                it->second.nicknameUtf8 = message.nicknameUtf8;
                changed = true;
            } else if (message.version == it->second.version) {
                if (message.configCode != it->second.code) {
                    conflict = true;
                } else if (message.nicknameUtf8 != it->second.nicknameUtf8) {
                    it->second.nicknameUtf8 = message.nicknameUtf8;
                    changed = true;
                }
            } else {
                older = true;
            }
        }
    }
    if (conflict) {
        Logf("RX-REJECT kind=C player=%s reason=version-conflict version=%u",
             message.playerId.c_str(), message.version);
    } else if (full) {
        Logf("RX-REJECT kind=C player=%s reason=table-full",
             message.playerId.c_str());
    } else if (older) {
        Logf("RX-REJECT kind=C player=%s reason=older version=%u",
             message.playerId.c_str(), message.version);
    } else if (changed) {
        Logf("RX-ACCEPT kind=C player=%s nick=\"%s\" code=%s version=%u",
             message.playerId.c_str(), message.nicknameUtf8.c_str(),
             message.configCode.c_str(), message.version);
    }
    return changed;
}

bool ProcessOccurrence(uintptr_t address, const RegionInfo& region,
                       bool baseline,uint32_t generation) {
    RoomPacket message;
    std::string wire;
    if (!ParseMessageAt(address, region, &message, &wire)) return false;
#ifdef RA3_ONLINE_MERGE
    if (message.player.id==g_workerPlayerId) return false;
#else
    if (message.playerId == g_workerPlayerId) return false;
#endif
    if (baseline) {
        g_sessionBaseline[address] = wire;
        return true;
    }
    auto baseIt = g_sessionBaseline.find(address);
    if (baseIt != g_sessionBaseline.end() && baseIt->second == wire) return true;
    if (!g_sessionProcessed.insert(wire).second) return true;
#ifdef RA3_ONLINE_MERGE
    std::lock_guard<std::mutex> lock(g_stateLock);
    if (!g_roomActive.load() || generation!=g_visit.generation || generation!=g_roomGeneration.load()) return true;
    const bool ok=g_visit.receive(message,GetTickCount64());
    Logf("RX kind=%c code=%s version=%u tag=%s accepted=%d",message.kind,message.player.code.c_str(),
         message.player.version,message.tag.c_str(),int(ok));
    ReportVotes();
#else
    if (message.kind == 'H') {
        g_sessionHello.insert(wire);
        g_responsePending.store(true);
        Logf("RX kind=H player=%s nick=\"%s\" version=0 code=-",
             message.playerId.c_str(), message.nicknameUtf8.c_str());
    } else if (message.kind == 'C') {
        AcceptConfig(message);
    }
#endif
    return true;
}

bool ScanRegions(bool baseline, uint32_t generation) {
    static unsigned char buffer[kChunkBytes + kOverlapBytes];
    for (const RegionInfo& region : g_hot) {
        if (g_stop.load()) return false;
        if (!g_roomActive.load() ||
            g_roomGeneration.load() != generation) return false;
        if (region.size < 2) continue;
        size_t carry = 0;
        size_t offset = 0;
        while (offset < region.size) {
            if (g_stop.load() || !g_roomActive.load() ||
                g_roomGeneration.load() != generation) return false;
            const size_t take =
                std::min(kChunkBytes, region.size - offset);
            SIZE_T read = 0;
            const BOOL ok = ReadProcessMemory(
                GetCurrentProcess(),
                reinterpret_cast<LPCVOID>(region.base + offset), buffer + carry,
                take, &read);
            if (!ok || read != take) {
                carry = 0;
                offset += take;
                continue;
            }
            const size_t total = carry + take;
            const size_t scanLimit =
                total >= 10 ? total - 9 : 0;  // five wide chars = 10 bytes
            for (size_t i = 0; i < scanLimit; i += 2) {
                if (buffer[i] != 'A' || buffer[i + 1] != 0) continue;
                bool match = true;
#ifdef RA3_ONLINE_MERGE
                static const char prefix[] = "ADJ2|";
#else
                static const char prefix[] = "ADJ1|";
#endif
                for (size_t j = 1; j < sizeof(prefix) - 1; ++j) {
                    if (buffer[i + j * 2] != (unsigned char)prefix[j] ||
                        buffer[i + j * 2 + 1] != 0) {
                        match = false;
                        break;
                    }
                }
                if (!match) continue;
                const uintptr_t address =
                    region.base + offset - carry + i;
                ProcessOccurrence(address, region, baseline, generation);
            }
            const size_t keep = std::min(kOverlapBytes, total);
            if (keep) std::memmove(buffer, buffer + total - keep, keep);
            carry = keep;
            offset += take;
        }
    }
    return true;
}

bool PerformBaseline(uint32_t generation) {
    g_sessionBaseline.clear();
    g_sessionProcessed.clear();
    g_sessionHello.clear();
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        g_peers.clear();
    }
    SetStatus(L"正在扫描当前房间聊天");
    const ULONGLONG start = GetTickCount64();
    const bool ok = ScanRegions(true, generation);
    if (!ok) return false;
    if (!g_roomActive.load() || g_roomGeneration.load() != generation)
        return false;
    g_baselineGeneration.store(generation);
    Logf("BASELINE entries=%zu ms=%llu", g_sessionBaseline.size(),
         (unsigned long long)(GetTickCount64() - start));
    return true;
}

// ---------------------------------------------------------------- local UI
struct Outbound {
    std::string message;
    char kind = 0;
    std::string reason;
    unsigned attempts = 0;
};

std::deque<Outbound> g_outbound;

bool BuildHello(std::string* message) {
    std::string id, nick, code, round;
    uint32_t version = 0;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        if (!g_settingsReady || g_playerId.empty() || g_nickname.empty() ||
            g_configVersion == 0) return false;
        id = g_playerId;
        nick = g_nickname;
        code = g_configCode;
        version = g_configVersion;
    }
    (void)version;
    if (!roomproto::ValidConfigCode(code) || g_roundId.empty()) return false;
    *message = roomproto::BuildHello(id, nick, g_roundId);
    return message->size() <= roomproto::kMaxMessageBytes;
}

bool BuildConfig(std::string* message) {
    std::string id, nick, code;
    uint32_t version = 0;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        if (!g_settingsReady || g_playerId.empty() || g_nickname.empty() ||
            g_configVersion == 0) return false;
        id = g_playerId;
        nick = g_nickname;
        code = g_configCode;
        version = g_configVersion;
    }
    if (!roomproto::ValidConfigCode(code) || g_roundId.empty()) return false;
    *message = roomproto::BuildConfig(id, nick, g_roundId, version, code);
    return message->size() <= roomproto::kMaxMessageBytes;
}

bool QueueMessage(std::string message, char kind, const char* reason) {
    if (message.empty()) return false;
    for (auto& item : g_outbound) {
        if (item.kind == kind) {
            if (item.message == message) return true;
            item.message = std::move(message);
            item.attempts = 0;
            item.reason = reason ? reason : "";
            return true;
        }
    }
    Outbound out;
    out.message = std::move(message);
    out.kind = kind;
    out.reason = reason ? reason : "";
    g_outbound.push_back(std::move(out));
    return true;
}

bool QueueHello(const char* reason) {
    std::string message;
    if (!BuildHello(&message)) {
        Logf("ERROR QUEUE hello build failed reason=%s", reason ? reason : "");
        return false;
    }
    return QueueMessage(std::move(message), 'H', reason);
}

bool QueueConfig(const char* reason) {
    std::string message;
    if (!BuildConfig(&message)) {
        Logf("ERROR QUEUE config build failed reason=%s", reason ? reason : "");
        return false;
    }
    return QueueMessage(std::move(message), 'C', reason);
}

void PumpQueue(ULONGLONG now) {
    if (g_outbound.empty() || !g_chatAvailable || now < g_nextSendAt) return;
    Outbound& item = g_outbound.front();
    std::string why;
    if (!SendViaChatComponent(item.message, &why)) {
        ++item.attempts;
        if (item.attempts == 1 || item.attempts % 20 == 0) {
            Logf("QUEUE retry kind=%c reason=%s attempts=%u error=%s",
                 item.kind, item.reason.c_str(), item.attempts,
                 why.c_str());
        }
        g_nextSendAt = now + kSendRetryMs;
        return;
    }
    const char kind = item.kind;
    const std::string reason = item.reason;
    g_outbound.pop_front();
    g_nextSendAt = now + kSendGapMs;
    Logf("SENT kind=%c reason=%s", kind, reason.c_str());
    if (!g_outbound.empty() && g_outbound.front().kind == 'C') {
        SetStatus(L"正在发送设置码");
    } else if (g_outbound.empty() && g_pairQueued) {
        SetStatus(L"已进入房间，等待其他玩家");
    }
}

void EnterRoom(ULONGLONG now) {
    g_inRoom = true;
    g_chatAvailable = true;
    g_pairQueued = false;
    g_lastRoomSeen = now;
    g_outbound.clear();
    g_responsePending.store(false);
#ifdef RA3_ONLINE_MERGE
    g_roundId = VisitRound();
#else
    g_roundId = NewRoundId();
#endif
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        g_peers.clear();
    }
    const uint32_t generation = g_roomGeneration.load() + 1;
#ifdef RA3_ONLINE_MERGE
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        g_visit.start(generation,OwnProfile());
        if (g_visit.waitingName()) Logf("ROOM receive-only generation=%u reason=waiting-name",generation);
        ReportVotes();
    }
#endif
    g_roomGeneration.store(generation);
    g_roomEnteredAt.store(GetTickCount64());
    g_roomActive.store(true);
    SetStatus(L"正在扫描当前房间聊天");
    Logf("ROOM enter generation=%u round=%s", generation, g_roundId.c_str());
}

void LeaveRoom() {
    ++g_roomGeneration;
    g_roomActive.store(false);
    g_inRoom = false;
    g_chatAvailable = false;
    g_pairQueued = false;
    g_outbound.clear();
    g_responsePending.store(false);
    g_roundId.clear();
    g_lastRoomSeen = 0;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
#ifdef RA3_ONLINE_MERGE
        g_visit.close(GetTickCount64());
        Logf("ROOM retain generation=%u confirmed=%d used=%d",g_visit.generation,
             int(g_visit.complete()),int(g_visit.consumed));
#endif
        g_peers.clear();
    }
    SetStatus(L"等待进入房间/队列");
    Logf("ROOM leave generation=%u", g_roomGeneration.load());
}

void PollRoom(ULONGLONG now) {
    const bool ready = IsChatReady();
    if (ready) {
        if (!g_inRoom) EnterRoom(now);
        g_chatAvailable = true;
        g_lastRoomSeen = now;
        return;
    }
    g_chatAvailable = false;
    if (g_inRoom && g_lastRoomSeen &&
        now - g_lastRoomSeen >= kRoomAbsentMs) {
        LeaveRoom();
    }
}

void UiTick(ULONGLONG now) {
    bool settings = false;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        settings = g_settingsReady;
    }
    if (!settings) return;
    if (now >= g_nextConfigPoll) {
        const bool changed = PollConfig(now);
#ifdef RA3_ONLINE_MERGE
        if (changed && g_inRoom) {
            std::lock_guard<std::mutex> lock(g_stateLock);
            g_visit.update(OwnProfile());
            ReportVotes();
        }
#else
        if (changed && g_inRoom && g_pairQueued) QueueConfig("local-config");
#endif
        g_nextConfigPoll = now + kConfigPollMs;
    }
    if (now >= g_nextRoomPoll) {
        PollRoom(now);
        g_nextRoomPoll = now + kRoomPollMs;
    }
    if (!g_inRoom || !g_chatAvailable) return;
    const uint32_t generation = g_roomGeneration.load();
#ifdef RA3_ONLINE_MERGE
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        if (g_visit.waitingName() && !g_nickname.empty() && !g_visit.consumed && g_visit.error.empty()) {
            g_visit.attach(OwnProfile());
            Logf("ROOM local-profile generation=%u in-room=1",generation);
            ReportVotes();
        }
    }
    if (g_baselineGeneration.load()==generation) MergeSend(now);
#else
    if (g_baselineGeneration.load() == generation && !g_pairQueued) {
        if (QueueHello("room-entry") && QueueConfig("room-entry")) {
            g_pairQueued = true;
            SetStatus(L"正在发送设置码");
        }
    }
    if (g_pairQueued && g_responsePending.exchange(false)) {
        QueueConfig("peer-hello");
    }
    PumpQueue(now);
#endif
}

// ---------------------------------------------------------------- worker
DWORD WINAPI WorkerThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (!OpenLog()) return 0;
#ifdef RA3_ONLINE_MERGE
    Logf("BEGIN merge=1.1 wire=ADJ2 pid=%lu build=%s",
#else
    Logf("BEGIN online_receiver=0.1 pid=%lu build=%s",
#endif
         (unsigned long)GetCurrentProcessId(), ra3build::tag);
    SetStatus(L"正在初始化");
    if (!InitializeSettings()) {
        SetStatus(L"初始化设置失败");
        return 0;
    }
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        g_workerPlayerId = g_playerId;
    }
    SetStatus(L"等待进入房间/队列");
    HMODULE game = FindGameModule();
    if (!game || !ValidateGameAndResolveTarget(game, &g_aptInvoke)) {
        SetStatus(L"当前游戏构建不支持聊天发送");
        Logf("END unsupported_game");
        return 0;
    }
    g_tickMessage = RegisterWindowMessageW(L"RA3OnlineReceiverUiTick_20261227_1");
    if (!g_tickMessage) {
        SetStatus(L"无法创建界面回调");
        Logf("ERROR RegisterWindowMessage failed err=%lu",
             (unsigned long)GetLastError());
        return 0;
    }
    RefreshHotRegions();
    ULONGLONG nextHookTry = 0;
    ULONGLONG nextPost = 0;
    ULONGLONG nextScan = 0;
    ULONGLONG baselineAt = 0;
    uint32_t localGeneration = 0;
    bool hadSession = false;
#ifdef RA3_ONLINE_MERGE
    ULONGLONG nextName=0;
#endif
    for (;;) {
        if (g_stop.load()) break;
        const ULONGLONG now = GetTickCount64();
#ifdef RA3_ONLINE_MERGE
        if (now>=nextName) {
            RefreshMergeName();
            std::lock_guard<std::mutex> lock(g_stateLock);
            nextName=now+(g_mergeSource.find("battlenet")==0?30000:1500);
        }
#endif
        if (now >= nextPost && InterlockedCompareExchange(&g_uiEnabled, 0, 0)) {
            if (!g_gameWindow || !IsWindow(g_gameWindow)) {
                InterlockedExchange(&g_uiEnabled, 0);
                g_hook = nullptr;
                g_gameWindow = nullptr;
            } else {
                PostUiTick();
                nextPost = now + kUiPollMs;
            }
        }
        if (!InterlockedCompareExchange(&g_uiEnabled, 0, 0) &&
            now >= nextHookTry) {
            EnsureTriggerHook();
            nextHookTry = now + kHookRetryMs;
        }
        const bool active = g_roomActive.load();
        const uint32_t generation = g_roomGeneration.load();
        if (active) {
            if (!hadSession || generation != localGeneration) {
                hadSession = true;
                localGeneration = generation;
                RefreshHotRegions();
                g_baselineGeneration.store(0);
                baselineAt = g_roomEnteredAt.load() + kBaselineDelayMs;
                nextScan = 0;
            }
            if (g_baselineGeneration.load() != generation) {
                if (now >= baselineAt) {
                    const bool ok = PerformBaseline(generation);
                    if (ok) nextScan = GetTickCount64() + 250;
                }
            } else if (now >= nextScan) {
                ScanRegions(false, generation);
                nextScan = GetTickCount64() + kScanIntervalMs;
            }
        } else if (hadSession) {
            hadSession = false;
            localGeneration = 0;
            g_baselineGeneration.store(0);
            g_sessionBaseline.clear();
            g_sessionProcessed.clear();
            g_sessionHello.clear();
            {
                std::lock_guard<std::mutex> lock(g_stateLock);
                g_peers.clear();
            }
        }
        Sleep(25);
    }
    return 0;
}

// ---------------------------------------------------------------- panel
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         (int)text.size(), nullptr, 0);
    if (need <= 0) return std::wstring();
    std::wstring out((size_t)need, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), &out[0],
                        need);
    return out;
}

struct DrawPeer {
    std::wstring nickname;
    std::wstring code;
    uint32_t version = 0;
};

void PanelLine(HDC dc, int x, int y, const wchar_t* text, COLORREF color) {
    RECT box{x, y, kPanelWidth - 12, y + 22};
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &box,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                  DT_END_ELLIPSIS);
}

} // namespace

// The module is deliberately split into a small public interface. The main
// plugin owns the opaque panel window, local settings and AI merge point.
void Start(CtrlBlock* ctrl, HINSTANCE self) {
    if (!ctrl || !self || g_started.exchange(true)) return;
    g_ctrl = ctrl;
    g_self = self;
    g_stop.store(false);
    InitializeCriticalSection(&g_logLock);
    g_logLockReady = true;
    HANDLE thread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
}

void Stop() {
    g_stop.store(true);
}

#ifdef RA3_ONLINE_MERGE
bool ShowRoom() {
    std::lock_guard<std::mutex> lock(g_stateLock);
    return !g_visit.consumed && (g_roomActive.load() || !g_ctrl || !g_ctrl->tick);
}
const char* Consume(merge1::Snapshot& snapshot) {
    std::string code;
    CurrentCode(&code);
    std::lock_guard<std::mutex> lock(g_stateLock);
    const auto reason=g_visit.take(GetTickCount64(),code,snapshot);
    Logf("ROOM consume generation=%u tag=%s players=%u closed=%d result=%s",g_visit.generation,
        g_visit.tag.c_str(),unsigned(g_visit.people.size()),int(g_visit.closedAt!=0),reason?reason:"ok");
    return reason;
}
#endif

void DrawPanel(HDC dc, int width, int height) {
    (void)width;
    (void)height;
    RECT rc{0, 0, kPanelWidth, kPanelHeight};
    HBRUSH background = CreateSolidBrush(RGB(13, 23, 34));
    FillRect(dc, &rc, background);
    DeleteObject(background);
    HBRUSH trim = CreateSolidBrush(RGB(57, 92, 121));
    FrameRect(dc, &rc, trim);
    DeleteObject(trim);
    SetBkMode(dc, TRANSPARENT);
    HFONT font = CreateFontW(-15, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HGDIOBJ oldFont = SelectObject(dc, font);

    std::wstring status;
    std::wstring localCode;
    std::wstring localNick;
    uint32_t localVersion = 0;
    std::vector<DrawPeer> peers;
#ifdef RA3_ONLINE_MERGE
    merge1::Visit current;
    bool pendingName=false;
    std::wstring nameSource;
#endif
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
#ifdef RA3_ONLINE_MERGE
        current=g_visit;
        pendingName=g_waitingNameLogged && g_nickname.empty();
        nameSource=g_mergeSource=="launcher"?L"启动器备用":g_mergeSource=="file"?L"文件备用":
                   g_nickname.empty()?L"":L"战网自动";
#endif
        status = g_status;
        localCode = Utf8ToWide(g_configCode);
        localNick = Utf8ToWide(g_nickname);
        localVersion = g_configVersion;
        for (const auto& entry : g_peers) {
            DrawPeer peer;
            peer.nickname = Utf8ToWide(entry.second.nicknameUtf8);
            peer.code = Utf8ToWide(entry.second.code);
            peer.version = entry.second.version;
            peers.push_back(std::move(peer));
        }
    }
    if (status.empty()) status = L"正在初始化";
    if (localCode.empty()) localCode = L"-";
    if (localNick.empty()) localNick = L"-";
    wchar_t line[512]{};
#ifdef RA3_ONLINE_MERGE
    const auto& v=current;
    const bool done=v.complete() && !v.closedAt;
    const wchar_t* phase=!v.error.empty()?L"配置冲突，请全员退出并重新进房":
        pendingName ? L"等待本机昵称，暂不发码。可在启动器填写备用游戏昵称并应用。":
        !v.generation || v.closedAt ? status.c_str():
        done ? L"已确认，请先核对人数和校验码":
        v.people.size()<2 ? L"等待其他玩家设置":L"正在核对配置，请勿开局";
    PanelLine(dc,14,8,L"联机副官  ·  合并测试 1.1      准备房设置",RGB(136,206,255));
    PanelLine(dc,14,34,phase,done?RGB(138,235,183):RGB(255,209,129));
    swprintf(line,512,L"本机  %ls     %ls   v%u    %ls",localNick.c_str(),localCode.c_str(),localVersion,nameSource.c_str());
    PanelLine(dc,14,60,line,RGB(220,230,240));
    if (v.generation && !v.closedAt) {
        swprintf(line,512,L"共 %u 人    确认 %u    就绪 %u    校验码 %ls",unsigned(v.people.size()),
            unsigned(v.count(v.ack)+v.ackSent),unsigned(v.count(v.ready)+v.readySent),Utf8ToWide(v.tag).c_str());
        if (v.waitingName()) swprintf(line,512,L"已收到 %u 人的设置，获得本机昵称后自动发码",unsigned(v.people.size()));
        PanelLine(dc,14,86,line,RGB(163,202,230));
        int y=112;
        for (const auto& pair:v.people) {
            if (pair.first==v.self) continue;
            if (y>=254) { PanelLine(dc,14,y,L"更多玩家已计入总人数",RGB(160,184,214)); break; }
            const auto& p=pair.second;
            swprintf(line,512,L"%ls    %ls  v%u     %ls",Utf8ToWide(p.name).c_str(),Utf8ToWide(p.code).c_str(),
                unsigned(p.version),v.seen(v.ready,p.id)?L"就绪":v.seen(v.ack,p.id)?L"已核对":L"等待确认");
            PanelLine(dc,16,y,line,RGB(213,225,242)); y+=23;
        }
    }
    PanelLine(dc,14,kPanelHeight-27,L"仅限全员同版的私人房间。各端均显示已确认且人数和校验码一致后开局。",RGB(255,209,129));
#else
    PanelLine(dc, 14, 8, L"联机设置码接收器 · 测试显示", RGB(136, 206, 255));
    PanelLine(dc, 14, 34, status.c_str(), RGB(255, 209, 129));
    swprintf(line, 512, L"本机  %ls   设置码 %ls   v%u",
             localNick.c_str(), localCode.c_str(), localVersion);
    PanelLine(dc, 14, 60, line, RGB(214, 226, 240));
    swprintf(line, 512, L"其他玩家配置（%u 人）",
             (unsigned)peers.size());
    PanelLine(dc, 14, 88, line, RGB(163, 182, 204));
    int y = 116;
    if (peers.empty()) {
        PanelLine(dc, 26, y, L"尚未接受其他玩家的设置码", RGB(140, 160, 183));
    } else {
        size_t shown = std::min<size_t>(peers.size(), 16);
        for (size_t i = 0; i < shown; ++i) {
            swprintf(line, 512, L"%-18ls   设置码 %-3ls   v%u",
                     peers[i].nickname.c_str(), peers[i].code.c_str(),
                     peers[i].version);
            PanelLine(dc, 26, y, line, RGB(227, 239, 250));
            y += 20;
        }
        if (peers.size() > shown) {
            swprintf(line, 512, L"…另有 %u 人",
                     (unsigned)(peers.size() - shown));
            PanelLine(dc, 26, y, line, RGB(140, 160, 183));
        }
    }
    PanelLine(dc, 14, kPanelHeight - 32,
              L"此列表仅用于测试，正式版可折叠或移除。",
              RGB(138, 235, 183));
#endif
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

} // namespace roomsync
