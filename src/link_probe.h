#pragma once
#include "link_probe_spec.h"
#include "link_probe_trace.h"
#ifdef RA3_LINK_TIMING
#include "link_probe_input.h"
#ifdef RA3_LINK_CLASSIC
#include "link_probe_classic.h"
#endif
#endif
#include <atomic>
#include <cstring>
#include <cstdint>

// Observation-only probe for the linking_test build. Include only after Log
// and SafeRead are defined and only when RA3_LINK_PROBE is set.
//
// This revision deliberately installs its hooks at match start rather than
// at DLL load. RA3BattleNet patches many game functions while the client
// starts. Installing after that lets us chain around an existing entry
// detour instead of replacing it before RA3BattleNet installs it.
namespace linkprobe {
using U = std::uint32_t;

static constexpr LONG kFirstHits = 16;
static constexpr LONG kEveryHits = 8192;
static constexpr U kBlockSize = 0x10000u;

enum HookMode : std::uint8_t {
    HookNone = 0, HookCall = 1, HookTrampoline = 2, HookChained = 3
};

static volatile LONG g_counts[CTR_TOTAL] = {};
static LONG g_summary[CTR_TOTAL] = {};
static DWORD g_lastSummary = 0;
static LONG g_lastRecState = -999, g_lastRecMode = -999, g_lastRecFlag = -999;
static LONG g_lastInstalled = -1;
static std::atomic<U> g_hqObject{0}, g_aqObject{0}, g_match{0}, g_installed{0};
static std::atomic<int> g_localIndex{-1};
static volatile LONG g_markers[linktrace::Stages]{};
#ifdef RA3_LINK_TIMING
static probeinput::Sampler taps; // only read and written by the panel thread
#ifdef RA3_LINK_CLASSIC
static probeinput::Classic classic;
static probeinput::Group selectedGroup() {
    auto read=[](U a,void* dst,size_t n) {
        return SafeRead(reinterpret_cast<const void*>(uintptr_t(a)),dst,n);
    };
    static const bool supported=sel::supported(read);
    if (!supported) return {};
    sel::Snapshot snap{};
    const auto state=sel::sample(read,snap);
    return probeinput::Group::capture(state,snap);
}
#endif
static std::atomic<U> g_origin{0},g_localGround{0},g_localChain{0};
// Time within one round on this machine. Never compare clocks across PCs.
static U tickMs() {
    static const LONGLONG hz=[](){
        LARGE_INTEGER q{};
        return QueryPerformanceFrequency(&q)?q.QuadPart:0LL;
    }();
    LARGE_INTEGER t{};
    if (!hz || !QueryPerformanceCounter(&t)) return GetTickCount();
    return U((t.QuadPart/hz)*1000+(t.QuadPart%hz)*1000/hz);
}
static U roundMs() {return tickMs()-g_origin.load();}
#endif
static U g_summaryMatch=0; // panel thread only

static U g_block = 0;
static U g_blockUsed = 0;
static HookMode g_mode[siteCount] = {};
static std::atomic<U> g_stub[siteCount]{};
static U g_slot[siteCount] = {};
static U g_forward[siteCount] = {};

static bool readMem(U address, void *out, size_t size) {
    return SafeRead(reinterpret_cast<const void*>(uintptr_t(address)), out, size);
}

static bool readU32(U address, U &value) {
    return readMem(address, &value, sizeof value);
}

static bool readFrame(U &frame) {
    U logic = 0;
    frame=0;
    if (!readU32(linkprobe_sites::gameLogic, logic) || !logic ||
        logic < 0x10000 || (logic & 3) ||
        !readU32(logic + 0x50, frame)) return false;
    return true;
}
static U frameNumber() {
    U frame;
    return readFrame(frame)?frame:0;
}

static U recorderPointer() {
    U pointer = 0;
    if (!readU32(linkprobe_sites::recorder, pointer)) return 0;
    return pointer;
}

static LONG recorderField(U offset) {
    const U pointer = recorderPointer();
    U value = 0;
    if (!pointer || !readU32(pointer + offset, value)) return -1;
    return LONG(value);
}

static LONG recorderState() { return recorderField(0x24); }
static LONG recorderMode() { return recorderField(0x2b80); }
static LONG recorderFlag() { return recorderField(0x2b84); }

static void refreshQueues() {
    U object = 0;
    g_hqObject = readU32(linkprobe_sites::humanQueue, object) ? object : 0;
    g_aqObject = readU32(linkprobe_sites::aiQueue, object) ? object : 0;
}

static U queueDepth(U global) {
    U object = 0, node = 0;
    if (!readU32(global, object) || !object) return 0;
    if (!readU32(object + 0x24, node)) return 0;
    U count = 0;
    while (node && count < 64) {
        ++count;
        U next = 0;
        if (!readU32(node, next) || !next) break;
        node = next;
    }
    return count;
}

static LONG countValue(CounterId id) {
    return InterlockedCompareExchange(&g_counts[id], 0, 0);
}

static LONG count(CounterId id) { return countValue(id); }

static unsigned installedCount() { return g_installed.load(); }

static unsigned countSites() {
    unsigned count = 0;
    for (unsigned i = 0; i < siteCount; ++i)
        if (g_mode[i] != HookNone) ++count;
    return count;
}

static LONG samples(linktrace::Stage stage) {
    return InterlockedCompareExchange(&g_markers[stage],0,0);
}

#ifdef RA3_LINK_PING
// The two test clients agree on a meaning for one normal game action.
// Never consume the action or read its optional list of selected units.
struct PingStats {
    std::atomic<U> events{0},local{0},peer{0},lastSender{0},lastFrame{0};
    std::atomic<U> saves{0},lastGroup{0},invalid{0};
    void reset() {
        events=0; local=0; peer=0; lastSender=0; lastFrame=0;
        saves=0; lastGroup=0; invalid=0;
    }
};
static PingStats ping;
static constexpr U pingGroup=9;

static void observeTeam(U match,linktrace::Stage stage,const orders::Header &h) {
    if (stage!=linktrace::Append && stage!=linktrace::Dispatch) return;
    orders::Arg first{};
    const bool valid=h.count<=sel::limit+1 && readMem(h.args,&first,sizeof first) &&
                     first.type==0 && first.value<=orders::maxTeam;
    U frame=0;
    const bool clock=readFrame(frame) && frame>0;
    const int local=g_localIndex.load();
    if (g_match.load()!=match) return;
    if (!valid) {
        if (stage==linktrace::Dispatch && ++ping.invalid<=16)
            Log("link-probe: team-invalid seq=%u frame=%u index=%u count=%u",match,frame,h.index,h.count);
        return;
    }
    if (stage==linktrace::Dispatch) {
        ping.lastGroup=first.value;
        ++ping.saves;
        if (first.value==pingGroup) {
            if (!clock || local<2 || local>=20) {
                ++ping.invalid;
                Log("link-probe: ping-invalid seq=%u frame=%u index=%u local=%d",match,frame,h.index,local);
                return;
            }
            ping.lastSender=h.index;
            ping.lastFrame=frame;
            if (h.index==U(local)) ++ping.local;
            else ++ping.peer;
            const U n=++ping.events;
            Log("link-probe: ping seq=%u n=%u stage=dispatch frame=%u clock=1 index=%u group=%u event=ADJ_PING",
                match,n,frame,h.index,first.value);
            return;
        }
    }
    // Appends and other group saves are diagnostics only, never receipts.
    Log("link-probe: team seq=%u stage=%s frame=%u clock=%d index=%u group=%u",
        match,linktrace::names[stage],frame,int(clock),h.index,first.value);
}
#endif

static void observeCommand(linktrace::Stage stage,U node,U hq,U aq) {
    const U match=g_match.load();
    if (!match) return;
    const bool capped=samples(stage)>linktrace::limit;
#ifdef RA3_LINK_PING
    if (capped && stage!=linktrace::Dispatch && stage!=linktrace::Append) return;
#else
    if (capped) return;
#endif
    orders::Header h{};
    if (!linktrace::readHeader(readMem,node,hq,aq,stage,h)) return;
#ifdef RA3_LINK_PING
    if (h.kind==orders::saveTeam) { observeTeam(match,stage,h); return; }
    if (capped) return;
#endif
    linktrace::Marker m{};
    if (!linktrace::moveArgs(readMem,h,m)) return;
    U frame=0;
    const bool clock=readFrame(frame);
#ifdef RA3_LINK_TIMING
    const U ms=roundMs();
#endif
    if (g_match.load()!=match) return;
    const LONG n=InterlockedIncrement(&g_markers[stage]);
    if (n>linktrace::limit) {
        if (n==linktrace::limit+1)
            Log("link-probe: truncated seq=%u stage=%s",match,linktrace::names[stage]);
        return;
    }
#ifdef RA3_LINK_TIMING
    if (m.index==U(g_localIndex.load()) && m.kind==tactics::move) {
        if (stage==linktrace::Dispatch) ++g_localGround;
        if (stage==linktrace::Chain) ++g_localChain;
    }
    Log("link-probe: move seq=%u stage=%s n=%ld frame=%u clock=%d index=%u kind=%03X key=%08X%08X ch1=%ld send=%ld recv=%ld ms=%u",
        match,linktrace::names[stage],n,frame,int(clock),m.index,m.kind,m.x,m.y,
        count(CTR_CHANNEL1_ENTRY),count(CTR_SEND_CALL),count(CTR_ENQUEUE_ENTRY),ms);
#else
    Log("link-probe: move seq=%u stage=%s n=%ld frame=%u clock=%d index=%u kind=%03X key=%08X%08X ch1=%ld send=%ld recv=%ld",
        match,linktrace::names[stage],n,frame,int(clock),m.index,m.kind,m.x,m.y,
        count(CTR_CHANNEL1_ENTRY),count(CTR_SEND_CALL),count(CTR_ENQUEUE_ENTRY));
#endif
}

// Snapshot only the head and a bounded prefix of the existing player list
// at collector entry. A hit means visible at entry, not serialized or sent.
static void observeCollect() {
    if (!g_match.load() || samples(linktrace::Collect)>linktrace::limit) return;
    refreshQueues();
    const U hq=g_hqObject.load(),aq=g_aqObject.load();
    U node=0,seen[16]{};
    if (!sel::valid(hq) || hq==aq || !readU32(hq+0x24,node)) return;
    for (unsigned i=0;i<16 && sel::valid(node);++i) {
        for (unsigned j=0;j<i;++j) if (seen[j]==node) return;
        seen[i]=node;
        observeCommand(linktrace::Collect,node,hq,aq);
        if (!readU32(node,node)) break;
    }
}

static bool due(LONG count) {
    return count <= kFirstHits || (count > 0 && count % kEveryHits == 0);
}

extern "C" __attribute__((used, force_align_arg_pointer))
void link_probe_observe_call(int rawSite) {
    if (rawSite < 0 || rawSite >= int(siteCount)) return;
    const SiteSpec &site = sites[rawSite];
    const LONG count = InterlockedIncrement(&g_counts[site.counter]);
    if (!due(count)) return;
    Log("link-probe: %s count=%ld frame=%u", site.name, count, frameNumber());
}

extern "C" __attribute__((used, force_align_arg_pointer))
void link_probe_observe_entry(int rawSite, U caller) {
    if (rawSite < 0 || rawSite >= int(siteCount)) return;
    const SiteSpec &site = sites[rawSite];
    const LONG count = InterlockedIncrement(&g_counts[site.counter]);
    if (site.counter==CTR_COLLECT_ENTRY) observeCollect();
    if (!due(count)) return;
    Log("link-probe: %s count=%ld frame=%u caller=0x%08X",
        site.name, count, frameNumber(), caller);
}

extern "C" __attribute__((used, force_align_arg_pointer))
void link_probe_observe_append(int rawSite, U queue, U node, U caller) {
    if (rawSite < 0 || rawSite >= int(siteCount)) return;
    const SiteSpec &site = sites[rawSite];
    if (site.counter==CTR_PLAYER_ROUTE || site.counter==CTR_DISPATCH_ENTRY) {
        const LONG n=InterlockedIncrement(&g_counts[site.counter]);
        if (due(n)) Log("link-probe: %s count=%ld frame=%u caller=0x%08X",
                         site.name,n,frameNumber(),caller);
        // Both sites use DispatchFn. ECX is GameLogic, the first argument
        // is the command. Do not confuse ECX with a queue at these sites.
        observeCommand(site.counter==CTR_PLAYER_ROUTE ? linktrace::Route : linktrace::Dispatch,
                    node,g_hqObject.load(),g_aqObject.load());
        return;
    }
    if (site.kind != SiteKind::FunctionEntryArgs) return;

    InterlockedIncrement(&g_counts[site.counter]);
    const bool chain = site.counter == CTR_CHAIN_ENTRY;
    const U hq=g_hqObject.load(),aq=g_aqObject.load();
    const bool human = hq && queue==hq && hq!=aq;
    const bool ai = aq && queue==aq && hq!=aq;
#ifdef RA3_LINK_TIMING
    // A submitted list may begin with selection changes. Preserve the queue
    // identity checks used for individual markers. Do not walk past a cycle.
    if (human && chain) {
        U seen[16]{},cur=node;
        for (unsigned i=0;i<16 && sel::valid(cur);++i) {
            bool repeated=false;
            for (unsigned j=0;j<i;++j) if (seen[j]==cur) {repeated=true;break;}
            if (repeated) break;
            seen[i]=cur;
            observeCommand(linktrace::Chain,cur,hq,aq);
            if (!readU32(cur,cur)) break;
        }
    } else if (human) observeCommand(linktrace::Append,node,hq,aq);
#else
    if (human) observeCommand(chain?linktrace::Chain:linktrace::Append,node,hq,aq);
#endif
    CounterId category;
    const char *label;
    if (chain) {
        if (human) { category = CTR_CHAIN_HQ; label = "chain-hq"; }
        else if (ai) { category = CTR_CHAIN_AI; label = "chain-ai"; }
        else { category = CTR_CHAIN_OTHER; label = "chain-other"; }
    } else {
        if (human) { category = CTR_APPEND_HQ; label = "append-hq"; }
        else if (ai) { category = CTR_APPEND_AI; label = "append-ai"; }
        else { category = CTR_APPEND_OTHER; label = "append-other"; }
    }
    const LONG count = InterlockedIncrement(&g_counts[category]);
    if (!due(count)) return;
    U kind = 0, index = 0;
    if (node >= 0x10000) {
        readU32(node + 0x0c, kind);
        readU32(node + 0x10, index);
    }
    Log("link-probe: %s count=%ld frame=%u queue=0x%08X node=0x%08X kind=%03X index=%u caller=0x%08X",
        label, count, frameNumber(), queue, node, unsigned(kind), unsigned(index), caller);
}

// ------------------------------------------------------------------ summary

static bool hookPresent(const SiteSpec &site,int index);

// A changed observation point makes a zero counter inconclusive. Report lost
// coverage, but never try to repair a site while the match is running.
static void auditCoverage(U match) {
    U expected=g_installed.load();
    if (!expected || g_match.load()!=match) return;
    U present=0;
    const char *first=nullptr;
    for (unsigned i=0;i<siteCount;++i) {
        if (!g_stub[i].load()) continue;
        if (hookPresent(sites[i],int(i))) ++present;
        else if (!first) first=sites[i].name;
    }
    if (present<expected && g_match.load()==match &&
        g_installed.compare_exchange_strong(expected,present))
        Log("link-probe: coverage-lost seq=%u installed=%u/%u first=%s",
            match,present,siteCount,first?first:"unknown");
}

static void summary(DWORD now) {
    const U match=g_match.load();
    if (!match) return;
    if (match!=g_summaryMatch) {
        g_summaryMatch=match;
        g_lastSummary=0;
        g_lastInstalled=-1;
        std::memset(g_summary,0,sizeof g_summary);
    }
    if (!g_lastSummary) g_lastSummary = now;
    if (now - g_lastSummary < 2000) return;
    g_lastSummary = now;
    auditCoverage(match);

    LONG counts[CTR_TOTAL];
    bool changed = false;
    for (int i = 0; i < CTR_TOTAL; ++i) {
        counts[i] = countValue(CounterId(i));
        if (counts[i] != g_summary[i]) changed = true;
    }
    const LONG state = recorderState();
    const LONG mode = recorderMode();
    const LONG flag = recorderFlag();
    const LONG installed = LONG(installedCount());
    if (state != g_lastRecState || mode != g_lastRecMode ||
        flag != g_lastRecFlag || installed != g_lastInstalled) changed = true;
    if (!changed) return;

    for (int i = 0; i < CTR_TOTAL; ++i) g_summary[i] = counts[i];
    g_lastRecState = state;
    g_lastRecMode = mode;
    g_lastRecFlag = flag;
    g_lastInstalled = installed;

    if (g_match.load()!=match) return;
    Log("link-probe: summary seq=%u appendMoves=%ld chainMoves=%ld collectMoves=%ld routeMoves=%ld dispatchMoves=%ld",
        match,samples(linktrace::Append),samples(linktrace::Chain),samples(linktrace::Collect),
        samples(linktrace::Route),samples(linktrace::Dispatch));
    Log("link-probe: summary frame=%u rec=0x%08X state=%ld mode=%ld flag=%ld hqDepth=%u aqDepth=%u local=%d installed=%ld/%u",
        frameNumber(), recorderPointer(), state, mode, flag,
        queueDepth(linkprobe_sites::humanQueue),
        queueDepth(linkprobe_sites::aiQueue), g_localIndex.load(),
        installed, siteCount);
    Log("link-probe: summary collect-call=%ld collect-tail=%ld collect-entry=%ld outer=%ld tick=%ld network=%ld",
        counts[CTR_COLLECT_CALL], counts[CTR_COLLECT_TAIL],
        counts[CTR_COLLECT_ENTRY], counts[CTR_OUTER_ENTRY],
        counts[CTR_TICK_ENTRY], counts[CTR_NETWORK_ENTRY]);
    Log("link-probe: summary scheduler=%ld chdispatch=%ld channel-call=%ld channel1=%ld send-call=%ld permsg=%ld altsend=%ld gamespy=%ld",
        counts[CTR_SCHED_ENTRY], counts[CTR_CHDISPATCH_ENTRY],
        counts[CTR_CHANNEL_CALL], counts[CTR_CHANNEL1_ENTRY],
        counts[CTR_SEND_CALL], counts[CTR_PERMSG_ENTRY],
        counts[CTR_ALTSEND_ENTRY], counts[CTR_GAMESPY_ENTRY]);
    Log("link-probe: summary cbsetup=%ld callback=%ld packet=%ld packet-call=%ld batch=%ld batch-call=%ld enqueue=%ld otherch=%ld inbound=%ld",
        counts[CTR_CBSETUP_ENTRY], counts[CTR_CALLBACK_ENTRY],
        counts[CTR_PKT_ENTRY], counts[CTR_PKT_CALL],
        counts[CTR_BATCH_ENTRY], counts[CTR_BATCH_CALL],
        counts[CTR_ENQUEUE_ENTRY], counts[CTR_OTHERCH_ENTRY],
        counts[CTR_INBOUND_ENTRY]);
    Log("link-probe: summary lowconn=%ld lowdata=%ld lowstate7=%ld lowstate6=%ld player-route=%ld ai-route=%ld dispatch=%ld fill-call=%ld playerfill=%ld",
        counts[CTR_LOW_CONN_ENTRY], counts[CTR_LOW_DATA_ENTRY],
        counts[CTR_LOW_STATE7_ENTRY], counts[CTR_LOW_STATE6_ENTRY],
        counts[CTR_PLAYER_ROUTE], counts[CTR_AI_ROUTE],
        counts[CTR_DISPATCH_ENTRY], counts[CTR_FILL_CALL],
        counts[CTR_PLAYERFILL_ENTRY]);
    Log("link-probe: summary append-entry=%ld append-hq=%ld append-ai=%ld append-other=%ld chain-entry=%ld chain-hq=%ld chain-ai=%ld chain-other=%ld",
        counts[CTR_APPEND_ENTRY], counts[CTR_APPEND_HQ],
        counts[CTR_APPEND_AI], counts[CTR_APPEND_OTHER],
        counts[CTR_CHAIN_ENTRY], counts[CTR_CHAIN_HQ],
        counts[CTR_CHAIN_AI], counts[CTR_CHAIN_OTHER]);
}

// -------------------------------------------------------------- match scope

static void beginMatch(U match,int local) {
    g_match.store(0);
    g_installed.store(0);
    g_localIndex.store(local);
    for (int i=0;i<CTR_TOTAL;++i) InterlockedExchange(&g_counts[i],0);
    for (auto &n:g_markers) InterlockedExchange(&n,0);
    refreshQueues();
#ifdef RA3_LINK_PING
    ping.reset();
    Log("link-probe: match-begin seq=%u local=%d schema=5 frame=%u state=%ld mode=%ld flag=%ld group=9",
#elif defined(RA3_LINK_TIMING)
    g_origin.store(tickMs());
    g_localGround.store(0);
    g_localChain.store(0);
#ifdef RA3_LINK_CLASSIC
    Log("link-probe: match-begin seq=%u local=%d schema=4 frame=%u state=%ld mode=%ld flag=%ld button=left",
#else
    Log("link-probe: match-begin seq=%u local=%d schema=3 frame=%u state=%ld mode=%ld flag=%ld",
#endif
#else
    Log("link-probe: match-begin seq=%u local=%d schema=2 frame=%u state=%ld mode=%ld flag=%ld",
#endif
        match,local,frameNumber(),recorderState(),recorderMode(),recorderFlag());
    g_match.store(match);
}

#ifdef RA3_LINK_TIMING
// Called only on the panel thread, which owns the sampler. An interrupted
// or stale observation never becomes an input marker in another round.
template<class Foreground,class Button>
static bool sampleTap(bool running,Foreground foreground,Button pressed) {
    U frame=0;
    const U match=g_match.load();
    const int slot=g_localIndex.load();
    bool on=running && match && slot>=2 && slot<20 && installedCount() &&
            recorderState()==0 && readFrame(frame) && frame>0 && foreground();
    const bool down=on && pressed();
    const U ms=roundMs();
    if (g_match.load()!=match) return false;
    auto result=taps.step(match,on,down,{frame,ms});
    if (result==probeinput::Result::Complete) {
        const auto &t=taps.current;
        Log("link-probe: tap seq=%u n=%u prior=%u down=%u up=%u priorMs=%u downMs=%u upMs=%u gapMs=%u",
            match,taps.accepted,t.prior.frame,t.down.frame,t.up.frame,
            t.prior.ms,t.down.ms,t.up.ms,t.gap);
    } else if (result==probeinput::Result::Limit) {
        Log("link-probe: truncated seq=%u stage=tap",match);
    } else if (result==probeinput::Result::Cancelled) {
        Log("link-probe: cancelled seq=%u total=%u",match,taps.rejected);
    }
#ifdef RA3_LINK_CLASSIC
    classic.observe(taps,result,{frame,ms},selectedGroup,[match](U id,probeinput::Choice c){
        Log("link-probe: choice seq=%u n=%u button=left selection=%s",
            match,id,probeinput::label(c));
    });
#endif
    return on;
}
#endif

// The recorder may construct or replace its queues after match setup.
static void update(DWORD now) {
    if (!g_match.load()) return;
    refreshQueues();
    summary(now);
}

// ------------------------------------------------------------- installation

static U allocateBytes(U size, U align) {
    const U at = (g_blockUsed + align - 1) & ~(align - 1);
    if (at + size > kBlockSize) return 0;
    g_blockUsed = at + size;
    return g_block + at;
}

static bool emitCall(U at, U &length, U target) {
    uint8_t *code = reinterpret_cast<uint8_t*>(uintptr_t(at));
    code[length++] = 0xE8;
    const int64_t delta = int64_t(target) - int64_t(at + length + 4);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    const int32_t rel = int32_t(delta);
    std::memcpy(code + length, &rel, sizeof rel);
    length += 4;
    return true;
}

static U buildCallStub(int siteIndex, U slot, U target) {
    const U at = allocateBytes(32, 16);
    if (!at) return 0;
    uint8_t *code = reinterpret_cast<uint8_t*>(uintptr_t(at));
    U length = 0;
    code[length++] = 0x9C;
    code[length++] = 0x60;
    code[length++] = 0x68;
    const U id = U(siteIndex);
    std::memcpy(code + length, &id, 4); length += 4;
    if (!emitCall(at, length, U(reinterpret_cast<uintptr_t>(&link_probe_observe_call)))) return 0;
    code[length++] = 0x83; code[length++] = 0xC4; code[length++] = 0x04;
    code[length++] = 0x61;
    code[length++] = 0x9D;
    code[length++] = 0xFF; code[length++] = 0x25;
    std::memcpy(code + length, &slot, 4); length += 4;
    *reinterpret_cast<U*>(uintptr_t(slot)) = target;
    FlushInstructionCache(GetCurrentProcess(), code, length);
    return at;
}

static U buildEntryStub(int siteIndex, U slot, U target) {
    const U at = allocateBytes(40, 16);
    if (!at) return 0;
    uint8_t *code = reinterpret_cast<uint8_t*>(uintptr_t(at));
    U length = 0;
    code[length++] = 0x9C;
    code[length++] = 0x60;
    // [esp+0x24] is the original return address after pushfd+pushad.
    code[length++] = 0x8B; code[length++] = 0x44; code[length++] = 0x24; code[length++] = 0x24;
    code[length++] = 0x50;
    code[length++] = 0x68;
    const U id = U(siteIndex);
    std::memcpy(code + length, &id, 4); length += 4;
    if (!emitCall(at, length, U(reinterpret_cast<uintptr_t>(&link_probe_observe_entry)))) return 0;
    code[length++] = 0x83; code[length++] = 0xC4; code[length++] = 0x08;
    code[length++] = 0x61;
    code[length++] = 0x9D;
    code[length++] = 0xFF; code[length++] = 0x25;
    std::memcpy(code + length, &slot, 4); length += 4;
    *reinterpret_cast<U*>(uintptr_t(slot)) = target;
    FlushInstructionCache(GetCurrentProcess(), code, length);
    return at;
}

static U buildArgsStub(int siteIndex, U slot, U target) {
    const U at = allocateBytes(48, 16);
    if (!at) return 0;
    uint8_t *code = reinterpret_cast<uint8_t*>(uintptr_t(at));
    U length = 0;
    code[length++] = 0x9C;
    code[length++] = 0x60;
    // ECX is the queue object; [esp+0x28] is the first stack argument.
    code[length++] = 0x8B; code[length++] = 0x44; code[length++] = 0x24; code[length++] = 0x18;
    code[length++] = 0x8B; code[length++] = 0x54; code[length++] = 0x24; code[length++] = 0x28;
    // The original caller return address is [esp+0x24].
    code[length++] = 0x8B; code[length++] = 0x4C; code[length++] = 0x24; code[length++] = 0x24;
    code[length++] = 0x51;
    code[length++] = 0x52;
    code[length++] = 0x50;
    code[length++] = 0x68;
    const U id = U(siteIndex);
    std::memcpy(code + length, &id, 4); length += 4;
    if (!emitCall(at, length, U(reinterpret_cast<uintptr_t>(&link_probe_observe_append)))) return 0;
    code[length++] = 0x83; code[length++] = 0xC4; code[length++] = 0x10;
    code[length++] = 0x61;
    code[length++] = 0x9D;
    code[length++] = 0xFF; code[length++] = 0x25;
    std::memcpy(code + length, &slot, 4); length += 4;
    *reinterpret_cast<U*>(uintptr_t(slot)) = target;
    FlushInstructionCache(GetCurrentProcess(), code, length);
    return at;
}

static bool parseDetour(const uint8_t *code, U pc, U &target) {
    if (code[0] == 0xE9) {
        int32_t rel = 0;
        std::memcpy(&rel, code + 1, sizeof rel);
        target = U(int64_t(pc) + 5 + rel);
        return target != 0;
    }
    if (code[0] == 0xFF && code[1] == 0x25) {
        U slot = 0;
        std::memcpy(&slot, code + 2, sizeof slot);
        return readU32(slot, target) && target != 0;
    }
    return false;
}

static bool patchBytes(U address, const void *bytes, size_t size) {
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(address)), size,
                        PAGE_EXECUTE_READWRITE, &old)) {
        Log("link-probe: VirtualProtect failed at 0x%08X error=%lu", address, GetLastError());
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(uintptr_t(address)), bytes, size);
    DWORD ignored = 0;
    VirtualProtect(reinterpret_cast<void*>(uintptr_t(address)), size, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(uintptr_t(address)), size);
    return true;
}

static bool hookPresent(const SiteSpec &site, int index) {
    uint8_t bytes[8]{};
    if (!readMem(site.pc, bytes, sizeof bytes)) return false;
    if (site.kind == SiteKind::CallFixed || site.kind == SiteKind::CallDynamic) {
        if (bytes[0]!=site.code[0]) return false;
        int32_t rel = 0;
        std::memcpy(&rel, bytes + 1, sizeof rel);
        return U(int64_t(site.pc) + 5 + rel) == g_stub[index];
    }
    if (bytes[0] != 0xE9) return false;
    int32_t rel = 0;
    std::memcpy(&rel, bytes + 1, sizeof rel);
    return U(int64_t(site.pc) + 5 + rel) == g_stub[index];
}

static bool installCallsite(const SiteSpec &site, int index) {
    uint8_t bytes[8]{};
    if (!readMem(site.pc, bytes, sizeof bytes)) {
        Log("link-probe: install failed site=%s pc=0x%08X read", site.name, site.pc);
        return false;
    }
    if (bytes[0]!=site.code[0]) {
        Log("link-probe: install failed site=%s pc=0x%08X op=%02X",
            site.name, site.pc, unsigned(bytes[0]));
        return false;
    }
    int32_t rel = 0;
    std::memcpy(&rel, bytes + 1, sizeof rel);
    const U target = U(int64_t(site.pc) + 5 + rel);
    if (!target) {
        Log("link-probe: install failed site=%s pc=0x%08X zero-target",
            site.name, site.pc);
        return false;
    }
    const U slot = allocateBytes(4, 4);
    if (!slot) {
        Log("link-probe: install failed site=%s pc=0x%08X allocation",
            site.name, site.pc);
        return false;
    }
    const U stub = site.counter==CTR_PLAYER_ROUTE ? buildArgsStub(index,slot,target)
                                                   : buildCallStub(index,slot,target);
    if (!stub) {
        Log("link-probe: install failed site=%s pc=0x%08X stub", site.name, site.pc);
        return false;
    }
    const U patch = U(int64_t(stub) - int64_t(site.pc) - 5);
    if (!patchBytes(site.pc + 1, &patch, sizeof patch)) {
        Log("link-probe: install failed site=%s pc=0x%08X patch", site.name, site.pc);
        return false;
    }
    g_mode[index] = HookCall;
    g_stub[index] = stub;
    g_slot[index] = slot;
    g_forward[index] = target;
    if (site.kind == SiteKind::CallFixed && target != site.target)
        Log("link-probe: site %s pc=0x%08X target=0x%08X expected=0x%08X (retargeted)",
            site.name, site.pc, target, site.target);
    else
        Log("link-probe: site %s pc=0x%08X target=0x%08X op=%02X",
            site.name, site.pc, target, unsigned(bytes[0]));
    return true;
}

static bool installEntry(const SiteSpec &site, int index) {
    uint8_t bytes[16]{};
    if (!readMem(site.pc, bytes, sizeof bytes)) {
        Log("link-probe: install failed site=%s pc=0x%08X read", site.name, site.pc);
        return false;
    }
    bool original = std::memcmp(bytes, site.code, site.codeLen) == 0;
    U chainTarget = 0;
    if (!original) {
        if (!parseDetour(bytes, site.pc, chainTarget) || U(chainTarget-site.pc)<5u) {
            Log("link-probe: install failed site=%s pc=0x%08X changed=%02X%02X%02X%02X",
                site.name, site.pc, unsigned(bytes[0]), unsigned(bytes[1]),
                unsigned(bytes[2]), unsigned(bytes[3]));
            return false;
        }
    }

    const U slot = allocateBytes(4, 4);
    if (!slot) {
        Log("link-probe: install failed site=%s pc=0x%08X allocation", site.name, site.pc);
        return false;
    }
    U forward = 0;
    U trampoline = 0;
    if (original) {
        trampoline = allocateBytes(site.copyLen + 5, 16);
        if (!trampoline) {
            Log("link-probe: install failed site=%s pc=0x%08X trampoline", site.name, site.pc);
            return false;
        }
        std::memcpy(reinterpret_cast<void*>(uintptr_t(trampoline)), bytes, site.copyLen);
        uint8_t *tail = reinterpret_cast<uint8_t*>(uintptr_t(trampoline + site.copyLen));
        tail[0] = 0xE9;
        const U back = site.pc + site.copyLen;
        const int32_t rel = int32_t(int64_t(back) - int64_t(trampoline + site.copyLen + 5));
        std::memcpy(tail + 1, &rel, sizeof rel);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(uintptr_t(trampoline)),
                              site.copyLen + 5);
        forward = trampoline;
    } else {
        forward = chainTarget;
    }

