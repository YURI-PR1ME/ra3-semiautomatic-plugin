// Included by the unified launcher only. No automatic load on timer ticks.
static HWND g_soloChoice, g_onlineChoice, g_hint, g_nameLabel, g_help;
static HFONT g_uiFont;
static constexpr int kSoloId = 41, kOnlineId = 42;

static void CreateUnifiedControls(HWND hwnd, HINSTANCE inst) {
    g_uiFont = CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                       int id, int x, int y, int w, int h, DWORD ex=0) {
        HWND c=CreateWindowExW(ex,cls,text,WS_CHILD|WS_VISIBLE|style,
                              x,y,w,h,hwnd,(HMENU)(INT_PTR)id,inst,nullptr);
        if (g_uiFont) SendMessageW(c,WM_SETFONT,(WPARAM)g_uiFont,TRUE);
        return c;
    };
    const DWORD choice=BS_RADIOBUTTON|WS_TABSTOP;
    const DWORD button=BS_PUSHBUTTON|WS_TABSTOP;
    const DWORD combo=CBS_DROPDOWNLIST|WS_TABSTOP|WS_VSCROLL;
    g_soloChoice=control(L"BUTTON",L"单机  ·  遭遇战 / 剧情战役",choice,kSoloId,20,14,236,30);
    g_onlineChoice=control(L"BUTTON",L"联机  ·  准备房同步",choice,kOnlineId,270,14,220,30);
    g_hint=control(L"STATIC",L"",SS_LEFT,104,20,58,324,27);
    g_btnInject=control(L"BUTTON",L"加载副官",BS_DEFPUSHBUTTON|WS_TABSTOP,1,352,49,148,40);
    control(L"STATIC",L"",SS_ETCHEDHORZ,0,20,102,480,2);
    g_status=control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX,100,20,117,482,122);
    control(L"STATIC",L"",SS_ETCHEDHORZ,0,20,244,480,2);
    g_btnAttach=control(L"BUTTON",L"下局启用",button,2,20,260,112,34);
    g_btnDetach=control(L"BUTTON",L"下局停用",button,3,142,260,112,34);
    g_btnPanel=control(L"BUTTON",L"显示 / 隐藏面板",button,4,264,260,125,34);
    g_btnPause=control(L"BUTTON",L"暂停 AI",button,6,399,260,101,34);
    control(L"STATIC",L"下局托管",SS_LEFT,103,20,314,80,26);
    g_mode=control(L"COMBOBOX",L"",combo,7,106,310,148,128);
    for (auto m : {MODE_FULL,MODE_SELECTED})
        SendMessageW(g_mode,CB_ADDSTRING,0,(LPARAM)ModeName(m));
    control(L"STATIC",L"下局难度",SS_LEFT,102,270,314,80,26);
    g_combo=control(L"COMBOBOX",L"",combo,5,354,310,146,166);
    for (int d=DIFF_EASY;d<=DIFF_BRUTAL;++d)
        SendMessageW(g_combo,CB_ADDSTRING,0,(LPARAM)DifficultyName(d));
    g_nameLabel=control(L"STATIC",L"备用游戏昵称",SS_LEFT,105,20,362,110,25);
    g_nameEdit=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,31,135,357,254,30,WS_EX_CLIENTEDGE);
    SendMessageW(g_nameEdit,EM_SETLIMITTEXT,100,0);
    g_nameButton=control(L"BUTTON",L"应用",button,32,399,355,101,34);
    g_help=control(L"STATIC",L"",SS_LEFT,101,20,404,484,100);
}

static void RefreshUnifiedControls(Link link, LONG build) {
    using unified::Mode;
    const bool ready=link==Link::Ready;
    const bool solo=g_session.mode==Mode::Solo, online=g_session.mode==Mode::Online;
    const bool locked=g_session.owner && g_session.owner==g_pid;
    SendMessageW(g_soloChoice,BM_SETCHECK,solo?BST_CHECKED:BST_UNCHECKED,0);
    SendMessageW(g_onlineChoice,BM_SETCHECK,online?BST_CHECKED:BST_UNCHECKED,0);
    EnableWindow(g_soloChoice,g_session.selectable && !g_session.busy);
    EnableWindow(g_onlineChoice,g_session.selectable && !g_session.busy);
    EnableWindow(g_btnInject,g_session.canLoad(link,build));
    SetWindowTextW(g_btnInject,ready ? (solo?L"单机已加载":L"联机已加载") :
        g_session.busy?L"正在加载…" : solo?L"加载单机副官":online?L"加载联机副官":L"加载副官");
    SetWindowTextW(g_hint,locked?L"切换模式需要完全退出并重开游戏。" :
        online?L"进入准备房前，在主菜单加载。":solo?L"开始遭遇战或新任务前，在主菜单加载。":
        L"请选择模式，然后在游戏主菜单加载。");
    static bool initialized=false;
    static Mode last=Mode::None;
    const bool changed=!initialized || last!=g_session.mode;
    if (changed) {
        initialized=true;
        for (HWND c : {g_nameLabel,g_nameEdit,g_nameButton})
            ShowWindow(c,online?SW_SHOWNA:SW_HIDE);
    }
    EnableWindow(g_nameEdit,online && ready);
    EnableWindow(g_nameButton,online && ready);
    static DWORD owner=0;
    if (owner!=g_pid || last!=g_session.mode) {
        owner=g_pid;
        last=g_session.mode;
        SetWindowTextW(g_nameEdit,L"");
        SetWindowTextW(g_nameButton,L"应用");
    }
    if (!ready) {
        SendMessageW(g_combo,CB_SETCURSEL,-1,0);
        SendMessageW(g_mode,CB_SETCURSEL,-1,0);
    }
    const bool pending=online && (PausePending(g_last) ||
        g_last.cmd==CMD_PAUSE_AI || g_last.cmd==CMD_RESUME_AI);
    SetWindowTextW(g_btnPause,pending?L"等待同步":g_last.aiPaused?L"恢复 AI":L"暂停 AI");
    EnableWindow(g_btnPanel,ready && g_last.cmd==CMD_NONE);
    if (!changed) return;
    static const wchar_t keys[]=L"Z+S 托管所选    Z+A 收回所选    X+A 暂停或恢复\r\n"
        L"X+S 在全局模式下全部交还，在指定模式下全部收回。";
    const wchar_t* tip=online ?
        L"所有真人使用同一版，人数和校验码一致后开局。\r\n"
        L"自动取名失败时填本机昵称。聊天会显示配置消息。" :
        solo ? L"只托管本地玩家，不收发房间消息。单机请勿进联机房。\r\n"
               L"剧情任务建议先选指定托管。关卡已有本地 AI 时跳过创建。" :
        L"独自游玩请选择单机。与其他玩家一起游戏请选择联机。\r\n"
        L"加载后可设置下局的托管方式和难度。";
    SetWindowPos(g_help,nullptr,20,online?404:360,484,online?102:132,SWP_NOZORDER|SWP_NOACTIVATE);
    SetWindowTextW(g_help,(std::wstring(tip)+L"\r\n"+keys).c_str());
}
