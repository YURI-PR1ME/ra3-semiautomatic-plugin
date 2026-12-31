// No WinMain, game process, live controller or game DLL execution.
#define EXIT_TEST 1
#define RA3_ONLINE_BETA 1
#define RA3_ONLINE_MERGE 1
#define RA3_UNIFIED_LAUNCHER 1
#include "../src/adjutant_launcher.cpp"
#include <cassert>

using unified::Mode;
static constexpr DWORD pid=2171;

static void testControl(LONG version) {
    const bool solo=version==SOLO_VERSION;
    const DWORD size=solo?80:136;
    HANDLE map=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,size,kCtrlName);
    assert(map && GetLastError()!=ERROR_ALREADY_EXISTS);
    auto b=static_cast<CtrlBlock*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,size));
    assert(b);
    b->magic=CTRL_MAGIC; b->installed=1; b->process=pid; b->version=version;
    b->state=SETUP_READY; b->queue=1;
    assert(WriteNext(pid,true) && WriteDifficulty(pid,DIFF_BRUTAL));
    assert(WriteCtrl(pid,SetMode,MODE_SELECTED));
    assert(!WriteNext(pid+1,false) && !WriteDifficulty(pid,10));
    assert(!WriteCtrl(pid,SetMode,5));
    assert(WriteCmd(pid,CMD_PAUSE_AI)==solo);
    b->queue=0;
    if (!solo) assert(WriteCmd(pid,CMD_PAUSE_AI));
    assert(!WriteCmd(pid,CMD_TOGGLE_PANEL));
    b->cmd=CMD_NONE; b->aiPaused=1;
    assert(WriteCmd(pid,CMD_RESUME_AI));
    assert(WriteCtrl(pid,WriteNameFromUi,0,sizeof(CtrlBlock))==!solo);
    if (!solo) assert(!std::strcmp(b->fallbackName,"TestName"));
    CtrlBlock snapshot{};
    assert(!ReadCtrl(&snapshot) && !snapshot.fallbackName[0]);
    assert(GetLink(pid,0,snapshot,true)==Link::Ready);
    assert(GetLink(pid+1,0,snapshot,true)==Link::WrongGame);
    assert(NextSettings(snapshot).code()==113);
    b->version=48;
    assert(!ReadCtrl(&snapshot) && GetLink(pid,0,snapshot,true)==Link::WrongVersion);
    assert(!WriteNext(pid,false) && !WriteCmd(pid,CMD_TOGGLE_PANEL));
    UnmapViewOfFile(b); CloseHandle(map);
}

static bool visibleStyle(HWND w) { return (GetWindowLongW(w,GWL_STYLE)&WS_VISIBLE)!=0; }
static bool contains(HWND w, const wchar_t* expected) {
    wchar_t t[640]{};
    GetWindowTextW(w,t,640);
    return wcsstr(t,expected)!=nullptr;
}

