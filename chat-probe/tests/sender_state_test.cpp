#include <cassert>
#include <cstdio>
#include "../src/sender_state.h"

using namespace chatprobe;

int main() {
    Sender s;
    const Sender::Names a{"A"},ab{"A","B"},ab2{"B","A"};
    assert(s.observe({},0,600)==Event::None && !s.stable);
    assert(s.observe(a,1,600)==Event::None && !s.stable);
    assert(s.observe(a,600,600)==Event::None);
    assert(s.observe(a,601,600)==Event::Initial && s.stable);
    assert(s.enqueue("hello-A",'H',"initial"));
    assert(s.enqueue("old",'C',"initial"));
    assert(!s.enqueue("old",'C',"initial"));
    assert(s.queue.size()==2);
    // The second player appears before HELLO was actually sent.
    assert(s.observe(ab,650,600)==Event::None && !s.stable);
    assert(s.observe(ab2,1250,600)==Event::Initial && s.stable);
    assert(s.queue.empty());
    assert(s.round==RosterRoundId(ab));
    assert(s.enqueue("hello-AB",'H',"initial"));
    assert(s.enqueue("config-AB",'C',"initial"));
    s.completed();
    assert(s.announced && s.queue.size()==1);
    s.queue.front().attempts=3;
    assert(s.enqueue("config-latest",'C',"config-change"));
    assert(s.queue.size()==1 && s.queue.front().attempts==0);
    assert(s.queue.front().message=="config-latest");
    s.suspend();
    assert(!s.stable);
    assert(s.observe(ab2,1350,600)==Event::None);
    assert(s.observe(ab,1950,600)==Event::None && s.stable);
    s.completed();
    assert(s.queue.empty());
    assert(s.observe(a,2200,600)==Event::None);
    assert(s.observe(a,2800,600)==Event::Shrink);
    assert(s.observe(ab,3000,600)==Event::None);
    assert(s.observe(ab2,3600,600)==Event::Join);
    assert(s.observe(ab,4800,600)==Event::None && s.stable);
    assert(s.enqueue("new",'C',"member-added"));
    assert(s.observe(a,4900,600)==Event::None);
    assert(s.observe(a,5500,600)==Event::Refresh && s.queue.empty());
    s.enqueue("bad",'C',"change");
    s.invalidateSettings();
    assert(s.queue.empty() && !s.announced);
    assert(ChatHasDraft("104,105") && !ChatHasDraft("0") && !ChatHasDraft(""));
    s = {};
    assert(s.current.empty() && s.round.empty() && !s.stable && s.queue.empty());
    std::puts("PASS room debounce, join, leave, stale queue, config edits, draft and reset");
    uint8_t pid[kPlayerIdBytes]={};
    const std::string id=Base64UrlEncode(pid,sizeof(pid));
    int good=0;
    for(int i=0;i<1000;++i) {
        char code[4]; std::snprintf(code,sizeof(code),"%03d",i);
        if(!ValidConfigCode(code))continue;
        const auto msg=BuildConfig(id,"测试123456789abcdefghijklmn",RosterRoundId(ab),4294967295u,code);
        DecodedMessage dec; std::string err;
        assert(msg.size()<=kMaxMessageBytes && DecodeMessage(msg,&dec,&err));
        assert(dec.configCode==code && dec.version==4294967295u);
        ++good;
    }
    assert(good==16);
    std::puts("PASS 16 config codes incl 000, UTF-8 nickname and max config version");
}
