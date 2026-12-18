// Render the real GDI panel and test its hidden windows. No game or visible UI.
#include "../src/adjutant_test.cpp"
#include <cassert>

static void checkPanelWindows(CtrlBlock &ctrl,HDC dc) {
    using namespace commandbar;
    assert(CreatePanelWindows());
    const LONG panelStyles=GetWindowLongW(g_panel,GWL_EXSTYLE);
    const LONG buttonStyles=GetWindowLongW(g_buttons,GWL_EXSTYLE);
    assert((panelStyles&WS_EX_LAYERED) && (panelStyles&WS_EX_TRANSPARENT));
    assert((buttonStyles&WS_EX_LAYERED) && !(buttonStyles&WS_EX_TRANSPARENT));
    assert((buttonStyles&WS_EX_NOACTIVATE) && GetWindow(g_buttons,GW_OWNER)==g_panel);
    BYTE alpha=0;
    DWORD flags=0;
    assert(GetLayeredWindowAttributes(g_buttons,nullptr,&alpha,&flags) && alpha && (flags&LWA_ALPHA));
    HRGN region=CreateRectRgn(0,0,0,0);
    assert(region && GetWindowRgn(g_buttons,region)==COMPLEXREGION);
    const COLORREF bg=GetPixel(dc,left-1,top);
    for (int y=0;y<PANEL_H;++y) {
        for (int x=0;x<PANEL_W;++x) {
            const bool painted=y>=top && y<top+height && x>=left && x<PANEL_W-left &&
                               GetPixel(dc,x,y)!=bg;
            const bool accepts=PtInRegion(region,x,y)!=0;
            if (painted!=accepts)
                std::fprintf(stderr,"Mismatch at %d,%d painted=%d accepts=%d\n",x,y,painted,accepts);
            assert(painted==accepts);
            if (accepts) assert(hit(x,y)>0);
        }
    }
    DeleteObject(region);
    for (int i=0;i<buttonCount;++i) {
        const int x=left+i*step+width/2, y=top+height/2;
        POINT p{x,y};
        assert(ClientToScreen(g_buttons,&p));
        assert(SendMessageW(g_panel,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y))==HTTRANSPARENT);
        assert(SendMessageW(g_buttons,WM_NCHITTEST,0,MAKELPARAM(p.x,p.y))==HTCLIENT);
        SendMessageW(g_buttons,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
        SendMessageW(g_buttons,WM_LBUTTONUP,0,MAKELPARAM(x,y));
        assert(InterlockedExchange(&orders::taskClick,0)==16+i+1);
    }
    const LPARAM first=MAKELPARAM(left+10,top+10);
    SendMessageW(g_buttons,WM_LBUTTONDOWN,MK_LBUTTON,first);
    SendMessageW(g_buttons,WM_LBUTTONUP,0,MAKELPARAM(left+width+1,top+10));
    assert(!orders::taskClick);
    SendMessageW(g_buttons,WM_LBUTTONDOWN,MK_LBUTTON,first);
    assert(down==1);
    RefreshPanel(false);
    assert(!down && !hover && GetCapture()!=g_buttons);
    assert(!IsWindowVisible(g_panel) && !IsWindowVisible(g_buttons));
    SendMessageW(g_buttons,WM_LBUTTONUP,0,first);
    assert(!orders::taskClick);
    ctrl.aiPaused=1;
    SendMessageW(g_buttons,WM_LBUTTONDOWN,MK_LBUTTON,first);
    SendMessageW(g_buttons,WM_LBUTTONUP,0,first);
    assert(!orders::taskClick);
    ctrl.aiPaused=0;
    DestroyWindow(g_panel);
    assert(!IsWindow(g_buttons));
}

int main(int argc,char **argv) {
    using namespace commandbar;
    CtrlBlock ctrl{};
    g_ctrl=&ctrl;
    ctrl.curMode=ctrl.nextMode=MODE_SELECTED;
    ctrl.curDifficulty=ctrl.nextDifficulty=DIFF_HARD;
    ctrl.tick=1; ctrl.nextEnabled=1;
    assert(!enabled() && hit(0,0)==0 && hit(left-1,top)==0 && hit(left,top+height)==0);
    ctrl.state=SETUP_READY;
    orders::gameThread=LONG(GetCurrentThreadId());
    orders::task.enabled=true;
    orders::publishTask();
    assert(enabled());
    for (int i=0;i<buttonCount;++i) {
        const int x=left+i*step;
        assert(hit(x,top)==i+1 && hit(x+width-1,top+height-1)==i+1);
        assert(hit(x+width,top)==0 && hit(x,top-1)==0);
        submit(i+1,ctrl.tick);
        assert(InterlockedExchange(&orders::taskClick,0)==16+i+1);
    }
    submit(3,2); assert(!orders::taskClick);
    ctrl.aiPaused=1; submit(3,1); assert(!orders::taskClick && !enabled());
    ctrl.aiPaused=0;
    orders::task.mission.click(Command::Assault,100);
    orders::publishTask();
    hotkeys::delegated.count=5;
    hotkeys::delegated.tracked[4].role=handoff::Role::Factory;
    hotkeys::message(L"托管 4   跳过 0   未确认 0");
    swprintf(selected,128,L"选中 1    有效对象 1    己方 1    首个 ID 2253");
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto &h=info.bmiHeader;
    h.biSize=sizeof(h); h.biWidth=PANEL_W; h.biHeight=PANEL_H;
    h.biPlanes=1; h.biBitCount=32; h.biCompression=BI_RGB;
    h.biSizeImage=PANEL_W*PANEL_H*4;
    void *pixels=nullptr;
    auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    assert(dc && bmp && pixels);
    auto previous=SelectObject(dc,bmp);
    DrawPanel(dc); GdiFlush();
    assert(GetPixel(dc,left+4,top+10)!=GetPixel(dc,left+step+4,top+10));
    checkPanelWindows(ctrl,dc);
    if (argc==2) {
        BITMAPFILEHEADER header{};
        header.bfType=0x4d42; header.bfOffBits=sizeof(header)+sizeof(h);
        header.bfSize=header.bfOffBits+h.biSizeImage;
        FILE *f=std::fopen(argv[1],"wb"); assert(f);
        std::fwrite(&header,sizeof header,1,f); std::fwrite(&h,sizeof h,1,f);
        std::fwrite(pixels,h.biSizeImage,1,f); std::fclose(f);
    }
    SelectObject(dc,previous); DeleteObject(bmp); DeleteDC(dc);
    g_ctrl=nullptr;
    puts("PASS: click-through panel, button regions vs GDI pixels, hide, pause and five mission buttons");
}
