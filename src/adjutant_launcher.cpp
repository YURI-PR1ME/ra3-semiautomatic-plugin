// RA3 AI 副官 v2.7.1 单文件启动器 · Steam / 零售 1.12，原版 / 日冕自动识别
// 构建：见 build_win32.ps1（i686-w64-mingw32-g++ -m32 -mwindows）

#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------- simple log
static void LogLine(const char* fmt, ...) {
    char path[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) slash[1] = 0; else path[0] = 0;
    strncat(path, "adjutant_launcher.log", MAX_PATH - strlen(path) - 1);
    FILE* f = fopen(path, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static bool IsElevated() {
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hTok)) return false;
    TOKEN_ELEVATION te = {};
    DWORD sz = 0;
    bool ok = GetTokenInformation(hTok, TokenElevation, &te, sizeof(te), &sz) &&
              te.TokenIsElevated;
    CloseHandle(hTok);
    return ok;
}

static void TryEnableDebugPrivilege() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
        return;
    LUID luid;
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid)) {
        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(tok);
}

static int IntegrityRid() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return -1;
    BYTE buf[256];
    DWORD sz = 0;
    int rid = -1;
    if (GetTokenInformation(tok, TokenIntegrityLevel, buf, sizeof(buf), &sz)) {
        TOKEN_MANDATORY_LABEL* tml = (TOKEN_MANDATORY_LABEL*)buf;
        PSID sid = tml->Label.Sid;
        DWORD* sub = (DWORD*)GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
        if (sub) rid = (int)*sub;
    }
    CloseHandle(tok);
    return rid;
}

static int SeDebugAttr() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return -1;
    LUID luid;
    int attr = -2;
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid)) {
        DWORD sz = 0;
        GetTokenInformation(tok, TokenPrivileges, nullptr, 0, &sz);
        BYTE* buf = (BYTE*)malloc(sz);
        if (buf && GetTokenInformation(tok, TokenPrivileges, buf, sz, &sz)) {
            TOKEN_PRIVILEGES* tp = (TOKEN_PRIVILEGES*)buf;
            for (DWORD i = 0; i < tp->PrivilegeCount; ++i) {
                if (tp->Privileges[i].Luid.LowPart == luid.LowPart &&
                    tp->Privileges[i].Luid.HighPart == luid.HighPart) {
                    attr = (int)tp->Privileges[i].Attributes;
                }
            }
        }
        free(buf);
    }
    CloseHandle(tok);
    return attr;
}

// ------------------------------------------------------------ control block
#include "control.h"
#ifdef RA3_ONLINE_TIMING
#include "online_timing.h"
static HWND g_timingChoice=nullptr;
static HWND g_advance=nullptr;
#endif
#include "launcher_state.h"
#include "embedded_dlls.h"
#include "version.h"
#ifdef RA3_UNIFIED_LAUNCHER
#include "unified_mode.h"
static unified::Session g_session;
#endif

static const wchar_t* kProcName = L"ra3_1.12.game";
static HWND g_status = nullptr;
static HWND g_btnInject = nullptr;
static HWND g_btnAttach = nullptr;
static HWND g_btnDetach = nullptr;
static HWND g_btnPanel = nullptr;
static HWND g_btnPause = nullptr;
static DWORD g_pid = 0;
static HWND g_mode = nullptr;
#ifdef RA3_ONLINE_MERGE
static HWND g_nameEdit=nullptr, g_nameButton=nullptr;
static char g_nameValue[52]{};
static bool WriteNameFromUi(CtrlBlock* block,DWORD pid,LONG) {
    return SetFallbackName(block,pid,g_nameValue);
}
static void ApplyLocalName(HWND hwnd) {
    wchar_t text[128]{};
    const int size=GetWindowTextW(g_nameEdit,text,128);
    bool ok=size<=48 && (!size || (text[0]>32 && text[size-1]>32));
    for (int i=0;i<size;++i)
        if (text[i]<32 || text[i]==127 || text[i]==0xfeff) ok=false;
    const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,-1,
                                        g_nameValue,sizeof g_nameValue,nullptr,nullptr);
    if (!ok || bytes<1 || bytes>49) {
        MessageBoxW(hwnd,L"请填写准确的本机游戏昵称，最多 48 个 UTF-8 字节，首尾不留空格。",L"备用昵称",MB_ICONWARNING);
        return;
    }
    if (!WriteCtrl(g_pid,WriteNameFromUi,0,sizeof(CtrlBlock))) {
        MessageBoxW(hwnd,L"昵称未应用，请确认副官已加载再试。",L"备用昵称",MB_ICONWARNING);
        return;
    }
    LogLine("name: session fallback bytes=%d",bytes-1);
    SetWindowTextW(g_nameButton,L"已应用");
}
#endif
static HWND g_combo = nullptr;
static bool g_dllLoaded = false;
static CtrlBlock g_last = {};
static bool g_multipleGames = false;
static HANDLE g_runtimeMap = nullptr;

#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

// ProcessCommandLineInformation (class 60) returns UNICODE_STRING followed by
// the text in the caller's buffer. Reading is enough to tell the stock game
// (no -modConfig) from the tested Corona client launch.
struct ProcessCommandLine {
    USHORT length, maximum;
    PWSTR buffer;
};
typedef LONG (NTAPI *NtQueryInformationProcessFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);

static bool ReadGameCommandLine(DWORD pid, std::wstring& out) {
    out.clear();
    if (!pid) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!process) return false;
    bool ok = false;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto query = ntdll ? reinterpret_cast<NtQueryInformationProcessFn>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQueryInformationProcess"))) : nullptr;
    if (query) {
        ULONG needed = 0;
        query(process, 60, nullptr, 0, &needed);
        if (needed >= sizeof(ProcessCommandLine) && needed <= 32768) {
            std::vector<unsigned char> buffer(needed + sizeof(wchar_t));
            ULONG written = 0;
            const LONG status = query(process, 60, buffer.data(), (ULONG)buffer.size(), &written);
            if (status >= 0) {
                const ProcessCommandLine* text =
                    reinterpret_cast<const ProcessCommandLine*>(buffer.data());
                const unsigned char* begin = reinterpret_cast<const unsigned char*>(text->buffer);
                const unsigned char* end = buffer.data() + buffer.size();
                if (text->length && (text->length & 1) == 0 &&
                    begin >= buffer.data() + sizeof(ProcessCommandLine) &&
                    begin + text->length <= end) {
                    out.assign(text->buffer, text->length / sizeof(wchar_t));
                    ok = !out.empty();
                }
            }
        }
    }
    CloseHandle(process);
    return ok;
}

// -1 unreadable, 0 stock, 1 tested Corona, 2 unsupported configuration.
static LONG DetectGameEdition(DWORD pid) {
    static DWORD cachedPid = 0;
    static LONG cached = -1;
    static bool known = false;
    if (!pid) return -1;
    if (!known || cachedPid != pid) {
        cachedPid = pid;
        cached = -1;
        known = true;
        std::wstring line;
        if (ReadGameCommandLine(pid, line)) {
            const auto edition = corona::detect(line.c_str());
            cached = edition == corona::Edition::Stock ? 0 :
                     edition == corona::Edition::Corona ? 1 : 2;
            LogLine("detect: pid=%lu edition=%ld", (unsigned long)pid, cached);
        } else {
            LogLine("detect: pid=%lu command line unreadable", (unsigned long)pid);
        }
    }
    return cached;
}

