#pragma once
#include <initializer_list>
// UI thread. The click channel contains a match serial and a command only.
namespace commandbar {
using tactics::Command;
using tactics::Phase;
using tactics::Notice;
using sel::U;
constexpr int buttonCount=5,top=37,height=37,left=12,corner=8;
#ifdef RA3_ONLINE_MERGE
constexpr int step=120,width=114;
#else
constexpr int step=102,width=96;
#endif
static const wchar_t *labels[]={L"计划进攻",L"立刻进攻",L"打击目标",L"驻守地点",L"自主指挥"};
static_assert(sizeof(labels)/sizeof(labels[0])==buttonCount,"button labels");
static int hover=0,down=0;
static LONG downSerial=0;
static bool enabled() {
    return g_ctrl && g_ctrl->state==SETUP_READY && !g_ctrl->aiPaused &&
#ifdef RA3_ONLINE_MERGE
           g_panelVisible && g_uiReady.load() && !roomsync::ShowRoom() && orders::taskView;
#else
           orders::gameThread && orders::taskView;
#endif
}
static int hit(int x,int y) {
    if (x<left || y<top || y>=top+height || x>=left+step*buttonCount) return 0;
    x-=left;
    return x%step<width ? x/step+1 : 0;
}
// Clip the input window itself. Even another thread's window can then
// receive the mouse in the gaps and outside the rounded button outlines.
static HRGN buttonRegion() {
    HRGN region=CreateRectRgn(0,0,0,0);
    if (!region) return nullptr;
    for (int i=0;i<buttonCount;++i) {
        const int x=left+i*step;
        // Match RoundRect's one-pixel pen at the right/bottom edges and
        // corner tips. The panel test compares the region to the drawn pixels.
        HRGN button=CreateRoundRectRgn(x,top,x+width+1,top+height+1,corner-1,corner);
        const bool ok=button && CombineRgn(region,region,button,RGN_OR)!=ERROR;
        if (button) DeleteObject(button);
        if (!ok) { DeleteObject(region); return nullptr; }
    }
    return region;
}
static void submit(int button,LONG serial) {
    if (!enabled() || serial!=g_ctrl->tick || button<0 || button>buttonCount) return;
#ifdef RA3_ONLINE_MERGE
    if (orders::taskPending) return;
    InterlockedCompareExchange(&orders::taskClick,LONG((U(serial)<<4)|U(button)),0);
#else
    InterlockedExchange(&orders::taskClick,LONG((U(serial)<<4)|U(button)));
#endif
}
static void paintText(HDC dc,int x,int y,const wchar_t *s,COLORREF color) {
    RECT box{x,y,PANEL_W-10,y+21};
    SetTextColor(dc,color);
    DrawTextW(dc,s,-1,&box,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
}
static void icon(HDC dc,int i,int x,int y,COLORREF color) {
    HPEN pen=CreatePen(PS_SOLID,2,color);
    auto old=SelectObject(dc,pen);
    auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    auto line=[&](int a,int b,int c,int d) {
        MoveToEx(dc,x+a,y+b,nullptr); LineTo(dc,x+c,y+d);
    };
    if (i==1) {
        for (int h:{-4,3}) { line(-7,h+4,0,h-2); line(0,h-2,7,h+4); }
    } else if (i==2) {
        POINT p[]={{x+2,y-8},{x-4,y+1},{x,y+1},{x-2,y+8}};
        Polyline(dc,p,4);
    } else if (i==3) {
        Ellipse(dc,x-6,y-6,x+7,y+7);
        line(-9,0,-3,0); line(4,0,10,0); line(0,-9,0,-3); line(0,4,0,10);
    } else if (i==4) {
        POINT p[]={{x,y-8},{x+7,y-5},{x+6,y+3},{x,y+8},{x-6,y+3},{x-7,y-5},{x,y-8}};
        Polyline(dc,p,7);
    } else {
        Arc(dc,x-7,y-7,x+8,y+8,x+7,y-3,x+7,y+3);
        line(7,-8,7,-2);line(7,-2,1,-2);
    }
    SelectObject(dc,brush); SelectObject(dc,old); DeleteObject(pen);
}
static void draw(HDC dc) {
    const U snapshot=U(orders::taskView);
    const Command wait=Command((snapshot>>1)&7);
    const Phase phase=Phase((snapshot>>4)&15);
    const Notice notice=Notice((snapshot>>8)&15);
    const U count=snapshot>>12;
    const bool live=enabled();
    int active=phase==Phase::Rally || phase==Phase::Assault ? 1 :
               phase==Phase::Immediate ? 2 :
               phase==Phase::Strike ? 3 : phase==Phase::Guard ? 4 : 5;
    for (int i=1;i<=buttonCount;++i) {
        const bool aim=int(wait)==i;
        const bool selected=live && (aim || (wait==Command::None && active==i));
        const COLORREF ink=!live ? RGB(103,123,143) : aim ? RGB(255,211,124) :
                           selected ? RGB(123,238,201) : RGB(210,230,249);
        const int x=left+step*(i-1);
        COLORREF bg=!live ? RGB(23,32,44) : down==i ? RGB(39,85,109) :
                    hover==i ? RGB(43,73,98) : aim ? RGB(77,56,26) :
                    selected ? RGB(20,64,63) : RGB(29,47,66);
        HBRUSH brush=CreateSolidBrush(bg);
        HPEN pen=CreatePen(PS_SOLID,1,selected ? ink : hover==i && live ? RGB(110,179,227) : RGB(47,70,89));
        auto oldBrush=SelectObject(dc,brush); auto oldPen=SelectObject(dc,pen);
        RoundRect(dc,x,top,x+width,top+height,corner,corner);
        SelectObject(dc,oldPen); SelectObject(dc,oldBrush); DeleteObject(pen); DeleteObject(brush);
        icon(dc,i,x+17,top+18,ink);
        RECT box{x+28,top,x+width-2,top+height};
        SetTextColor(dc,ink);
        DrawTextW(dc,labels[i-1],-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    }
    const wchar_t *hint=nullptr;
    wchar_t state[112]{};
    if (g_ctrl && g_ctrl->state==SETUP_ISOLATION_FAILED)
        hint=L"本局副官已停用，单位和建筑均由玩家控制";
#ifdef RA3_ONLINE_MERGE
    else if (!g_ctrl || g_ctrl->state!=SETUP_READY) hint=L"本槽副官就绪后可下令";
    else if (orders::taskPending || orders::taskClick) hint=L"正在同步按钮操作，请等到选点提示出现后再下令";
    else if (orders::taskError==1) hint=L"按钮操作未确认，请等待或重新点击";
    else if (orders::taskError==2) hint=L"选中单位过多，请选择不超过 253 个单位再点按钮";
#else
    else if (!g_ctrl || g_ctrl->state!=SETUP_READY) hint=L"单机遭遇战或剧情任务中，副官就绪后可下令";
#endif
    else if (!snapshot) hint=L"战术指令未通过版本检查，原托管功能保持可用";
    else if (!live) hint=L"副官已暂停，X+A 恢复后可下令";
#ifdef RA3_ONLINE_MERGE
    else if (wait==Command::Strike) hint=L"用游戏攻击键点可见敌人    Esc 取消    经典模式可用左键";
    else if (wait!=Command::None) hint=L"用游戏移动键点地面    Esc 取消    经典模式可用左键";
#else
    else if (wait==Command::Strike) hint=L"选己方攻击单位，右键可见敌人    Esc 取消";
    else if (wait!=Command::None) hint=L"选己方移动单位，右键指定地面    Esc 取消";
#endif
    else if (notice==Notice::Empty) hint=g_ctrl->curMode==MODE_SELECTED ?
        L"没有可调动的战斗单位，请先用 Z+S 托管部队" :
        L"没有可调动的部队，请选中 AI 控制的战斗单位再下令";
    else if (notice==Notice::Invalid) hint=L"目标不匹配，请重新点指令并指定目标";
    else if (notice==Notice::Failed) hint=L"游戏未接收本次任务，请重新下令";
#ifdef RA3_ONLINE_MERGE
    else if (phase==Phase::Idle) {
        if (notice==Notice::Expired) hint=L"选点已超时，恢复普通操作";
        else if (notice==Notice::Cancelled) hint=L"已取消选点，恢复普通操作";
        else if (notice==Notice::Done) hint=L"任务结束，副官已恢复自主指挥";
        else hint=L"先选己方单位，再点任务。等选点提示出现后，用游戏操作键指定目标。";
#else
    else if (phase==Phase::Idle) {
        if (notice==Notice::Expired) hint=L"选点已超时，右键恢复正常";
        else if (notice==Notice::Cancelled) hint=L"已取消选点，右键恢复正常";
        else if (notice==Notice::Done) hint=L"任务指挥时间结束，副官已恢复自主指挥";
        else hint=L"选己方单位 → 点任务 → 右键地面或敌人";
#endif
    } else {
        const wchar_t *action=phase==Phase::Rally ? L"集结中" :
            (phase==Phase::Assault || phase==Phase::Immediate) ? L"进攻中" :
            phase==Phase::Guard ? L"驻守中" :
            phase==Phase::Strike ? L"正在打击目标" : L"正在交回副官";
        swprintf(state,112,L"%ls  ·  %u 个单位    点「自主指挥」解除",action,count);
        hint=state;
    }
    paintText(dc,13,top+height+5,hint,wait!=Command::None?RGB(255,205,117):RGB(168,213,250));
}
} // namespace commandbar
