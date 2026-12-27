// RA3 lobby chat native probe (test endpoint).
//
// This DLL is intentionally a test component. It does not touch the adjutant
// mod, maps, settings, or game files. It injects into the running game and:
//   1. Calls the same native APT function-invocation primitive used by
//      RA3LuaBridge's RA3AptPlugin to operate the live room's native
//      ChatComponent: it sets the chatInputBox contents in the engine's
//      character-code format and invokes ChatComponent.sendButtonClicked.
//   2. Scans committed process memory for fresh RA3CHAT-XXXXXXXX markers.
// No OCR, mouse clicks, or simulated keyboard input are used for sending or
// receiving the markers. The injector can run at game startup; the worker
// waits for a physical F8 press in the preparation room. A WH_GETMESSAGE hook
// on the window thread performs each APT call when our private registered
// message is retrieved.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

constexpr char kTokenPrefix[] = "RA3CHAT-";
constexpr size_t kPrefixLen = sizeof(kTokenPrefix) - 1; // 8
constexpr size_t kTokenHexLen = 8;
constexpr size_t kTokenLen = kPrefixLen + kTokenHexLen; // 16

constexpr int kTriggerVk = VK_F8;
constexpr ULONGLONG kBurstIntervalMs = 2000;
constexpr unsigned kBurstCount = 5;
constexpr ULONGLONG kSessionDurationMs = 20000;
constexpr ULONGLONG kMemoryScanIntervalMs = 1000;
constexpr UINT kUiPollIntervalMs = 100;
constexpr UINT kHotkeyPollMs = 25;
constexpr size_t kAptOutSize = 8192;

// Steam 1.12 production build (the build with the E:\Projects\Ra3\Production
// OpenContain source path). The offsets are relative to the preferred image
// base 0x00400000. The QA build uses the other branch of RA3LuaBridge's
// resolver and is intentionally not accepted by this probe.
constexpr uintptr_t kPreferredGameBase = 0x00400000;
constexpr uintptr_t kProductionPathRva = 0x0084D3A8;
constexpr uintptr_t kAptInvokeRva = 0x005FA050; // VA 0x009FA050
constexpr uintptr_t kAptLockGlobalRva = 0x008F0EE4; // VA 0x00CF0EE4
constexpr char kChatComponentPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent";
constexpr char kChatInputPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent.chatInputBox";
constexpr char kProductionPath[] =
    "E:\\Projects\\Ra3\\Production\\code\\SageEngine\\source\\GameEngine\\"
    "GameLogic/Object/Contain/OpenContain.h:144";

// First 16 bytes of the production 1.12 APT invocation target.
constexpr unsigned char kAptInvokeSignature[] = {
    0x81, 0xEC, 0x84, 0x00, 0x00, 0x00, 0x53, 0x8B,
    0x9C, 0x24, 0x98, 0x00, 0x00, 0x00, 0x56, 0x33,
    0xF6,
};

typedef BOOLEAN (WINAPI *RtlGenRandomFn)(PVOID, ULONG);

// The native APT function takes:
//   (function name, result buffer, movie-clip path, argument count,
//    pointer to an iterator over an array of argument strings).
// The last argument is passed as the address of a pointer variable, matching
// the RA3LuaBridge wrapper's cdecl call site.
typedef void (__cdecl *AptInvokeFn)(const char*, char*, const char*, int, void*);

HMODULE g_self = nullptr;
HANDLE g_log = INVALID_HANDLE_VALUE;
HANDLE g_instanceMutex = nullptr;
CRITICAL_SECTION g_logLock;
CRITICAL_SECTION g_stateLock;
std::wstring g_logPath;

AptInvokeFn g_aptInvoke = nullptr;
uintptr_t g_gameBase = 0;
LPCRITICAL_SECTION g_aptLock = nullptr;
HWND g_gameWindow = nullptr;
DWORD g_gameWindowTid = 0;
HHOOK g_hook = nullptr;
UINT g_tickMessage = 0;

volatile LONG g_uiEnabled = 0;
volatile LONG g_uiEntered = 0;
volatile LONG g_tickPending = 0;
volatile LONG g_uiTicks = 0;
volatile LONG g_active = 0;
DWORD g_sessionStart = 0;
unsigned g_burstTotal = 0;
unsigned g_burstSent = 0;
unsigned g_sequence = 0;
unsigned g_sent = 0;
std::uint16_t g_sessionTag = 0;

