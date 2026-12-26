#define RA3_LINK_PROBE_SELFTEST 1
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../src/link_probe_sites.h"
static std::uint32_t fakeHQ=0,fakeAQ=0,fakeLogic=0,fakeRecorder=0;
static char g_lastLog[512] = {};

static void Log(const char *fmt, ...) {
    char buffer[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buffer, sizeof buffer, fmt, ap);
    va_end(ap);
    std::printf("%s\n", buffer);
    std::fflush(stdout);
    std::strncpy(g_lastLog, buffer, sizeof g_lastLog - 1);
    g_lastLog[sizeof g_lastLog - 1] = 0;
}

static bool SafeRead(const void *address, void *out, size_t size) {
    if (size==4) {
        const auto a=uintptr_t(address);
        if (a==linkprobe_sites::humanQueue || a==linkprobe_sites::aiQueue ||
            a==linkprobe_sites::gameLogic || a==linkprobe_sites::recorder) {
            std::uint32_t value=a==linkprobe_sites::humanQueue?fakeHQ:
                a==linkprobe_sites::aiQueue?fakeAQ:a==linkprobe_sites::gameLogic?fakeLogic:fakeRecorder;
            std::memcpy(out,&value,4);
            return true;
        }
    }
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, out, size, &got) &&
           got == size;
}

#include "../src/link_probe.h"

static const linkprobe::SiteSpec *site(const char *name) {
    for (const auto &entry : linkprobe::sites)
        if (std::strcmp(entry.name, name) == 0) return &entry;
    return nullptr;
}

static void bytes(std::uint8_t *base, std::uint32_t offset,
                  const void *source, size_t size) {
    std::memcpy(base + offset, source, size);
}