// Read the running game's PE TimeDateStamp to choose the matching DLL.
static uint32_t Read32(const unsigned char* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

static bool ReadGameImagePath(DWORD pid, std::wstring& out) {
    out.clear();
    if (!pid) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[1024] = {0};
    DWORD length = 1024;
    const bool ok = QueryFullProcessImageNameW(process, 0, path, &length) != FALSE;
    CloseHandle(process);
    if (!ok || !length) return false;
    out.assign(path, length);
    return true;
}

static LONG ReadGameBuild(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return BUILD_UNKNOWN;
    unsigned char header[0x400] = {0};
    DWORD got = 0;
    const bool ok = ReadFile(file, header, sizeof(header), &got, nullptr) != FALSE;
    CloseHandle(file);
    if (!ok || got < 0x40) return BUILD_UNKNOWN;
    const uint32_t pe = Read32(header + 0x3c);
    if (pe < 0x40 || pe + 0x10 > got || std::memcmp(header + pe, "PE\0\0", 4) != 0)
        return BUILD_UNKNOWN;
    const uint32_t stamp = Read32(header + pe + 8);
    if (stamp == 0x50185C01u) return BUILD_STEAM;
    if (stamp == 0x4A53BB67u) return BUILD_RETAIL;
    return BUILD_UNKNOWN;
}

static LONG DetectGameBuild(DWORD pid) {
    static DWORD cachedPid = 0;
    static LONG cached = BUILD_UNKNOWN;
    static bool known = false;
    if (!pid) return BUILD_UNKNOWN;
    if (!known || cachedPid != pid) {
        cachedPid = pid;
        cached = BUILD_UNKNOWN;
        known = true;
        std::wstring path;
        if (ReadGameImagePath(pid, path)) {
            cached = ReadGameBuild(path);
            LogLine("build: pid=%lu %s", (unsigned long)pid,
                    cached == BUILD_STEAM ? "steam-2012" :
                    cached == BUILD_RETAIL ? "retail-2009" : "unknown");
        } else {
            LogLine("build: pid=%lu image path unreadable", (unsigned long)pid);
        }
    }
    return cached;
}

struct EmbeddedDll {
    LONG build;
    int resource;
    const wchar_t* fileName;
    const char* logName;
};

static const EmbeddedDll kEmbeddedDlls[] = {
    {BUILD_STEAM, IDR_ADJUTANT_STEAM, L"adjutant.dll", "steam-2012"},
    {BUILD_RETAIL, IDR_ADJUTANT_RETAIL, L"adjutant_retail.dll", "retail-2009"},
};

static const EmbeddedDll* FindEmbeddedDll(LONG build) {
#ifdef RA3_UNIFIED_LAUNCHER
    static const EmbeddedDll solo[] = {
        {BUILD_STEAM, IDR_ADJUTANT_SOLO_STEAM, L"adjutant.dll", "solo-steam-2012"},
        {BUILD_RETAIL, IDR_ADJUTANT_SOLO_RETAIL, L"adjutant_retail.dll", "solo-retail-2009"},
    };
    if (g_session.mode == unified::Mode::None) return nullptr;
    if (g_session.mode == unified::Mode::Solo) {
        for (const auto& dll : solo)
            if (dll.build == build) return &dll;
        return nullptr;
    }
#endif
    for (const auto& dll : kEmbeddedDlls)
        if (dll.build == build) return &dll;
    return nullptr;
}

// The launcher ships with both game-build DLLs in its resource section. Only
// the matching one is written to %TEMP% for LoadLibrary; the distribution
// itself stays a single EXE.
static bool EnsureDirectory(const std::wstring& path) {
    if (CreateDirectoryW(path.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

static uint64_t PayloadHash(const unsigned char* data, DWORD size) {
    uint64_t hash = 1469598103934665603ull;
    for (DWORD i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static bool FileMatches(const std::wstring& path, const unsigned char* data, DWORD size) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER actual = {};
    bool ok = GetFileSizeEx(file, &actual) && actual.QuadPart == (LONGLONG)size;
    unsigned char block[16384];
    DWORD offset = 0;
    while (ok && offset < size) {
        const DWORD want = (size - offset < sizeof(block)) ? size - offset : sizeof(block);
        DWORD got = 0;
        ok = ReadFile(file, block, want, &got, nullptr) && got == want &&
             std::memcmp(block, data + offset, want) == 0;
        offset += got;
    }
    CloseHandle(file);
    return ok && offset == size;
}

static bool ExtractEmbeddedDll(const EmbeddedDll& dll, std::wstring& outPath) {
    HMODULE self = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(dll.resource),
                              MAKEINTRESOURCEW(10)); // RT_RCDATA
    if (!res) {
        LogLine("extract: resource %d missing", dll.resource);
        return false;
    }
    DWORD size = SizeofResource(self, res);
    HGLOBAL loaded = LoadResource(self, res);
    const unsigned char* data = static_cast<const unsigned char*>(
        loaded ? LockResource(loaded) : nullptr);
    if (!data || !size) {
        LogLine("extract: resource %d unreadable", dll.resource);
        return false;
    }

    wchar_t temp[MAX_PATH] = {0};
    const DWORD tempLength = GetTempPathW(MAX_PATH, temp);
    if (!tempLength || tempLength >= MAX_PATH) {
        LogLine("extract: temp directory unavailable err=%lu",
                (unsigned long)GetLastError());
        return false;
    }
    std::wstring base(temp);
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base += L'\\';
    wchar_t leaf[48] = {0};
    swprintf(leaf, 48, L"RA3Adjutant-%016llX",
             (unsigned long long)PayloadHash(data, size));
    const std::wstring root = base + L"RA3Adjutant";
    const std::wstring dir = root + L"\\" + leaf;
    if (!EnsureDirectory(root) || !EnsureDirectory(dir)) {
        LogLine("extract: directory %ls unavailable err=%lu", dir.c_str(),
                (unsigned long)GetLastError());
        return false;
    }
    outPath = dir + L"\\" + dll.fileName;
    if (FileMatches(outPath, data, size)) return true;

    HANDLE file = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        LogLine("extract: create %ls failed err=%lu", outPath.c_str(),
                (unsigned long)GetLastError());
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(file, data, size, &written, nullptr) && written == size;
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(outPath.c_str());
        LogLine("extract: write %ls failed err=%lu", outPath.c_str(),
                (unsigned long)GetLastError());
        return false;
    }
    LogLine("extract: %s resource=%d bytes=%lu", dll.logName, dll.resource,
            (unsigned long)size);
    return true;
}

static void PublishLauncherDirectory() {
    wchar_t exe[MAX_PATH] = {0};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!length || length >= MAX_PATH) {
        LogLine("runtime: launcher path unavailable err=%lu",
                (unsigned long)GetLastError());
        return;
    }
    std::wstring dir(exe);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;
    dir.resize(slash + 1);
    g_runtimeMap = PublishRuntimeDirectory(dir.c_str());
    if (!g_runtimeMap)
        LogLine("runtime: log directory publish failed err=%lu",
                (unsigned long)GetLastError());
}

// ------------------------------------------------------------------ helpers
struct FindWinCtx { DWORD pid; HWND hwnd; };

static BOOL CALLBACK FindGameWindowCb(HWND h, LPARAM lp) {
    const FindWinCtx* ctx = reinterpret_cast<const FindWinCtx*>(lp);
    if (!IsWindowVisible(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == ctx->pid && GetWindowTextLengthW(h) > 0) {
        reinterpret_cast<FindWinCtx*>(lp)->hwnd = h;
        return FALSE;
    }
    return TRUE;
}

static HWND FindGameWindow(DWORD pid) {
    FindWinCtx ctx = {pid, nullptr};
    EnumWindows(FindGameWindowCb, (LPARAM)&ctx);
    return ctx.hwnd;
}

static DWORD FindGamePid() {
    g_multipleGames = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof(pe);
        DWORD pid = 0;
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, kProcName) == 0) {
                    if (pid) {
                        pid = 0;
                        g_multipleGames = true;
                        break;
                    }
                    pid = pe.th32ProcessID;
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        if (pid) return pid;
    }
    return 0;
}

static bool IsDllLoaded(DWORD pid) {
    if (!pid) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me;
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, L"adjutant.dll") == 0 ||
                _wcsicmp(me.szModule, L"adjutant_retail.dll") == 0 ||
                _wcsicmp(me.szModule, L"adjutant_v2.dll") == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

static void ChooseNext(bool enabled) {
    if (!WriteNext(g_pid, enabled))
        MessageBoxW(nullptr, L"下局设置未写入，请查看启动器的连接状态。", L"RA3 AI 副官", MB_ICONWARNING);
}

static void ChooseDifficulty() {
    if (!g_combo) return;
    LRESULT sel = SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
    if (sel < 0) return;
    if (!WriteDifficulty(g_pid, (LONG)sel))
        MessageBoxW(nullptr, L"难度设置未写入，请查看启动器的连接状态。", L"RA3 AI 副官", MB_ICONWARNING);
}

static bool StatusFromGame(DWORD pid) {
    CtrlBlock status{};
    if (!pid || ReadCtrl(&status) != ERROR_SUCCESS) return false;
#ifdef RA3_UNIFIED_LAUNCHER
    return ControlVersionOk(status.version) && status.process == (LONG)pid &&
           unified::fromVersion(status.version) == g_session.mode;
#else
    return status.version == STATUS_VERSION && status.process == (LONG)pid;
#endif
}

// Fallback injection when OpenProcess is denied: SetWindowsHookEx with a
// WH_GETMESSAGE hook on the game's GUI thread makes Windows load this DLL
// into the game (no OpenProcess / WriteProcessMemory needed).
static bool InjectByHook(DWORD pid, const std::wstring& dllPath) {
    HWND hwnd = FindGameWindow(pid);
    if (!hwnd) { LogLine("hook: no game window pid=%lu", (unsigned long)pid); return false; }
    DWORD tid = GetWindowThreadProcessId(hwnd, nullptr);
    if (!tid) { LogLine("hook: no thread id"); return false; }
    HMODULE hm = LoadLibraryW(dllPath.c_str());
    if (!hm) {
        LogLine("hook: LoadLibrary failed err=%lu", (unsigned long)GetLastError());
        return false;
    }
    FARPROC proc = GetProcAddress(hm, "AdjHookProc");
    if (!proc) {
        LogLine("hook: AdjHookProc export not found");
        FreeLibrary(hm);
        return false;
    }
    HHOOK hk = SetWindowsHookExW(WH_GETMESSAGE, (HOOKPROC)proc, hm, tid);
    if (!hk) {
        LogLine("hook: SetWindowsHookEx failed err=%lu", (unsigned long)GetLastError());
        FreeLibrary(hm);
        return false;
    }
    PostThreadMessageW(tid, WM_NULL, 0, 0);
    Sleep(600);
    UnhookWindowsHookEx(hk);
    // The game process loaded its own copy via the hook; release ours so the
    // DLL file stays replaceable (it also keeps the launcher from locking it).
    FreeLibrary(hm);
    LogLine("hook: injected via WH_GETMESSAGE tid=%lu", (unsigned long)tid);
    for (int i = 0; i < 25; ++i) {
        Sleep(100);
        if (StatusFromGame(pid)) return true;
    }
    return false;
}

static bool InjectDll(bool quiet) {
    DWORD pid = FindGamePid();
    if (!pid) {
        if (!quiet) MessageBoxW(nullptr, L"找不到 ra3_1.12.game 进程。请先启动游戏并停留在主菜单。",
                    L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
#ifdef RA3_UNIFIED_LAUNCHER
    if (pid!=g_pid || !g_session.busy || g_session.mode==unified::Mode::None) return false;
#endif
    const LONG build = DetectGameBuild(pid);
    const EmbeddedDll* dll = FindEmbeddedDll(build);
    if (!dll) {
        LogLine("inject: pid=%lu unknown game build", (unsigned long)pid);
        if (!quiet) MessageBoxW(nullptr,
                    L"无法确认游戏是 Steam 1.12 还是零售 1.12，未加载副官。\r\n"
                    L"请核对 Data\\ra3_1.12.game 的版本。",
                    L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
    std::wstring path;
    if (!ExtractEmbeddedDll(*dll, path) ||
        GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        wchar_t mb[600];
        swprintf(mb, 600,
                 L"无法释放内置的 %ls 副官组件。\r\n请检查 %%TEMP%% 目录是否可写。",
                 dll->fileName);
        if (!quiet) MessageBoxW(nullptr, mb, L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
    LogLine("inject: pid=%lu build=%s dll=%ls elevated=%d rid=0x%X seDebug=0x%X",
            (unsigned long)pid, build == BUILD_RETAIL ? "retail-2009" : "steam-2012",
            path.c_str(), IsElevated() ? 1 : 0,
            (unsigned)IntegrityRid(), (unsigned)SeDebugAttr());
    HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                               PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                               FALSE, pid);
    if (!hProc) {
        DWORD e = GetLastError();
        LogLine("inject: OpenProcess failed err=%lu", (unsigned long)e);
        if (InjectByHook(pid, path)) {
            g_dllLoaded = true;
            LogLine("control: connected, pid=%lu", pid);
            return true;
        }
        wchar_t buf[256];
        swprintf(buf, 256,
                 L"OpenProcess 失败 (%lu)。\n如果游戏是管理员权限运行，请以管理员身份运行本启动器。",
                 (unsigned long)e);
        if (!quiet) MessageBoxW(nullptr, buf, L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
    const size_t sz = (path.size() + 1) * sizeof(wchar_t);
    void* mem = VirtualAllocEx(hProc, nullptr, sz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) {
        LogLine("inject: VirtualAllocEx failed err=%lu", (unsigned long)GetLastError());
        CloseHandle(hProc);
        if (!quiet) MessageBoxW(nullptr, L"VirtualAllocEx 失败", L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
    WriteProcessMemory(hProc, mem, path.c_str(), sz, nullptr);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    LPTHREAD_START_ROUTINE load = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
    HANDLE th = CreateRemoteThread(hProc, nullptr, 0, load, mem, 0, nullptr);
    if (!th) {
        LogLine("inject: CreateRemoteThread failed err=%lu", (unsigned long)GetLastError());
        VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        if (!quiet) MessageBoxW(nullptr, L"CreateRemoteThread 失败", L"RA3 AI 副官", MB_ICONERROR);
        return false;
    }
    WaitForSingleObject(th, 5000);
    CloseHandle(th);
    VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
    CloseHandle(hProc);
    g_dllLoaded = false;
    for (int i = 0; i < 25; ++i) {
        Sleep(100);
        g_pid = FindGamePid();
        if (StatusFromGame(pid) || IsDllLoaded(pid)) {
            g_dllLoaded = true;
            break;
        }
    }
    if (!g_dllLoaded) {
        LogLine("inject: load not confirmed");
        if (!quiet) MessageBoxW(nullptr,
                    L"注入返回了，但进程里没有对应的副官 DLL（可能被安全软件拦截，或架构不对）。",
                    L"RA3 AI 副官", MB_ICONWARNING);
        return false;
    }
    LogLine("module: detected, pid=%lu; checking control status", pid);
    return true;
}

// --------------------------------------------------------------------- UI
#ifdef RA3_UNIFIED_LAUNCHER
#include "unified_ui.inl"
#endif
static void RenderUi(Link link, DWORD err, LONG localEdition, LONG localBuild) {
#ifdef RA3_UNIFIED_LAUNCHER
    g_session.update(g_pid,link,g_last.version,g_multipleGames);
    const bool solo=g_session.mode==unified::Mode::Solo;
#endif
    const bool ready = link == Link::Ready;
    static int previous = -1;
    static DWORD previousPid = 0, previousError = 0;
    static LONG previousState = -1, previousSeq = -1, previousNext = -1, previousDiff = -1, previousIssue=-1;
    if (previous != (int)link || previousPid != g_pid || previousError != err ||
        previousState != g_last.state || previousSeq != g_last.tick ||
        previousNext != g_last.nextEnabled || previousDiff != g_last.nextDifficulty ||
        previousIssue!=g_last.issue) {
        LogLine("status: pid=%lu read=%lu version=%ld owner=%ld installed=%ld seq=%ld state=%ld next=%ld diff=%ld build=%ld env=%ld issue=%ld reason=%s",
                g_pid, err, g_last.version, g_last.process, g_last.installed,
                g_last.tick, g_last.state, g_last.nextEnabled, g_last.nextDifficulty,
                g_last.build, g_last.env, g_last.issue,corona::name(corona::Reason(g_last.issue)));
        previousIssue=g_last.issue;
        previous = (int)link;
        previousPid = g_pid;
        previousError = err;
        previousState = g_last.state;
        previousSeq = g_last.tick;
        previousNext = g_last.nextEnabled;
        previousDiff = g_last.nextDifficulty;
    }
    const wchar_t* result = L"等待开局";
    if (ready) {
        switch (g_last.state) {
#ifdef RA3_ONLINE_BETA
#if defined(RA3_ONLINE_PRESET) || defined(RA3_ONLINE_MERGE)
            case SETUP_CHECK_TEAMS: result=L"副官已创建，正在检查队伍"; break;
            case SETUP_TEAMS_MISSING: result=L"队伍未就绪，请保留日志"; break;
            case SETUP_MERGE_SKIPPED: result=L"准备房配置未匹配，已跳过创建"; break;
            case SETUP_PRESET_SKIPPED: result=L"需要参战真人槽位 2 和 3，本局跳过"; break;
#ifdef RA3_ONLINE_TIMING
            case SETUP_TIMING_WAIT: result=L"等待本局目标帧"; break;
            case SETUP_TIMING_SKIPPED: result=L"时机测试无效，请保留日志"; break;
#endif
#endif
            case SETUP_SYNC: result = L"正在同步各玩家设置"; break;
            case SETUP_SYNC_FAILED: result = L"设置未对齐，已跳过本局创建"; break;
#endif
            case SETUP_STARTED: result = L"正在创建副官"; break;
            case SETUP_READY: result = g_last.issue==corona::Production ?
                L"仅托管指定单位，建筑手控" : L"副官已创建"; break;
            case SETUP_DISABLED: result = L"已按设置跳过副官"; break;
            case SETUP_UNAVAILABLE: result = L"本地玩家尚未就绪"; break;
            case SETUP_EXISTING: result = L"检测到已有 AI，已跳过"; break;
            case SETUP_FAILED: result = L"副官未完整创建"; break;
            case SETUP_ISOLATION_FAILED: result = corona::message(g_last.issue); break;
        }
    }
#ifdef RA3_ONLINE_RECEIVER
    if (ready) result = L"设置码接收器已加载";
#endif
    wchar_t buf[640] = {};
    const wchar_t* text = nullptr;
#ifdef RA3_UNIFIED_LAUNCHER
    const wchar_t* waitPrompt=solo?L"请开始单机遭遇战或新的剧情任务。":L"请进入联机准备房。";
#elif defined(RA3_ONLINE_RECEIVER)
    const wchar_t* waitPrompt = L"接收器已加载，进入房间后自动发送设置码。";
#elif defined(RA3_ONLINE_ALPHA) || defined(RA3_ONLINE_BETA)
    const wchar_t* waitPrompt = L"等待开局，请开始一局联机对局。";
#else
    const wchar_t* waitPrompt = L"等待开局，请开始一局单机遭遇战。";
#endif
    switch (link) {
        case Link::Ready: {
            int n = 0;
#ifdef RA3_ONLINE_RECEIVER
            n += swprintf(buf + n, 640 - n,
                          L"已连接  ·  %ls  ·  %ls  ·  设置码接收器已加载\r\n",
                          BuildName(g_last.build), EnvName(g_last.env));
            const auto receiverNext = NextSettings(g_last);
            n += swprintf(buf + n, 640 - n,
                          L"本机  %ls  ·  %ls  ·  %ls   设置码 %03u\r\n",
                          receiverNext.enabled ? L"启用" : L"停用",
                          ModeName(receiverNext.mode),
                          DifficultyName(receiverNext.difficulty),
                          receiverNext.code());
            n += swprintf(buf + n, 640 - n,
                          L"进入房间后自动发送；面板显示其他玩家配置（测试用）。");
            break;
#endif
            n += swprintf(buf + n, 640 - n,
                         L"已连接  ·  %ls  ·  %ls  ·  开局回调已就绪\r\n%ls%ls",
                         BuildName(g_last.build), EnvName(g_last.env),
                         g_last.tick ? L"最近一次开局    " : L"",
                         g_last.tick ? result :
                         g_last.issue ? corona::message(g_last.issue) :
                         waitPrompt);
#ifdef RA3_ONLINE_PRESET
            if (g_last.state==SETUP_READY || g_last.state==SETUP_TEAMS_MISSING ||
                g_last.state==SETUP_CHECK_TEAMS)
                n += swprintf(buf+n,640-n,L"\r\n本机槽位 %d    %ls · %ls",
                    g_last.curMode==MODE_SELECTED ? 3 : 2,ModeName(g_last.curMode),DifficultyName(g_last.curDifficulty));
#ifdef RA3_ONLINE_TIMING
            {
                wchar_t current[32]{},next[32]{};
                timing::describe(g_last.timingCurrent,current);
                timing::describe(timing::target(g_last.timingPlan),next);
                n += swprintf(buf+n,640-n,L"\r\n本局目标 %ls     下局 %ls     进房前双方核对",current,next);
            }
#else
            n += swprintf(buf+n,640-n,L"\r\n双人预设已锁定，双方使用同一个程序。");
#endif
#elif defined(RA3_ONLINE_BETA)
#ifdef RA3_UNIFIED_LAUNCHER
            if (solo) {
                n += swprintf(buf+n,640-n,L"\r\n下局    %ls    %ls    %ls",
                    g_last.nextEnabled?L"启用":L"停用",ModeName(g_last.nextMode),
                    DifficultyName(g_last.nextDifficulty));
                if (g_last.state==SETUP_READY)
                    swprintf(buf+n,640-n,L"\r\n本局    %ls    %ls    AI %ls",
                        ModeName(g_last.curMode),DifficultyName(g_last.curDifficulty),
                        g_last.aiPaused?L"已暂停":L"运行中");
                break;
            }
#endif
            const auto next=NextSettings(g_last);
            n += swprintf(buf+n,640-n,L"\r\n下局    %ls    %ls    %ls    本槽码 %03u",
                         next.enabled?L"启用":L"停用",ModeName(next.mode),DifficultyName(next.difficulty),next.code());
            if (g_last.state==SETUP_READY)
                n += swprintf(buf+n,640-n,L"\r\n本局    %ls    %ls    本槽 AI %ls",
                    ModeName(g_last.curMode),DifficultyName(g_last.curDifficulty),
                    g_last.queue?L"等待分发":g_last.aiPaused?L"已暂停":L"运行中");
#ifdef RA3_ONLINE_MERGE
            n += swprintf(buf+n,640-n,L"\r\n开局前核对准备房面板上的人数、设置码和校验码。");
#else
            n += swprintf(buf+n,640-n,L"\r\n开局自动交换个人设置，面板显示各槽设置码。");
#endif
#else
            if (g_last.tick)
                n += swprintf(buf + n, 640 - n, L"    队列 %ls",
                              g_last.queue ? L"非空" : L"空");
#ifdef RA3_ONLINE_ALPHA
            n += swprintf(buf + n, 640 - n,
                         L"\r\n固定    所有人类槽位 · 全局托管 · 困难");
#else
            n += swprintf(buf + n, 640 - n,
                         L"\r\n下局    %ls    %ls    %ls",
                         g_last.nextEnabled ? L"启用" : L"停用",
                         DifficultyName(g_last.nextDifficulty), ModeName(g_last.nextMode));
#endif
            if (g_last.state==SETUP_READY)
                n += swprintf(buf + n, 640 - n, L"\r\n本局    %ls    %ls",
                              DifficultyName(g_last.curDifficulty), ModeName(g_last.curMode));
            if (g_last.tick && g_last.state==SETUP_READY)
                n += swprintf(buf + n, 640 - n, L"\r\nAI 状态 %ls",
                              g_last.aiPaused ? L"已暂停（可恢复）" : L"运行中");
#endif
            break;
        }
        case Link::NoGame: text = g_multipleGames ?
            L"检测到多份游戏进程。请只保留一份游戏，再加载副官。" :
            L"等待游戏启动。"; break;
        case Link::NotLoaded:
            if (localBuild == BUILD_UNKNOWN)
                swprintf(buf, 640,
                         L"已找到游戏，但无法确认是 Steam 1.12 还是零售 1.12 构建，未加载。\r\n"
                         L"请核对 Data\\ra3_1.12.game。");
#ifdef RA3_UNIFIED_LAUNCHER
            else
                swprintf(buf,640,L"已找到 %ls%ls。%ls",BuildName(localBuild),
                         localEdition==0?L" 原版":localEdition==1?L" 日冕 3.259":L"",
                         g_session.owner==g_pid ? L"正在等待副官状态，请勿重复加载。" :
                         L"进入主菜单后手动加载。");
#else
            else if (localEdition == 0)
                swprintf(buf, 640,
                         L"已找到 %ls 原版。进入主菜单后会自动加载；也可点击「加载副官」。",
                         BuildName(localBuild));
            else if (localEdition == 1)
                swprintf(buf, 640,
                         L"已找到 %ls 日冕 3.259。进入主菜单后点击「加载副官」。",
                         BuildName(localBuild));
            else if (localEdition == 2)
                swprintf(buf, 640,
                         L"已找到 %ls 游戏，但启动参数未通过环境识别。\r\n点击「加载副官」查看游戏端结果。",
                         BuildName(localBuild));
            else
                swprintf(buf, 640,
                         L"已找到 %ls 游戏。进入主菜单后点击「加载副官」。",
                         BuildName(localBuild));
#endif
            break;
        case Link::Missing: text = L"DLL 已加载，但状态通道尚未建立。\r\n若持续如此，请完全退出游戏后重开，并使用同一套文件。"; break;
        case Link::Denied: text = L"系统拒绝访问副官的状态通道（错误 5）。"; break;
        case Link::Invalid: text = L"副官状态数据无效，正在等待初始化。"; break;
        case Link::ReadFailed:
            swprintf(buf, 640, L"读取副官状态失败，Windows 错误码 %lu。", err);
            break;
        case Link::WrongVersion:
#ifdef RA3_UNIFIED_LAUNCHER
            swprintf(buf,640,L"游戏端通信版本 %ld 与统一版不兼容，请完全退出游戏后重开。",g_last.version);
#else
            swprintf(buf, 640, L"通信版本不一致（游戏端 %ld，启动器 %ld）。\r\n请完全退出游戏，使用同一套 DLL 和启动器。",
                     g_last.version, (LONG)STATUS_VERSION);
#endif
            break;
        case Link::WrongGame: text = L"状态通道属于另一个游戏进程。请检查是否开了两份游戏。"; break;
        case Link::Starting: text = L"已连接，正在等待开局回调就绪。"; break;
        case Link::SetupFailed:
            if (g_last.issue)
                swprintf(buf, 640, L"%ls。本局副官未启用。", corona::message(g_last.issue));
            else
                text = L"开局接口未通过版本检查，已停用。\r\n请核对 Steam / 零售 1.12 游戏文件，以及日冕版本。";
            break;
    }
    SetWindowTextW(g_status, text ? text : buf);
#ifndef RA3_UNIFIED_LAUNCHER
    EnableWindow(g_btnInject, link == Link::NotLoaded);
#ifdef RA3_ONLINE_MERGE
    static DWORD nameOwner=0;
    if (nameOwner!=g_pid) {
        nameOwner=g_pid;
        SetWindowTextW(g_nameEdit,L"");
        SetWindowTextW(g_nameButton,L"应用");
    }
    EnableWindow(g_nameEdit,ready);
    EnableWindow(g_nameButton,ready);
#endif
#endif
#ifdef RA3_ONLINE_TIMING
    EnableWindow(g_timingChoice,ready);
    EnableWindow(g_advance,ready);
    if (!SendMessageW(g_timingChoice,CB_GETDROPPEDSTATE,0,0)) {
        const LONG plan=ready ? g_last.timingPlan : timing::advance;
        if (SendMessageW(g_timingChoice,CB_GETCURSEL,0,0)!=timing::target(plan))
            SendMessageW(g_timingChoice,CB_SETCURSEL,timing::target(plan),0);
        SendMessageW(g_advance,BM_SETCHECK,(plan&timing::advance)?BST_CHECKED:BST_UNCHECKED,0);
    }
#endif
#ifdef RA3_ONLINE_PRESET
    EnableWindow(g_btnPanel,ready);
    EnableWindow(g_btnPause,ready && g_last.state==SETUP_READY && !PausePending(g_last) && g_last.cmd==CMD_NONE);
    SetWindowTextW(g_btnPause,g_last.queue ? L"等待游戏分发" :
                   g_last.aiPaused ? L"恢复本槽 AI" : L"暂停本槽 AI");
#elif defined(RA3_ONLINE_ALPHA)
    EnableWindow(g_btnAttach, FALSE);
    EnableWindow(g_btnDetach, FALSE);
    EnableWindow(g_btnPanel, ready);
    EnableWindow(g_btnPause, FALSE);
    EnableWindow(g_mode, FALSE);
    EnableWindow(g_combo, FALSE);
#else
    EnableWindow(g_btnAttach, ready && !g_last.nextEnabled);
    EnableWindow(g_btnDetach, ready && g_last.nextEnabled);
    EnableWindow(g_btnPanel, ready);
#ifdef RA3_ONLINE_BETA
    EnableWindow(g_btnPause,ready && g_last.state==SETUP_READY && !PausePending(g_last) && g_last.cmd==CMD_NONE);
#else
    EnableWindow(g_btnPause, ready && g_last.state==SETUP_READY);
#endif
    EnableWindow(g_mode,ready);
    if (ready && g_mode && !SendMessageW(g_mode,CB_GETDROPPEDSTATE,0,0) &&
        SendMessageW(g_mode,CB_GETCURSEL,0,0)!=g_last.nextMode)
        SendMessageW(g_mode,CB_SETCURSEL,g_last.nextMode,0);
    EnableWindow(g_combo, ready);
#ifndef RA3_UNIFIED_LAUNCHER
#ifdef RA3_ONLINE_BETA
    if (g_btnPause && (g_last.queue || g_last.cmd==CMD_PAUSE_AI || g_last.cmd==CMD_RESUME_AI))
        SetWindowTextW(g_btnPause,L"等待游戏分发");
    else
#endif
    if (g_btnPause)
        SetWindowTextW(g_btnPause, g_last.aiPaused ? L"④ 恢复 AI（本局）"
                                                    : L"④ 暂停 AI（本局）");
#endif
    if (ready && g_combo && !SendMessageW(g_combo,CB_GETDROPPEDSTATE,0,0) && g_last.nextDifficulty >= 0 && g_last.nextDifficulty <= 3) {
        LRESULT cur = SendMessageW(g_combo, CB_GETCURSEL, 0, 0);
        if (cur != g_last.nextDifficulty)
            SendMessageW(g_combo, CB_SETCURSEL, g_last.nextDifficulty, 0);
    }
#endif

#ifdef RA3_UNIFIED_LAUNCHER
    RefreshUnifiedControls(link,localBuild);
#else
    // Stock games auto-load at the main menu; the Corona client launch waits
    // for the button as in the verified 2.2 path. The build chooses the DLL.
    static DWORD autoTriedPid = 0;
    static RecentConnection recent;
    const DWORD now=GetTickCount();
    if (ready) recent.remember(g_pid,now);
    if (!g_pid) {
        autoTriedPid = 0;
    } else if (link==Link::NotLoaded && recent.closing(g_pid,now)) {
        // A closing game is not a new session. No automatic retry.
        autoTriedPid=g_pid;
    } else if (link == Link::NotLoaded && autoTriedPid != g_pid) {
        autoTriedPid = g_pid;
        if (localEdition == 0 && localBuild != BUILD_UNKNOWN) {
            LogLine("auto: %s stock game pid=%lu -> injecting",
                    localBuild == BUILD_RETAIL ? "retail-2009" : "steam-2012",
                    (unsigned long)g_pid);
            InjectDll(true);
        } else {
            LogLine("auto: game pid=%lu edition=%ld build=%ld -> manual load required",
                    (unsigned long)g_pid, localEdition, localBuild);
        }
    }
#endif
}

static void RefreshUi() {
    g_pid = FindGamePid();
    const DWORD err = g_pid ? ReadCtrl(&g_last) : ERROR_FILE_NOT_FOUND;
    if (!g_pid) g_last = {};
    const bool module = g_pid && err == ERROR_FILE_NOT_FOUND && IsDllLoaded(g_pid);
    const Link link = GetLink(g_pid, err, g_last, module);
    const bool detect = g_pid && link!=Link::Ready;
    RenderUi(link,err,detect ? DetectGameEdition(g_pid) : -1,detect ? DetectGameBuild(g_pid) : BUILD_UNKNOWN);
}

#ifdef RA3_UNIFIED_LAUNCHER
static void LoadSelected(HWND hwnd) {
    if (g_session.busy) return;
    // Serialize simultaneous clicks in two launcher windows. Re-read the
    // actual game & controller before honoring a possibly stale button.
    HANDLE guard=CreateMutexW(nullptr,FALSE,L"Local\\RA3AdjutantLoad");
    if (!guard) {
        MessageBoxW(hwnd,L"无法确认加载状态，请重新打开启动器。",L"RA3 AI 副官",MB_ICONWARNING);
        return;
    }
    const DWORD lock=WaitForSingleObject(guard,0);
    if (lock==WAIT_OBJECT_0 || lock==WAIT_ABANDONED) {
        const auto chosen=g_session.mode;
        const DWORD pid=g_pid;
        RefreshUi();
        if (pid && pid==g_pid && chosen==g_session.mode && IsWindowEnabled(g_btnInject)) {
            g_session.busy=true;
            RefreshUnifiedControls(Link::NotLoaded,BUILD_UNKNOWN);
            LogLine("unified: pid=%lu mode=%s",pid,chosen==unified::Mode::Solo?"solo":"online");
            if (InjectDll(false)) {
                g_session.owner=pid;
                g_session.loaded=chosen;
            }
            g_session.busy=false;
        }
        ReleaseMutex(guard);
    }
    CloseHandle(guard);
    RefreshUi();
}
#endif

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            RefreshUi();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
#ifdef RA3_UNIFIED_LAUNCHER
                case kSoloId:
                case kOnlineId:
                    if (HIWORD(wp)==BN_CLICKED && g_session.choose(LOWORD(wp)==kSoloId?
                            unified::Mode::Solo:unified::Mode::Online)) RefreshUi();
                    return 0;
                case 1: if (HIWORD(wp)==BN_CLICKED) LoadSelected(hwnd); return 0;
#else
                case 1: InjectDll(false); RefreshUi(); return 0;
#endif
#ifdef RA3_ONLINE_MERGE
                case 31:
                    if (HIWORD(wp)==EN_CHANGE && g_nameButton) SetWindowTextW(g_nameButton,L"应用");
                    return 0;
                case 32:
                    if (HIWORD(wp)==BN_CLICKED && IsWindowEnabled(g_nameButton)) ApplyLocalName(hwnd);
                    return 0;
#endif
#ifdef RA3_ONLINE_TIMING
                case 21:
                case 22: {
                    if ((LOWORD(wp)==21 && HIWORD(wp)!=CBN_SELCHANGE) ||
                        (LOWORD(wp)==22 && HIWORD(wp)!=BN_CLICKED)) return 0;
                    const LONG index=LONG(SendMessageW(g_timingChoice,CB_GETCURSEL,0,0));
                    const LONG plan=index | (SendMessageW(g_advance,BM_GETCHECK,0,0)==BST_CHECKED ?
                                             timing::advance : 0);
                    if (!WriteCtrl(g_pid,timing::choose,plan))
                        MessageBoxW(hwnd,L"下局时机未保存，请检查连接。",L"创建时机测试",MB_ICONWARNING);
                    else LogLine("timing: next=%ld auto=%d",index,int((plan&timing::advance)!=0));
                    RefreshUi();
                    return 0;
                }
#endif
#ifndef RA3_ONLINE_PRESET
                case 2: ChooseNext(true); RefreshUi(); return 0;
                case 3: ChooseNext(false); RefreshUi(); return 0;
#endif
                case 4: WriteCmd(g_pid, CMD_TOGGLE_PANEL); RefreshUi(); return 0;
                case 6: WriteCmd(g_pid, g_last.aiPaused ? CMD_RESUME_AI : CMD_PAUSE_AI);
                        RefreshUi(); return 0;
#ifndef RA3_ONLINE_PRESET
                case 7:
                    if (HIWORD(wp)==CBN_SELCHANGE) {
                        LONG mode=LONG(SendMessageW(g_mode,CB_GETCURSEL,0,0));
                        if (!WriteCtrl(g_pid,SetMode,mode))
                            MessageBoxW(hwnd,L"下局模式未写入，请检查连接。",L"RA3 AI 副官",MB_ICONWARNING);
                        RefreshUi();
                    }
                    return 0;
                case 5:
                    if (HIWORD(wp) == CBN_SELCHANGE) ChooseDifficulty();
                    return 0;
#endif
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
    // If the game runs elevated, a normal-integrity launcher gets
    // ERROR_ACCESS_DENIED (5) from OpenProcess. Relaunch ourselves elevated.
    if (!IsElevated()) {
        wchar_t exe[MAX_PATH] = {0};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        SHELLEXECUTEINFOW sei = { sizeof(sei) };
        sei.lpVerb = L"runas";
        sei.lpFile = exe;
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) return 0;
        // user declined UAC -> continue unelevated (injection will fail with a clear message)
    }
    TryEnableDebugPrivilege();
    PublishLauncherDirectory();
    LogLine("start: version=%s elevated=%d rid=0x%X seDebug=0x%X",
            ADJUTANT_VERSION, IsElevated() ? 1 : 0,
            (unsigned)IntegrityRid(), (unsigned)SeDebugAttr());
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"Ra3AdjutantLauncher";
    RegisterClassExW(&wc);

#ifdef RA3_UNIFIED_LAUNCHER
    RECT frame={0,0,520,522};
    AdjustWindowRect(&frame,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,FALSE);
#endif
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName,
#ifdef RA3_UNIFIED_LAUNCHER
    L"RA3 AI 副官 " ADJUTANT_VERSION_WIDE L"  ·  单机与联机",
#elif defined(RA3_ONLINE_MERGE)
    L"RA3 联机副官 " ADJUTANT_VERSION_WIDE L" · Steam 合并测试",
#elif defined(RA3_ONLINE_RECEIVER)
    L"RA3 联机设置码接收器 " ADJUTANT_VERSION_WIDE L" · 测试",
#elif defined(RA3_ONLINE_BETA)
    L"RA3 联机副官 " ADJUTANT_VERSION_WIDE L" · Steam / 分发版",
#elif defined(RA3_ONLINE_ALPHA)
    L"RA3 联机副官 " ADJUTANT_VERSION_WIDE
    L" · 多槽位 · 全局托管 · Steam / 分发版",
#else
    L"RA3 AI 副官 " ADJUTANT_VERSION_WIDE
    L" · 单文件 · 战网兼容 · Steam / 分发版",
#endif
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
#ifdef RA3_UNIFIED_LAUNCHER
                                CW_USEDEFAULT,CW_USEDEFAULT,frame.right-frame.left,frame.bottom-frame.top,
#else
                                CW_USEDEFAULT, CW_USEDEFAULT, 500, 488,
#endif
                                nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
#ifdef RA3_UNIFIED_LAUNCHER
    CreateUnifiedControls(hwnd,inst);
#else
    g_status = CreateWindowExW(0, L"STATIC", L"",
                               WS_CHILD | WS_VISIBLE | SS_LEFT,
                               16, 12, 460, 110, hwnd, (HMENU)100, inst, nullptr);
    g_btnInject  = CreateWindowExW(0, L"BUTTON",
#ifdef RA3_ONLINE_RECEIVER
                                   L"① 加载接收器",
#else
                                   L"① 加载副官",
#endif
                                   WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   16, 128, 120, 34, hwnd, (HMENU)1, inst, nullptr);
#ifdef RA3_ONLINE_PRESET
    g_btnPanel = CreateWindowExW(0,L"BUTTON",L"显示或隐藏面板",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,146,128,146,34,hwnd,(HMENU)4,inst,nullptr);
    g_btnPause = CreateWindowExW(0,L"BUTTON",L"暂停本槽 AI",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,302,128,148,34,hwnd,(HMENU)6,inst,nullptr);
#ifdef RA3_ONLINE_TIMING
    CreateWindowExW(0,L"STATIC",L"下局创建",WS_CHILD|WS_VISIBLE|SS_LEFT,
        16,183,82,24,hwnd,(HMENU)104,inst,nullptr);
    g_timingChoice=CreateWindowExW(0,L"COMBOBOX",L"",
        WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,
        100,178,150,290,hwnd,(HMENU)21,inst,nullptr);
    for (LONG i=0;i<=timing::last;++i) {
        wchar_t label[32]{};
        timing::describe(i,label);
        SendMessageW(g_timingChoice,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
    }
    g_advance=CreateWindowExW(0,L"BUTTON",L"逐局自动推进一档",
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,
        268,178,198,26,hwnd,(HMENU)22,inst,nullptr);
    CreateWindowExW(0,L"STATIC",L"槽 2  全局困难 102          槽 3  指定残酷 113",
        WS_CHILD|WS_VISIBLE|SS_LEFT,16,218,455,26,hwnd,(HMENU)103,inst,nullptr);
#else
    CreateWindowExW(0,L"STATIC",L"预设 1      游戏槽位 2         全局托管  ·  困难        102",
        WS_CHILD | WS_VISIBLE | SS_LEFT,16,181,455,26,hwnd,(HMENU)102,inst,nullptr);
    CreateWindowExW(0,L"STATIC",L"预设 2      游戏槽位 3         指定托管  ·  残酷        113",
        WS_CHILD | WS_VISIBLE | SS_LEFT,16,215,455,26,hwnd,(HMENU)103,inst,nullptr);
#endif
#else
    g_btnAttach  = CreateWindowExW(0, L"BUTTON",
#ifdef RA3_ONLINE_RECEIVER
                                   L"② 启用设置码",
#else
                                   L"② 下局启用",
#endif
                                   WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   146, 128, 130, 34, hwnd, (HMENU)2, inst, nullptr);
    g_btnDetach  = CreateWindowExW(0, L"BUTTON",
#ifdef RA3_ONLINE_RECEIVER
                                   L"③ 停用设置码",
#else
                                   L"③ 下局停用",
#endif
                                   WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   286, 128, 130, 34, hwnd, (HMENU)3, inst, nullptr);
    CreateWindowExW(0, L"STATIC",
#ifdef RA3_ONLINE_RECEIVER
                    L"设置难度：",
#else
                    L"副官难度（下一局）：",
#endif
                    WS_CHILD | WS_VISIBLE | SS_LEFT,
                    16, 178, 160, 22, hwnd, (HMENU)102, inst, nullptr);
    g_combo = CreateWindowExW(0, L"COMBOBOX", nullptr,
                              WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                              180, 174, 120, 130, hwnd, (HMENU)5, inst, nullptr);
    if (g_combo) {
        SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"简单");
        SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"普通");
        SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"困难");
        SendMessageW(g_combo, CB_ADDSTRING, 0, (LPARAM)L"残酷");
        SendMessageW(g_combo, CB_SETCURSEL, DIFF_HARD, 0);
    }
    g_btnPanel = CreateWindowExW(0, L"BUTTON", L"显示/隐藏面板",
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                 320, 172, 130, 30, hwnd, (HMENU)4, inst, nullptr);
    g_btnPause = CreateWindowExW(0, L"BUTTON", L"④ 暂停 AI（本局）",
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                 16, 214, 180, 34, hwnd, (HMENU)6, inst, nullptr);
    CreateWindowExW(0,L"STATIC",
#ifdef RA3_ONLINE_RECEIVER
                    L"设置模式",
#else
                    L"下局模式",
#endif
                    WS_CHILD | WS_VISIBLE | SS_LEFT,
                    212,222,76,24,hwnd,(HMENU)103,inst,nullptr);
    g_mode=CreateWindowExW(0,L"COMBOBOX",nullptr,
                          WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                          296,218,154,108,hwnd,(HMENU)7,inst,nullptr);
    if (g_mode) {
        SendMessageW(g_mode,CB_ADDSTRING,0,(LPARAM)ModeName(MODE_FULL));
        SendMessageW(g_mode,CB_ADDSTRING,0,(LPARAM)ModeName(MODE_SELECTED));
        SendMessageW(g_mode,CB_SETCURSEL,MODE_FULL,0);
    }
#endif
#ifdef RA3_ONLINE_ALPHA
    // Alpha-1b fixes every slot to full mode and hard difficulty. Hide the
    // preference controls rather than pretending they still work.
    ShowWindow(g_btnAttach, SW_HIDE);
    ShowWindow(g_btnDetach, SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, 102), SW_HIDE);
    ShowWindow(g_combo, SW_HIDE);
    ShowWindow(g_btnPause, SW_HIDE);
    ShowWindow(GetDlgItem(hwnd, 103), SW_HIDE);
    ShowWindow(g_mode, SW_HIDE);
#endif
#ifdef RA3_ONLINE_RECEIVER
    ShowWindow(g_btnPause, SW_HIDE);
#endif
#ifdef RA3_ONLINE_MERGE
    CreateWindowExW(0,L"STATIC",L"备用游戏昵称",WS_CHILD|WS_VISIBLE|SS_LEFT,
                    16,263,118,24,hwnd,nullptr,inst,nullptr);
    g_nameEdit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                               136,258,206,28,hwnd,(HMENU)31,inst,nullptr);
    SendMessageW(g_nameEdit,EM_SETLIMITTEXT,100,0);
    g_nameButton=CreateWindowExW(0,L"BUTTON",L"应用",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
                                 350,256,100,32,hwnd,(HMENU)32,inst,nullptr);
#endif
    CreateWindowExW(0, L"STATIC",
#ifdef RA3_ONLINE_MERGE
                    L"自动取名失败时填本机昵称并应用，仅本次游戏有效。\r\n"
                    L"限全员同版的 Steam 私人房。聊天会显示配置消息。\r\n"
                    L"两端均已确认且人数和校验码一致后开局。\r\n"
                    L"Z+S 交给副官，Z+A 收回，X+A 暂停或恢复。\r\n"
                    L"X+S 按模式全部交还或收回。停用只影响本人。\r\n"
                    L"先选兵再点战术按钮。等选点提示后指定目标，Esc 取消。",
#elif defined(RA3_ONLINE_RECEIVER)
                    L"双方加载同一份接收器测试版，并进入同一个准备房间。\r\n"
                    L"上方设置本机启用、模式和难度，进入房间后自动发送设置码。\r\n"
                    L"面板显示已接受的其他玩家配置；此列表仅用于测试。\r\n"
                    L"本构建不创建 AI、不接管单位。离开后重新进入会重新发送。\r\n"
                    L"保留启动器旁的 online_receiver.log 和双方游戏日志。",
#elif defined(RA3_ONLINE_TIMING)
                    L"仅限两台都加载本版的私人双人房。\r\n"
                    L"每次进房前，确认双方的下局创建时机相同。\r\n"
                    L"默认从建队前开始，随后第 1 帧、第 2 帧，最多 60 帧。\r\n"
                    L"取消自动推进可重复同一档。更改只影响下一局。\r\n"
                    L"槽 2 用 Z+A 收回兵营，再用 Z+S 交还。\r\n"
                    L"槽 3 用 Z+S 托管兵营，检查新兵能否接受 AI 调动。\r\n"
                    L"遇到失步、队伍缺失或控制异常，保留双端日志。",
#elif defined(RA3_ONLINE_PRESET)
                    L"双方在主菜单加载同一份预设版，进入双人测试房。\r\n"
                    L"开局按游戏槽位自动分配，面板显示你的实际槽位。\r\n"
                    L"等队伍就绪后，再选择己方兵营或单位。\r\n"
                    L"2 号位按 Z+A 收回兵营，Z+S 交还。\r\n"
                    L"3 号位按 Z+S 托管兵营，Z+A 收回。\r\n"
                    L"各自检查新兵控制权，再轮流暂停和恢复 AI。\r\n"
                    L"若出现失步或队伍异常，请保留双方日志和录像。",
#elif defined(RA3_ONLINE_BETA)
                    L"所有真人须加载同一版。各自选择模式和难度。\r\n"
                    L"停用仅影响本槽。开局等设置同步后再使用热键。\r\n"
                    L"Z+S 托管所选，Z+A 收回所选，X+A 暂停或恢复。\r\n"
                    L"全局托管下，X+S 将手控对象全部交还副官。\r\n"
                    L"指定托管下，X+S 收回全部已托管对象。\r\n"
                    L"生产出的单位继承建筑归属。0-9 号编队照常使用。\r\n"
                    L"请保留启动器旁的 adjutant.log 供双端核对。",
#elif defined(RA3_ONLINE_ALPHA)
                    L"alpha-1b 联机测试：所有实际参赛玩家自动创建副官，固定全局托管 + 困难。\r\n"
                    L"先选己方单位或生产建筑，再按 Z+S 托管、Z+A 收回。\r\n"
                    L"X+S 把本机全部手控对象交还；X+A 暂停或恢复本机副官。\r\n"
                    L"热键通过 UI 待发队列同步，所有客户端须使用同一版本。\r\n"
                    L"生产归属继承已启用；0-9 号编队保持原用途。\r\n"
                    L"暂不提供战术按钮和模式/难度设置；原生 S/散开副作用未屏蔽。\r\n"
                    L"日志：启动器目录 adjutant.log。",
#else
                    L"先选单位或生产建筑，再按 Z+S 托管、Z+A 收回。\r\n"
                    L"全局托管下，X+S 把全部手控单位交还 AI。\r\n"
                    L"指定托管下，X+S 全部收回。新单位默认手控。\r\n"
                    L"X+A 暂停或恢复新指令。暂停期间仍可移交。\r\n"
                    L"托管工厂可花钱出兵，托管基地可建造和放置。\r\n"
                    L"游戏内选己方单位，点副官任务，再右键指定目标。\r\n"
                    L"Esc 取消选点。点「自主指挥」解除任务。",
#endif
                    WS_CHILD | WS_VISIBLE | SS_LEFT,
#ifdef RA3_ONLINE_MERGE
                    16, 301, 460, 142, hwnd, (HMENU)101, inst, nullptr);
#else
                    16, 258, 460, 163, hwnd, (HMENU)101, inst, nullptr);
#endif

#endif
    SetTimer(hwnd, 1, 400, nullptr);
    RefreshUi();
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
#ifdef RA3_UNIFIED_LAUNCHER
        // The legacy control ids 1/2 overlap IDOK and IDCANCEL. Route
        // keyboard focus only, never turn Esc into "enable next match".
        if (m.message==WM_KEYDOWN && m.wParam==VK_TAB && IsDialogMessageW(hwnd,&m)) continue;
#endif
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
#ifdef RA3_UNIFIED_LAUNCHER
    if (g_uiFont) DeleteObject(g_uiFont);
#endif
    return 0;
}
