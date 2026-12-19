#pragma once
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

// Read-only identity check for the local RA3BattleNet content release.
// The launcher is updated independently from its game component. Pin the
// latter. A process name, an installed file or a running client alone never
// selects the alternate player route.
namespace battle {
using U=std::uint32_t;
constexpr U imageBytes=3972608;
inline bool knownFile(U size,const unsigned char *digest,U length) {
    constexpr unsigned char expected[]={
        0x53,0x2a,0xb7,0x3a,0x44,0x0c,0x97,0x36,0x8f,0x46,0x87,0x81,0x94,0xbb,0xaf,0x9d,
        0xdb,0xcf,0x75,0x74,0x00,0x14,0x18,0x1f,0x6d,0xbd,0x80,0x6a,0x9e,0x69,0x16,0xac};
    return size==imageBytes && digest && length==sizeof expected &&
           std::memcmp(digest,expected,sizeof expected)==0;
}
#ifdef _WIN32
inline bool verifyFile(const wchar_t *path) {
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (file==INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    HCRYPTPROV provider=0;
    HCRYPTHASH hash=0;
    bool ok=GetFileSizeEx(file,&size) && size.QuadPart==imageBytes &&
        CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) &&
        CryptCreateHash(provider,CALG_SHA_256,0,0,&hash);
    BYTE buffer[16384],digest[32]{};
    DWORD length=sizeof digest,remaining=imageBytes;
    while (ok && remaining) {
        DWORD count=0;
        ok=ReadFile(file,buffer,sizeof buffer,&count,nullptr) && count && count<=remaining &&
            CryptHashData(hash,buffer,count,0);
        if (ok) remaining-=count;
    }
    ok=ok && CryptGetHashParam(hash,HP_HASHVAL,digest,&length,0) &&
       knownFile(imageBytes,digest,length);
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider,0);
    CloseHandle(file);
    return ok;
}
#endif
enum class Identity { Missing, Different, Verified };
struct Client {
    Identity id=Identity::Missing;
#ifdef _WIN32
    HMODULE component=nullptr;
#endif
    // Called once per match, outside the loader lock. Do not load a DLL.
    void refresh() {
        *this={};
#ifdef _WIN32
        HMODULE mod=GetModuleHandleW(L"NativeDll.dll");
        if (!mod) return;
        id=Identity::Different;
        wchar_t path[1024]{};
        DWORD n=GetModuleFileNameW(mod,path,1024);
        if (!n || n>=1024 || !verifyFile(path)) return;
        component=mod;
        id=Identity::Verified;
#endif
    }
    const char *label() const {
        return id==Identity::Verified?"ra3bn-2.0.0.4":id==Identity::Different?"other":"none";
    }
    bool owns(U destination) const {
#ifdef _WIN32
        HMODULE owner=nullptr;
        if (id!=Identity::Verified || !component || !destination) return false;
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void*>(uintptr_t(destination)),&info,sizeof info) ||
            info.State!=MEM_COMMIT || info.Type!=MEM_IMAGE || info.AllocationBase!=component ||
            (info.Protect&PAGE_GUARD) ||
            !(info.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_WRITECOPY|PAGE_EXECUTE_READWRITE)))
            return false;
        return
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(uintptr_t(destination)),&owner) &&
            owner==component;
#else
        (void)destination;
        return false;
#endif
    }
};
inline Client client;
} // namespace battle
