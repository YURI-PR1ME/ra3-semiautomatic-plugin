// RA3 lobby chat reader test 0.6.
//
// The DLL is an independent test endpoint. It does not create adjutants, edit
// maps, or touch game/BattleNet files. It:
//   1. Reads the local profile (stable player id, display nickname, config
//      version and 3-digit config code) from chat_probe.ini plus a per-user
//      identity file.
//   2. Watches the live room's player roster through the current
//      RA3BattleNet NativeDll connection-information cache (2.0.0.4).
//   3. On entering a room, or when the roster gains a player, sends ADJ1 HELLO
//      and/or CONFIG lines through the room ChatComponent using the same APT
//      send path proven by 0.4. Messages are queued and rate-limited.
//
// If the optional roster is unavailable, send a local trial pair on room
// entry and coalesce new RoomJoin notifications. No roster is fabricated.
// The receiver checks the tail of the same UI list for ADJ1 rows. RoomMessage
// log notifications are counters only, never evidence of a decoded preset.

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
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "sender_state.h"
#include "join_log.h"
#include "receiver.h"
#ifdef CHATPROBE_ECHO
#include "echo_trial.h"
#endif

namespace {

#ifdef CHATPROBE_ECHO
constexpr char kProbeVersion[] = "0.8";
bool g_echoCleared=false;
bool SendViaChatComponent(const std::string&);
#else
constexpr char kProbeVersion[] = "0.6";
#endif
constexpr int kManualTriggerVk = VK_F8;
constexpr UINT kUiPollIntervalMs = 200;
constexpr UINT kHotkeyPollMs = 25;
constexpr ULONGLONG kRoomPollMs = 500;
constexpr ULONGLONG kRosterPollMs = 400;
constexpr ULONGLONG kConfigPollMs = 500;
constexpr ULONGLONG kRosterQuietMs = 600;
constexpr ULONGLONG kRoomAbsentMs = 1500;
constexpr ULONGLONG kSendGapMs = 450;
constexpr ULONGLONG kSendRetryMs = 900;
constexpr unsigned kSendAttempts = 4;
constexpr ULONGLONG kDraftWaitMs = 15000;
constexpr size_t kAptOutSize = 8192;

// Steam 1.12 production build. These offsets are relative to the preferred
// image base 0x00400000.
constexpr uintptr_t kProductionPathRva = 0x0084D3A8;
constexpr uintptr_t kAptInvokeRva = 0x005FA050;
constexpr uintptr_t kAptLockGlobalRva = 0x008F0EE4;
constexpr char kChatComponentPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent";
constexpr char kChatInputPath[] =
    "_level0.Cafe2_BaseUIScreen.m_screen.chatComponent.chatInputBox";
constexpr char kProductionPath[] =
    "E:\\Projects\\Ra3\\Production\\code\\SageEngine\\source\\GameEngine\\"
    "GameLogic/Object/Contain/OpenContain.h:144";

constexpr unsigned char kAptInvokeSignature[] = {
    0x81, 0xEC, 0x84, 0x00, 0x00, 0x00, 0x53, 0x8B,
    0x9C, 0x24, 0x98, 0x00, 0x00, 0x00, 0x56, 0x33,
    0xF6,
};

// RA3BattleNet NativeDll 2.0.0.4 connection-information query support.
//
// The handler is registered for the virtual file
// "Ra3BattleNet_ConnectionInformation" and every APT query stores the latest
// response in a std::string at +0xC0 of the singleton object whose pointer is
// stored at NativeDll+0x3D97B8. We only read this cache; we do not invoke the
// handler ourselves.
constexpr uintptr_t kNativeQueryHandlerRva = 0x00033060;
constexpr uintptr_t kNativeConnectionInfoRva = 0x003D97B8;
constexpr uintptr_t kNativeResultStringOffset = 0x000000C0;
constexpr size_t kMaxNativeResultBytes = 8192;
constexpr unsigned char kNativeQuerySignature[] = {
    0x55, 0x8B, 0xEC, 0x51, 0x33, 0xC9, 0xBA, 0xB8,
    0x97, 0x3D, 0x10, 0x33, 0xC0, 0xF0, 0x0F, 0xB1,
    0x0A, 0x68, 0x04, 0x0D, 0x32, 0x10, 0x50, 0x8B,
};

typedef BOOLEAN(WINAPI* RtlGenRandomFn)(PVOID, ULONG);

// Native APT function signature proven by the 0.2-0.4 probes:
//   (function name, result buffer, movie-clip path, argument count,
//    pointer to an iterator over C-string arguments)
typedef void(__cdecl* AptInvokeFn)(const char*, char*, const char*, int, void*);

HMODULE g_self = nullptr;
HANDLE g_log = INVALID_HANDLE_VALUE;
HANDLE g_instanceMutex = nullptr;
CRITICAL_SECTION g_logLock;
std::wstring g_moduleDir;
std::wstring g_configPath;
std::wstring g_identityPath;
std::wstring g_logPath;
bool g_logEnabled = false;

AptInvokeFn g_aptInvoke = nullptr;
uintptr_t g_gameBase = 0;
LPCRITICAL_SECTION g_aptLock = nullptr;
bool g_lockFailureLogged = false;
HWND g_gameWindow = nullptr;
DWORD g_gameWindowTid = 0;
HHOOK g_hook = nullptr;
UINT g_tickMessage = 0;

volatile LONG g_uiEnabled = 0;
volatile LONG g_uiEntered = 0;
volatile LONG g_tickPending = 0;
volatile LONG g_manualSend = 0;

// Local profile. Values are read once by the worker and updated only on the
// UI thread if chat_probe.ini changes.
bool g_settingsReady = false;
std::string g_playerId;
std::string g_nickname;
std::string g_configCode;
std::string g_configFingerprint;
uint32_t g_configVersion = 0;
bool g_configValid = false;
bool g_hasStoredFingerprint = false;
std::string g_lastConfigError;

// Native roster source state.
bool g_nativeChecked = false;
bool g_nativeReady = false;
uintptr_t g_nativeBase = 0;
bool g_nativeMissingLogged = false;
bool g_nativeSignatureFailureLogged = false;

// Room/roster state. Only the game UI thread touches these.
bool g_inRoom = false;
chatprobe::Sender g_sender;
chatprobe::RoomTrigger g_entry;
volatile LONG g_joinPing = 0;
bool g_chatAvailable = false;
bool g_deferredForDraft = false;
ULONGLONG g_draftSince = 0;
ULONGLONG g_lastRoomSeen = 0;
ULONGLONG g_nextRoomPoll = 0;
ULONGLONG g_nextRosterPoll = 0;
ULONGLONG g_nextConfigPoll = 0;
ULONGLONG g_nextSendAt = 0;
std::string g_localRoundId;
std::string g_lastRosterError;
// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

void Logf(const char* fmt, ...) {
    if (!g_logEnabled || g_log == INVALID_HANDLE_VALUE) return;

    char line[2048];
    SYSTEMTIME st;
    GetSystemTime(&st);
    int n = snprintf(line, sizeof(line),
                     "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ "
                     "pid=%lu tid=%lu ",
                     (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
                     (unsigned)st.wHour, (unsigned)st.wMinute,
                     (unsigned)st.wSecond, (unsigned)st.wMilliseconds,
                     (unsigned long)GetCurrentProcessId(),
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
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr,
                                nullptr);
    if (n <= 1) return "";
    std::string out((size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    return WideToUtf8(s.c_str());
}

// ---------------------------------------------------------------------------
// Small string/path/file helpers
// ---------------------------------------------------------------------------

bool FileExistsW(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring JoinPath(const std::wstring& directory, const wchar_t* leaf) {
    if (directory.empty()) return leaf;
    wchar_t last = directory[directory.size() - 1];
    if (last == L'\\' || last == L'/') return directory + leaf;
    return directory + L"\\" + leaf;
}

std::wstring ModuleDirectory() {
    wchar_t path[2048] = {};
    DWORD n = GetModuleFileNameW(g_self, path,
                                 (DWORD)(sizeof(path) / sizeof(path[0])));
    if (n == 0 || n >= (DWORD)(sizeof(path) / sizeof(path[0]))) return L"";
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return L"";
    *(slash + 1) = L'\0';
    return std::wstring(path);
}

std::string TrimAscii(const std::string& text) {
    size_t first = 0;
    while (first < text.size() &&
           (text[first] == ' ' || text[first] == '\t' ||
            text[first] == '\r' || text[first] == '\n')) {
        ++first;
    }
    size_t last = text.size();
    while (last > first &&
           (text[last - 1] == ' ' || text[last - 1] == '\t' ||
            text[last - 1] == '\r' || text[last - 1] == '\n')) {
        --last;
    }
    return text.substr(first, last - first);
}

std::string AsciiLower(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return value;
}

std::string DefaultNickname() {
    // Never advertise a Windows account or machine name to the room.
    return "Player";
}

bool ReadFileBytes(const std::wstring& path, std::vector<unsigned char>* out,
                   DWORD* error) {
    if (error) *error = 0;
    if (!out) return false;
    out->clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (error) *error = GetLastError();
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 ||
        size.QuadPart > 65536) {
        if (error) *error = ERROR_FILE_INVALID;
        CloseHandle(h);
        return false;
    }
    out->resize((size_t)size.QuadPart);
    size_t offset = 0;
    while (offset < out->size()) {
        DWORD got = 0;
        DWORD want = (DWORD)std::min<size_t>(out->size() - offset, 1u << 20);
        if (!ReadFile(h, out->data() + offset, want, &got, nullptr) ||
            got == 0) {
            if (error) *error = GetLastError();
            CloseHandle(h);
            return false;
        }
        offset += got;
    }
    CloseHandle(h);
    return true;
}

bool WriteFileBytes(const std::wstring& path,
                    const std::string& bytes, DWORD* error) {
    if (error) *error = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (error) *error = GetLastError();
        return false;
    }
    size_t offset = 0;
    while (offset < bytes.size()) {
        DWORD wrote = 0;
        DWORD want = (DWORD)std::min<size_t>(bytes.size() - offset, 1u << 20);
        if (!WriteFile(h, bytes.data() + offset, want, &wrote, nullptr) ||
            wrote == 0) {
            if (error) *error = GetLastError();
            CloseHandle(h);
            return false;
        }
        offset += wrote;
    }
    CloseHandle(h);
    return true;
}

std::string DecodeTextFile(const std::vector<unsigned char>& bytes) {
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB &&
        bytes[2] == 0xBF) {
        return std::string(reinterpret_cast<const char*>(bytes.data() + 3),
                           bytes.size() - 3);
    }
    if (bytes.size() >= 2 &&
        ((bytes[0] == 0xFF && bytes[1] == 0xFE) ||
         (bytes[0] == 0xFE && bytes[1] == 0xFF))) {
        const bool bigEndian = bytes[0] == 0xFE;
        std::wstring wide;
        wide.reserve((bytes.size() - 2) / 2);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            unsigned lo = bytes[i];
            unsigned hi = bytes[i + 1];
            if (bigEndian) std::swap(lo, hi);
            wide.push_back((wchar_t)(lo | (hi << 8)));
        }
        return WideToUtf8(wide);
    }
    return std::string(reinterpret_cast<const char*>(bytes.data()),
                       bytes.size());
}

std::map<std::string, std::string> ParseKeyValues(const std::string& text) {
    std::map<std::string, std::string> values;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        std::string line = text.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        start = end == std::string::npos ? text.size() + 1 : end + 1;
        line = TrimAscii(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' ||
            line[0] == '[') {
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = AsciiLower(TrimAscii(line.substr(0, eq)));
        std::string value = TrimAscii(line.substr(eq + 1));
        if (!key.empty()) values[key] = value;
    }
    return values;
}

bool ParseUInt32(const std::string& text, uint32_t* out) {
    if (!out || text.empty()) return false;
    uint64_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (unsigned)(c - '0');
        if (value > 0xFFFFFFFFull) return false;
    }
    *out = (uint32_t)value;
    return true;
}

