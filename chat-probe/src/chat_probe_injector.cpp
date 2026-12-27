// Companion injector for chat_probe.dll.
//
// Run this before or at Red Alert 3 startup. It waits for the 32-bit
// ra3_1.12.game process, injects chat_probe.dll, and displays the location
// of the test log. The injected DLL then waits for F8 to be pressed in the
// preparation room. It does not launch, patch, or modify any game file and
// does not use OCR, mouse clicks, or keyboard simulation.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kGameExe[] = L"ra3_1.12.game";
constexpr wchar_t kProbeDll[] = L"chat_probe.dll";
constexpr wchar_t kProbeLog[] = L"chat_probe.log";
constexpr const wchar_t* kTitle = L"RA3 Chat Probe 0.4";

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

bool IsModuleLoaded(DWORD pid, const std::wstring& leafName) {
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

void ShowInfo(const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), kTitle,
                MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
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

    if (!FileExists(dllPath)) {
        ShowError(L"找不到 " + std::wstring(kProbeDll) +
                  L"。\n请把 injector 和 DLL 放在同一目录。");
        return 1;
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
    if (IsModuleLoaded(pid, kProbeDll)) {
        ShowError(L"chat_probe.dll 已经加载到这个游戏进程。\n"
                  L"请完全退出游戏并重新启动，再运行本工具。");
        return 1;
    }

    const unsigned long long previousLogSize = FileSizeOf(logPath);
    std::wstring reason;
    if (!InjectDll(pid, dllPath, &reason)) {
        ShowError(L"注入失败：\n" + reason);
        return 1;
    }

    // The DLL opens its log before waiting for F8. Make sure it really
    // started, otherwise show a warning even though LoadLibrary succeeded.
    bool logGrew = false;
    for (int i = 0; i < 50; ++i) {
        if (FileSizeOf(logPath) > previousLogSize) {
            logGrew = true;
            break;
        }
        Sleep(100);
    }

    wchar_t msg[1600];
    if (logGrew) {
        swprintf(
            msg, sizeof(msg) / sizeof(msg[0]),
            L"测试端已注入游戏（PID %lu）。\n\n"
            L"不需要在准备房间里注入；现在可以继续启动游戏。\n"
            L"双方进入同一个私人准备房间后，各按一次 F8 触发测试。\n"
            L"按一次 F8 会发送 5 个测试码（约每 2 秒一个），并扫描对端测试码 20 秒。\n"
            L"不用等 3 分钟；等 20 秒扫描结束后，需要重试可以再按一次 F8。\n"
            L"请两边尽量在几秒内各按一次，然后查看聊天栏和日志。\n\n"
            L"日志：%ls\n\n"
            L"结束后请把两台电脑的 chat_probe.log 一起发回。",
            (unsigned long)pid, logPath.c_str());
    } else {
        swprintf(
            msg, sizeof(msg) / sizeof(msg[0]),
            L"测试端已注入游戏（PID %lu），但没有检测到新的测试日志。\n"
            L"可能未启动或游戏版本不受支持。请把游戏现象和现有日志发回。\n\n"
            L"预期日志：%ls",
            (unsigned long)pid, logPath.c_str());
    }
    ShowInfo(msg);
    return 0;
}
