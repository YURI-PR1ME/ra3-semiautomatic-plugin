#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cassert>
#include <cstdarg>
#include <cstring>
#include "../src/echo_trial.h"
#include "../src/receiver.h"
using namespace chatprobe;
namespace {
CRITICAL_SECTION lock;
auto* g_aptLock=&lock;
bool g_inRoom=true,g_chatAvailable=true,g_configValid=true,g_deferredForDraft=false;
bool draft=false,g_echoCleared=true;
int calls=0;
std::string g_configCode="102",g_nickname="TestA",g_playerId="AAAAAAAAAAAAAAAAAAAAAA";
int g_configVersion=1;
std::string last,summary;
const char* kChatComponentPath="mock";
int count=0,seq=0;
auto g_gameWindow=GetForegroundWindow();
std::map<int,std::string> list;
std::string reverseValue="undefined", propertyValue="undefined", helper="undefined", card;
int zeroCalls=0,correctCalls=0,reverseCalls=0;
std::string NewRoundId(){return RosterRoundId({std::to_string(++seq)});}
void RandomBytes(unsigned char* p,int n){memset(p,seq,n);}
void Logf(const char* fmt,...) {
    va_list v;va_start(v,fmt);char line[2048];vsnprintf(line,sizeof(line),fmt,v);va_end(v);
    if(strstr(line,"ECHO8 ")==line)summary=line;
    if(strstr(line,"ECHO-PROBE ")==line)card=line;
}
bool SendViaChatComponent(const std::string& wire) {
    if(draft){g_deferredForDraft=true;return false;}
    last=wire;calls++;return true;
}
std::string CallAptFunction(const char*,const char* method,const char* path,int argc,const char** args,bool log) {
    assert(!log && std::string(path).find("chatInputBox")==std::string::npos);
    if(std::string(method)=="getGreatestColumnDataCount")return std::to_string(count);
    if(std::string(method)=="getElementData"){
        assert(argc==2);
        // Real APT signature: column first, then row. Invalid columns do not
        // index the chat column. They may be seeded with a false positive.
        int column=std::stoi(args[0]),row=std::stoi(args[1]);
        if(column!=0){assert(row==0);++reverseCalls;return reverseValue;}
        if(!row)++zeroCalls;else ++correctCalls;
        return list[row];
    }
    if(std::string(method)=="adjEcho08Data"){assert(argc==1);return helper;}
    if(std::string(method)=="toString" && std::string(path).find(".element0.data")!=std::string::npos)
        return propertyValue;
    return std::string(method)=="getData"?"[object Object]":"undefined";
}
#include "../src/echo_room.h"
}
int main(){
    InitializeCriticalSection(&lock);
    unsigned char bytes[5]={2,2,2,2,2};
    assert(EchoDigits("102",bytes)=="7474444410278");
    assert(FormatDigits("7474444410278")=="747 44444 102 78");
    assert(EchoLine("玩家：747 44444 102 78","747 44444 102 78"));
    assert(EchoLine("97,98,99","abc"));
    assert(!EchoLine("xabc","abc"));
    assert(!EchoLine("abcD","abc"));
    assert(!EchoLine("$CHAT_TEXT_LOCAL1,123","abc"));
    EchoRoom room;count=2;
    room.tick(100,false);room.tick(1800,false);
    assert(calls==1 && room.t.sentAt==1800 && room.t.base==2);
    auto prior=last;list[1]=prior;room.tick(2300,false);
    assert(room.t.kind=="-");
    list[0]=prior;reverseValue=prior;
    list[2]="$CHAT_TEXT_LOCAL2,256";count=3;room.tick(2900,false);assert(room.t.kind=="-");
    assert(room.modelState=="indexed" && room.recordState=="object");
    assert(room.fieldState=="undefined" && room.helperState=="absent");
    assert(zeroCalls && correctCalls && reverseCalls);
    assert(card.find(prior)==std::string::npos && card.find("reverse=ADJ1")!=std::string::npos);
    reverseValue="undefined";
    assert(ModelValue("test,not-a-color")=="test,not-a-color");
    assert(ModelValue("97,98,99")=="97,98,99");
    list[2]="Player: "+prior+",-1";room.tick(3500,false);
    assert(room.t.kind=="C" && room.t.source=="model" && room.t.matchRow==2);
    room.tick(5500,false);assert(calls==1 && summary.find("ECHO8 match ")==0);
    room.tick(6200,true);assert(calls==2 && prior!=last);
    list[3]=prior;count=4;room.tick(6900,false);assert(room.t.kind=="-");
    room.tick(9500,false);assert(calls==3 && last==FormatDigits(room.t.digits));
    list[4]=last;count=5;room.tick(10200,false);
    assert(room.t.kind=="N" && room.t.matchRow==4);
    room={};draft=true;room.tick(13100,false);room.tick(15000,false);
    assert(calls==3 && room.blocked);
    draft=false;room.tick(15800,false);assert(calls==4);
    count=0;room.tick(16400,false);assert(!room.t.valid);
    room={};g_echoCleared=false;room.tick(17000,true);assert(room.stage=="failed");
    room.tick(25000,false);assert(calls==5 && !room.t.sentAt);
    g_echoCleared=true;room={};count=1;
    room.tick(30000,true);
    list[1]="$CHAT_TEXT_LOCAL1,-1";count=2;
    helper="D8:token";room.tick(30500,false);assert(room.t.kind=="-" && room.helperState=="token");
    helper="D8:line:"+prior;room.tick(31000,false);assert(room.t.kind=="-");
    helper="D8:line:"+last;room.tick(31500,false);
    assert(room.t.source=="data" && room.t.kind=="C");
    helper="undefined";room.tick(35000,true);count=3;
    propertyValue="Name: "+last;room.tick(35500,false);
    assert(room.t.source=="property" && room.t.kind=="C");
    propertyValue="undefined";room.tick(39500,true);count=4;
    list[3]="$CHAT_TEXT_LOCAL0,77";room.tick(40000,false);
    assert(room.modelState=="token" && room.t.kind=="-");
    puts("PASS column 0, reverse and zero diagnostics only, record vs cell, optional UI adapter, token index, no payload in diagnostic log");
    DeleteCriticalSection(&lock);
    puts("PASS 0.8 list source only, ADJ1 exact match, decimal list, tokens, old rows, F8 new nonce, digit control, draft, reset, uncleared input");
}