bool ValidPlayerId(const std::string& id) {
    std::vector<uint8_t> bytes;
    return chatprobe::Base64UrlDecode(id, &bytes) &&
           bytes.size() == chatprobe::kPlayerIdBytes &&
           id.size() == chatprobe::kPlayerIdChars;
}

bool RandomBytes(void* out, size_t size) {
    if (!out || size == 0) return true;
    static RtlGenRandomFn randomFunction = nullptr;
    if (!randomFunction) {
        HMODULE advapi = GetModuleHandleW(L"advapi32.dll");
        if (advapi) {
            randomFunction = reinterpret_cast<RtlGenRandomFn>(
                reinterpret_cast<void*>(
                    GetProcAddress(advapi, "SystemFunction036")));
        }
    }
    if (randomFunction && randomFunction(out, (ULONG)size)) return true;

    static ULONGLONG counter = 0;
    ULONGLONG value = GetTickCount64() ^ ((ULONGLONG)GetCurrentProcessId() << 32) ^
                      (ULONGLONG)GetCurrentThreadId() ^ (++counter);
    LARGE_INTEGER qpc{};
    if (QueryPerformanceCounter(&qpc)) value ^= (ULONGLONG)qpc.QuadPart;
    unsigned char* bytes = (unsigned char*)out;
    for (size_t i = 0; i < size; ++i) {
        value ^= value << 13;
        value ^= value >> 7;
        value ^= value << 17;
        bytes[i] = (unsigned char)(value >> (i % 8 * 8));
    }
    return true;
}

std::string NewPlayerId() {
    uint8_t bytes[chatprobe::kPlayerIdBytes] = {};
    RandomBytes(bytes, sizeof(bytes));
    return chatprobe::Base64UrlEncode(bytes, sizeof(bytes));
}

