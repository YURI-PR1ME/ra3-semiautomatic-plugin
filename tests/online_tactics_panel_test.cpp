// Exercise the real merge overlay in a standalone process with no game.
#define RA3_ONLINE_BETA 1
#define RA3_ONLINE_MERGE 1
#define EXIT_TEST 1
#include "../src/online_adjutant.cpp"
#include <cassert>

namespace roomsync {
static bool lobby=false;
bool ShowRoom(){ return lobby; }
void DrawPanel(HDC,int,int){}
void Start(CtrlBlock*,HINSTANCE){}
void Stop(){}
const char* Consume(merge1::Snapshot&){return "test";}
}
static void checkBar() {
    using namespace commandbar;
    assert(enabled());
    assert(GetWindow(g_buttons,GW_OWNER)==g_panel);
    assert(GetWindowLongW(g_panel,GWL_EXSTYLE)&WS_EX_TRANSPARENT);
    assert(!(GetWindowLongW(g_buttons,GWL_EXSTYLE)&WS_EX_TRANSPARENT));
    assert(GetWindowLongW(g_buttons,GWL_EXSTYLE)&WS_EX_NOACTIVATE);
    HRGN region=CreateRectRgn(0,0,0,0);
    assert(GetWindowRgn(g_buttons,region)==COMPLEXREGION);
    for (int i=0;i<buttonCount;++i) {
        const int x=left+i*step+width/2,y=top+height/2;
        assert(PtInRegion(region,x,y));
        assert(!PtInRegion(region,left+i*step+width+1,y));
        assert(!PtInRegion(region,x,top-1) && !PtInRegion(region,x,top+height+1));
        POINT screen{x,y}; ClientToScreen(g_buttons,&screen);
        auto pt=MAKELPARAM(screen.x,screen.y);
        assert(SendMessageW(g_panel,WM_NCHITTEST,0,pt)==HTTRANSPARENT);
        assert(SendMessageW(g_buttons,WM_NCHITTEST,0,pt)==HTCLIENT);
        SendMessageW(g_buttons,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
        SendMessageW(g_buttons,WM_LBUTTONUP,0,MAKELPARAM(x,y));
        assert(InterlockedExchange(&orders::taskClick,0)==LONG((g_ctrl->tick<<4)|(i+1)));
    }
    assert(!PtInRegion(region,20,155));
    DeleteObject(region);
    submit(3,g_ctrl->tick-1);
    assert(!orders::taskClick);
    orders::taskPending=1;submit(2,g_ctrl->tick);assert(!orders::taskClick);
    orders::taskPending=0;
    g_ctrl->aiPaused=1; assert(!enabled());
    g_ctrl->aiPaused=0; roomsync::lobby=true; assert(!enabled());
    roomsync::lobby=false; g_panelVisible=0; assert(!enabled());
    g_panelVisible=1;g_ctrl->state=SETUP_DISABLED;assert(!enabled());
    g_ctrl->state=SETUP_READY;assert(enabled());
}
int main(int argc,char** argv) {
    CtrlBlock block{};
    g_ctrl=&block;
    block.state=SETUP_READY;block.tick=3;block.nextEnabled=1;
    block.curMode=block.nextMode=MODE_SELECTED;
    block.curDifficulty=block.nextDifficulty=DIFF_BRUTAL;
    g_uiReady=1;g_uiLocal=3;g_uiMask=12;g_uiCode[2]=102;g_uiCode[3]=113;
    g_uiEvents=1;g_uiLastSlot=3;g_uiLastGroup=260;g_uiLastFrame=1260;
    g_uiUnits=8;g_uiBuildings=1;g_corona=true;
    orders::taskView=1|(LONG(tactics::Phase::Guard)<<4)|(8<<12);
    assert(createPanelWindow() && g_buttons);
    checkBar();
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof h;h.biWidth=PANEL_W;h.biHeight=PANEL_H;h.biPlanes=1;h.biBitCount=32;
    void* pixels=nullptr;
    auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    assert(bmp && pixels);
    auto old=SelectObject(dc,bmp);
    drawPanel(dc);GdiFlush();
    auto& t=commandbar::top;
    assert(GetPixel(dc,commandbar::left+5,t+10)!=GetPixel(dc,4,t+10));
    if (argc==2) {
        FILE* f=std::fopen(argv[1],"wb");assert(f);
        BITMAPFILEHEADER file{};
        file.bfType=0x4d42;file.bfOffBits=sizeof file+sizeof h;
        file.bfSize=file.bfOffBits+PANEL_W*PANEL_H*4;
        std::fwrite(&file,sizeof file,1,f);std::fwrite(&h,sizeof h,1,f);
        std::fwrite(pixels,4,PANEL_W*PANEL_H,f);std::fclose(f);
    }
    SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);DestroyWindow(g_panel);
    puts("PASS: merge panel, five click routes, stale clicks, pending, lobby, pause, disabled and gaps");
    return 0;
}