std::unordered_set<std::string> g_baseline;
std::unordered_set<std::string> g_own;
std::unordered_set<std::string> g_peerSeen;

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

bool g_logEnabled = false;

void Logf(const char* fmt, ...) {
    if (!g_logEnabled || g_log == INVALID_HANDLE_VALUE) return;

    char line[2048];
    SYSTEMTIME st;
    GetSystemTime(&st);
    int n = snprintf(line, sizeof(line),
                     "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ "
                     "pid=%lu tid=%lu ",
                     (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                     (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond,
                     (unsigned)st.wMilliseconds, (unsigned long)GetCurrentProcessId(),
                     (unsigned long)GetCurrentThreadId());
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof(line)) n = (int)sizeof(line) - 1;

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    size_t used = (size_t)n + (size_t)m;
    if (used > sizeof(line) - 3) used = sizeof(line) - 3;
    line[used++] = '\r';
    line[used++] = '\n';
    line[used] = '\0';

    EnterCriticalSection(&g_logLock);
    DWORD written = 0;
    WriteFile(g_log, line, (DWORD)used, &written, nullptr);
    LeaveCriticalSection(&g_logLock);
}

std::string Printable(const char* p, size_t limit) {
    std::string out;
    if (!p) return out;
    for (size_t i = 0; i < limit && p[i]; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 0x20 && c < 0x7F) {
            out.push_back((char)c);
        } else {
            char esc[8];
            snprintf(esc, sizeof(esc), "\\x%02X", (unsigned)c);
            out += esc;
        }
        if (out.size() > 240) {
            out += "...";
            break;
        }
    }
    return out;
}

