// Companion injector for chat_probe.dll 0.6.
//
// Run this before or at Red Alert 3 startup. It waits for the 32-bit
// ra3_1.12.game process, injects chat_probe.dll, and monitors VIEW6 records
// for that process in this package's log. The injected DLL automatically sends ADJ1 player-config
// messages when it sees the room and when the room roster gains a player.
// F8 remains available as a manual diagnostic send. It does not launch, patch,
// or modify any game file and does not use OCR, mouse clicks, or keyboard
// simulation for the automatic path.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#ifdef CHATPROBE_ECHO
#include "launch_echo.h"
#else
#include "monitor.h"
#endif

namespace {

constexpr wchar_t kGameExe[] = L"ra3_1.12.game";
constexpr wchar_t kProbeDll[] = L"chat_probe.dll";
constexpr wchar_t kProbeLog[] = L"chat_probe.log";
#ifdef CHATPROBE_ECHO
constexpr const wchar_t* kTitle = L"RA3 Chat Probe 0.8";
#else
constexpr const wchar_t* kTitle = L"RA3 Chat Probe 0.6";
#endif

std::wstring DirectoryOf(std::wstring path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    return path.substr(0, slash + 1);
}

std::wstring LeafOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring ModulePath(HMODULE module) {
    wchar_t path[2048] = {};
    DWORD n = GetModuleFileNameW(module, path,
                                 (DWORD)(sizeof(path) / sizeof(path[0])));
    if (n == 0 || n >= (DWORD)(sizeof(path) / sizeof(path[0]))) return L"";
    return path;
}

bool FileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

unsigned long long FileSizeOf(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return 0;
    }
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    return ((unsigned long long)data.nFileSizeHigh << 32) | data.nFileSizeLow;
}

std::vector<DWORD> FindGameProcesses() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, kGameExe) == 0) {
                pids.push_back(entry.th32ProcessID);
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return pids;
}

bool IsModuleLoaded(DWORD pid, const std::wstring& leafName, std::wstring* loaded=nullptr) {
    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Module32FirstW(snap, &entry)) {
        do {
            std::wstring modulePath = entry.szExePath;
            if (_wcsicmp(LeafOf(modulePath).c_str(), leafName.c_str()) == 0 ||
                _wcsicmp(entry.szModule, leafName.c_str()) == 0) {
                if(loaded)*loaded=modulePath;
                found = true;
                break;
            }
        } while (Module32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

bool EnableDebugPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    LUID luid{};
    bool ok = LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &luid) != FALSE;
    if (ok) {
        privileges.Privileges[0].Luid = luid;
        ok = AdjustTokenPrivileges(token, FALSE, &privileges,
                                   sizeof(privileges), nullptr, nullptr) != FALSE &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}

bool InjectDll(DWORD pid, const std::wstring& dllPath, std::wstring* reason) {
    EnableDebugPrivilege();

    HANDLE process = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
            PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ |
            SYNCHRONIZE,
        FALSE, pid);
    if (!process) {
        DWORD err = GetLastError();
        wchar_t buf[256];
        swprintf(buf, 256,
                 L"OpenProcess 失败（错误 %lu）。\n请以管理员身份运行本工具后重试。",
                 (unsigned long)err);
        *reason = buf;
        return false;
    }

    const size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE,
                                  PAGE_READWRITE);
    if (!remote) {
        DWORD err = GetLastError();
        CloseHandle(process);
        wchar_t buf[256];
        swprintf(buf, 256, L"VirtualAllocEx 失败（错误 %lu）。", (unsigned long)err);
        *reason = buf;
        return false;
    }

    SIZE_T written = 0;
    bool ok = WriteProcessMemory(process, remote, dllPath.c_str(), bytes, &written) != FALSE &&
              written == bytes;
    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    FARPROC loadLibrary = kernel32 ? GetProcAddress(kernel32, "LoadLibraryW") : nullptr;
    HANDLE thread = nullptr;
    DWORD exitCode = 0;
    if (ok && loadLibrary) {
        thread = CreateRemoteThread(process, nullptr, 0,
                                    (LPTHREAD_START_ROUTINE)loadLibrary, remote,
                                    0, nullptr);
        if (!thread) {
            wchar_t buf[256];
            swprintf(buf, 256, L"CreateRemoteThread 失败（错误 %lu）。",
                     (unsigned long)GetLastError());
            *reason = buf;
            ok = false;
        }
    } else {
        *reason = L"无法取得 LoadLibraryW 地址或写入 DLL 路径。";
        ok = false;
    }

    if (ok && thread) {
        DWORD wait = WaitForSingleObject(thread, 15000);
        if (wait != WAIT_OBJECT_0) {
            *reason = L"远程 LoadLibraryW 超时。";
            ok = false;
        } else if (!GetExitCodeThread(thread, &exitCode) || exitCode == 0) {
            *reason = L"远程 LoadLibraryW 返回失败。";
            ok = false;
        }
    }

    if (thread) CloseHandle(thread);
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);

    if (ok) {
        // The worker opens its log before waiting for F8. Give it a moment,
        // and verify the module really is present in the game.
        bool moduleSeen = false;
        for (int i = 0; i < 20 && !moduleSeen; ++i) {
            if (IsModuleLoaded(pid, kProbeDll)) {
                moduleSeen = true;
                break;
            }
            Sleep(100);
        }
        if (!moduleSeen) {
            *reason = L"LoadLibraryW 返回成功，但游戏进程中没有找到 chat_probe.dll。";
            ok = false;
        }
    }
    return ok;
}

