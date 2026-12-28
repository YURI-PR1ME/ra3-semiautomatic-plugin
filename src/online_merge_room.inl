// Included in the room worker's anonymous namespace for -OnlineMerge.
// Only the worker reads files. The game thread consumes a bounded snapshot
// without waiting for chat I/O, scanning, timers or a network response.
merge1::Visit g_visit;
std::string g_mergeSource;
bool g_waitingNameLogged=false;
ULONGLONG g_lastPlanNotice=0;
std::string g_lastTag;
unsigned g_lastVotes=0;

std::string LocalStartStamp() {
    FILETIME created{},exit{},kernel{},user{},local{};
    SYSTEMTIME st{};
    if (!GetProcessTimes(GetCurrentProcess(),&created,&exit,&kernel,&user) ||
        !FileTimeToLocalFileTime(&created,&local) || !FileTimeToSystemTime(&local,&st)) return {};
    char buf[40]{};
    std::snprintf(buf,sizeof(buf),"%04u-%02u-%02u %02u:%02u:%02u.%03u",
        unsigned(st.wYear),unsigned(st.wMonth),unsigned(st.wDay),unsigned(st.wHour),
        unsigned(st.wMinute),unsigned(st.wSecond),unsigned(st.wMilliseconds));
    return buf;
}

// Cache unchanged files while waiting. Read only the two known client
// logs. Never search unrelated directories or write log contents to disk.
struct LoginFile {
    std::wstring path;
    FILETIME written{};
    LONGLONG length=-1;
    merge1::SignIn entry;
    DWORD error=0;
    void read(const std::wstring& file,const std::string& since) {
        WIN32_FILE_ATTRIBUTE_DATA attr{};
        if (!GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&attr)) {
            error=GetLastError(); length=-1; entry={}; entry.status="stat"; return;
        }
        LARGE_INTEGER size{};
        size.HighPart=attr.nFileSizeHigh;
        size.LowPart=attr.nFileSizeLow;
        if (!error && file==path && size.QuadPart==length &&
            CompareFileTime(&attr.ftLastWriteTime,&written)==0) return;
        length=-1; entry={};
        HANDLE f=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                             nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (f==INVALID_HANDLE_VALUE) { error=GetLastError(); entry.status="open"; return; }
        LARGE_INTEGER offset{};
        offset.QuadPart=std::max<LONGLONG>(0,size.QuadPart-4*1024*1024);
        std::string text(size_t(size.QuadPart-offset.QuadPart),'\0');
        DWORD got=0;
        const bool ok=SetFilePointerEx(f,offset,nullptr,FILE_BEGIN) &&
                      ReadFile(f,text.data(),DWORD(text.size()),&got,nullptr);
        error=ok?0:GetLastError();
        CloseHandle(f);
        if (!ok || got!=text.size()) { entry.status="read"; return; }
        entry=merge1::parseSignIn(text,since);
        if (text.empty()) entry.status="empty";
        path=file; length=size.QuadPart; written=attr.ftLastWriteTime;
    }
};
struct LoginDirectory {
    LoginFile current,old;
    merge1::NameChoice lookup(const std::wstring& dir,const std::string& since,std::string& details) {
        if (dir.empty()) { details="unavailable"; return {}; }
        current.read(JoinPath(dir,L"NativeDll.dll.txt"),since);
        old.read(JoinPath(dir,L"NativeDll.dll.old.txt"),since);
        details=std::string(current.entry.status)+"/"+std::to_string(current.error)+","+
                old.entry.status+"/"+std::to_string(old.error);
        return merge1::selectName(current.entry,old.entry,{},{});
    }
};

merge1::NameChoice LocalSignIn(std::string& report) {
    static LoginDirectory loaded,standard;
    static const auto since=LocalStartStamp();
    std::wstring dir,defaultDir;
    wchar_t path[2048]{};
    HMODULE mod=GetModuleHandleW(L"NativeDll.dll");
    if (mod) {
        const DWORD n=GetModuleFileNameW(mod,path,2048);
        if (n && n<2048) dir=merge1::componentLogDir(std::wstring(path,n));
    }
    DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",path,2048);
    if (n && n<2048) defaultDir=JoinPath(path,L"Programs\\RA3BattleNet\\RA3BattleNetData\\Logs");
    std::string detail;
    auto chosen=loaded.lookup(dir,since,detail);
    report=std::string("component=")+(mod?"loaded":"missing")+" actual="+detail;
    if (chosen.name.empty() && _wcsicmp(defaultDir.c_str(),dir.c_str())!=0) {
        chosen=standard.lookup(defaultDir,since,detail);
        report+=" default="+detail;
    }
    return chosen;
}