std::string WideToUtf8(const wchar_t* s) {
    if (!s || !*s) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string out((size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

// ---------------------------------------------------------------------------
// Token helpers
// ---------------------------------------------------------------------------

bool IsHexDigit(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

unsigned char UpperHex(unsigned char c) {
    if (c >= 'a' && c <= 'f') return (unsigned char)(c - 'a' + 'A');
    return c;
}

void FindAsciiTokens(const unsigned char* buf, size_t n,
                     std::unordered_set<std::string>& out) {
    if (!buf || n < kTokenLen) return;
    size_t last = n - kTokenLen;
    for (size_t i = 0; i <= last; ++i) {
        if (buf[i] != (unsigned char)kTokenPrefix[0]) continue;
        if (memcmp(buf + i, kTokenPrefix, kPrefixLen) != 0) continue;
        bool ok = true;
        char hex[kTokenHexLen + 1] = {};
        for (size_t j = 0; j < kTokenHexLen; ++j) {
            unsigned char c = buf[i + kPrefixLen + j];
            if (!IsHexDigit(c)) {
                ok = false;
                break;
            }
            hex[j] = (char)UpperHex(c);
        }
        if (!ok) continue;
        std::string token;
        token.reserve(kTokenLen);
        token.append(kTokenPrefix, kPrefixLen);
        token.append(hex, kTokenHexLen);
        out.insert(std::move(token));
        i += kTokenLen - 1;
    }
}

void FindUtf16Tokens(const unsigned char* buf, size_t n,
                     std::unordered_set<std::string>& out) {
    if (!buf) return;
    static const wchar_t kPrefixW[] = L"RA3CHAT-";
    constexpr size_t kPrefixChars = kPrefixLen;
    constexpr size_t kTokenChars = kTokenLen;
    if (n < kTokenChars * 2) return;
    const unsigned char* end = buf + n;
    // Step by one byte so both even and odd alignment are covered after
    // overlapping chunks are copied into the scan buffer.
    for (const unsigned char* p = buf; p + kTokenChars * 2 <= end; ++p) {
        if (p[0] != (unsigned char)kPrefixW[0] || p[1] != 0) continue;
        bool prefixOk = true;
        for (size_t j = 1; j < kPrefixChars; ++j) {
            if (p[j * 2] != (unsigned char)kPrefixW[j] || p[j * 2 + 1] != 0) {
                prefixOk = false;
                break;
            }
        }
        if (!prefixOk) continue;
        bool ok = true;
        char hex[kTokenHexLen + 1] = {};
        for (size_t j = 0; j < kTokenHexLen; ++j) {
            unsigned char hi = p[(kPrefixChars + j) * 2];
            unsigned char lo = p[(kPrefixChars + j) * 2 + 1];
            if (lo != 0 || !IsHexDigit(hi)) {
                ok = false;
                break;
            }
            hex[j] = (char)UpperHex(hi);
        }
        if (!ok) continue;
        std::string token;
        token.reserve(kTokenLen);
        token.append(kTokenPrefix, kPrefixLen);
        token.append(hex, kTokenHexLen);
        out.insert(std::move(token));
    }
}

// ---------------------------------------------------------------------------
// Memory scan
// ---------------------------------------------------------------------------

struct ScanStats {
    ULONGLONG bytes = 0;
    ULONGLONG ms = 0;
};

std::vector<std::string> ScanProcessMemory(ScanStats* stats) {
    constexpr size_t kChunk = 256 * 1024;
    // The overlap covers both the ASCII and the UTF-16LE form of a token
    // crossing a chunk boundary.
    constexpr size_t kOverlap = kTokenLen * 2 - 1;
    std::vector<unsigned char> buffer(kChunk + kOverlap + 1);
    std::unordered_set<std::string> found;
    ULONGLONG begin = GetTickCount64();
    HANDLE self = GetCurrentProcess();

    uintptr_t addr = 0;
    for (;;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t base = (uintptr_t)mbi.BaseAddress;
        uintptr_t next = base + (uintptr_t)mbi.RegionSize;
        if (next <= addr) break;
        addr = next;

        if (mbi.State != MEM_COMMIT) continue;
        if (mbi.Type == MEM_IMAGE) continue;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) continue;
        const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                               PAGE_EXECUTE_WRITECOPY;
        if ((mbi.Protect & readable) == 0) continue;
        if (mbi.RegionSize == 0) continue;

        size_t regionSize = (size_t)mbi.RegionSize;
        size_t off = 0;
        size_t carry = 0;
        while (off < regionSize) {
            size_t take = std::min(kChunk, regionSize - off);
            SIZE_T got = 0;
            BOOL ok = ReadProcessMemory(self, (LPCVOID)(base + off),
                                        buffer.data() + carry, take, &got);
            if (!ok || got != take) {
                carry = 0;
                off += take;
                continue;
            }
            size_t total = carry + take;
            FindAsciiTokens(buffer.data(), total, found);
            FindUtf16Tokens(buffer.data(), total, found);
            if (stats) stats->bytes += take;
            size_t keep = std::min(kOverlap, total);
            if (keep) memmove(buffer.data(), buffer.data() + total - keep, keep);
            carry = keep;
            off += take;
        }
    }
    if (stats) stats->ms = GetTickCount64() - begin;
    return std::vector<std::string>(found.begin(), found.end());
}

// ---------------------------------------------------------------------------
// Game module / target validation
// ---------------------------------------------------------------------------

HMODULE FindGameModule() {
    HMODULE mod = GetModuleHandleW(L"ra3_1.12.game");
    if (mod) return mod;
    mod = GetModuleHandleW(nullptr);
    if (mod) {
        wchar_t path[2048] = {};
        DWORD n = GetModuleFileNameW(mod, path, (DWORD)(sizeof(path) / sizeof(path[0])));
        if (n > 0 && n < (DWORD)(sizeof(path) / sizeof(path[0]))) {
            const wchar_t* leaf = wcsrchr(path, L'\\');
            leaf = leaf ? leaf + 1 : path;
            if (_wcsicmp(leaf, L"ra3_1.12.game") == 0) return mod;
        }
    }
    return nullptr;
}

bool ReadSelfMemory(const void* address, void* buffer, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, buffer, size, &got) &&
           got == size;
}

bool ValidateGameAndResolveTarget(HMODULE game, AptInvokeFn* fnOut) {
    if (!game) {
        Logf("ERROR game module ra3_1.12.game not found");
        return false;
    }
    uintptr_t base = (uintptr_t)game;
    g_gameBase = base;
    char pathProbe[256] = {};
    const size_t need = sizeof(kProductionPath);
    if (!ReadSelfMemory((const void*)(base + kProductionPathRva), pathProbe,
                        need)) {
        Logf("ERROR cannot read production marker addr=0x%08X", (unsigned)base + kProductionPathRva);
        return false;
    }
    if (memcmp(pathProbe, kProductionPath, need) != 0) {
        Logf("ERROR unsupported game build (production marker mismatch) base=0x%08X",
             (unsigned)base);
        return false;
    }

    unsigned char sig[sizeof(kAptInvokeSignature)] = {};
    uintptr_t targetVa = base + kAptInvokeRva;
    if (!ReadSelfMemory((const void*)targetVa, sig, sizeof(sig))) {
        Logf("ERROR cannot read APT target at 0x%08X", (unsigned)targetVa);
        return false;
    }
    if (memcmp(sig, kAptInvokeSignature, sizeof(sig)) != 0) {
        Logf("ERROR APT target signature mismatch at 0x%08X", (unsigned)targetVa);
        return false;
    }
    *fnOut = reinterpret_cast<AptInvokeFn>(targetVa);
    Logf("TARGET game_base=0x%08X target=0x%08X production=1 signature=1",
         (unsigned)base, (unsigned)targetVa);
    return true;
}

bool ResolveAptLock() {
    if (g_aptLock) return true;
    if (!g_gameBase) return false;
    uintptr_t lockGlobal = g_gameBase + kAptLockGlobalRva;
    void* lockObject = nullptr;
    if (!ReadSelfMemory((const void*)lockGlobal, &lockObject,
                        sizeof(lockObject)) ||
        lockObject == nullptr) {
        Logf("ERROR APT lock pointer unavailable global=0x%08X", (unsigned)lockGlobal);
        return false;
    }
    LPCRITICAL_SECTION lock =
        reinterpret_cast<LPCRITICAL_SECTION>((uintptr_t)lockObject + 0x238);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery((LPCVOID)lock, &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_NOACCESS) != 0) {
        Logf("ERROR APT lock not committed cs=0x%08X", (unsigned)(uintptr_t)lock);
        return false;
    }
    g_aptLock = lock;
    Logf("LOCK ok global=0x%08X object=0x%08X cs=0x%08X",
         (unsigned)lockGlobal, (unsigned)(uintptr_t)lockObject,
         (unsigned)(uintptr_t)lock);
    return true;
}

// ---------------------------------------------------------------------------
// Window discovery
// ---------------------------------------------------------------------------

struct WindowCandidate {
    HWND hwnd = nullptr;
    DWORD tid = 0;
    long long area = 0;
    std::wstring title;
    std::wstring className;
};

WindowCandidate g_bestWindow;
std::vector<WindowCandidate> g_windows;

BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lparam) {
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (pid != (DWORD)lparam) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t title[512] = {};
    GetWindowTextW(hwnd, title, (int)(sizeof(title) / sizeof(title[0])));
    wchar_t className[256] = {};
    GetClassNameW(hwnd, className, (int)(sizeof(className) / sizeof(className[0])));
    RECT rc;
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

bool FindGameWindow(DWORD timeoutMs) {
    ULONGLONG start = GetTickCount64();
    for (;;) {
        g_bestWindow = WindowCandidate();
        g_windows.clear();
        EnumWindows(EnumGameWindowProc, (LPARAM)GetCurrentProcessId());
        if (g_bestWindow.hwnd) {
            Logf("WINDOW source=largest hwnd=0x%X tid=%lu client_area=%lld "
                 "candidates=%zu class=\"%s\" title=\"%s\"",
                 (unsigned)(uintptr_t)g_bestWindow.hwnd,
                 (unsigned long)g_bestWindow.tid,
                 g_bestWindow.area,
                 g_windows.size(),
                 WideToUtf8(g_bestWindow.className.c_str()).c_str(),
                 WideToUtf8(g_bestWindow.title.c_str()).c_str());
            return true;
        }
        if (GetTickCount64() - start >= timeoutMs) break;
        Sleep(250);
    }
    Logf("ERROR no visible game window for pid=%lu", (unsigned long)GetCurrentProcessId());
    return false;
}

bool DescribeGameWindow(HWND hwnd, WindowCandidate* out) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return false;
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    wchar_t title[512] = {};
    wchar_t className[256] = {};
    GetWindowTextW(hwnd, title, (int)(sizeof(title) / sizeof(title[0])));
    GetClassNameW(hwnd, className, (int)(sizeof(className) / sizeof(className[0])));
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
        Logf("WINDOW source=foreground hwnd=0x%X tid=%lu client_area=%lld "
             "class=\"%s\" title=\"%s\"",
             (unsigned)(uintptr_t)candidate.hwnd, (unsigned long)candidate.tid,
             candidate.area, WideToUtf8(candidate.className.c_str()).c_str(),
             WideToUtf8(candidate.title.c_str()).c_str());
        return true;
    }
    return FindGameWindow(0);
}