int main() {
    constexpr std::uint32_t baseAddress = 0x20000000u;
    std::uint8_t *base = static_cast<std::uint8_t*>(VirtualAlloc(
        reinterpret_cast<void*>(uintptr_t(baseAddress)), 0x1000,
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (base != reinterpret_cast<std::uint8_t*>(uintptr_t(baseAddress))) {
        std::printf("FAIL: synthetic code page unavailable (error %lu)\n", GetLastError());
        return 1;
    }

    // 0x20000100: cdecl entry with a two-instruction prologue.
    const std::uint8_t entryCode[] = {
        0x8B,0x44,0x24,0x04,  // mov eax, [esp+4]
        0x83,0xC0,0x01,       // add eax, 1
        0xC3                  // ret
    };
    // 0x20000200: thiscall entry that records ECX and returns its stack arg.
    const std::uint8_t argsCode[] = {
        0x89,0x0D,0x00,0x04,0x00,0x20, // mov [0x20000400], ecx
        0x8B,0x44,0x24,0x04,            // mov eax, [esp+4]
        0xC2,0x04,0x00                  // ret 4
    };
    // 0x20000300: callsite function; 0x20000380: returning target.
    const std::uint8_t callCode[] = {0xE8,0x7B,0x00,0x00,0x00,0xC3};
    const std::uint8_t targetCode[] = {0xB8,0x34,0x12,0x00,0x00,0xC3};
    // 0x20000500 already has an E9 detour to 0x20000580. The original body at
    // the detour target returns 7. Installing over it must chain to that target.
    const std::uint8_t detourCode[] = {0xE9,0x7B,0x00,0x00,0x00};
    const std::uint8_t chainedTarget[] = {0xB8,0x07,0x00,0x00,0x00,0xC3};
    bytes(base, 0x100, entryCode, sizeof entryCode);
    bytes(base, 0x200, argsCode, sizeof argsCode);
    bytes(base, 0x300, callCode, sizeof callCode);
    bytes(base, 0x380, targetCode, sizeof targetCode);
    bytes(base, 0x500, detourCode, sizeof detourCode);
    bytes(base, 0x580, chainedTarget, sizeof chainedTarget);
    bytes(base, 0x800, argsCode, sizeof argsCode);
#ifdef RA3_LINK_TIMING
    bytes(base, 0xf00, argsCode, sizeof argsCode);
#endif
    bytes(base, 0x900, callCode, sizeof callCode);
    bytes(base, 0x980, targetCode, sizeof targetCode);
    FlushInstructionCache(GetCurrentProcess(), base, 0x1000);

    int failures = 0;
    auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::printf("FAIL: %s\n", message);
            ++failures;
        }
    };

    check(site("selftest-entry") != nullptr &&
          site("selftest-args") != nullptr &&
          site("selftest-call") != nullptr &&
          site("selftest-chain") != nullptr, "selftest sites present");
    const std::uint32_t installed = linkprobe::install();
    check(installed == linkprobe::siteCount, "all selftest sites install");

    typedef int (__cdecl *EntryFn)(int);
    EntryFn entry = reinterpret_cast<EntryFn>(uintptr_t(0x20000100u));
    check(entry(41) == 42, "entry trampoline result");
    check(linkprobe::count(linkprobe::CTR_LOW_STATE7_ENTRY) == 1,
          "entry observer");

    typedef void *(__attribute__((thiscall)) *ArgsFn)(void*, void*);
    ArgsFn args = reinterpret_cast<ArgsFn>(uintptr_t(0x20000200u));
    void *queue = reinterpret_cast<void*>(uintptr_t(0x20000600u));
    void *node = reinterpret_cast<void*>(uintptr_t(0x20000700u));
    void *returned = args(queue, node);
    std::uint32_t recordedQueue = 0;
    std::memcpy(&recordedQueue, base + 0x400, sizeof recordedQueue);
    check(returned == node, "args stack argument reached the original function");
    check(recordedQueue == 0x20000600u, "args this pointer reached the original function");
    check(linkprobe::count(linkprobe::CTR_APPEND_ENTRY) == 1,
          "args observer");
    check(linkprobe::count(linkprobe::CTR_APPEND_OTHER) == 1,
          "args queue classification");
    check(std::strstr(g_lastLog, "queue=0x20000600") != nullptr,
          "args observer captured the queue");
    check(std::strstr(g_lastLog, "node=0x20000700") != nullptr,
          "args observer captured the node");

    typedef int (__cdecl *CallFn)();
    CallFn call = reinterpret_cast<CallFn>(uintptr_t(0x20000300u));
    check(call() == 0x1234, "callsite target result");
    check(linkprobe::count(linkprobe::CTR_COLLECT_CALL) == 1,
          "callsite observer");

    EntryFn chained = reinterpret_cast<EntryFn>(uintptr_t(0x20000500u));
    check(chained(0) == 7, "existing detour chain forwarded");
    check(linkprobe::count(linkprobe::CTR_LOW_STATE6_ENTRY) == 1,
          "chained entry observer");

    using namespace linkprobe;
    auto at=[&](const char *name){return int(site(name)-sites);};
    fakeHQ=baseAddress+0x600;
    fakeAQ=baseAddress+0xd00;
    fakeLogic=baseAddress+0xa00;
    const U frame=142,addr=baseAddress+0x700;
    bytes(base,0xa50,&frame,4);
    bytes(base,0x624,&addr,4);
    bytes(base,0x700,&addr,4); // cycle, stop after one marker
    const orders::Header head{fakeHQ,tactics::move,2,1,1,baseAddress+0xb00};
    const orders::Arg point{7,0x41200000,0x41A00000,0};
    bytes(base,0x708,&head,sizeof head);
    bytes(base,0xb00,&point,sizeof point);
    beginMatch(1,2);
    check(install()==siteCount,"repeated setup retains every observer");
    check(args(queue,node)==node && samples(linktrace::Append)==1,"player append");
    observeCollect();
    check(samples(linktrace::Collect)==1,"bounded collector snapshot");
    CallFn route=reinterpret_cast<CallFn>(uintptr_t(0x20000900u));
    g_hqObject.store(0);
    check(route()==0x1234 && count(CTR_PLAYER_ROUTE)==1,"route preserves return value");
    refreshQueues();
    link_probe_observe_append(at("selftest-route"),fakeLogic,addr,0);
    check(samples(linktrace::Route)==1,"route marker");
    ArgsFn dispatch=reinterpret_cast<ArgsFn>(uintptr_t(0x20000800u));
    check(dispatch(queue,node)==node && samples(linktrace::Dispatch)==1,
          "dispatch arguments preserved");
    check(std::strstr(g_lastLog,"stage=dispatch n=1 frame=142 clock=1 index=2 kind=214 key=4120000041A00000"),
          "paired marker fields");
#ifdef RA3_LINK_TIMING
    check(std::strstr(g_lastLog," ms=") && g_localGround.load()==1,
          "match clock, local ground count");
    fakeRecorder=baseAddress+0xc00;
    int reads=0;
    bool focused=false,held=false;
    auto sample=[&](bool running) {
        return sampleTap(running,[&](){return focused;},[&](){++reads;return held;});
    };
    check(!sample(true) && !reads,"background input skipped");
    focused=true;
    check(!sample(false) && !reads,"inactive input skipped");
    check(sample(true),"foreground in match");
    held=true;
    sample(true);
    held=false;
    sample(true);
    check(taps.accepted==1 && std::strstr(g_lastLog,"tap seq=1 n=1 prior=142 down=142 up=142"),
          "one complete tap includes frame bounds");
    const U menu=2;
    bytes(base,0xc24,&menu,4);
    check(!sample(true) && reads==3,"menu cannot read input");
#ifdef RA3_LINK_CLASSIC
    check(std::strstr(g_lastLog,"choice seq=1 n=1 button=left selection=unknown"),
          "pending choice on exit is not a stable move");
#endif
    fakeRecorder=0;
    U first=baseAddress+0xe00;
    bytes(base,0xe00,&addr,4);
    link_probe_observe_append(at("selftest-list"),fakeHQ,first,0);
    check(samples(linktrace::Chain)==1 && g_localChain.load()==1,"marker behind list head and self-cycle");
    link_probe_observe_append(at("selftest-list"),fakeAQ,first,0);
    check(samples(linktrace::Chain)==1,"AI lists do not contribute");
    auto remote=head;
    remote.index=3;
    bytes(base,0x708,&remote,sizeof remote);
    dispatch(queue,node);
    check(g_localGround.load()==1,"peer moves do not count as local");
    InterlockedExchange(&g_markers[linktrace::Dispatch],1);
    bytes(base,0x708,&head,sizeof head);
#endif
    auto invalid=head;
    invalid.queue=fakeAQ;
    bytes(base,0x708,&invalid,sizeof invalid);
    dispatch(queue,node);
    invalid=head; invalid.capacity=0;
    bytes(base,0x708,&invalid,sizeof invalid);
    dispatch(queue,node);
    invalid=head; invalid.kind=tactics::stop;
    bytes(base,0x708,&invalid,sizeof invalid);
    dispatch(queue,node);
    check(samples(linktrace::Dispatch)==1,"skip AI, malformed and unrelated orders");
#ifdef RA3_LINK_PING
    const orders::Header save{fakeHQ,orders::saveTeam,2,2,2,baseAddress+0xb00};
    const orders::Arg nine{0,9,0,0};
    auto team=[&](orders::Header h,orders::Arg a) {
        bytes(base,0x708,&h,sizeof h);
        bytes(base,0xb00,&a,sizeof a);
    };
    team(save,nine);
    check(args(queue,node)==node,"save forwarded unchanged at append");
    observeCollect();
    link_probe_observe_append(at("selftest-route"),fakeLogic,addr,0);
    check(!ping.events.load() && !ping.saves.load(),"no receipt at append, collect or route");
    auto h=save;
    h.kind=orders::selectTeam; team(h,nine); dispatch(queue,node);
    h=save; h.queue=fakeAQ; team(h,nine); dispatch(queue,node);
    h=save; h.queue=0; team(h,nine); dispatch(queue,node);
    h=save; h.capacity=1; team(h,nine); dispatch(queue,node);
    h=save; h.index=1; team(h,nine); dispatch(queue,node);
    h=save; h.index=20; team(h,nine); dispatch(queue,node);
    h=save; h.count=0; team(h,nine); dispatch(queue,node);
    team(save,{4,9,0,0}); dispatch(queue,node);
    team(save,{0,orders::maxTeam+1,0,0}); dispatch(queue,node);
    check(!ping.events.load() && !ping.saves.load() && ping.invalid.load()==2,
          "reject recall, AI, invalid queue, sender, type, count or group");
    team(save,{0,1,0,0}); dispatch(queue,node);
    check(!ping.events.load() && ping.saves.load()==1 && ping.lastGroup.load()==1,
          "unreserved group is diagnostic only");
    team(save,nine);
    check(dispatch(queue,node)==node && ping.local.load()==1 && !ping.peer.load() &&
          std::strstr(g_lastLog,"ping seq=1 n=1 stage=dispatch frame=142 clock=1 index=2 group=9 event=ADJ_PING"),
          "local ADJ_PING at dispatch only");
    h=save; h.index=3; h.count=1; team(h,nine);
    InterlockedExchange(&g_markers[linktrace::Dispatch],linktrace::limit+1);
    const U later=204;
    bytes(base,0xa50,&later,4);
    check(dispatch(queue,node)==node && ping.local.load()==1 && ping.peer.load()==1 &&
          ping.events.load()==2 && ping.lastSender.load()==3 && ping.lastFrame.load()==204 &&
          std::strstr(g_lastLog,"ping seq=1 n=2 stage=dispatch frame=204 clock=1 index=3 group=9 event=ADJ_PING"),
          "remote receipt still counted after movement trace cap");
    InterlockedExchange(&g_markers[linktrace::Dispatch],1);
    fakeLogic=0;
    dispatch(queue,node);
    check(ping.events.load()==2 && std::strstr(g_lastLog,"ping-invalid seq=1"),"no receipt without clock");
    bytes(base,0xb00,&point,sizeof point);
#endif
    bytes(base,0x708,&head,sizeof head);
    fakeLogic=0;
    dispatch(queue,node);
    check(std::strstr(g_lastLog,"clock=0")!=nullptr,"missing clock never treated as frame zero");
    beginMatch(2,3);
#ifdef RA3_LINK_PING
    check(!ping.events.load() && !ping.local.load() && !ping.peer.load() && !ping.saves.load() &&
          !ping.invalid.load() && !ping.lastSender.load() && !ping.lastFrame.load() &&
          std::strstr(g_lastLog,"local=3 schema=5") && std::strstr(g_lastLog,"group=9"),
          "reset ping diagnostics between rounds");
#endif
#ifdef RA3_LINK_TIMING
    check(!sample(true) && !taps.accepted && !g_localGround.load() && !g_localChain.load(),
          "no local input state crosses rounds");
#endif
    check(!samples(linktrace::Route) && !samples(linktrace::Dispatch) && !count(CTR_PLAYER_ROUTE),
          "match isolation");
    fakeHQ=0;
    refreshQueues();
    observeCollect();
    check(!samples(linktrace::Collect),"missing queue");
    fakeHQ=baseAddress+0x600;
    observeCollect();
    check(samples(linktrace::Collect)==1,"late queue discovery");
    check(install()==siteCount,"new match coverage");
    bytes(base,0x900,callCode,sizeof callCode); // simulate removal of one synthetic observer
    auditCoverage(2);
    check(installedCount()==siteCount-1 && std::strstr(g_lastLog,"coverage-lost seq=2"),
          "detect lost coverage");
    check(install()==siteCount-1 && install()==siteCount-1,
          "leave a replaced site alone on later matches");
    if (failures) {
        std::printf("FAIL: %d synthetic hook checks\n", failures);
        return 1;
    }
    std::printf("PASS: %u synthetic hook sites installed; entry, args and callsite stubs verified\n",
                installed);
    return 0;
}