static void testChoices() {
    HINSTANCE inst=GetModuleHandleW(nullptr);
    HWND parent=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,520,522,nullptr,nullptr,inst,nullptr);
    assert(parent);
    CreateUnifiedControls(parent,inst);
    assert(g_soloChoice && g_onlineChoice && g_btnInject && g_btnPause && g_nameEdit && g_combo);
    g_pid=0;
    RenderUi(Link::NoGame,ERROR_FILE_NOT_FOUND,-1,BUILD_UNKNOWN);
    assert(contains(g_help,L"独自游玩") && !visibleStyle(g_nameEdit));
    g_pid=pid;
    RenderUi(Link::NotLoaded,ERROR_FILE_NOT_FOUND,0,BUILD_STEAM);
    assert(!IsWindowEnabled(g_btnInject) && !FindEmbeddedDll(BUILD_STEAM));
    for (auto mode:{Mode::Solo,Mode::Online}) {
        bool solo=mode==Mode::Solo;
        assert(g_session.choose(mode));
        RenderUi(Link::NotLoaded,ERROR_FILE_NOT_FOUND,0,BUILD_UNKNOWN);
        assert(!IsWindowEnabled(g_btnInject) && !FindEmbeddedDll(BUILD_UNKNOWN));
        RenderUi(Link::NotLoaded,ERROR_FILE_NOT_FOUND,0,BUILD_STEAM);
        assert(IsWindowEnabled(g_btnInject));
        assert(visibleStyle(g_nameEdit)==!solo);
        g_session.busy=true;
        RefreshUnifiedControls(Link::NotLoaded,BUILD_STEAM);
        assert(!IsWindowEnabled(g_btnInject) && !IsWindowEnabled(g_soloChoice));
        assert(!g_session.choose(Mode::Online));
        g_session.busy=false;
        const auto* steam=FindEmbeddedDll(BUILD_STEAM);
        const auto* retail=FindEmbeddedDll(BUILD_RETAIL);
        assert(steam && steam->resource==(solo?IDR_ADJUTANT_SOLO_STEAM:IDR_ADJUTANT_STEAM));
        assert(retail && retail->resource==(solo?IDR_ADJUTANT_SOLO_RETAIL:IDR_ADJUTANT_RETAIL));
        g_session={}; // simulate reopening the launcher mid-game
        g_last.version=solo?32:49;
        g_last.process=pid; g_last.installed=1; g_last.magic=CTRL_MAGIC;
        g_last.state=SETUP_READY; g_last.tick=1; g_last.queue=1;
        RenderUi(GetLink(pid,0,g_last,true),0,-1,BUILD_UNKNOWN);
        assert(g_session.mode==mode && !g_session.choose(solo?Mode::Online:Mode::Solo));
        assert(!IsWindowEnabled(g_btnInject) && !IsWindowEnabled(g_soloChoice));
        assert(bool(IsWindowEnabled(g_nameEdit))==!solo && visibleStyle(g_nameEdit)==!solo);
        assert(bool(IsWindowEnabled(g_btnPause))==solo);
        assert(contains(g_status,L"本槽码")==!solo && contains(g_status,L"等待分发")==!solo);
        g_last.queue=0;
        RenderUi(Link::Ready,0,-1,BUILD_UNKNOWN);
        assert(IsWindowEnabled(g_btnPause));
        if (!solo) {
            g_last.state=SETUP_MERGE_SKIPPED;
            RenderUi(Link::Ready,0,-1,BUILD_UNKNOWN);
            assert(g_session.mode==Mode::Online && !IsWindowEnabled(g_btnPause));
            assert(contains(g_status,L"准备房配置未匹配"));
        }
        RenderUi(Link::NotLoaded,ERROR_FILE_NOT_FOUND,0,BUILD_RETAIL);
        assert(!IsWindowEnabled(g_btnInject));
        g_multipleGames=true;
        g_pid=0;
        RenderUi(Link::NoGame,ERROR_FILE_NOT_FOUND,-1,BUILD_UNKNOWN);
        assert(!g_session.choose(Mode::Online));
        g_multipleGames=false;
        g_pid=pid;
        RenderUi(Link::NotLoaded,ERROR_FILE_NOT_FOUND,0,BUILD_STEAM);
        assert(!IsWindowEnabled(g_btnInject));
        g_pid=0; g_last={};
        RenderUi(Link::NoGame,ERROR_FILE_NOT_FOUND,-1,BUILD_UNKNOWN);
        assert(g_session.mode==Mode::None);
        g_pid=pid;
    }
    for (auto link:{Link::Missing,Link::Denied,Link::WrongVersion,Link::WrongGame,Link::Invalid}) {
        RenderUi(link,ERROR_INVALID_DATA,0,BUILD_RETAIL);
        assert(!IsWindowEnabled(g_btnInject) && !g_session.choose(Mode::Solo));
    }
    DestroyWindow(parent);
    if (g_uiFont) DeleteObject(g_uiFont);
}

static void verifyResources(char** paths) {
    HMODULE image=LoadLibraryExA(paths[0],nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    assert(image);
    int ids[]={IDR_ADJUTANT_STEAM, IDR_ADJUTANT_RETAIL, IDR_ADJUTANT_SOLO_STEAM, IDR_ADJUTANT_SOLO_RETAIL};
    for (int i=0;i<4;++i) {
        auto res=FindResourceW(image,MAKEINTRESOURCEW(ids[i]),MAKEINTRESOURCEW(10));
        assert(res);
        auto data=LockResource(LoadResource(image,res));
        DWORD bytes=SizeofResource(image,res);
        assert(bytes && data);
        FILE* f=fopen(paths[i+1],"rb");
        assert(f);
        std::vector<unsigned char> expected(bytes);
        assert(fread(expected.data(),1,bytes,f)==bytes && fgetc(f)==EOF);
        fclose(f);
        assert(!memcmp(data,expected.data(),bytes));
        printf("PASS: embedded resource %x matches %lu bytes\n",ids[i],bytes);
    }
    FreeLibrary(image);
}

int main(int argc, char** argv) {
    if (argc==6) { verifyResources(argv+1); return 0; }
    assert(argc==1);
    std::snprintf(kCtrlName,sizeof kCtrlName,"Local\\Ra3UnifiedTest_%lu",GetCurrentProcessId());
    std::strcpy(g_nameValue,"TestName");
    testControl(32); testControl(49);
    testChoices();
    puts("PASS: unified pre-load choice, four builds, reconnect, command isolation, missing profiles and mode lock");
}
