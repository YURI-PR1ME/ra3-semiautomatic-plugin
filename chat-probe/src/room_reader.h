// Included in chat_probe.cpp inside its private namespace. All calls below
// run on the existing UI tick, using only the current chat list, never input.
struct RoomReader {
    chatprobe::Receiver rx;
    chatprobe::RowWindow window;
    unsigned notices=0, sent=0, bad=0, echoes=0, joins=0;
    int total=-1, visible=-1, best=-1;
    ULONGLONG due=0, opened=0;
    std::string shape="idle", diagnostic;
    bool baseline=true;
    int historyFloor=0;
    void joined() {
        ++joins;
        rx.recheck();
        baseline=true;
        due=0;
    }
    static bool blank(const std::string& s) {
        return s.empty() || s=="undefined" || s=="null" || s=="[object Object]" ||
               s=="[object TextField]" || s.find("_level0.")==0 || s=="[object]";
    }
    static std::string classify(const std::string& s) {
        if(s.find("ADJ1|")!=std::string::npos)return "wire";
        if(s.find("$CHAT_TEXT_")!=std::string::npos)return "token";
        if(s=="undefined" || s.empty())return "empty";
        if(blank(s) || s.find("[object")==0)return "object";
        return "value";
    }
    static std::string get(const char* method,const std::string& path) {
        return CallAptFunction("RX",method,path.c_str(),0,nullptr,false);
    }
    static constexpr int methods=8;
    static std::string read(const std::string& list,int i,int mode) {
        const std::string num=std::to_string(i);
        const std::string cell=list+".m_clipAnchor.listboxEntity"+num+".element0";
        switch(mode) {
        case 0:return get("toString",cell+".textClip.text");
        case 1:return get("toString",cell+".textClip");
        case 2:return get("getData",cell);
        case 3:return get("toString",list+".m_entryClips."+num+".m_elementList.0.textClip.text");
        case 4:return get("toString",list+".m_dataArrays.0."+num);
        case 5:return get("toString",cell+".textClip.htmlText");
        case 6:return get("valueOf",cell+".textClip.text");
        case 7:return get("getText",cell+".textClip");
        default:return {};
        }
    }

