// 0.8 single-player trial. Called by the existing UI tick only.
struct EchoRoom {
    chatprobe::EchoTrial t;
    ULONGLONG entered=0,probeDue=0,hb=0,lastStart=0,waitSince=0;
    int rows=-1,highWater=-1;
    std::string stage="opening",lastView,lastDetail;
    bool tried=false,blocked=false;
    std::string modelState="-",fieldState="-",recordState="-",helperState="-";
    // The UI model is m_dataArrays[column][row]. APT's string argument
    // forwarding is checked separately via (0,0) and (row,0) controls.
    static std::string column(const std::string& list,const char* col,const char* row) {
        const char* args[]={col,row};
        return chatprobe::ModelValue(CallAptFunction("ECHO","getElementData",
                                                     list.c_str(),2,args,false));
    }
    static std::string modelShape(const std::string& s,const std::string& num) {
        if(s=="$CHAT_TEXT_LOCAL"+num)return "indexed";
        return shape(s);
    }
    static std::string shape(const std::string& s) {
        if(s.empty())return "empty";
        if(s=="undefined" || s=="null")return s;
        if(s=="[object Object]" || s=="[object]")return "object";
        if(s.rfind("[object",0)==0)return "typed-object";
        if(s.find("$CHAT_TEXT_")!=std::string::npos)return "token";
        if(s.find("ADJ1|")!=std::string::npos)return "ADJ1";
        return "value";
    }
    static std::string get(const char* method,const std::string& path) {
        return CallAptFunction("ECHO",method,path.c_str(),0,nullptr,false);
    }
    void inspect(ULONGLONG now,bool force) {
        if(!g_aptLock || (!force && now<probeDue))return;
        probeDue=now+400;
        const auto list=std::string(kChatComponentPath)+".uiScrollingTextBox";
        std::string detail;
        bool found=false;
        {
            struct Guard {
                Guard(){EnterCriticalSection(g_aptLock);}
                ~Guard(){LeaveCriticalSection(g_aptLock);}
            } guard;
            rows=chatprobe::ReadCount(get("getGreatestColumnDataCount",list));
            if(rows>1024)rows=-1;
            t.observeCount(rows);
            if(rows>=0) {
                if(t.sentAt && rows<highWater)t.valid=false;
                highWater=rows;
            }
            if(!t.valid || !t.sentAt || rows<=t.base || t.kind!="-" ||
               now-t.sentAt>23000)return;
            const auto zero=column(list,"0","0");
            detail=" zero="+modelShape(zero,"0");
            for(int i=std::max(t.base,rows-4);i<rows && !found;++i) {
                const auto num=std::to_string(i);
                const auto cell=list+".m_clipAnchor.listboxEntity"+num+".element0";
                const auto model=column(list,"0",num.c_str());
                // Neither control can enter accept(), even if it contains
                // a current marker. Do not read any other chat channel.
                const auto rev=i==0?"same":shape(column(list,num.c_str(),"0"));
                modelState=modelShape(model,num);
                detail+=" row="+num+" model="+modelState+"/"+std::to_string(model.size())+
                        " reverse="+rev;
                auto check=[&](const char* source,const std::string& raw) {
                    const auto kind=shape(raw);
                    detail+=" "+std::string(source)+"="+kind+"/"+std::to_string(raw.size());
                    if(!found && kind!="token" && t.accept(i,raw,source))found=true;
                    return kind;
                };
                // Get a field within the UI before the result can be flattened.
                // The optional AS2 adapter is only present on a UI that binds it.
                // Missing method and a record without data have different states.
                const char* arg[]={num.c_str()};
                auto result=CallAptFunction("ECHO","adjEcho08Data",kChatComponentPath,1,arg,false);
                helperState="absent";
                if(result.rfind("D8:line:",0)==0) {
                    helperState="line";
                    check("data",result.substr(8));
                } else {
                    for(const char* state:{"missing","empty","invalid","token","value"})
                        if(result==std::string("D8:")+state)helperState=state;
                }
                detail+=" helper="+helperState;
                // Stock UI returns a temporary object, not the cell itself.
                // Keep its diagnostic type separate from a cell-owned property.
                const auto record=get("getData",cell);
                recordState=shape(record);
                detail+=" record="+recordState+"/"+std::to_string(record.size());
                fieldState=check("property",get("toString",cell+".data"));
                if(fieldState=="undefined" || fieldState=="empty")
                    fieldState=check("arrayProp",get("toString",list+".m_entryClips."+num+".m_elementList.0.data"));
                // This is the value assigned to getData().data in the installed
                // UI. Keep its provenance distinct from an actual record read.
                const auto source=check("text",get("toString",cell+".textClip.text"));
                if(source=="undefined" || source=="empty")
                    check("slice",get("slice",cell+".textClip.text"));
                if(!found && modelState!="indexed" && modelState!="token" &&
                   t.accept(i,model,"model"))found=true;
            }
        }
        if(!detail.empty() && detail!=lastDetail){
            Logf("ECHO-PROBE rows=%d base=%d%s",rows,t.base,detail.c_str());lastDetail=detail;
        }
        if(found)Logf("ECHO-MATCH source=%s kind=%s row=%d trial=%s",
                      t.source.c_str(),t.kind.c_str(),t.matchRow,t.round.c_str());
    }
    void view(ULONGLONG now) {
        std::string state=!g_inRoom?"lobby":!g_chatAvailable?"paused":
            !t.valid?"reset":t.kind!="-"?"match":blocked?"draft":stage;
        std::string line=state+" "+(t.round.empty()?"-":t.round)+" "+
            (t.code.empty()?"-":t.code)+" "+std::to_string(t.base)+" "+
            std::to_string(rows)+" "+(t.sentAt?"1":"0")+" "+
            (t.digitAt?t.digits:"-")+" "+std::to_string(t.digitBase)+" "+
            t.kind+" "+t.source+" "+std::to_string(t.matchRow)+" "+
            modelState+" "+recordState+" "+fieldState+" "+helperState;
        if(line!=lastView || now>=hb) {
            Logf("ECHO8 %s",line.c_str());
            hb=now+2000;lastView=line;
        }
    }
    void tick(ULONGLONG now,bool manual) {
        if(!g_inRoom || !g_chatAvailable) {view(now);return;}
        if(!entered)entered=now;
        if(manual && (!lastStart || now-lastStart>=4000)) {
            *this=EchoRoom{};entered=now;
            Logf("ECHO-RESET via=F8");
        }
        const bool first=!tried && (manual || now-entered>=1600);
        bool fallback=t.sentAt && t.valid && t.kind=="-" && !t.digitAt &&
                      now-t.sentAt>=3200 && now-t.sentAt<12000 && stage!="failed";
        inspect(now,first || fallback);
        if(t.kind!="-" || !t.valid) {view(now);return;}
        if(!tried && !first)stage="waiting";
        if((first || fallback) && rows<0)stage="list";
        else if(first || fallback) {
            if(!g_configValid || (g_configCode!="102" && g_configCode!="113")) {
                stage="settings";view(now);return;
            }
            if(GetForegroundWindow()!=g_gameWindow) {
                stage="focus";view(now);return;
            }
            if(first && t.round.empty()) {
                t.round=NewRoundId();t.code=g_configCode;
                t.wire=chatprobe::BuildConfig(g_playerId,g_nickname,t.round,g_configVersion,t.code);
                unsigned char r[5]={};RandomBytes(r,sizeof(r));
                t.digits=chatprobe::EchoDigits(t.code,r);
            }
            const auto msg=first?t.wire:chatprobe::FormatDigits(t.digits);
            if(g_configCode!=t.code) {stage="settings";view(now);return;}
            g_deferredForDraft=false;
            const bool ok=SendViaChatComponent(msg);
            blocked=g_deferredForDraft;
            if(blocked){
                if(!waitSince)waitSince=now;
                if(now-waitSince>=10000) {tried=true;stage="failed";blocked=false;}
            } else {
                tried=true; waitSince=0;
                if(!ok || !g_echoCleared)stage="failed";
                else if(first) {
                    lastStart=now;t.base=rows;t.sentAt=now;stage="native";
                } else {
                    t.digitBase=rows;t.digitAt=now;stage="backup";
                }
                Logf("ECHO-SUBMIT kind=%s trial=%s rows_before=%d cleared=%d stage=%s",
                    first?"C":"N",t.round.c_str(),rows,int(ok && g_echoCleared),stage.c_str());
            }
        }
        if(t.sentAt && now-t.sentAt>=23000 && stage!="failed") {
            stage="timeout";blocked=false;
        }
        view(now);
    }
};
EchoRoom g_echo;