std::string NewRoundId() {
    uint8_t bytes[chatprobe::kRoundIdBytes] = {};
    RandomBytes(bytes, sizeof(bytes));
    return chatprobe::Base64UrlEncode(bytes, sizeof(bytes));
}

std::string ConfigFingerprint(const std::string& code,
                             const std::string& nickname) {
    const std::string wireNick =
        chatprobe::TruncateUtf8(nickname, chatprobe::kMaxNicknameBytes);
    return chatprobe::Hex32(
        chatprobe::Crc32("C|" + code + "|" + wireNick));
}

std::string DefaultConfigText() {
    std::string text;
    text += "# RA3 Chat Probe 0.5.1 local sender settings\r\n";
    text += "# config: three digits. 000=disabled, 102=global/hard, "
            "113=selected/brutal.\r\n";
    text += "config=102\r\n";
    text += "# nickname is carried in chat and is truncated to 16 UTF-8 "
            "bytes on the wire.\r\n";
    text += "nickname=" + DefaultNickname() + "\r\n";
    return text;
}

bool EnsureConfigFile() {
    if (FileExistsW(g_configPath)) return true;
    DWORD error = 0;
    HANDLE h = CreateFileW(g_configPath.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
            return true;
        }
        Logf("ERROR CONFIG create path=\"%s\" err=%lu",
             WideToUtf8(g_configPath).c_str(), (unsigned long)error);
        return false;
    }
    const std::string text = DefaultConfigText();
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, text.data(), (DWORD)text.size(), &wrote, nullptr);
    CloseHandle(h);
    if (!ok || wrote != text.size()) {
        Logf("ERROR CONFIG write path=\"%s\" wrote=%lu expected=%zu",
             WideToUtf8(g_configPath).c_str(), (unsigned long)wrote,
             text.size());
        return false;
    }
    Logf("CONFIG create path=\"%s\" config=102 nickname=\"%s\"",
         WideToUtf8(g_configPath).c_str(), DefaultNickname().c_str());
    return true;
}

bool LoadConfigValues(std::string* code, std::string* nickname,
                      std::string* error) {
    if (error) error->clear();
    std::vector<unsigned char> bytes;
    DWORD readError = 0;
    if (!ReadFileBytes(g_configPath, &bytes, &readError)) {
        if (error) {
            *error = "config-file-read err=" + std::to_string(readError);
        }
        return false;
    }
    const std::map<std::string, std::string> values =
        ParseKeyValues(DecodeTextFile(bytes));
    const auto configIt = values.find("config");
    if (configIt == values.end()) {
        if (error) *error = "config-key-missing";
        return false;
    }
    std::string parsedCode = TrimAscii(configIt->second);
    std::string parsedNick = DefaultNickname();
    const auto nickIt = values.find("nickname");
    if (nickIt != values.end()) {
        const std::string custom = TrimAscii(nickIt->second);
        if (!custom.empty()) parsedNick = custom;
    }
    if (!chatprobe::ValidConfigCode(parsedCode)) {
        if (error) *error = "config-invalid=" + parsedCode;
        return false;
    }
    if (code) *code = parsedCode;
    if (nickname) *nickname = parsedNick;
    return true;
}

struct StoredIdentity {
    std::string playerId;
    uint32_t version = 0;
    std::string fingerprint;
    bool hasVersion = false;
    bool hasFingerprint = false;
};

bool ReadIdentity(StoredIdentity* out) {
    if (!out) return false;
    *out = StoredIdentity();
    std::vector<unsigned char> bytes;
    DWORD error = 0;
    if (!ReadFileBytes(g_identityPath, &bytes, &error)) return false;
    const auto values = ParseKeyValues(DecodeTextFile(bytes));
    const auto idIt = values.find("player_id");
    if (idIt != values.end() && ValidPlayerId(TrimAscii(idIt->second))) {
        out->playerId = TrimAscii(idIt->second);
    }
    const auto versionIt = values.find("config_version");
    if (versionIt != values.end()) {
        uint32_t version = 0;
        if (ParseUInt32(TrimAscii(versionIt->second), &version) &&
            version != 0) {
            out->version = version;
            out->hasVersion = true;
        }
    }
    const auto fpIt = values.find("config_fingerprint");
    if (fpIt != values.end()) {
        const std::string fp = TrimAscii(fpIt->second);
        if (fp.size() == 8) {
            bool valid = true;
            for (char c : fp) {
                if (chatprobe::HexValue(c) < 0) {
                    valid = false;
                    break;
                }
            }
            if (valid) {
                out->fingerprint = fp;
                out->hasFingerprint = true;
            }
        }
    }
    return true;
}

bool SaveIdentity() {
    std::string text;
    text += "player_id=" + g_playerId + "\r\n";
    text += "config_version=" + std::to_string(g_configVersion) + "\r\n";
    text += "config_fingerprint=";
    if (g_hasStoredFingerprint) text += g_configFingerprint;
    text += "\r\n";
    DWORD error = 0;
    if (!WriteFileBytes(g_identityPath, text, &error)) {
        Logf("ERROR IDENTITY write path=\"%s\" err=%lu",
             WideToUtf8(g_identityPath).c_str(), (unsigned long)error);
        return false;
    }
    return true;
}

bool EnsureIdentityDirectory() {
    wchar_t local[1024] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local,
                                      (DWORD)(sizeof(local) / sizeof(local[0])));
    std::wstring base;
    if (n > 0 && n < DWORD(sizeof(local) / sizeof(local[0]))) {
        base = local;
        base += L"\\RA3ChatProbe";
    } else {
        base = g_moduleDir;
    }
    DWORD attrs = GetFileAttributesW(base.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        g_identityPath = base + L"\\identity.ini";
        return true;
    }
    if (!CreateDirectoryW(base.c_str(), nullptr) &&
        GetLastError() != ERROR_ALREADY_EXISTS) {
        const std::wstring fallback =
            JoinPath(g_moduleDir, L"chat_probe_identity.ini");
        g_identityPath = fallback;
        Logf("ERROR IDENTITY directory unavailable=\"%s\" fallback=\"%s\"",
             WideToUtf8(base).c_str(),
             WideToUtf8(fallback).c_str());
        return false;
    }
    g_identityPath = base + L"\\identity.ini";
    return true;
}

