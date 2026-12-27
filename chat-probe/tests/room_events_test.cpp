#define NOMINMAX
#include "../src/join_log.h"
#include "../src/sender_state.h"
#include <cassert>
#include <cstdio>
#include <fstream>
using namespace chatprobe;

int main() {
    const char* name="offline-room-tests.tmp";
    const std::string line="[2026-12-27 16:09:35.622] [info] Raise event RA3BattleNet!RoomJoin success\r\n";
    const std::string other="[2026-12-27 16:09:36.622] [info] Raise event RA3BattleNet!RoomMessage success\r\n";
    auto write=[&](const std::string& s,bool append=true) {
        std::ofstream f(name,std::ios::binary|(append ? std::ios::app : std::ios::trunc));
        f<<s; assert(f.good());
    };
    write(line,false);
    JoinLog log; log.file=L"offline-room-tests.tmp";
    assert(!log.poll() && log.attached);
    write(other); assert(!log.poll()); assert(log.lines.messages==1);
    write(line.substr(0,46)); assert(!log.poll());
    write(line.substr(46)); assert(log.poll()); assert(!log.poll());
    write(line+line+line); assert(log.poll()); assert(!log.poll());
    write(line,false); assert(log.poll());
    std::puts("PASS truncated and split notification log, ignored history, counted RoomMessage separately, coalesced RoomJoin");

    RoomTrigger host, guest;
    host.start(18485);
    assert(!host.fallbackDue(19984,false));
    assert(!host.fallbackDue(19985,true));
    assert(host.fallbackDue(19985,false));
    host.local=true;
    assert(!host.fallbackDue(20000,false));
    host.memberJoined(35622);
    guest.start(39077);
    assert(host.takeJoin(39077));
    assert(!host.takeJoin(41077));
    assert(guest.fallbackDue(41077,false));
    guest.local=true;
    guest={};
    host.memberJoined(74952);
    host.memberJoined(75000);
    assert(!host.takeJoin(75500));
    assert(host.takeJoin(77000));
    guest.start(78279);
    assert(guest.fallbackDue(80279,false));
    assert(!host.takeJoin(80400));
    RoomTrigger reset;
    reset.start(4200);
    reset.local=true;reset.memberJoined(9999);
    reset.start(10300);reset.local=true;
    assert(!reset.takeJoin(17000));
    std::puts("PASS timeline of both 0.5 logs, unsupported roster, late join, reentry, stale notification");
}