    void poll(ULONGLONG now) {
        if(now<due || !g_aptLock || !g_aptInvoke)return;
        if(!opened)opened=now;
        due=now+400;
        const std::string list=std::string(kChatComponentPath)+".uiScrollingTextBox";
        std::vector<std::string> rows;
        std::string info;
        {
            struct AptGuard {
                AptGuard(){EnterCriticalSection(g_aptLock);}
                ~AptGuard(){LeaveCriticalSection(g_aptLock);}
            } guard;
            total=chatprobe::ReadCount(get("getGreatestColumnDataCount",list));
            visible=chatprobe::ReadCount(get("getNumEntries",list));
            if(total<0) {
                total=chatprobe::ReadCount(get("toString",list+".m_dataArrays.0.length"));
                if(total>=0)info="array-count ";
            }
            if(total<0 || total>1024) {
                shape="no-list";total=-1;
            } else if(!total) {
                shape="empty";
            } else {
                const int last=total-1;
                const auto cell=list+".m_clipAnchor.listboxEntity"+std::to_string(last)+".element0";
                bool mapped=IsDepthResult(get("getDepth",cell.c_str()));
                info+=mapped?"cell=1":"cell=0";
                // Select a path only after a real ADJ1 line appears. Some
                // runtimes stringify getData() as an opaque object.
                bool tokens=false, values=false;
                if(best<0) {
                    for(int mode=0;mode<methods;++mode) {
                        auto s=read(list,last,mode);
                        auto kind=classify(s);
                        info+=" r"+std::to_string(mode)+"="+kind;
                        if(kind=="token")tokens=true;
                        if(kind=="value")values=true;
                        if(kind=="wire" && best<0)best=mode;
                    }
                    if(best<0 && last>0) {
                        for(int mode=0;mode<methods;++mode)
                            if(classify(read(list,last-1,mode))=="wire"){best=mode;break;}
                    }
                }
                shape=best>=0?"wire":tokens?"token":values?"value":mapped?"no-text":"no-cell";
                // Do not retain ordinary chat. Keep a constant placeholder
                // for non-protocol rows so scrolling can be recognized.
                for(int i=std::max(0,total-6);i<total;++i) {
                    auto line=read(list,i,best);
                    rows.push_back(line.find("ADJ1|")==std::string::npos?"":line);
                }
            }
        }
        if(total<0)due=now+1000;
        const std::string detail=shape+" rows="+std::to_string(total)+" visible="+
            std::to_string(visible)+" mode="+std::to_string(best)+" "+info;
        if(detail!=diagnostic) {
            Logf("RX-LIST state=%s",detail.c_str());
            diagnostic=detail;
        }
        if(total<0)return;
        if(baseline) {
            window={};
            historyFloor=total;
            baseline=false;
        }
        const int before=window.count;
        if(window.ready && total<before) {
            rx.recheck();historyFloor=total;
        }
        size_t begin=window.firstNew(total,rows);
        // Discard history even if the first useful read path becomes known
        // only when a later line is displayed.
        if(now-opened<650){historyFloor=total;return;}
        begin=std::max(begin,size_t(std::max(0,historyFloor-total+int(rows.size()))));
        for(size_t i=begin;i<rows.size();++i) {
            if(rows[i].empty())continue;
            chatprobe::DecodedMessage msg;
            std::string why;
            if(!chatprobe::ReadRow(rows[i],msg,why)) {
                ++bad;
                Logf("RX-REJECT reason=%s row=%d",why.empty()?"prefix":why.c_str(),
                     total-int(rows.size()-i));
                continue;
            }
            const char* event=rx.apply(msg,g_playerId);
            if(strcmp(event,"self")==0)++echoes;
            Logf("RX event=%s kind=%c player=%s nick64=%s round=%s version=%u config=%s crc=%s row=%d",
                event,msg.kind,msg.playerId.c_str(),chatprobe::NicknameField(msg.nicknameUtf8).c_str(),
                msg.roundId.c_str(),unsigned(msg.version),msg.configCode.empty()?"-":msg.configCode.c_str(),
                chatprobe::Hex32(chatprobe::Crc32(msg.payload)).c_str(),total-int(rows.size()-i));
        }
    }
};
RoomReader g_reader;
std::string g_lastView;
ULONGLONG g_nextView=0;
[[maybe_unused]] void PublishView(ULONGLONG now) {
    auto& r=g_reader;
    const auto& peer=r.rx.peer;
    std::string state=!g_inRoom?"lobby":!g_chatAvailable?"paused":r.rx.conflict?"conflict":
        peer.kind=='C'?"config":peer.kind=='H'?"hello":r.shape;
    auto field=[](const std::string& s){return s.empty()?std::string("-"):s;};
    std::string line=state+" "+field(chatprobe::NicknameField(g_nickname))+" "+
        (g_configValid?g_configCode:"-")+" "+std::to_string(g_configVersion)+" "+
        field(chatprobe::NicknameField(peer.nicknameUtf8))+" "+field(peer.configCode)+" "+
        std::to_string(peer.version)+" "+field(peer.playerId.substr(0,6))+" "+
        std::to_string(r.sent)+" "+std::to_string(r.notices)+" "+std::to_string(r.total)+" "+
        std::to_string(r.bad)+" "+std::to_string(r.echoes)+" "+std::to_string(r.joins)+" "+
        std::to_string(r.rx.accepted)+" "+std::to_string(g_draftSince?1:0);
    if(line!=g_lastView || now>=g_nextView) {
        Logf("VIEW6 %s",line.c_str());
        g_lastView=line;
        g_nextView=now+3000;
    }
}