bool InitializeSettings() {
    g_settingsReady = false;
    EnsureConfigFile();
    EnsureIdentityDirectory();

    StoredIdentity identity;
    const bool identityExists = ReadIdentity(&identity);
    if (!ValidPlayerId(identity.playerId)) {
        identity.playerId = NewPlayerId();
        Logf("IDENTITY new player_id=%s", identity.playerId.c_str());
    }
    g_playerId = identity.playerId;

    g_configVersion = identity.hasVersion ? identity.version : 1;
    g_hasStoredFingerprint =
        identity.hasFingerprint && !identity.fingerprint.empty();
    g_configFingerprint =
        g_hasStoredFingerprint ? identity.fingerprint : std::string();

    std::string code;
    std::string nickname;
    std::string configError;
    const bool configOk = LoadConfigValues(&code, &nickname, &configError);
    if (configOk) {
        const std::string fingerprint = ConfigFingerprint(code, nickname);
        if (g_hasStoredFingerprint && fingerprint != g_configFingerprint) {
            ++g_configVersion;
            Logf("CONFIG change source=startup old_fp=%s new_fp=%s "
                 "version=%u",
                 g_configFingerprint.c_str(), fingerprint.c_str(),
                 (unsigned)g_configVersion);
        }
        g_configCode = code;
        g_nickname = nickname;
        g_configFingerprint = fingerprint;
        g_hasStoredFingerprint = true;
        g_configValid = true;
        g_lastConfigError.clear();
    } else {
        g_configValid = false;
        g_lastConfigError = configError;
        Logf("ERROR SETTINGS invalid config=\"%s\" config_file=\"%s\"",
             configError.c_str(), WideToUtf8(g_configPath).c_str());
    }

    SaveIdentity();
    Logf("SETTINGS player=%s nickname=\"%s\" config=%s version=%u "
         "config_file=\"%s\" identity_file=\"%s\" identity_loaded=%d",
         g_playerId.c_str(), g_nickname.c_str(),
         g_configCode.empty() ? "?" : g_configCode.c_str(),
         (unsigned)g_configVersion, WideToUtf8(g_configPath).c_str(),
         WideToUtf8(g_identityPath).c_str(), identityExists ? 1 : 0);
    g_settingsReady = true;
    return true;
}

// Returns true if a message was queued.
bool QueueMessage(const std::string& message, char kind,
                  const std::string& reason) {
    if (message.empty()) return false;
    if (message.size() > chatprobe::kMaxMessageBytes) {
        Logf("ERROR QUEUE too_long kind=%c bytes=%zu reason=%s",
             kind, message.size(), reason.c_str());
        return false;
    }
    if (!g_sender.enqueue(message, kind, reason)) return false;
    Logf("QUEUE kind=%c bytes=%zu reason=%s",
         kind, message.size(), reason.c_str());
    return true;
}

bool QueueConfigWithRound(const std::string& roundId,
                          const std::string& reason) {
    if (!g_configValid) {
        Logf("ERROR QUEUE config_invalid reason=%s", reason.c_str());
        return false;
    }
    if (roundId.empty()) {
        Logf("ERROR QUEUE no_round reason=%s", reason.c_str());
        return false;
    }
    const std::string message =
        chatprobe::BuildConfig(g_playerId, g_nickname, roundId, g_configVersion,
                               g_configCode);
    return QueueMessage(message, 'C', reason);
}

bool QueueHelloWithRound(const std::string& roundId,
                         const std::string& reason) {
    if (roundId.empty()) {
        Logf("ERROR QUEUE hello_no_round reason=%s", reason.c_str());
        return false;
    }
    const std::string message =
        chatprobe::BuildHello(g_playerId, g_nickname, roundId);
    return QueueMessage(message, 'H', reason);
}

void QueueInitialPair(const std::string& reason) {
    if (!g_configValid) {
        Logf("ERROR INITIAL config_invalid reason=%s", reason.c_str());
        return;
    }
    QueueHelloWithRound(g_sender.round, reason);
    QueueConfigWithRound(g_sender.round, reason);
}

void QueueConfigAfterChange(const std::string& reason) {
    if (!g_inRoom || g_sender.round.empty()) return;
    if (!g_configValid) return;
    if (!g_sender.announced) {
        QueueInitialPair(reason);
    } else {
        QueueConfigWithRound(g_sender.round, reason);
    }
}

// ---------------------------------------------------------------------------
// Native connection-information reader
// ---------------------------------------------------------------------------

std::string DecodeNameToken(const std::string& token) {
    if (token.empty()) return "";
    std::wstring wide;
    size_t start = 0;
    bool numeric = true;
    while (start <= token.size()) {
        size_t end = token.find('_', start);
        const std::string part = token.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty()) {
            numeric = false;
            break;
        }
        unsigned long value = 0;
        for (char c : part) {
            if (c < '0' || c > '9') {
                numeric = false;
                break;
            }
            value = value * 10 + (unsigned long)(c - '0');
            if (value > 0xFFFFul) {
                numeric = false;
                break;
            }
        }
        if (!numeric) break;
        wide.push_back((wchar_t)value);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (!numeric) return Printable(token.c_str(), token.size());
    return WideToUtf8(wide);
}

bool ReadSelfMemory(const void* address, void* buffer, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, buffer, size, &got) &&
           got == size;
}

bool EnsureNativeReady(std::string* error) {
    if (g_nativeReady) return true;
    if (g_nativeChecked) {
        if (error) *error = "native-version";
        return false;
    }
    HMODULE native = GetModuleHandleW(L"NativeDll.dll");
    if (!native) native = GetModuleHandleW(L"NativeDll");
    if (!native) {
        if (error) *error = "native-missing";
        if (!g_nativeMissingLogged) {
            g_nativeMissingLogged = true;
            Logf("NATIVE wait reason=missing");
        }
        return false;
    }
    const uintptr_t base = (uintptr_t)native;
    unsigned char signature[sizeof(kNativeQuerySignature)] = {};
    if (!ReadSelfMemory((const void*)(base + kNativeQueryHandlerRva),
                        signature, sizeof(signature)) ||
        memcmp(signature, kNativeQuerySignature, sizeof(signature)) != 0) {
        if (error) *error = "native-version";
        if (!g_nativeSignatureFailureLogged) {
            g_nativeSignatureFailureLogged = true;
            Logf("NATIVE roster disabled: compatibility check failed base=0x%08X expected=2.0.0.4",
                 (unsigned)base);
        }
        g_nativeChecked = true;
        return false;
    }
    g_nativeBase = base;
    g_nativeReady = true;
    g_nativeChecked = true;
    Logf("NATIVE source=NativeDll.dll base=0x%08X signature=1 version=2.0.0.4",
         (unsigned)base);
    return true;
}

