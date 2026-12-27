#pragma once
namespace monitor {
// The launcher opens a normal visible companion panel. Only positional
// numbers are passed. The panel reads its package's own log starting at EOF
// from before this run, or at the next heartbeat if reopened.
inline int run(DWORD pid,const std::wstring& log,unsigned long long offset) {
    auto exe=log.substr(0,log.find_last_of(L"\\/")+1)+L"echo_panel.exe";
    auto cmd=L"\""+exe+L"\" "+std::to_wstring(pid)+L" "+std::to_wstring(offset);
    STARTUPINFOW si{};si.cb=sizeof(si);
    PROCESS_INFORMATION proc{};
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,
                       nullptr,nullptr,&si,&proc)) {
        MessageBoxW(nullptr,L"无法启动回显面板，请检查 echo_panel.exe 后重试。",
                    L"RA3 Chat Probe 0.8",MB_ICONERROR);return 1;
    }
    CloseHandle(proc.hThread);CloseHandle(proc.hProcess);
    return 0;
}
}
