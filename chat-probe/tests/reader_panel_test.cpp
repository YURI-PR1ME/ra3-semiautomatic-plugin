#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdarg>
#include <fstream>
#include <cstring>
#include "../src/receiver.h"
#include "../src/monitor.h"

using namespace chatprobe;
namespace {
CRITICAL_SECTION lock;
auto* g_aptLock=&lock;
bool g_aptInvoke=true,g_configValid=true,g_inRoom=true,g_chatAvailable=true;
int g_draftSince=0;
std::string g_nickname="TestA",g_configCode="102",g_playerId;
uint32_t g_configVersion=1;
const char kChatComponentPath[]="mock";
std::vector<std::string> history;
std::string view;
int mode=0;
void Logf(const char* fmt,...) {
    char line[2048]={};va_list v;va_start(v,fmt);
    vsnprintf(line,sizeof(line),fmt,v);va_end(v);
    if(strstr(line,"VIEW6 ")==line)view="2026-12-27T08:17:35.634Z pid=1234 tid=90 "+std::string(line);
}
bool IsDepthResult(const std::string& s){return s=="4";}
std::string CallAptFunction(const char*,const char* method,const char* path,int argc,const char**,bool log) {
    assert(!argc && !log);
    std::string name=method,p=path;
    if(name=="getGreatestColumnDataCount")return mode==-2?"undefined":std::to_string(history.size());
    if(name=="getNumEntries")return "8";
    if(name=="getDepth")return "4";
    auto i=p.find("listboxEntity");
    if(i==std::string::npos)return "undefined";
    if(mode==-1)return "$CHAT_TEXT_LOCAL0";
    if((mode==0 && p.find(".textClip.text")!=std::string::npos) || (mode==2 && name=="getData"))
        return history.at(std::stoi(p.substr(i+13)));
    return "undefined";
}
#include "../src/room_reader.h"
monitor::Panel panel;
ULONGLONG now=100;
void advance() {
    now+=1100;
    g_reader.poll(now);
    PublishView(now);
    assert(panel.view.update(view,1234));
}
void render() {
    using namespace monitor;
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    auto& h=bi.bmiHeader;
    h.biSize=sizeof(h);h.biPlanes=1;h.biWidth=width;h.biHeight=height;
    h.biBitCount=32;h.biCompression=BI_RGB;
    void* bits=nullptr;
    HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
    assert(bits && bmp);
    auto old=SelectObject(dc,bmp);
    paint(dc,panel);GdiFlush();
    BITMAPFILEHEADER fh{};fh.bfType=0x4d42;
    fh.bfOffBits=sizeof(fh)+sizeof(h);fh.bfSize=fh.bfOffBits+width*height*4;
    std::ofstream file("preview.bmp",std::ios::binary);
    file.write((char*)&fh,sizeof(fh));file.write((char*)&h,sizeof(h));
    file.write((char*)bits,width*height*4);assert(file.good());
    SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);
}
std::vector<std::string> lines(const char* file){
    std::vector<std::string> out;
    std::ifstream f(file);
    std::string l;
    while(getline(f,l)){
        auto p=l.find(" message=ADJ1|");
        if(p!=std::string::npos && l.find(" SENT-CHAT ")!=std::string::npos)
            out.push_back(l.substr(p+9));
    }
    assert(out.size()==4);
    return out;
}
}
int main(int argc,char** argv){
    InitializeCriticalSection(&lock);
    uint8_t a[16]={1},b[16]={2};
    auto ida=Base64UrlEncode(a,16),idb=Base64UrlEncode(b,16);
    auto r=RosterRoundId({"A"}),s=RosterRoundId({"B"}),s2=RosterRoundId({"BB"});
    auto c=BuildConfig(ida,"TestA",r,1,"102");
    std::vector<std::string> A{BuildHello(ida,"TestA",r),c,c,c},
        B{BuildHello(idb,"TestB",s),BuildConfig(idb,"TestB",s,1,"113"),
          BuildHello(idb,"TestB",s2),BuildConfig(idb,"TestB",s2,1,"113")};
    if(argc==3) {
        A=lines(argv[1]);B=lines(argv[2]);
        auto x=SplitFields(A[1]),y=SplitFields(B[1]);
        ida=x[2];idb=y[2];r=x[4];s=y[4];
    }
    g_playerId=ida;
    auto& m=panel.view;
    history={B[1]};advance();advance();assert(m.state!="config");
    history.push_back(A[0]);history.push_back(A[1]);advance();
    assert(m.echoes==2 && !m.accepted);
    g_reader.joined();advance();
    g_reader.sent=3;g_reader.notices=2;history.push_back("Player: "+B[0]);advance();assert(m.state=="hello");
    history.push_back(A[2]);history.push_back("玩家："+B[1]);advance();
    assert(m.state=="config" && m.code=="113" && m.accepted==1);
    assert(monitor::nickname(m.nick)==L"TestB");
    assert(!m.update(view,4567) && !m.update("2026-12-27T08:17:35.634Z pid=1234 tid=90 SENT "+view,1234));
    if(argc==1)render();
    g_reader.joined();advance();assert(m.state!="config");
    history.push_back(B[2]);history.push_back(B[3]);history.push_back(A[3]);advance();
    assert(m.state=="config" && m.accepted==2 && m.code=="113");
    g_reader={};g_playerId=idb;history.clear();mode=2;advance();
    history={A[2]};advance();assert(m.code=="102" && m.accepted==1);
    g_reader={};history.clear();advance();history={A[3]};advance();assert(m.code=="102");
    history.push_back(BuildConfig(ida,"TestA",r,2,"112"));advance();assert(m.code=="112" && m.version==2);
    history.push_back(A[1]);advance();assert(m.code=="112");
    history.push_back(A[1]+"x");advance();assert(m.bad==1 && m.code=="112");
    history.push_back(BuildConfig(ida,"TestA",r,2,"103"));advance();assert(m.state=="conflict");
    g_reader={};mode=-1;advance();g_reader.notices=4;advance();
    assert(m.state=="token" && m.notices==4 && !m.accepted && m.code=="-");
    mode=-2;advance();assert(m.state=="no-list");
    mode=0;advance();assert(m.state!="config");
    g_reader={};history.clear();advance();
    history={A[0],A[1]};advance();
    assert(m.state=="config");
    g_reader.joined();advance();assert(m.state!="config");
    history.push_back(A[1]);advance();assert(m.state=="config");
    std::ofstream out("offline-panel.log",std::ios::binary);
    out<<view.substr(0,45);out.flush();
    monitor::Panel saved;saved.path=L"offline-panel.log";saved.pid=1234;saved.tick();
    assert(saved.view.state=="opening");
    out<<view.substr(45)<<"\r\n";out.close();saved.tick();
    assert(saved.view.state=="config" && saved.view.code=="102");
    g_inRoom=false;advance();assert(m.state=="lobby");
    DeleteCriticalSection(&lock);
    puts("PASS room list -> receiver -> panel: baseline, echoes, join, config-only, reentry, version, CRC, conflict, token, missing list, leave, PID");
}