bool ReadNativeResponse(std::string* response, std::string* error) {
    if (error) error->clear();
    if (!response) return false;
    response->clear();
    if (!EnsureNativeReady(error)) return false;

    uintptr_t object = 0;
    if (!ReadSelfMemory(
            (const void*)(g_nativeBase + kNativeConnectionInfoRva),
            &object, sizeof(object)) ||
        object == 0) {
        if (error) *error = "native-object";
        return false;
    }

    const uintptr_t textObject = object + kNativeResultStringOffset;
    uint32_t size = 0;
    uint32_t capacity = 0;
    uintptr_t dataPointer = 0;
    if (!ReadSelfMemory((const void*)(textObject + 0x10), &size,
                        sizeof(size)) ||
        !ReadSelfMemory((const void*)(textObject + 0x14), &capacity,
                        sizeof(capacity)) ||
        !ReadSelfMemory((const void*)textObject, &dataPointer,
                        sizeof(dataPointer))) {
        if (error) *error = "native-cache-read";
        return false;
    }
    if (size == 0) {
        if (error) *error = "native-cache-empty";
        return false;
    }
    if (size > kMaxNativeResultBytes || capacity > 65535 ||
        (capacity > 15 && capacity < size)) {
        if (error) *error = "native-cache-invalid";
        return false;
    }
    const uintptr_t data =
        capacity > 15 ? dataPointer : textObject;
    if (data == 0) {
        if (error) *error = "native-cache-null";
        return false;
    }
    response->resize(size);
    if (!ReadSelfMemory((const void*)data, response->data(), size)) {
        if (error) *error = "native-cache-read";
        return false;
    }
    return true;
}

bool ParseNamesField(const std::string& response,
                     std::vector<std::string>* names,
                     std::string* error) {
    if (error) error->clear();
    if (!names) return false;
    names->clear();
    size_t pos = response.find("names=");
    if (pos == std::string::npos) {
        if (error) *error = "names-missing";
        return false;
    }
    pos += 6;
    size_t end = response.find('&', pos);
    const std::string field = TrimAscii(response.substr(
        pos, end == std::string::npos ? std::string::npos : end - pos));
    size_t start = 0;
    while (start <= field.size()) {
        size_t comma = field.find(',', start);
        std::string token = TrimAscii(field.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start));
        if (!token.empty()) {
            const std::string decoded = DecodeNameToken(token);
            if (!decoded.empty() && token != "0") {
                names->push_back(token);
            }
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    std::sort(names->begin(), names->end());
    if (names->empty()) {
        if (error) *error = "names-empty";
        return false;
    }
    return true;
}

bool ReadNativeRoster(std::vector<std::string>* names,
                      std::string* error) {
    std::string response;
    if (!ReadNativeResponse(&response, error)) return false;
    return ParseNamesField(response, names, error);
}

void NoteRosterWait(const std::string& error) {
    if (g_lastRosterError != error) {
        g_lastRosterError = error;
        Logf("ROSTER wait reason=%s", error.c_str());
    }
}

// ---------------------------------------------------------------------------
// Room/roster state
// ---------------------------------------------------------------------------

std::string CallAptFunction(const char*,const char*,const char*,int,const char**,bool);
bool IsDepthResult(const std::string&);
volatile LONG g_messageCount=0;
#include "room_reader.h"
#ifdef CHATPROBE_ECHO
#include "echo_room.h"
#endif

void ClearRoomState() {
    g_reader={};
#ifdef CHATPROBE_ECHO
    g_echo={};
#endif
    InterlockedExchange(&g_messageCount,0);
    g_inRoom = false;
    g_sender = {};
    g_entry = {};
    InterlockedExchange(&g_joinPing, 0);
    g_chatAvailable = false;
    g_draftSince = 0;
    g_lastRoomSeen = 0;
    g_localRoundId.clear();
    g_lastRosterError.clear();
    g_nextSendAt = 0;
}

void EnterRoom(ULONGLONG now) {
    ClearRoomState();
    g_inRoom = true;
    g_entry.start(now);
    g_lastRoomSeen = now;
    g_localRoundId = NewRoundId();
    g_nextRosterPoll = now;
    Logf("ROOM enter local_round=%s", g_localRoundId.c_str());
}

void LeaveRoom(ULONGLONG now) {
    (void)now;
    Logf("ROOM leave");
    ClearRoomState();
}

void PollRoster(ULONGLONG now) {
    std::vector<std::string> names;
    std::string error;
    if (!ReadNativeRoster(&names, &error)) {
        g_sender.suspend();
        NoteRosterWait(error);
        return;
    }
    if (!g_lastRosterError.empty()) {
        g_lastRosterError.clear();
        Logf("ROSTER source=ok");
    }
    const size_t oldCount = g_sender.current.size();
    const auto event = g_sender.observe(std::move(names), now, kRosterQuietMs);
    using chatprobe::Event;
    if (event == Event::None) return;
    g_draftSince = 0;
    Logf("ROSTER count=%zu old_count=%zu added=%d initial=%d round=%s",
         g_sender.current.size(), oldCount, event == Event::Join,
         oldCount == 0, g_sender.round.c_str());
    if (!g_configValid) return;
    if (event == Event::Initial) QueueInitialPair("roster-initial");
    if (event == Event::Join) QueueConfigWithRound(g_sender.round, "member-added");
    if (event == Event::Refresh) QueueConfigWithRound(g_sender.round, "roster-refresh");
}

// ---------------------------------------------------------------------------
// APT target, lock, and window hook
// ---------------------------------------------------------------------------

HMODULE FindGameModule() {
    HMODULE mod = GetModuleHandleW(L"ra3_1.12.game");
    if (mod) return mod;
    mod = GetModuleHandleW(nullptr);
    if (mod) {
        wchar_t path[2048] = {};
        DWORD n = GetModuleFileNameW(
            mod, path, (DWORD)(sizeof(path) / sizeof(path[0])));
        if (n > 0 && n < (DWORD)(sizeof(path) / sizeof(path[0]))) {
            const wchar_t* leaf = wcsrchr(path, L'\\');
            leaf = leaf ? leaf + 1 : path;
            if (_wcsicmp(leaf, L"ra3_1.12.game") == 0) return mod;
        }
    }
    return nullptr;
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
        Logf("ERROR cannot read production marker addr=0x%08X",
             (unsigned)base + kProductionPathRva);
        return false;
    }
    if (memcmp(pathProbe, kProductionPath, need) != 0) {
        Logf("ERROR unsupported game build (production marker mismatch) "
             "base=0x%08X",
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
        Logf("ERROR APT target signature mismatch at 0x%08X",
             (unsigned)targetVa);
        return false;
    }
    *fnOut = reinterpret_cast<AptInvokeFn>(targetVa);
    Logf("TARGET game_base=0x%08X target=0x%08X production=1 signature=1",
         (unsigned)base, (unsigned)targetVa);
    return true;
}

bool ResolveAptLock(bool quiet) {
    if (g_aptLock) return true;
    if (!g_gameBase) return false;
    uintptr_t lockGlobal = g_gameBase + kAptLockGlobalRva;
    void* lockObject = nullptr;
    if (!ReadSelfMemory((const void*)lockGlobal, &lockObject,
                        sizeof(lockObject)) ||
        lockObject == nullptr) {
        if (!quiet && !g_lockFailureLogged) {
            g_lockFailureLogged = true;
            Logf("LOCK wait global=0x%08X", (unsigned)lockGlobal);
        }
        return false;
    }
    LPCRITICAL_SECTION lock =
        reinterpret_cast<LPCRITICAL_SECTION>((uintptr_t)lockObject + 0x238);
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery((LPCVOID)lock, &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_NOACCESS) != 0) {
        if (!quiet && !g_lockFailureLogged) {
            g_lockFailureLogged = true;
            Logf("LOCK wait cs=0x%08X", (unsigned)(uintptr_t)lock);
        }
        return false;
    }
    g_aptLock = lock;
    g_lockFailureLogged = false;
    Logf("LOCK ok global=0x%08X object=0x%08X cs=0x%08X",
         (unsigned)lockGlobal, (unsigned)(uintptr_t)lockObject,
         (unsigned)(uintptr_t)lock);
    return true;
}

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
    GetClassNameW(hwnd, className,
                  (int)(sizeof(className) / sizeof(className[0])));
    RECT rc;
    long long area = 0;
    if (GetClientRect(hwnd, &rc)) {
        area = (long long)(rc.right - rc.left) *
               (long long)(rc.bottom - rc.top);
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
            Logf("WINDOW source=largest hwnd=0x%X tid=%lu "
                 "client_area=%lld candidates=%zu class=\"%s\" title=\"%s\"",
                 (unsigned)(uintptr_t)g_bestWindow.hwnd,
                 (unsigned long)g_bestWindow.tid, g_bestWindow.area,
                 g_windows.size(),
                 WideToUtf8(g_bestWindow.className).c_str(),
                 WideToUtf8(g_bestWindow.title).c_str());
            return true;
        }
        if (GetTickCount64() - start >= timeoutMs) break;
        Sleep(250);
    }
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
    GetClassNameW(hwnd, className,
                  (int)(sizeof(className) / sizeof(className[0])));
    RECT rc{};
    long long area = 0;
    if (GetClientRect(hwnd, &rc)) {
        area = (long long)(rc.right - rc.left) *
               (long long)(rc.bottom - rc.top);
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
             (unsigned)(uintptr_t)candidate.hwnd,
             (unsigned long)candidate.tid, candidate.area,
             WideToUtf8(candidate.className).c_str(),
             WideToUtf8(candidate.title).c_str());
        return true;
    }
    return FindGameWindow(0);
}

