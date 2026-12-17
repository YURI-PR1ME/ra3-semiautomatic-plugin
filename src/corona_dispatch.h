#pragma once
#include "corona.h"
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

namespace corona {
enum class Provider { Stock, Enhancer, LuaBridge, Unknown, Invalid, Unreadable };
inline const char *providerName(Provider p) {
    switch (p) {
        case Provider::Stock: return "stock";
        case Provider::Enhancer: return "enhancer";
        case Provider::LuaBridge: return "lua-bridge";
        case Provider::Unknown: return "unknown-provider";
        case Provider::Invalid: return "unrecognized-entry";
        default: return "unreadable";
    }
}

// Identify only the two game extensions included with the tested client.
// This is a compatibility check, not an authentication mechanism.
inline Provider component(const wchar_t *leaf, uint32_t built, uint32_t size) {
    auto equal=[&](const wchar_t *name) { return wcslen(leaf)==wcslen(name) && sameName(leaf,name,wcslen(name)); };
    if (equal(L"EnhancerCorona.dll") && built==1792757126u && size==4907008u)
        return Provider::Enhancer;
    if (equal(L"RA3LuaBridge.dll") && built==1783081865u && size==1540096u)
        return Provider::LuaBridge;
    return Provider::Unknown;
}

inline Provider owner(uint32_t address) {
#ifdef _WIN32
    if (!launch(GetCommandLineW())) return Provider::Unknown;
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(reinterpret_cast<const void*>(uintptr_t(address)),&page,sizeof(page)) ||
        page.State!=MEM_COMMIT || page.Type!=MEM_IMAGE ||
        !(page.Protect & (PAGE_EXECUTE_READ|PAGE_EXECUTE|PAGE_EXECUTE_WRITECOPY|PAGE_EXECUTE_READWRITE)) ||
        (page.Protect & PAGE_GUARD)) return Provider::Unknown;
    HMODULE module=static_cast<HMODULE>(page.AllocationBase);
    if (!module || (module!=GetModuleHandleW(L"EnhancerCorona.dll") &&
                    module!=GetModuleHandleW(L"RA3LuaBridge.dll"))) return Provider::Unknown;
    wchar_t path[MAX_PATH]={};
    const DWORD length=GetModuleFileNameW(module,path,MAX_PATH);
    if (!length || length>=MAX_PATH) return Provider::Unknown;
    const wchar_t *leaf=wcsrchr(path,L'\\');
    if (!leaf) return Provider::Unknown;
    const auto base=reinterpret_cast<const unsigned char*>(module);
    const auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<64 || dos->e_lfanew>4096)
        return Provider::Unknown;
    const auto header=reinterpret_cast<const IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    if (header->Signature!=IMAGE_NT_SIGNATURE || header->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386)
        return Provider::Unknown;
    return component(leaf+1,header->FileHeader.TimeDateStamp,header->OptionalHeader.SizeOfImage);
#else
    (void)address;
    return Provider::Unknown;
#endif
}

// Keep the game's public dispatcher intact. A compatible Corona extension
// may own its entry; no extension address is ever invoked by this check.
template<class Read,class Owner>
Provider provider(Read read,uint32_t entry,Owner identify) {
    unsigned char bytes[6]{};
    if (!read(entry,bytes,sizeof bytes)) return Provider::Unreadable;
    const unsigned char stock[]={0x81,0xec,0x98,0x02,0,0};
    if (!std::memcmp(bytes,stock,sizeof stock)) return Provider::Stock;
    if (bytes[0]!=0xe9) return Provider::Invalid;
    uint32_t offset=0;
    std::memcpy(&offset,bytes+1,sizeof offset);
    return identify(entry+5+offset);
}
inline bool compatible(Provider p) {
    return p==Provider::Stock || p==Provider::Enhancer || p==Provider::LuaBridge;
}
}
