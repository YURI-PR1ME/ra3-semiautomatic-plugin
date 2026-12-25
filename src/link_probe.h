#pragma once
#include "link_probe_sites.h"
#include <cstring>

// Observation-only probe for the linking_test build. Include only after Log
// and SafeRead are defined and only when RA3_LINK_PROBE is set. Every hook
// preserves all registers and forwards to the original function unchanged.
namespace linkprobe {
using U = std::uint32_t;

struct Snapshot {
    LONG collect = 0, channel = 0, sent = 0, recvPacket = 0, recvBatch = 0;
};

static volatile LONG g_collect = 0, g_channel = 0, g_sent = 0;
static volatile LONG g_recvPacket = 0, g_recvBatch = 0;
static bool g_installed = false;
static DWORD g_lastSummary = 0;
static Snapshot g_summary{};

static U frameNumber() {
    U logic = 0, frame = 0;
    if (!SafeRead(reinterpret_cast<const void*>(uintptr_t(linkprobe_sites::gameLogic)),
                  &logic, sizeof logic) ||
        !logic || logic < 0x10000 || (logic & 3) ||
        !SafeRead(reinterpret_cast<const void*>(uintptr_t(logic + 0x50)),
                  &frame, sizeof frame)) return 0;
    return frame;
}

static void note(const char *name, volatile LONG *counter, LONG first, LONG every) {
    const LONG n = InterlockedIncrement(counter);
    if (n <= first || (every > 0 && n % every == 0))
        Log("link-probe: %s count=%ld frame=%u", name, n, frameNumber());
}

extern "C" __attribute__((used, force_align_arg_pointer)) void link_probe_observe_collect() {
    note("collect-humanqueue", &g_collect, 24, 2048);
}
extern "C" __attribute__((used, force_align_arg_pointer)) void link_probe_observe_channel() {
    note("channel1-call", &g_channel, 24, 2048);
}
extern "C" __attribute__((used, force_align_arg_pointer)) void link_probe_observe_send() {
    note("channel1-send", &g_sent, 64, 2048);
}
extern "C" __attribute__((used, force_align_arg_pointer)) void link_probe_observe_recv_packet() {
    note("recv-from-packet", &g_recvPacket, 64, 2048);
}
extern "C" __attribute__((used, force_align_arg_pointer)) void link_probe_observe_recv_batch() {
    note("recv-from-batch", &g_recvBatch, 64, 2048);
}

#define LINK_PROBE_STR2(x) #x
#define LINK_PROBE_STR(x) LINK_PROBE_STR2(x)
#define LINK_PROBE_STUB(name, observer, target)                              \
    extern "C" __attribute__((naked, noinline, used)) void name() {          \
        __asm__("pushfl\n\t"                                                 \
                "pushal\n\t"                                                 \
                "call _" observer "\n\t"                                     \
                "popal\n\t"                                                  \
                "popfl\n\t"                                                  \
                "pushl $" LINK_PROBE_STR(target) "\n\t"                      \
                "ret\n");                                                    \
    }

LINK_PROBE_STUB(link_probe_hook_collect, "link_probe_observe_collect",
                LINK_PROBE_COLLECT_TARGET)
LINK_PROBE_STUB(link_probe_hook_channel, "link_probe_observe_channel",
                LINK_PROBE_CHANNEL_TARGET)
LINK_PROBE_STUB(link_probe_hook_send, "link_probe_observe_send",
                LINK_PROBE_SEND_TARGET)
LINK_PROBE_STUB(link_probe_hook_recv_packet, "link_probe_observe_recv_packet",
                LINK_PROBE_RECV_TARGET)
LINK_PROBE_STUB(link_probe_hook_recv_batch, "link_probe_observe_recv_batch",
                LINK_PROBE_RECV_TARGET)

#undef LINK_PROBE_STUB
#undef LINK_PROBE_STR
#undef LINK_PROBE_STR2

struct Site {
    const char *name;
    U pc, target, hook;
};

static Snapshot snapshot() {
    return {InterlockedCompareExchange(&g_collect, 0, 0),
            InterlockedCompareExchange(&g_channel, 0, 0),
            InterlockedCompareExchange(&g_sent, 0, 0),
            InterlockedCompareExchange(&g_recvPacket, 0, 0),
            InterlockedCompareExchange(&g_recvBatch, 0, 0)};
}

static void summary(DWORD now) {
    if (!g_lastSummary) g_lastSummary = now;
    if (now - g_lastSummary < 2000) return;
    g_lastSummary = now;
    const Snapshot s = snapshot();
    if (s.collect == g_summary.collect && s.channel == g_summary.channel &&
        s.sent == g_summary.sent && s.recvPacket == g_summary.recvPacket &&
        s.recvBatch == g_summary.recvBatch) return;
    g_summary = s;
    Log("link-probe: summary collect=%ld channel=%ld sent=%ld recv-packet=%ld recv-batch=%ld frame=%u",
        s.collect, s.channel, s.sent, s.recvPacket, s.recvBatch, frameNumber());
}

static void beginMatch() {
    const Snapshot previous = snapshot();
    if (previous.collect || previous.channel || previous.sent ||
        previous.recvPacket || previous.recvBatch)
        Log("link-probe: previous collect=%ld channel=%ld sent=%ld recv-packet=%ld recv-batch=%ld",
            previous.collect, previous.channel, previous.sent,
            previous.recvPacket, previous.recvBatch);
    InterlockedExchange(&g_collect, 0);
    InterlockedExchange(&g_channel, 0);
    InterlockedExchange(&g_sent, 0);
    InterlockedExchange(&g_recvPacket, 0);
    InterlockedExchange(&g_recvBatch, 0);
    g_summary = {};
    g_lastSummary = 0;
    Log("link-probe: match-begin frame=%u", frameNumber());
}

static bool install() {
    if (g_installed) return true;
    const Site sites[] = {
        {"collect", linkprobe_sites::collectPc, linkprobe_sites::collectTarget,
         U(reinterpret_cast<uintptr_t>(&link_probe_hook_collect))},
        {"channel1", linkprobe_sites::channelPc, linkprobe_sites::channelTarget,
         U(reinterpret_cast<uintptr_t>(&link_probe_hook_channel))},
        {"send", linkprobe_sites::sendPc, linkprobe_sites::sendTarget,
         U(reinterpret_cast<uintptr_t>(&link_probe_hook_send))},
        {"recv-packet", linkprobe_sites::recvPacketPc, linkprobe_sites::recvPacketTarget,
         U(reinterpret_cast<uintptr_t>(&link_probe_hook_recv_packet))},
        {"recv-batch", linkprobe_sites::recvBatchPc, linkprobe_sites::recvBatchTarget,
         U(reinterpret_cast<uintptr_t>(&link_probe_hook_recv_batch))},
    };
    const unsigned count = sizeof(sites) / sizeof(sites[0]);
    for (unsigned i = 0; i < count; ++i) {
        unsigned char op = 0;
        U rel = 0;
        const bool opRead = SafeRead(reinterpret_cast<const void*>(uintptr_t(sites[i].pc)),
                                     &op, sizeof op);
        const bool relRead = SafeRead(reinterpret_cast<const void*>(uintptr_t(sites[i].pc + 1)),
                                      &rel, sizeof rel);
        const U actual = relRead ? sites[i].pc + 5 + rel : 0;
        const bool ok = opRead && op == 0xE8 && relRead && actual == sites[i].target;
        if (!ok) {
            Log("link-probe: install failed site=%s pc=0x%08X expected=0x%08X actual=0x%08X op=%02X",
                sites[i].name, sites[i].pc, sites[i].target, actual, unsigned(op));
            return false;
        }
    }
    DWORD old[8]{};
    unsigned protectedCount = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(sites[i].pc)),
                            5, PAGE_EXECUTE_READWRITE, &old[i])) {
            Log("link-probe: VirtualProtect failed site=%s error=%lu",
                sites[i].name, GetLastError());
            while (protectedCount) {
                DWORD ignored = 0;
                --protectedCount;
                VirtualProtect(reinterpret_cast<void*>(uintptr_t(sites[protectedCount].pc)),
                               5, old[protectedCount], &ignored);
            }
            return false;
        }
        ++protectedCount;
    }
    for (unsigned i = 0; i < count; ++i) {
        const U rel = sites[i].hook - sites[i].pc - 5;
        std::memcpy(reinterpret_cast<void*>(uintptr_t(sites[i].pc + 1)),
                    &rel, sizeof rel);
        FlushInstructionCache(GetCurrentProcess(),
                              reinterpret_cast<const void*>(uintptr_t(sites[i].pc)), 5);
    }
    for (unsigned i = 0; i < count; ++i) {
        DWORD ignored = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(uintptr_t(sites[i].pc)),
                            5, old[i], &ignored))
            Log("link-probe: restore protection failed site=%s error=%lu",
                sites[i].name, GetLastError());
        Log("link-probe: site %s pc=0x%08X target=0x%08X", sites[i].name,
            sites[i].pc, sites[i].target);
    }
    g_installed = true;
    Log("link-probe: installed sites=%u", count);
    return true;
}
} // namespace linkprobe