// ---------------------------------------------------------------------------
// Native APT calls
// ---------------------------------------------------------------------------

std::string CallAptFunction(const char* tag, const char* method,
                            const char* path, int argc, const char** argv,
                            bool logCall) {
    if (!g_aptInvoke) {
        if (logCall) Logf("%s ERROR APT target not resolved", tag);
        return std::string();
    }
    char out[kAptOutSize] = {};
    const char* dummy[1] = {"0"};
    const char** pointerTable = (argc > 0 && argv) ? argv : dummy;
    g_aptInvoke(method, out, path, argc, (void*)&pointerTable);
    out[kAptOutSize - 1] = '\0';
    size_t length = strlen(out);
    std::string result(out, length);
    if (logCall) {
        std::string safe = Printable(out, kAptOutSize);
        Logf("%s method=%s path=%s argc=%d out_len=%zu out=\"%s\"", tag,
             method, path, argc, length, safe.c_str());
    }
    return result;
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
// as comma-separated ASCII codes. Calling sendButtonClicked submits it exactly
// like the real send button did in 0.4.
bool SendViaChatComponent(const std::string& message) {
    if (!g_aptLock && !ResolveAptLock(false)) {
        Logf("ERROR CHAT send skipped: APT lock unavailable");
        return false;
    }
    if (!g_aptLock) {
        Logf("ERROR CHAT send skipped: APT lock unavailable");
        return false;
    }
    const char* noArgs[1] = {"0"};
    EnterCriticalSection(g_aptLock);
    std::string chatDepth = CallAptFunction(
        "CHAT-DEPTH", "getDepth", kChatComponentPath, 0, noArgs, true);
    std::string inputDepth = CallAptFunction(
        "CHAT-INPUT", "getDepth", kChatInputPath, 0, noArgs, true);
    if (!IsDepthResult(chatDepth) || !IsDepthResult(inputDepth)) {
        Logf("ERROR CHAT not ready: chat_depth=%s input_depth=%s",
             chatDepth.c_str(), inputDepth.c_str());
        LeaveCriticalSection(g_aptLock);
        return false;
    }

    // Do not overwrite an unsent draft, or copy its contents to the log.
    const auto draft = CallAptFunction(
        "DRAFT", "getContents", kChatInputPath, 0, noArgs, false);
    if (chatprobe::ChatHasDraft(draft)) {
        LeaveCriticalSection(g_aptLock);
        g_deferredForDraft = true;
        return false;
    }
    std::string encoded = EncodeCodeCsv(message);
    CallAptFunction("CHAT-FOCUS", "takeFocus", kChatInputPath, 0, noArgs,
                    true);
    const char* setArgs[1] = {encoded.c_str()};
    CallAptFunction("CHAT-SET", "setContents", kChatInputPath, 1, setArgs,
                    true);
    std::string contents = CallAptFunction(
        "CHAT-CHECK", "getContents", kChatInputPath, 0, noArgs, true);
    if (contents != encoded) {
        Logf("ERROR CHAT input mismatch bytes=%zu got_len=%zu expected_len=%zu",
             message.size(), contents.size(), encoded.size());
        LeaveCriticalSection(g_aptLock);
        return false;
    }

    CallAptFunction("CHAT-SEND", "sendButtonClicked", kChatComponentPath, 0,
                    noArgs, true);
    std::string after = CallAptFunction(
        "CHAT-AFTER", "getContents", kChatInputPath, 0, noArgs, true);
    LeaveCriticalSection(g_aptLock);
#ifdef CHATPROBE_ECHO
    g_echoCleared=after=="0";
#endif
    Logf("SENT-CHAT bytes=%zu input_after=\"%s\" message=%s", message.size(),
         after.c_str(), message.c_str());
    return true;
}

bool IsChatReady() {
    if (!g_aptLock && !ResolveAptLock(false)) return false;
    const char* noArgs[1] = {"0"};
    EnterCriticalSection(g_aptLock);
    std::string depth = CallAptFunction(
        "ROOM-CHECK", "getDepth", kChatComponentPath, 0, noArgs, false);
    LeaveCriticalSection(g_aptLock);
    return IsDepthResult(depth);
}

// ---------------------------------------------------------------------------
// Queue pump and automatic state machine
// ---------------------------------------------------------------------------

void HandleManualSend() {
    if (!g_inRoom) {
        Logf("HOTKEY F8 ignored: not in room");
        return;
    }
    if (!g_configValid) {
        Logf("HOTKEY F8 ignored: config invalid");
        return;
    }
    if (!g_chatAvailable) return;
    const bool useRoster = g_sender.stable && !g_entry.local;
    const auto& key = useRoster ? g_sender.round : g_localRoundId;
    Logf("HOTKEY F8 send kind=C source=%s round=%s",
         useRoster ? "roster" : "local", key.c_str());
    QueueConfigWithRound(key, "manual-f8");
}

void PumpQueue(ULONGLONG now) {
    if (!g_chatAvailable || !g_configValid ||
        g_sender.queue.empty() || now < g_nextSendAt) return;
    if (!g_entry.local && !g_sender.stable &&
        g_sender.queue.front().reason != "manual-f8") return;
    auto& item = g_sender.queue.front();
    g_deferredForDraft = false;
    if (!SendViaChatComponent(item.message)) {
        if (g_deferredForDraft) {
            if (!g_draftSince) {
                g_draftSince = now;
                Logf("WAIT draft present; preserving input");
            } else if (now - g_draftSince >= kDraftWaitMs) {
                Logf("WAIT draft timeout; queued test messages cancelled");
                g_sender.queue.clear();
                g_draftSince = 0;
            }
            g_nextSendAt = now + kSendRetryMs;
            return;
        }
        g_draftSince = 0;
        ++item.attempts;
        Logf("ERROR SEND-FAIL kind=%c reason=%s attempt=%u/%u",
             item.kind, item.reason.c_str(), item.attempts, kSendAttempts);
        if (item.attempts >= kSendAttempts) {
            Logf("ERROR SEND-DROP kind=%c reason=%s bytes=%zu", item.kind,
                 item.reason.c_str(), item.message.size());
            g_sender.queue.pop_front();
        }
        g_nextSendAt = now + kSendRetryMs;
        return;
    }
    chatprobe::DecodedMessage decoded;
    std::string decodeError;
    if (chatprobe::DecodeMessage(item.message, &decoded, &decodeError)) {
        Logf("SENT kind=%c reason=%s player=%s nickname=\"%s\" round=%s "
             "config=%s version=%u bytes=%zu",
             item.kind, item.reason.c_str(), decoded.playerId.c_str(),
             decoded.nicknameUtf8.c_str(), decoded.roundId.c_str(),
             decoded.configCode.c_str(), (unsigned)decoded.version,
             item.message.size());
    } else {
        Logf("SENT kind=%c reason=%s bytes=%zu decode=%s", item.kind,
             item.reason.c_str(), item.message.size(), decodeError.c_str());
    }
    g_draftSince = 0;
    ++g_reader.sent;
    g_sender.completed();
    g_nextSendAt = now + kSendGapMs;
}

void PollConfig(ULONGLONG now) {
    (void)now;
    std::string code;
    std::string nickname;
    std::string error;
    if (!LoadConfigValues(&code, &nickname, &error)) {
        g_configValid = false;
        g_sender.invalidateSettings();
        g_draftSince = 0;
        if (g_lastConfigError != error) {
            g_lastConfigError = error;
            Logf("CONFIG wait reason=%s path=\"%s\"", error.c_str(),
                 WideToUtf8(g_configPath).c_str());
        }
        return;
    }
    if (!g_lastConfigError.empty()) {
        g_lastConfigError.clear();
    }
    const std::string fingerprint = ConfigFingerprint(code, nickname);
    if (!g_configValid) {
        if (g_hasStoredFingerprint && fingerprint != g_configFingerprint) {
            ++g_configVersion;
        }
        g_configCode = code;
        g_nickname = nickname;
        g_configFingerprint = fingerprint;
        g_hasStoredFingerprint = true;
        g_configValid = true;
        SaveIdentity();
        Logf("CONFIG valid code=%s nickname=\"%s\" version=%u", code.c_str(),
             nickname.c_str(), (unsigned)g_configVersion);
        QueueConfigAfterChange("config-now-valid");
        return;
    }
    if (fingerprint != g_configFingerprint) {
        ++g_configVersion;
        g_configCode = code;
        g_nickname = nickname;
        g_configFingerprint = fingerprint;
        g_hasStoredFingerprint = true;
        SaveIdentity();
        Logf("CONFIG change code=%s nickname=\"%s\" version=%u", code.c_str(),
             nickname.c_str(), (unsigned)g_configVersion);
        QueueConfigAfterChange("config-change");
        return;
    }
    if (nickname != g_nickname) {
        // Only bytes beyond the 16-byte wire truncation changed.
        g_nickname = nickname;
    }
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
    g_sender.suspend();
    if (g_inRoom && g_lastRoomSeen != 0 &&
        now - g_lastRoomSeen >= kRoomAbsentMs) {
        LeaveRoom(now);
    }
}

void UiTick() {
    if (!g_settingsReady) return;
    const ULONGLONG now = GetTickCount64();

    if (now >= g_nextConfigPoll) {
        PollConfig(now);
        g_nextConfigPoll = now + kConfigPollMs;
    }
    if (now >= g_nextRoomPoll) {
        PollRoom(now);
        g_nextRoomPoll = now + kRoomPollMs;
    }

#ifdef CHATPROBE_ECHO
    g_echo.tick(now,InterlockedExchange(&g_manualSend,0)!=0);
    return;
#endif
    if (g_inRoom && g_chatAvailable) {
        if (!g_entry.local && now >= g_nextRosterPoll) {
            PollRoster(now);
            g_nextRosterPoll = now + kRosterPollMs;
        }
        if (InterlockedExchange(&g_joinPing, 0)) {
            g_entry.memberJoined(now);
            g_reader.joined();
        }
        g_reader.notices+=unsigned(InterlockedExchange(&g_messageCount,0));
        g_reader.poll(now);
        if (g_entry.fallbackDue(now, !g_sender.current.empty())) {
            // The session key belongs to this sender only. It must never be
            // used as evidence that the other players confirmed a roster.
            g_entry.local = true;
            g_sender.round = g_localRoundId;
            Logf("ROOM mode=local roster=unavailable session=%s",
                 g_localRoundId.c_str());
            if (g_configValid) QueueInitialPair("room-entry");
        }
        if (g_entry.takeJoin(now) && g_configValid) {
            Logf("ROOM member signal=RoomJoin");
            QueueConfigWithRound(g_localRoundId, "join-notice");
        }
        if (InterlockedExchange(&g_manualSend, 0) != 0) {
            HandleManualSend();
        }
        if (g_inRoom) PumpQueue(now);
    } else if (InterlockedExchange(&g_manualSend, 0) != 0) {
        Logf("HOTKEY F8 ignored: not in room");
    }
}

LRESULT CALLBACK GetMessageHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam != 0 &&
        InterlockedCompareExchange(&g_uiEnabled, 0, 0) != 0) {
        MSG* msg = reinterpret_cast<MSG*>(lParam);
        if (msg->message == g_tickMessage && msg->hwnd == g_gameWindow) {
            // Do not let the game see our private registered message.
            msg->message = WM_NULL;
            InterlockedExchange(&g_tickPending, 0);
            if (InterlockedCompareExchange(&g_uiEntered, 1, 0) == 0) {
                UiTick();
#ifndef CHATPROBE_ECHO
                PublishView(GetTickCount64());
#endif
                InterlockedExchange(&g_uiEntered, 0);
            }
        }
    }
    return CallNextHookEx(g_hook, code, wParam, lParam);
}

