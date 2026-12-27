#pragma once
#include <windows.h>
#include "room_events.h"
namespace chatprobe {
// Monitor a single local game notification log, starting at its current EOF.
// Run only on the probe worker, never the game UI thread. Bounded reads.
struct JoinLog {
    std::wstring file;
    bool attached=false;
    DWORD indexHi=0,indexLo=0;
    LONGLONG offset=0;
    JoinLines lines;

    bool poll() {
        if (file.empty()) return false;
        HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (h==INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION info{};
        LARGE_INTEGER size{};
        if(!GetFileInformationByHandle(h,&info) || !GetFileSizeEx(h,&size)) {
            CloseHandle(h);
            return false;
        }
        if (!attached) {
            offset=size.QuadPart;
            attached=true;
        } else if (indexHi!=info.nFileIndexHigh || indexLo!=info.nFileIndexLow ||
                   offset>size.QuadPart) {
            lines={};
            offset=0;
        }
        indexHi=info.nFileIndexHigh; indexLo=info.nFileIndexLow;
        if (size.QuadPart-offset>65536) { offset=size.QuadPart-65536; lines={}; }
        LARGE_INTEGER pos{};
        pos.QuadPart=offset;
        bool hit=false;
        if(offset<size.QuadPart && SetFilePointerEx(h,pos,nullptr,FILE_BEGIN)) {
            char buf[4096];
            while(offset<size.QuadPart) {
                DWORD read=0;
                const auto remain=size.QuadPart-offset;
                DWORD count=remain>4096 ? 4096 : DWORD(remain);
                if(!ReadFile(h,buf,count,&read,nullptr) || !read)break;
                if(lines.feed(buf,read)) hit=true;
                offset+=read;
            }
        }
        CloseHandle(h);
        return hit;
    }
};
} // namespace chatprobe
