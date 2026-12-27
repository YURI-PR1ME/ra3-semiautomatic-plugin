#pragma once
#include "panel_model.h"
namespace monitor {
using std::wstring;
using std::to_wstring;
using chatprobe::PanelModel;

struct Panel {
    PanelModel view;
    DWORD pid=0;
    HANDLE game=nullptr;
    std::wstring path;
    unsigned long long offset=0;
    std::string partial;
    ULONGLONG last=0, start=0;
    bool ended=false,failed=false,stale=false;

    void tick() {
        HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h!=INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{},pos{};
            if(GetFileSizeEx(h,&size) && size.QuadPart>=0) {
                if(offset>static_cast<unsigned long long>(size.QuadPart)) {
                    offset=0; partial.clear(); last=0;view={};
                }
                pos.QuadPart=offset;
                if(SetFilePointerEx(h,pos,nullptr,FILE_BEGIN)){
                    char buf[8192];
                    for(int i=0;i<8;++i) {
                        DWORD n=0;
                        if(!ReadFile(h,buf,sizeof(buf),&n,nullptr) || !n)break;
                        offset+=n;
                        for(DWORD j=0;j<n;++j){
                            if(buf[j]=='\n'){
                                if(view.update(partial,pid))last=GetTickCount64();
                                if(partial.find(" pid="+std::to_string(pid)+" tid=")==24 &&
                                   partial.find(" END ")!=std::string::npos)failed=true;
                                partial.clear();
                            }else if(partial.size()<2048)partial+=buf[j];
                        }
                    }
                }
            }
            CloseHandle(h);
        }
        stale=GetTickCount64()-(last?last:start)>8000;
        if(game && WaitForSingleObject(game,0)==WAIT_OBJECT_0)ended=true;
    }
};
inline wstring nickname(const std::string& encoded){
    std::vector<uint8_t> b;
    if(encoded=="-" || !chatprobe::Base64UrlDecode(encoded,&b) ||
       b.empty() || b.size()>chatprobe::kMaxNicknameBytes)return L"—";
    wchar_t buf[20]={};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,
        reinterpret_cast<const char*>(b.data()),int(b.size()),buf,19);
    if(!n)return L"无效代号";
    for(int i=0;i<n;++i)if(buf[i]<32 || (buf[i]>=0x202a && buf[i]<=0x202e)
                         || (buf[i]>=0x2066 && buf[i]<=0x2069))buf[i]=L'?';
    return wstring(buf,n);
}
inline wstring config(const std::string& s) {
    if(!chatprobe::ValidConfigCode(s))return L"—";
    const wchar_t* difficulty[]={L"简单",L"普通",L"困难",L"残酷"};
    return wstring(s.begin(),s.end())+L"   "+(s[0]=='0'?L"已停用":
        (wstring(s[1]=='0'?L"全局 · ":L"指定 · ")+difficulty[s[2]-'0']));
}
inline wstring status(const Panel& p) {
    const auto& m=p.view;
    const auto& s=m.state;
    if(p.ended)return L"游戏已退出";
    if(p.failed)return L"测试端启动失败";
    if(p.stale)return L"等待游戏界面更新";
    if(s=="opening")return L"正在连接游戏";
    if(s=="lobby")return L"等待进入准备房";
    if(s=="paused")return L"房间界面暂不可用";
    if(s=="conflict")return L"配置冲突或人数超出双人测试";
    if(s=="config")return L"已读取对方配置";
    if(s=="hello")return L"收到对方握手，等待配置";
    if(m.bad)return L"测试消息不完整或校验失败";
    if(s=="token")return L"仅读到占位符";
    if(s=="no-list")return L"未读到聊天列表";
    if(s=="no-cell")return L"未定位聊天行控件";
    if(s=="no-text")return L"聊天行未返回正文";
    if(m.notices)return L"有房间通知，等待读取配置";
    if(m.echoes)return L"读到本机回显，等待对方";
    return L"等待对方配置";
}
constexpr int width=400,height=258;
inline void paint(HDC dc,const Panel& p) {
    const PanelModel& m=p.view;
    const bool live=!p.ended && !p.failed && !p.stale;
    const bool ok=live && m.state=="config";
    const bool peer=ok || (live && m.state=="hello");
    const COLORREF bg=RGB(19,26,37),surface=RGB(30,41,56),text=RGB(240,245,252),
        muted=RGB(168,186,208),cyan=RGB(122,205,246),amber=RGB(255,201,113),
        green=RGB(91,225,174);
    auto box=[&](int x,int y,int w,int h,COLORREF c){
        RECT r{x,y,x+w,y+h};
        HBRUSH b=CreateSolidBrush(c); FillRect(dc,&r,b); DeleteObject(b);
    };
    auto label=[&](int x,int y,int right,int size,COLORREF c,const wstring& s,bool bold=false){
        HFONT f=CreateFontW(-size,0,0,0,bold?FW_SEMIBOLD:FW_NORMAL,FALSE,FALSE,FALSE,
            DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
            DEFAULT_PITCH,L"Microsoft YaHei UI");
        auto old=SelectObject(dc,f);
        RECT r{x,y,right,y+size+8};
        SetTextColor(dc,c); SetBkMode(dc,TRANSPARENT);
        DrawTextW(dc,s.c_str(),int(s.size()),&r,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        SelectObject(dc,old); DeleteObject(f);
    };
    box(0,0,width,height,bg);
    const COLORREF accent=ok?green:(m.state=="lobby" && live?cyan:amber);
    box(17,17,4,21,accent);
    label(31,12,388,20,accent,status(p),true);
    label(18,49,150,13,muted,L"测试代号");
    label(161,49,324,13,muted,L"预设 / 托管 / 难度");
    label(332,49,390,13,muted,L"版本");
    for(int i=0;i<2;i++){
        int y=75+i*41;
        box(12,y,376,38,surface);
        label(21,y+8,59,14,i?accent:cyan,i?L"对方":L"本机",true);
        label(64,y+7,153,15,text,i?(peer?nickname(m.nick):L"—"):nickname(m.self));
        label(161,y+7,329,15,i&&ok?green:text,i?(ok?config(m.code):L"—"):config(m.ownCode),true);
        uint32_t v=i?(ok?m.version:0):m.ownVersion;
        label(332,y+7,385,14,muted,v?L"v"+to_wstring(v):L"—");
    }
    label(18,163,387,14,text,L"本机提交 "+to_wstring(m.sent)+L"     房间通知 "+to_wstring(m.notices)+
        L"     聊天行 "+(m.rows<0?L"—":to_wstring(m.rows))+L"     拒收 "+to_wstring(m.bad));
    wstring detail=L"本机回显 "+to_wstring(m.echoes)+L"     读入配置 "+to_wstring(m.accepted);
    if(peer) detail+=L"     对方 ID  "+wstring(m.tag.begin(),m.tag.end());
    label(18,188,389,13,muted,detail);
    box(16,218,368,1,surface);
    wstring hint=L"仅限双人私人准备房   ·   不开局   ·   关窗不会卸载";
    if(p.ended)hint=L"测试已结束，请保留本目录 chat_probe.log";
    else if(p.failed || p.stale)hint=L"请确认游戏在运行，并检查 chat_probe.log";
    else if(m.draft)hint=L"检测到聊天草稿，已暂停发送";
    else if(m.ownCode=="-" && p.last)hint=L"请检查 chat_probe.ini 中的 config 配置";
    else if(ok)hint=L"正文校验通过   ·   未验证战网身份和槽位   ·   不开局";
    label(18,226,393,13,muted,hint);
}
inline LRESULT CALLBACK proc(HWND w,UINT message,WPARAM wp,LPARAM lp) {
    auto* p=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(message==WM_NCCREATE){
        p=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));
    }
    if(!p)return DefWindowProcW(w,message,wp,lp);
    switch(message){
    case WM_CREATE: SetTimer(w,1,400,nullptr);return 0;
    case WM_TIMER:
        p->tick();InvalidateRect(w,nullptr,FALSE);
        if(p->ended)KillTimer(w,1);
        return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps;
        HDC dc=BeginPaint(w,&ps),mem=CreateCompatibleDC(dc);
        HBITMAP bitmap=CreateCompatibleBitmap(dc,width,height);
        auto old=SelectObject(mem,bitmap);
        paint(mem,*p);BitBlt(dc,0,0,width,height,mem,0,0,SRCCOPY);
        SelectObject(mem,old);DeleteObject(bitmap);DeleteDC(mem);EndPaint(w,&ps);
        return 0;
    }
    case WM_DESTROY: KillTimer(w,1);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,message,wp,lp);
}
inline int run(DWORD pid,const wstring& path,unsigned long long start) {
    Panel p;
    p.pid=pid;p.path=path;p.offset=start;p.start=GetTickCount64();
    p.game=OpenProcess(SYNCHRONIZE,FALSE,pid);
    WNDCLASSW wc{};
    wc.lpszClassName=L"RA3ChatProbeMonitor6";wc.lpfnWndProc=proc;
    wc.hInstance=GetModuleHandleW(nullptr);wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    RegisterClassW(&wc);
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT rect{0,0,width,height},work{};
    AdjustWindowRectEx(&rect,style,FALSE,WS_EX_TOPMOST);
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    int sx=rect.right-rect.left,sy=rect.bottom-rect.top;
    HWND w=CreateWindowExW(WS_EX_TOPMOST,wc.lpszClassName,L"副官   /   房间收发测试     0.6",
        style,work.right-sx-16,work.top+20,sx,sy,nullptr,nullptr,wc.hInstance,&p);
    if(!w){
        if(p.game)CloseHandle(p.game);
        MessageBoxW(nullptr,L"面板创建失败，请保留 chat_probe.log。",L"Chat Probe",MB_ICONERROR);
        return 1;
    }
    p.tick();ShowWindow(w,SW_SHOWNOACTIVATE);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(p.game)CloseHandle(p.game);
    return 0;
}
} // namespace monitor