bool PostUiTick() {
    if (InterlockedCompareExchange(&g_tickPending, 1, 0) != 0) return true;
    if (!PostMessageW(g_gameWindow, g_tickMessage, 0, 0)) {
        InterlockedExchange(&g_tickPending, 0);
        return false;
    }
    return true;
}

bool EnsureTriggerHook() {
    if (!SelectTriggerWindow()) {
        return false;
    }
    HWND target = g_bestWindow.hwnd;
    DWORD tid = g_bestWindow.tid;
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
    Logf("HOOK installed hwnd=0x%X tid=%lu tick_msg=0x%X class=\"%s\" "
         "title=\"%s\"",
         (unsigned)(uintptr_t)target, (unsigned long)tid,
         (unsigned)g_tickMessage,
         WideToUtf8(g_bestWindow.className).c_str(),
         WideToUtf8(g_bestWindow.title).c_str());
    return true;
}

bool OpenLogFile() {
    g_moduleDir = ModuleDirectory();
    if (g_moduleDir.empty()) return false;
    g_logPath = JoinPath(g_moduleDir, L"chat_probe.log");
    g_log = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return g_log != INVALID_HANDLE_VALUE;
}

bool EnsureSessionMutex() {
    wchar_t name[96];
    swprintf(name, sizeof(name) / sizeof(name[0]),
             L"Local\\RA3ChatProbe_%lu", (unsigned long)GetCurrentProcessId());
    g_instanceMutex = CreateMutexW(nullptr, TRUE, name);
    if (!g_instanceMutex) return false;
    return GetLastError() != ERROR_ALREADY_EXISTS;
}

