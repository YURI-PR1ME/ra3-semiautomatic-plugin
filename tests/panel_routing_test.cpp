// Run the overlay and a mock game on different threads, just like RA3.
// The isolated test desktop never becomes visible and receives no user input.
#include "../src/adjutant_test.cpp"
#include <cassert>
static HDESK testDesk;
static HANDLE ready,probe;
enum View : LONG { paused,live,hidden,done };
static volatile LONG mode=paused;
static DWORD WINAPI mockGame(LPVOID) {
    using namespace commandbar;
    assert(SetThreadDesktop(testDesk));
    WNDCLASSW wc{};
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"MockGameWindow";
    wc.lpfnWndProc=DefWindowProcW;
    assert(RegisterClassW(&wc));
    HWND game=CreateWindowExW(WS_EX_NOACTIVATE,wc.lpszClassName,L"test",WS_POPUP,
        0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(game);
    ShowWindow(game,SW_SHOWNOACTIVATE);
    SetEvent(ready);
    for (;;) {
        assert(WaitForSingleObject(probe,5000)==WAIT_OBJECT_0);
        if (mode==done) break;
        auto check=[&](int x,int y,bool button) {
            POINT p{40+x,40+y};
            HWND got=WindowFromPoint(p);
            HWND expected=button && mode==live ? g_buttons : game;
            if (got!=expected) {
                fprintf(stderr,"mode=%ld x=%d y=%d got=%p want=%p game=%p panel=%p buttons=%p\n",
                    mode,x,y,got,expected,game,g_panel,g_buttons);
                assert(got==expected);
            }
        };
        check(0,0,false); check(50,15,false); check(15,84,false);
        check(150,141,false); check(280,246,false); check(PANEL_W-1,PANEL_H-1,false);
        for (int i=0;i<buttonCount;++i) {
            int x=left+i*step;
            check(x+width/2,top+height/2,true);
            check(x,top,false);
            check(x+width/2,top-1,false);
            check(x+width/2,top+height,false);
            for (int gap=width;gap<step;++gap) check(x+gap,top+height/2,false);
        }
        SetEvent(ready);
    }
    DestroyWindow(game);
    return 0;
}
int main() {
    wchar_t name[64];
    swprintf(name,64,L"PanelRoutingTest_%lu",GetCurrentProcessId());
    testDesk=CreateDesktopW(name,nullptr,nullptr,0,
        DESKTOP_CREATEWINDOW|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,nullptr);
    if (!testDesk || !SetThreadDesktop(testDesk)) {
        fprintf(stderr,"Isolated test desktop unavailable (%lu)\n",GetLastError());
        return 2;
    }
    ready=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    probe=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE t=CreateThread(nullptr,0,mockGame,nullptr,0,nullptr);
    assert(t && WaitForSingleObject(ready,5000)==WAIT_OBJECT_0);
    CtrlBlock ctrl{};
    g_ctrl=&ctrl; ctrl.tick=1; ctrl.state=SETUP_READY;
    orders::gameThread=LONG(GetThreadId(t)); orders::task.enabled=true;
    orders::publishTask();
    assert(CreatePanelWindows());
    for (View m : {live,paused,live,hidden,paused,live}) {
        ctrl.aiPaused=(m==paused);
        RefreshPanel(m!=hidden);
        if (m==live) UpdateWindow(g_buttons);
        InterlockedExchange(&mode,m);
        SetEvent(probe);
        assert(WaitForSingleObject(ready,5000)==WAIT_OBJECT_0);
    }
    InterlockedExchange(&mode,done);
    SetEvent(probe);
    assert(WaitForSingleObject(t,5000)==WAIT_OBJECT_0);
    DestroyWindow(g_panel);
    CloseHandle(t); CloseHandle(ready); CloseHandle(probe);
    puts("PASS: cross-thread Windows hit tests, enabled, paused, resumed, hidden, shown");
}