    U stub = 0;
    if (site.kind == SiteKind::FunctionEntryArgs || site.counter==CTR_DISPATCH_ENTRY)
        stub = buildArgsStub(index, slot, forward);
    else
        stub = buildEntryStub(index, slot, forward);
    if (!stub) {
        Log("link-probe: install failed site=%s pc=0x%08X stub", site.name, site.pc);
        return false;
    }
    uint8_t patch[5];
    patch[0] = 0xE9;
    const int32_t rel = int32_t(int64_t(stub) - int64_t(site.pc + 5));
    std::memcpy(patch + 1, &rel, sizeof rel);
    if (!patchBytes(site.pc, patch, sizeof patch)) {
        Log("link-probe: install failed site=%s pc=0x%08X patch", site.name, site.pc);
        return false;
    }
    g_mode[index] = original ? HookTrampoline : HookChained;
    g_stub[index] = stub;
    g_slot[index] = slot;
    g_forward[index] = forward;
    Log("link-probe: site %s pc=0x%08X mode=%s target=0x%08X",
        site.name, site.pc, original ? "trampoline" : "chain", forward);
    return true;
}

static U install() {
    if (!g_block) {
        g_block = U(reinterpret_cast<uintptr_t>(VirtualAlloc(
            nullptr, kBlockSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)));
        if (!g_block) {
            Log("link-probe: VirtualAlloc failed error=%lu", GetLastError());
            return 0;
        }
        g_blockUsed = 0;
    }

    for (unsigned i = 0; i < siteCount; ++i) {
        if (g_mode[i] != HookNone) {
            if (hookPresent(sites[i], int(i))) continue;
            Log("link-probe: hook lost site=%s pc=0x%08X", sites[i].name, sites[i].pc);
            g_mode[i] = HookNone;
            g_stub[i].store(0);
            // Do not wrap a third-party replacement again in a later match.
        }
        if (g_forward[i]) continue;
        bool ok = false;
        if (sites[i].kind == SiteKind::CallFixed ||
            sites[i].kind == SiteKind::CallDynamic)
            ok = installCallsite(sites[i], int(i));
        else
            ok = installEntry(sites[i], int(i));
        (void)ok;
    }
    const unsigned installed = countSites();
    g_installed.store(installed);
    Log("link-probe: installed=%u/%u", installed, siteCount);
    return installed;
}

static void preflight() {
    refreshQueues();
    unsigned call = 0, original = 0, detoured = 0, changed = 0;
    for (unsigned i = 0; i < siteCount; ++i) {
        const SiteSpec &site = sites[i];
        uint8_t bytes[16]{};
        if (!readMem(site.pc, bytes, sizeof bytes)) {
            ++changed;
            continue;
        }
        if (site.kind == SiteKind::CallFixed ||
            site.kind == SiteKind::CallDynamic) {
            if (bytes[0]==site.code[0]) ++call;
            else ++changed;
            continue;
        }
        if (std::memcmp(bytes, site.code, site.codeLen) == 0) ++original;
        else {
            U target = 0;
            if (parseDetour(bytes, site.pc, target) && U(target-site.pc)>=5u) ++detoured;
            else ++changed;
        }
    }
    Log("link-probe: preflight sites=%u call=%u original=%u detoured=%u changed=%u",
        siteCount, call, original, detoured, changed);
    Log("link-probe: preflight rec=0x%08X state=%ld mode=%ld flag=%ld hq=0x%08X aq=0x%08X",
        recorderPointer(), recorderState(), recorderMode(), recorderFlag(),
        g_hqObject.load(), g_aqObject.load());
}
} // namespace linkprobe