void RefreshMergeName() {
    static std::string lastReport;
    std::string report;
    auto chosen=LocalSignIn(report);
    if (chosen.name.empty()) {
        char manual[52]{};
        if (!ReadFallbackName(g_ctrl,manual)) return;
        std::string file;
        std::vector<unsigned char> buf;
        if (ReadFileBytes(JoinPath(g_runtimeDir,L"adjutant-name.txt"),&buf) &&
            !buf.empty() && buf.size()<=merge1::maxName+5) {
            file.assign(buf.begin(),buf.end());
            if (file.compare(0,3,"\xef\xbb\xbf")==0) file.erase(0,3);
            while (!file.empty() && (file.back()=='\n'||file.back()=='\r')) file.pop_back();
            if (merge1::wide(file).empty()) report+=" file=invalid";
        }
        chosen=merge1::selectName({},{},manual,file);
    }
    if (report!=lastReport) {
        Logf("NAME lookup %s",report.c_str());
        lastReport=report;
    }
    std::lock_guard<std::mutex> lock(g_stateLock);
    // A sign-in already observed during this process stays valid when both
    // files roll over again. Do not silently switch to an older fallback.
    if (g_mergeSource.find("battlenet")==0 && chosen.source.find("battlenet")!=0) return;
    if (chosen.name.empty()) {
        if (!g_nickname.empty()) {
            if (g_visit.generation && !g_visit.consumed && !g_visit.waitingName()) g_visit.fail("nickname-cleared");
            g_nickname.clear(); g_mergeSource.clear();
        }
        if (!g_waitingNameLogged) {
            g_status=L"等待战网昵称，可在启动器填备用昵称并应用";
            Logf("NAME waiting for current game sign-in");
            g_waitingNameLogged=true;
        }
        return;
    }
    if (g_nickname==chosen.name && g_mergeSource==chosen.source) return;
    if (g_nickname!=chosen.name && g_visit.generation && !g_visit.consumed && !g_visit.waitingName())
        g_visit.fail("nickname-changed");
    g_nickname=chosen.name;
    g_mergeSource=chosen.source;
    g_waitingNameLogged=false;
    g_status=L"已取得游戏昵称，等待进入准备房";
    Logf("NAME source=%s bytes=%u",chosen.source.c_str(),unsigned(chosen.name.size()));
}
std::string VisitRound() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return roomproto::Hex32(ft.dwHighDateTime)+roomproto::Hex32(ft.dwLowDateTime);
}
merge1::Profile OwnProfile() {
    return {g_playerId,g_roundId,g_nickname,g_configCode,g_configVersion};
}
void ReportVotes() {
    const unsigned a=unsigned(g_visit.count(g_visit.ack)),r=unsigned(g_visit.count(g_visit.ready));
    const unsigned state=a*100+r+(g_visit.complete()?10000:0)+(!g_visit.error.empty()?20000:0);
    if (state==g_lastVotes && g_lastTag==g_visit.tag) return;
    g_lastTag=g_visit.tag; g_lastVotes=state;
    Logf("ROOM table generation=%u rows=%u tag=%s ackPeers=%u readyPeers=%u confirmed=%d error=%s",
        g_visit.generation,unsigned(g_visit.people.size()),g_visit.tag.c_str(),a,r,
        int(g_visit.complete()),g_visit.error.empty()?"none":g_visit.error.c_str());
}
void MergeSend(ULONGLONG now) {
    if (now<g_nextSendAt) return;
    merge1::Packet msg;
    {
        std::lock_guard<std::mutex> lock(g_stateLock);
        msg=g_visit.next(now);
    }
    if (!msg.kind) return;
    const auto text=merge1::wire(msg);
    std::string why;
    if (text.empty() || !SendViaChatComponent(text,&why)) {
        g_nextSendAt=now+kSendRetryMs;
        if (!g_lastPlanNotice || now-g_lastPlanNotice>5000) {
            Logf("QUEUE retry kind=%c error=%s",msg.kind,why.c_str());
            g_lastPlanNotice=now;
        }
        return;
    }
    g_nextSendAt=now+kSendGapMs;
    std::lock_guard<std::mutex> lock(g_stateLock);
    g_visit.sent(msg,now);
    Logf("SENT kind=%c version=%u code=%s tag=%s serial=%u",msg.kind,
        msg.player.version,msg.player.code.c_str(),msg.tag.c_str(),msg.serial);
    ReportVotes();
}