// ---------------------------------------------------------------------------
// Native APT call
// ---------------------------------------------------------------------------

bool g_selftestDone = false;

std::string CallAptFunction(const char* tag, const char* method, const char* path,
                            int argc, const char** argv) {
    if (!g_aptInvoke) {
        Logf("%s ERROR APT target not resolved", tag);
        return std::string();
    }
    char out[kAptOutSize] = {};
    const char* dummy[1] = {"0"};
    const char** pointerTable = (argc > 0 && argv) ? argv : dummy;
    // The target treats this argument as the address of a pointer variable
    // that walks through argc C string pointers.
    g_aptInvoke(method, out, path, argc, (void*)&pointerTable);
    out[kAptOutSize - 1] = '\0';
    std::string safe = Printable(out, kAptOutSize);
    Logf("%s method=%s path=%s argc=%d out_len=%zu out=\"%s\"", tag, method,
         path, argc, strlen(out), safe.c_str());
    return safe;
}

bool IsDepthResult(const std::string& value) {
    if (value.empty()) return false;
    for (char c : value) {
        if (!((c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

std::string EncodeCodeCsv(const std::string& text) {
    std::string out;
    for (unsigned char c : text) {
        if (!out.empty()) out += ',';
        out += std::to_string((unsigned)c);
    }
    return out;
}

// The room ChatComponent exchanges its text with the native text-input system
// as comma-separated ASCII codes. Setting plain text does not work; setting
// this encoded form and then pressing the component's own send button does.
bool SendViaChatComponent(const std::string& token) {
    if (!g_aptLock) ResolveAptLock();
    if (!g_aptLock) {
        Logf("ERROR CHAT send skipped: APT lock unavailable");
        return false;
    }
    const char* noArgs[1] = {"0"};
    EnterCriticalSection(g_aptLock);
    std::string chatDepth = CallAptFunction("CHAT-DEPTH", "getDepth",
                                            kChatComponentPath, 0, noArgs);
    std::string inputDepth = CallAptFunction("CHAT-INPUT", "getDepth",
                                             kChatInputPath, 0, noArgs);
    if (!IsDepthResult(chatDepth) || !IsDepthResult(inputDepth)) {
        Logf("ERROR CHAT not ready: chat_depth=%s input_depth=%s",
             chatDepth.c_str(), inputDepth.c_str());
        LeaveCriticalSection(g_aptLock);
        return false;
    }

    std::string encoded = EncodeCodeCsv(token);
    CallAptFunction("CHAT-FOCUS", "takeFocus", kChatInputPath, 0, noArgs);
    const char* setArgs[1] = {encoded.c_str()};
    CallAptFunction("CHAT-SET", "setContents", kChatInputPath, 1, setArgs);
    std::string contents = CallAptFunction("CHAT-CHECK", "getContents",
                                           kChatInputPath, 0, noArgs);
    if (contents != encoded) {
        Logf("ERROR CHAT input mismatch token=%s got_len=%zu expected_len=%zu",
             token.c_str(), contents.size(), encoded.size());
        LeaveCriticalSection(g_aptLock);
        return false;
    }

    CallAptFunction("CHAT-SEND", "sendButtonClicked", kChatComponentPath, 0,
                    noArgs);
    std::string after = CallAptFunction("CHAT-AFTER", "getContents",
                                        kChatInputPath, 0, noArgs);
    LeaveCriticalSection(g_aptLock);
    Logf("SENT-CHAT token=%s method=ChatComponent.sendButtonClicked "
         "input_after=\"%s\"", token.c_str(), after.c_str());
    return true;
}

void UiTick() {
    if (InterlockedCompareExchange(&g_active, 0, 0) == 0) return;
    DWORD now = GetTickCount();
    DWORD elapsed = now - g_sessionStart;

    if (!g_selftestDone) {
        g_selftestDone = true;
        const char* noArgs[1] = {"0"};
        if (g_aptLock) EnterCriticalSection(g_aptLock);
        CallAptFunction("SELFTEST", "getDepth", kChatComponentPath, 0, noArgs);
        CallAptFunction("SELFTEST", "getDepth", kChatInputPath, 0, noArgs);
        if (g_aptLock) LeaveCriticalSection(g_aptLock);
    }

    if (g_burstSent < g_burstTotal &&
        elapsed >= (ULONGLONG)g_burstSent * kBurstIntervalMs) {
        unsigned seq = g_sequence++;
        char hex[kTokenHexLen + 1];
        snprintf(hex, sizeof(hex), "%04X%04X", (unsigned)g_sessionTag,
                 seq & 0xFFFFu);
        std::string token;
        token.reserve(kTokenLen);
        token.append(kTokenPrefix, kPrefixLen);
        token.append(hex, kTokenHexLen);
        {
            EnterCriticalSection(&g_stateLock);
            g_own.insert(token);
            LeaveCriticalSection(&g_stateLock);
        }
        ++g_burstSent;
        if (SendViaChatComponent(token)) {
            ++g_sent;
            Logf("SENT seq=%u token=%s burst=%u/%u "
                 "method=ChatComponent.sendButtonClicked",
                 seq, token.c_str(), g_burstSent, g_burstTotal);
        } else {
            Logf("SEND-FAIL seq=%u token=%s burst=%u/%u",
                 seq, token.c_str(), g_burstSent, g_burstTotal);
        }
    }
}

LRESULT CALLBACK GetMessageHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam != 0 &&
        InterlockedCompareExchange(&g_uiEnabled, 0, 0) != 0) {
        MSG* msg = reinterpret_cast<MSG*>(lParam);
        if (msg->message == g_tickMessage && msg->hwnd == g_gameWindow) {
            // Prevent the game's window procedure from seeing our private
            // registered message; WM_NULL is harmless when dispatched.
            msg->message = WM_NULL;
            InterlockedExchange(&g_tickPending, 0);
            if (InterlockedCompareExchange(&g_uiEntered, 1, 0) == 0) {
                UiTick();
                InterlockedIncrement(&g_uiTicks);
                InterlockedExchange(&g_uiEntered, 0);
            }
        }
    }
    return CallNextHookEx(g_hook, code, wParam, lParam);
}

bool PostUiTick() {
    if (InterlockedCompareExchange(&g_tickPending, 1, 0) != 0) {
        return true;
    }
    if (!PostMessageW(g_gameWindow, g_tickMessage, 0, 0)) {
        InterlockedExchange(&g_tickPending, 0);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Worker
// ---------------------------------------------------------------------------

bool OpenLogFile() {
    wchar_t modulePath[2048] = {};
    DWORD n = GetModuleFileNameW(g_self, modulePath,
                                 (DWORD)(sizeof(modulePath) / sizeof(modulePath[0])));
    if (n == 0 || n >= (DWORD)(sizeof(modulePath) / sizeof(modulePath[0]))) {
        return false;
    }
    wchar_t* slash = wcsrchr(modulePath, L'\\');
    if (!slash) return false;
    *(slash + 1) = L'\0';
    g_logPath = modulePath;
    g_logPath += L"chat_probe.log";
    g_log = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    return g_log != INVALID_HANDLE_VALUE;
}

bool EnsureSessionMutex() {
    wchar_t name[96];
    swprintf(name, sizeof(name) / sizeof(name[0]), L"Local\\RA3ChatProbe_%lu",
             (unsigned long)GetCurrentProcessId());
    g_instanceMutex = CreateMutexW(nullptr, TRUE, name);
    if (!g_instanceMutex) return false;
    return GetLastError() != ERROR_ALREADY_EXISTS;
}

bool InitRandom() {
    HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
    RtlGenRandomFn fn = advapi
        ? (RtlGenRandomFn)GetProcAddress(advapi, "SystemFunction036")
        : nullptr;
    unsigned char bytes[2] = {};
    bool ok = false;
    if (fn) {
        ok = fn(bytes, sizeof(bytes)) != FALSE;
    }
    if (!ok) {
        ULONGLONG v = GetTickCount64() ^ (ULONGLONG)GetCurrentProcessId() ^
                      (ULONGLONG)GetCurrentThreadId();
        LARGE_INTEGER qpc;
        if (QueryPerformanceCounter(&qpc)) v ^= (ULONGLONG)qpc.QuadPart;
        bytes[0] = (unsigned char)(v & 0xFF);
        bytes[1] = (unsigned char)((v >> 8) & 0xFF);
    }
    g_sessionTag = (std::uint16_t)(bytes[0] | ((std::uint16_t)bytes[1] << 8));
    return true;
}

void ScanForPeers(DWORD sessionStart) {
    ScanStats stats;
    std::vector<std::string> found = ScanProcessMemory(&stats);
    std::vector<std::string> newPeers;
    {
        EnterCriticalSection(&g_stateLock);
        for (const auto& t : found) {
            if (g_baseline.find(t) != g_baseline.end()) continue;
            if (g_own.find(t) != g_own.end()) continue;
            if (g_peerSeen.insert(t).second) newPeers.push_back(t);
        }
        LeaveCriticalSection(&g_stateLock);
    }
    for (const auto& t : newPeers) {
        Logf("RX-PEER token=%s", t.c_str());
    }
    if (!newPeers.empty()) {
        Logf("SCAN found=%zu bytes=%llu ms=%llu elapsed_ms=%lu",
             newPeers.size(), (unsigned long long)stats.bytes,
             (unsigned long long)stats.ms,
             (unsigned long)(GetTickCount() - sessionStart));
    }
}

bool RunBaseline() {
    ScanStats stats;
    std::vector<std::string> baseline = ScanProcessMemory(&stats);
    {
        EnterCriticalSection(&g_stateLock);
        g_baseline.clear();
        for (const auto& t : baseline) g_baseline.insert(t);
        LeaveCriticalSection(&g_stateLock);
    }
    Logf("BASELINE tokens=%zu bytes=%llu ms=%llu", baseline.size(),
         (unsigned long long)stats.bytes,
         (unsigned long long)stats.ms);
    return true;
}

bool EnsureTriggerHook() {
    if (!SelectTriggerWindow()) {
        Logf("ERROR trigger: no visible game window");
        return false;
    }
    HWND target = g_bestWindow.hwnd;
    DWORD tid = g_bestWindow.tid;
    if (g_hook && g_gameWindow == target && g_gameWindowTid == tid &&
        IsWindow(target)) {
        InterlockedExchange(&g_uiEnabled, 1);
        Logf("HOOK reuse hwnd=0x%X tid=%lu tick_msg=0x%X",
             (unsigned)(uintptr_t)target, (unsigned long)tid,
             (unsigned)g_tickMessage);
        return true;
    }

    InterlockedExchange(&g_uiEnabled, 0);
    for (int i = 0;
         i < 100 && InterlockedCompareExchange(&g_uiEntered, 0, 0) != 0; ++i) {
        Sleep(10);
    }
    if (g_hook) {
        if (!UnhookWindowsHookEx(g_hook)) {
            Logf("ERROR UnhookWindowsHookEx failed err=%lu",
                 (unsigned long)GetLastError());
        }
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
    Logf("HOOK installed hwnd=0x%X tid=%lu tick_msg=0x%X class=\"%s\" title=\"%s\"",
         (unsigned)(uintptr_t)target, (unsigned long)tid,
         (unsigned)g_tickMessage,
         WideToUtf8(g_bestWindow.className.c_str()).c_str(),
         WideToUtf8(g_bestWindow.title.c_str()).c_str());
    return true;
}

DWORD WINAPI WorkerThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (!EnsureSessionMutex()) {
        return 0;
    }

    if (!OpenLogFile()) {
        return 0;
    }
    g_logEnabled = true;
    Logf("BEGIN chat_probe=0.4 session=0x%08X", (unsigned)GetCurrentProcessId());

    HMODULE game = FindGameModule();
    if (!game || !ValidateGameAndResolveTarget(game, &g_aptInvoke)) {
        Logf("END unsupported_or_missing_game");
        return 0;
    }
    InitRandom();
    g_tickMessage = RegisterWindowMessageW(L"RA3ChatProbeUiTick_20261227");
    if (!g_tickMessage) {
        Logf("ERROR RegisterWindowMessage failed err=%lu", (unsigned long)GetLastError());
        Logf("END no_tick_message");
        return 0;
    }
    Logf("READY hotkey=F8 tag=%04X prefix=%s burst=%u burst_interval_ms=%llu "
         "session_ms=%llu send=ChatComponent.sendButtonClicked",
         (unsigned)g_sessionTag, kTokenPrefix, kBurstCount,
         (unsigned long long)kBurstIntervalMs,
         (unsigned long long)kSessionDurationMs);

    bool wasDown = (GetAsyncKeyState(kTriggerVk) & 0x8000) != 0;
    for (;;) {
        bool down = (GetAsyncKeyState(kTriggerVk) & 0x8000) != 0;
        bool pressed = down && !wasDown;
        wasDown = down;

        if (pressed) {
            if (InterlockedCompareExchange(&g_active, 0, 0) != 0) {
                Logf("HOTKEY F8 ignored (session active)");
            } else {
                Logf("HOTKEY F8 pressed pid=%lu",
                     (unsigned long)GetCurrentProcessId());
                if (!ResolveAptLock()) {
                    Logf("ERROR APT lock unavailable at F8; will retry during send");
                }
                if (!EnsureTriggerHook()) {
                    Logf("ERROR trigger aborted: window/hook unavailable");
                } else if (!RunBaseline()) {
                    Logf("ERROR trigger aborted: baseline failed");
                } else {
                    DWORD sessionStart = GetTickCount();
                    unsigned sessionSentStart = g_sent;
                    ULONGLONG nextScan =
                        GetTickCount64() + kMemoryScanIntervalMs;
                    ULONGLONG sessionEnd =
                        GetTickCount64() + kSessionDurationMs;
                    LONG uiTicksAtTrigger =
                        InterlockedCompareExchange(&g_uiTicks, 0, 0);
                    bool postFailedLogged = false;
                    bool noTickWarned = false;

                    g_sessionStart = sessionStart;
                    g_burstTotal = kBurstCount;
                    g_burstSent = 0;
                    InterlockedExchange(&g_active, 1);
                    Logf("TRIGGER F8 hwnd=0x%X tid=%lu burst=%u "
                         "interval_ms=%llu session_ms=%llu",
                         (unsigned)(uintptr_t)g_gameWindow,
                         (unsigned long)g_gameWindowTid, kBurstCount,
                         (unsigned long long)kBurstIntervalMs,
                         (unsigned long long)kSessionDurationMs);
                    if (!PostUiTick()) {
                        Logf("ERROR initial trigger PostMessage failed err=%lu",
                             (unsigned long)GetLastError());
                    }

                    for (;;) {
                        bool activeDown =
                            (GetAsyncKeyState(kTriggerVk) & 0x8000) != 0;
                        bool activePressed = activeDown && !wasDown;
                        wasDown = activeDown;
                        if (activePressed) {
                            Logf("HOTKEY F8 ignored (session active)");
                        }

                        ULONGLONG now = GetTickCount64();
                        if (now >= nextScan) {
                            ScanForPeers(sessionStart);
                            nextScan = now + kMemoryScanIntervalMs;
                        }
                        if (!PostUiTick() && !postFailedLogged) {
                            postFailedLogged = true;
                            Logf("ERROR PostMessage tick failed");
                        }
                        if (!noTickWarned &&
                            GetTickCount() - sessionStart >= 3000 &&
                            InterlockedCompareExchange(&g_uiTicks, 0, 0) ==
                                uiTicksAtTrigger) {
                            noTickWarned = true;
                            Logf("ERROR no UI-thread tick 3s after F8 hwnd=0x%X tid=%lu",
                                 (unsigned)(uintptr_t)g_gameWindow,
                                 (unsigned long)g_gameWindowTid);
                        }
                        if (now >= sessionEnd) {
                            ScanForPeers(sessionStart);
                            InterlockedExchange(&g_active, 0);
                            size_t peerCount = 0;
                            size_t baselineCount = 0;
                            size_t ownCount = 0;
                            {
                                EnterCriticalSection(&g_stateLock);
                                peerCount = g_peerSeen.size();
                                baselineCount = g_baseline.size();
                                ownCount = g_own.size();
                                LeaveCriticalSection(&g_stateLock);
                            }
                            Logf("SESSION-END sent_this_session=%u "
                                 "burst=%u/%u peer_tokens=%zu baseline=%zu "
                                 "own=%zu ui_ticks=%ld",
                                 g_sent - sessionSentStart, g_burstSent,
                                 g_burstTotal, peerCount, baselineCount,
                                 ownCount,
                                 (long)InterlockedCompareExchange(&g_uiTicks, 0, 0));
                            break;
                        }
                        Sleep(kUiPollIntervalMs);
                    }
                }
            }
        }
        Sleep(kHotkeyPollMs);
    }
}

} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_logLock);
        InitializeCriticalSection(&g_stateLock);
        HANDLE thread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
        return TRUE;
    }
    return TRUE;
}