void ShowError(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), kTitle,
                MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    const std::wstring injectorPath = ModulePath(nullptr);
    if (injectorPath.empty()) {
        ShowError(L"无法取得本工具所在目录。");
        return 1;
    }
    const std::wstring folder = DirectoryOf(injectorPath);
    const std::wstring dllPath = folder + kProbeDll;
    const std::wstring logPath = folder + kProbeLog;
    const std::wstring configPath = folder + L"chat_probe.ini";

    if (!FileExists(dllPath)) {
        ShowError(L"找不到 " + std::wstring(kProbeDll) +
                  L"。\n请把 injector 和 DLL 放在同一目录。");
        return 1;
    }

#ifdef CHATPROBE_ECHO
    if (!FileExists(folder+L"echo_panel.exe")) {
        ShowError(L"请先完整解压，缺少 echo_panel.exe。");return 1;
    }
#endif
    if (!FileExists(configPath)) {
        const int pick = MessageBoxW(nullptr,
#ifdef CHATPROBE_ECHO
            L"0.8 本机回显测试    ·    仅在自己创建的私人房使用\n\n"
            L"【是】全局困难 102    【否】指定残酷 113\n"
            L"【取消】不启动\n\n"
            L"进房后自动发一条含本机标识的配置。若原生读取未成功，再发一次数字码。"
            L"此时面板会短暂使用 Windows OCR 读取前台游戏右侧聊天区域。"
            L"不保存截图或普通聊天。请保持输入框为空，不要开局或进入公开房。",
#else
            L"0.6 双人收发测试   ·   仅在双方同意的私人准备房使用\n\n"
            L"【是】本机 A    全局困难 102\n"
            L"【否】对方 B    指定残酷 113\n"
            L"【取消】不启动\n\n"
            L"两端各选一个。进房后测试码会出现在房间聊天中，包含测试代号、"
            L"本机生成的标识和配置。请勿进入公开房间。\n"
            L"本次选择会保存到同目录 chat_probe.ini，之后可编辑。",
#endif
            kTitle, MB_YESNOCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND);
        if (pick != IDYES && pick != IDNO) return 0;
        const std::string initial = pick == IDYES ?
            "config=102\r\nnickname=TestA\r\n" :
            "config=113\r\nnickname=TestB\r\n";
        HANDLE ini = CreateFileW(configPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (ini == INVALID_HANDLE_VALUE) {
            ShowError(L"无法创建 chat_probe.ini。请完整解压到可写目录再运行。");
            return 1;
        }
        DWORD n = 0;
        const BOOL saved = WriteFile(ini, initial.data(), (DWORD)initial.size(), &n, nullptr);
        CloseHandle(ini);
        if (!saved || n != initial.size()) {
            ShowError(L"初始配置保存失败，请检查 chat_probe.ini 后重试。");
            return 1;
        }
    }

    std::vector<DWORD> pids = FindGameProcesses();
    if (pids.empty()) {
        int choice = MessageBoxW(
            nullptr,
            L"没有检测到 ra3_1.12.game 进程。\n\n"
            L"点击【确定】后，本工具会等待游戏启动并自动注入（最长约 5 分钟）。\n"
            L"请现在启动游戏；不需要先进准备房间。",
            kTitle, MB_OKCANCEL | MB_ICONINFORMATION | MB_SETFOREGROUND);
        if (choice != IDOK) return 0;
        ULONGLONG deadline = GetTickCount64() + 300000;
        do {
            pids = FindGameProcesses();
            if (!pids.empty()) break;
            Sleep(250);
        } while (GetTickCount64() < deadline);
        if (pids.empty()) {
            ShowError(L"等待 ra3_1.12.game 启动超时（约 5 分钟）。\n"
                      L"请启动游戏后重新运行本工具。");
            return 1;
        }
    }
    if (pids.size() > 1) {
        std::wstring msg = L"检测到多个 ra3_1.12.game 进程：\n";
        for (DWORD pid : pids) {
            wchar_t buf[64];
            swprintf(buf, 64, L"  PID %lu\n", (unsigned long)pid);
            msg += buf;
        }
        msg += L"请只保留正在测试的那一个游戏进程，再重新运行本工具。";
        ShowError(msg);
        return 1;
    }

    const DWORD pid = pids.front();
    std::wstring loaded;
    if (IsModuleLoaded(pid, kProbeDll, &loaded)) {
        if (_wcsicmp(loaded.c_str(),dllPath.c_str())!=0) {
            ShowError(L"游戏中已加载其他目录的测试端。请完全退出游戏再用本版测试。");
            return 1;
        }
        // Resume only from future heartbeat records of this PID. Never
        // interpret an older test's final state as the current room.
        return monitor::run(pid,logPath,FileSizeOf(logPath));
    }

    const unsigned long long previousLogSize = FileSizeOf(logPath);
    std::wstring reason;
    if (!InjectDll(pid, dllPath, &reason)) {
        ShowError(L"注入失败：\n" + reason);
        return 1;
    }

    return monitor::run(pid,logPath,previousLogSize);
}