DWORD WINAPI WorkerThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (!EnsureSessionMutex()) return 0;
    if (!OpenLogFile()) return 0;
    g_logEnabled = true;

#ifdef CHATPROBE_ECHO
    Logf("BEGIN chat_probe=%s build=data1 pid=%lu", kProbeVersion,
#else
    Logf("BEGIN chat_probe=%s build=panel1 pid=%lu", kProbeVersion,
#endif
         (unsigned long)GetCurrentProcessId());

    g_configPath = JoinPath(g_moduleDir, L"chat_probe.ini");
    InitializeSettings();

    HMODULE game = FindGameModule();
    if (!game || !ValidateGameAndResolveTarget(game, &g_aptInvoke)) {
        Logf("END unsupported_or_missing_game");
        return 0;
    }
#ifndef CHATPROBE_ECHO
    std::string nativeError;
    EnsureNativeReady(&nativeError);
#endif

    g_tickMessage = RegisterWindowMessageW(L"RA3ChatProbeUiTick_20261227_05");
    if (!g_tickMessage) {
        Logf("ERROR RegisterWindowMessage failed err=%lu",
             (unsigned long)GetLastError());
        Logf("END no_tick_message");
        return 0;
    }
#ifdef CHATPROBE_ECHO
    Logf("READY echo=1 auto=1 hotkey=F8 protocol=ADJ1+747 roster=off");
#else
    Logf("READY auto=1 hotkey=F8 send=ChatComponent.sendButtonClicked "
         "protocol=ADJ1");
    Logf("READY source=room-ui+optional-roster "
         "roster_required=0 fallback_ms=1500 send_gap_ms=%llu quiet_ms=%llu",
         (unsigned long long)kSendGapMs,
         (unsigned long long)kRosterQuietMs);

#endif
#ifndef CHATPROBE_ECHO
    chatprobe::JoinLog joins;
    ULONGLONG nextLogPoll = 0;
    bool logChecked = false;
#endif
    bool wasDown = (GetAsyncKeyState(kManualTriggerVk) & 0x8000) != 0;
    ULONGLONG nextHookTry = 0;
    ULONGLONG nextPost = 0;
    for (;;) {
        const bool down = (GetAsyncKeyState(kManualTriggerVk) & 0x8000) != 0;
        const bool pressed = down && !wasDown;
        wasDown = down;
        if (pressed && GetForegroundWindow() == g_gameWindow) {
            Logf("HOTKEY F8 pressed");
            InterlockedExchange(&g_manualSend, 1);
        }

        const ULONGLONG now = GetTickCount64();
#ifndef CHATPROBE_ECHO
        if (now >= nextLogPoll) {
            if (!joins.attached) {
                wchar_t local[1024] = {};
                const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA",local,1024);
                if (n && n<1024)
                    joins.file = std::wstring(local) + L"\\Programs\\RA3BattleNet\\RA3BattleNetData\\Logs\\NativeDll.dll.txt";
                // Also support a non-default installation. Only use its
                // public module path to locate the neighbouring log directory.
                HMODULE loaded = GetModuleHandleW(L"NativeDll.dll");
                wchar_t filename[2048] = {};
                if (loaded) {
                    const DWORD len = GetModuleFileNameW(loaded,filename,2048);
                    if (len && len<2048) {
                        std::wstring path(filename);
                        const auto pos = path.find_last_of(L"\\/");
                        if(pos!=std::wstring::npos) {
                            path.resize(pos);
                            const auto parent=path.find_last_of(L"\\/");
                            if(parent!=std::wstring::npos) {
                                path.resize(parent);
                                path+=L"\\Logs\\NativeDll.dll.txt";
                                if(FileExistsW(path)) joins.file=path;
                            }
                        }
                    }
                }
            }
            const bool before=joins.attached;
            if(joins.poll()) {
                Logf("JOIN-LOG event=RoomJoin");
                InterlockedExchange(&g_joinPing,1);
            }
            if (joins.lines.messages) {
                InterlockedExchangeAdd(&g_messageCount,LONG(joins.lines.messages));
                Logf("JOIN-LOG event=RoomMessage count=%u",joins.lines.messages);
                joins.lines.messages=0;
            }
            if (!logChecked || before!=joins.attached) {
                Logf("JOIN-LOG attached=%d",int(joins.attached));
                logChecked=true;
            }
            nextLogPoll=now+(joins.attached?400:1500);
        }
#endif
        if (InterlockedCompareExchange(&g_uiEnabled, 0, 0) != 0) {
            if (!g_gameWindow || !IsWindow(g_gameWindow)) {
                InterlockedExchange(&g_uiEnabled, 0);
                g_hook = nullptr;
                g_gameWindow = nullptr;
            } else {
                if (now >= nextPost) {
                    if (!PostUiTick()) {
                        Logf("ERROR PostMessage tick failed");
                    }
                    nextPost = now + kUiPollIntervalMs;
                }
            }
        }
        if (InterlockedCompareExchange(&g_uiEnabled, 0, 0) == 0 &&
            now >= nextHookTry) {
            EnsureTriggerHook();
            nextHookTry = now + 5000;
        }
        Sleep(kHotkeyPollMs);
    }
}

} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason,
                               LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_logLock);
        HANDLE thread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0,
                                     nullptr);
        if (thread) CloseHandle(thread);
        return TRUE;
    }
    return TRUE;
}
