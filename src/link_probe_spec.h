#pragma once
#include "link_probe_sites.h"
#include <cstdint>

// Shared, pure metadata for the linkprobe build. The game executable and the
// offline link_probe_test both use this table. Function entries record the
// complete instructions copied into their trampoline; call sites record the
// five-byte instruction for fixed sites and only the opcode for dynamic sites.
namespace linkprobe {
using U = std::uint32_t;

enum class SiteKind : std::uint8_t {
    CallFixed,
    CallDynamic,
    FunctionEntry,
    FunctionEntryArgs
};

enum CounterId : int {
    CTR_COLLECT_CALL,
    CTR_COLLECT_TAIL,
    CTR_COLLECT_ENTRY,
    CTR_OUTER_ENTRY,
    CTR_TICK_ENTRY,
    CTR_NETWORK_ENTRY,
    CTR_SCHED_ENTRY,
    CTR_CHDISPATCH_ENTRY,
    CTR_CHANNEL_CALL,
    CTR_CHANNEL1_ENTRY,
    CTR_SEND_CALL,
    CTR_PERMSG_ENTRY,
    CTR_ALTSEND_ENTRY,
    CTR_GAMESPY_ENTRY,
    CTR_CBSETUP_ENTRY,
    CTR_CALLBACK_ENTRY,
    CTR_PKT_ENTRY,
    CTR_PKT_CALL,
    CTR_BATCH_ENTRY,
    CTR_BATCH_CALL,
    CTR_ENQUEUE_ENTRY,
    CTR_OTHERCH_ENTRY,
    CTR_INBOUND_ENTRY,
    CTR_LOW_CONN_ENTRY,
    CTR_LOW_DATA_ENTRY,
    CTR_LOW_STATE7_ENTRY,
    CTR_LOW_STATE6_ENTRY,
    CTR_PLAYER_ROUTE,
    CTR_AI_ROUTE,
    CTR_DISPATCH_ENTRY,
    CTR_FILL_CALL,
    CTR_PLAYERFILL_ENTRY,
    CTR_APPEND_ENTRY,
    CTR_APPEND_HQ,
    CTR_APPEND_AI,
    CTR_APPEND_OTHER,
    CTR_CHAIN_ENTRY,
    CTR_CHAIN_HQ,
    CTR_CHAIN_AI,
    CTR_CHAIN_OTHER,
    CTR_TOTAL
};

struct SiteSpec {
    const char *name;
    SiteKind kind;
    U pc;
    U target;
    U copyLen;
    U codeLen;
    std::uint8_t code[12];
    CounterId counter;
};

#ifdef RA3_LINK_PROBE_SELFTEST
#include "../tests/link_probe_runtime_spec.h"
#else
inline constexpr SiteSpec sites[] = {
#if RA3_BUILD_RETAIL
    {"collect-call", SiteKind::CallFixed, 0x00625D16u, 0x00624F40u, 0u, 5u,
     {0xE8,0x25,0xF2,0xFF,0xFF}, CTR_COLLECT_CALL},
    {"collect-tail", SiteKind::CallFixed, 0x00625D25u, 0x00624F40u, 0u, 5u,
     {0xE9,0x16,0xF2,0xFF,0xFF}, CTR_COLLECT_TAIL},
    {"channel-call", SiteKind::CallFixed, 0x0062107Bu, 0x0061F930u, 0u, 5u,
     {0xE8,0xB0,0xE8,0xFF,0xFF}, CTR_CHANNEL_CALL},
    {"send-call", SiteKind::CallFixed, 0x0061FA06u, 0x00603920u, 0u, 5u,
     {0xE8,0x15,0x3F,0xFE,0xFF}, CTR_SEND_CALL},
    {"recv-packet-call", SiteKind::CallFixed, 0x00624873u, 0x00620A00u, 0u, 5u,
     {0xE8,0x88,0xC1,0xFF,0xFF}, CTR_PKT_CALL},
    {"recv-batch-call", SiteKind::CallFixed, 0x006246B4u, 0x00620A00u, 0u, 5u,
     {0xE8,0x47,0xC3,0xFF,0xFF}, CTR_BATCH_CALL},
    {"fill-call", SiteKind::CallFixed, 0x004F2465u, 0x00838C40u, 0u, 5u,
     {0xE8,0xD6,0x67,0x34,0x00}, CTR_FILL_CALL},
    {"player-route", SiteKind::CallDynamic, 0x004F85FDu, 0u, 0u, 1u,
     {0xE8}, CTR_PLAYER_ROUTE},
    {"ai-route", SiteKind::CallDynamic, 0x004F8627u, 0u, 0u, 1u,
     {0xE8}, CTR_AI_ROUTE},
    {"outer-entry", SiteKind::FunctionEntry, 0x00625CA0u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x24}, CTR_OUTER_ENTRY},
    {"tick-entry", SiteKind::FunctionEntry, 0x00625CE0u, 0u, 5u, 5u,
     {0xA1,0xE4,0x8C,0xCD,0x00}, CTR_TICK_ENTRY},
    {"network-entry", SiteKind::FunctionEntry, 0x00624CC0u, 0u, 6u, 6u,
     {0x83,0xEC,0x20,0x56,0x8B,0xF1}, CTR_NETWORK_ENTRY},
    {"scheduler-entry", SiteKind::FunctionEntry, 0x00624B60u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x4E,0x0C}, CTR_SCHED_ENTRY},
    {"collect-entry", SiteKind::FunctionEntry, 0x00624F40u, 0u, 6u, 6u,
     {0x83,0xEC,0x20,0x57,0x8B,0xF9}, CTR_COLLECT_ENTRY},
    {"channel-dispatch-entry", SiteKind::FunctionEntry, 0x00620FC0u, 0u, 5u, 5u,
     {0x83,0xEC,0x14,0x53,0x55}, CTR_CHDISPATCH_ENTRY},
    {"channel1-entry", SiteKind::FunctionEntry, 0x0061F930u, 0u, 5u, 5u,
     {0x83,0xEC,0x2C,0x53,0x55}, CTR_CHANNEL1_ENTRY},
    {"per-message-entry", SiteKind::FunctionEntry, 0x00603920u, 0u, 10u, 10u,
     {0x56,0x8B,0xF1,0x83,0xBE,0x48,0x16,0x00,0x00,0x04}, CTR_PERMSG_ENTRY},
    {"alt-send-entry", SiteKind::FunctionEntry, 0x005FF490u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x04}, CTR_ALTSEND_ENTRY},
    {"gamespy-send-entry", SiteKind::FunctionEntry, 0x0093D5C0u, 0u, 5u, 5u,
     {0x56,0x8B,0x74,0x24,0x0C}, CTR_GAMESPY_ENTRY},
    {"callback-setup-entry", SiteKind::FunctionEntry, 0x00625D80u, 0u, 7u, 7u,
     {0x56,0x8B,0xF1,0x80,0x7E,0x7C,0x00}, CTR_CBSETUP_ENTRY},
    {"recv-callback-entry", SiteKind::FunctionEntry, 0x00625D30u, 0u, 5u, 5u,
     {0xA1,0xD0,0x2F,0xCE,0x00}, CTR_CALLBACK_ENTRY},
    {"packet-dispatch-entry", SiteKind::FunctionEntry, 0x00624750u, 0u, 6u, 6u,
     {0x83,0xEC,0x78,0x53,0x33,0xDB}, CTR_PKT_ENTRY},
    {"batch-processor-entry", SiteKind::FunctionEntry, 0x00624670u, 0u, 6u, 6u,
     {0x83,0xEC,0x34,0x56,0x8B,0xF1}, CTR_BATCH_ENTRY},
    {"recv-enqueue-entry", SiteKind::FunctionEntry, 0x00620A00u, 0u, 8u, 8u,
     {0x83,0xEC,0x14,0xA1,0xE4,0x8C,0xCD,0x00}, CTR_ENQUEUE_ENTRY},
    {"other-channels-entry", SiteKind::FunctionEntry, 0x006210F0u, 0u, 5u, 5u,
     {0x83,0xEC,0x60,0x53,0x55}, CTR_OTHERCH_ENTRY},
    {"inbound-update-entry", SiteKind::FunctionEntry, 0x00620900u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x70}, CTR_INBOUND_ENTRY},
    {"game-dispatch-entry", SiteKind::FunctionEntry, 0x004F23E0u, 0u, 6u, 6u,
     {0x81,0xEC,0x98,0x02,0x00,0x00}, CTR_DISPATCH_ENTRY},
    {"player-fill-entry", SiteKind::FunctionEntry, 0x00838C40u, 0u, 6u, 6u,
     {0x8B,0x89,0x38,0x12,0x00,0x00}, CTR_PLAYERFILL_ENTRY},
    {"low-connection-entry", SiteKind::FunctionEntry, 0x00620670u, 0u, 5u, 5u,
     {0xA1,0xD0,0x2F,0xCE,0x00}, CTR_LOW_CONN_ENTRY},
    {"low-data-entry", SiteKind::FunctionEntry, 0x0061C4C0u, 0u, 5u, 5u,
     {0x83,0xEC,0x7C,0x53,0x55}, CTR_LOW_DATA_ENTRY},
    {"low-state7-entry", SiteKind::FunctionEntry, 0x00603890u, 0u, 5u, 5u,
     {0xA1,0xD0,0x2F,0xCE,0x00}, CTR_LOW_STATE7_ENTRY},
    {"low-state6-entry", SiteKind::FunctionEntry, 0x006038B0u, 0u, 5u, 5u,
     {0xA1,0xD0,0x2F,0xCE,0x00}, CTR_LOW_STATE6_ENTRY},
    {"queue-append-entry", SiteKind::FunctionEntryArgs, 0x00600320u, 0u, 6u, 6u,
     {0x8B,0x44,0x24,0x04,0x85,0xC0}, CTR_APPEND_ENTRY},
    {"queue-chain-entry", SiteKind::FunctionEntryArgs, 0x00600500u, 0u, 6u, 6u,
     {0x8B,0x44,0x24,0x04,0x85,0xC0}, CTR_CHAIN_ENTRY},
#else
    {"collect-call", SiteKind::CallFixed, 0x00664C46u, 0x00663E70u, 0u, 5u,
     {0xE8,0x25,0xF2,0xFF,0xFF}, CTR_COLLECT_CALL},
    {"collect-tail", SiteKind::CallFixed, 0x00664C55u, 0x00663E70u, 0u, 5u,
     {0xE9,0x16,0xF2,0xFF,0xFF}, CTR_COLLECT_TAIL},
    {"channel-call", SiteKind::CallFixed, 0x0065FFABu, 0x0065E810u, 0u, 5u,
     {0xE8,0x60,0xE8,0xFF,0xFF}, CTR_CHANNEL_CALL},
    {"send-call", SiteKind::CallFixed, 0x0065E8E6u, 0x00642760u, 0u, 5u,
     {0xE8,0x75,0x3E,0xFE,0xFF}, CTR_SEND_CALL},
    {"recv-packet-call", SiteKind::CallFixed, 0x006637A3u, 0x0065F930u, 0u, 5u,
     {0xE8,0x88,0xC1,0xFF,0xFF}, CTR_PKT_CALL},
    {"recv-batch-call", SiteKind::CallFixed, 0x006635E4u, 0x0065F930u, 0u, 5u,
     {0xE8,0x47,0xC3,0xFF,0xFF}, CTR_BATCH_CALL},
    {"fill-call", SiteKind::CallFixed, 0x00533D75u, 0x00876DE0u, 0u, 5u,
     {0xE8,0x66,0x30,0x34,0x00}, CTR_FILL_CALL},
    {"player-route", SiteKind::CallDynamic, 0x00539F2Du, 0u, 0u, 1u,
     {0xE8}, CTR_PLAYER_ROUTE},
    {"ai-route", SiteKind::CallDynamic, 0x00539F57u, 0u, 0u, 1u,
     {0xE8}, CTR_AI_ROUTE},
    {"outer-entry", SiteKind::FunctionEntry, 0x00664BD0u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x24}, CTR_OUTER_ENTRY},
    {"tick-entry", SiteKind::FunctionEntry, 0x00664C10u, 0u, 5u, 5u,
     {0xA1,0x84,0xDE,0xCD,0x00}, CTR_TICK_ENTRY},
    {"network-entry", SiteKind::FunctionEntry, 0x00663BF0u, 0u, 6u, 6u,
     {0x83,0xEC,0x20,0x56,0x8B,0xF1}, CTR_NETWORK_ENTRY},
    {"scheduler-entry", SiteKind::FunctionEntry, 0x00663A90u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x4E,0x0C}, CTR_SCHED_ENTRY},
    {"collect-entry", SiteKind::FunctionEntry, 0x00663E70u, 0u, 6u, 6u,
     {0x83,0xEC,0x20,0x57,0x8B,0xF9}, CTR_COLLECT_ENTRY},
    {"channel-dispatch-entry", SiteKind::FunctionEntry, 0x0065FEF0u, 0u, 5u, 5u,
     {0x83,0xEC,0x14,0x53,0x55}, CTR_CHDISPATCH_ENTRY},
    {"channel1-entry", SiteKind::FunctionEntry, 0x0065E810u, 0u, 5u, 5u,
     {0x83,0xEC,0x2C,0x53,0x55}, CTR_CHANNEL1_ENTRY},
    {"per-message-entry", SiteKind::FunctionEntry, 0x00642760u, 0u, 10u, 10u,
     {0x56,0x8B,0xF1,0x83,0xBE,0x48,0x16,0x00,0x00,0x04}, CTR_PERMSG_ENTRY},
    {"alt-send-entry", SiteKind::FunctionEntry, 0x0063E3F0u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x04}, CTR_ALTSEND_ENTRY},
    {"gamespy-send-entry", SiteKind::FunctionEntry, 0x00B2FD50u, 0u, 5u, 5u,
     {0x56,0x8B,0x74,0x24,0x0C}, CTR_GAMESPY_ENTRY},
    {"callback-setup-entry", SiteKind::FunctionEntry, 0x00664CB0u, 0u, 7u, 7u,
     {0x56,0x8B,0xF1,0x80,0x7E,0x7C,0x00}, CTR_CBSETUP_ENTRY},
    {"recv-callback-entry", SiteKind::FunctionEntry, 0x00664C60u, 0u, 5u, 5u,
     {0xA1,0x60,0x81,0xCE,0x00}, CTR_CALLBACK_ENTRY},
    {"packet-dispatch-entry", SiteKind::FunctionEntry, 0x00663680u, 0u, 6u, 6u,
     {0x83,0xEC,0x78,0x53,0x33,0xDB}, CTR_PKT_ENTRY},
    {"batch-processor-entry", SiteKind::FunctionEntry, 0x006635A0u, 0u, 6u, 6u,
     {0x83,0xEC,0x34,0x56,0x8B,0xF1}, CTR_BATCH_ENTRY},
    {"recv-enqueue-entry", SiteKind::FunctionEntry, 0x0065F930u, 0u, 8u, 8u,
     {0x83,0xEC,0x14,0xA1,0x84,0xDE,0xCD,0x00}, CTR_ENQUEUE_ENTRY},
    {"other-channels-entry", SiteKind::FunctionEntry, 0x00660020u, 0u, 5u, 5u,
     {0x83,0xEC,0x60,0x53,0x55}, CTR_OTHERCH_ENTRY},
    {"inbound-update-entry", SiteKind::FunctionEntry, 0x0065F830u, 0u, 6u, 6u,
     {0x56,0x8B,0xF1,0x8B,0x46,0x70}, CTR_INBOUND_ENTRY},
    {"game-dispatch-entry", SiteKind::FunctionEntry, 0x00533CF0u, 0u, 6u, 6u,
     {0x81,0xEC,0x98,0x02,0x00,0x00}, CTR_DISPATCH_ENTRY},
    {"player-fill-entry", SiteKind::FunctionEntry, 0x00876DE0u, 0u, 6u, 6u,
     {0x8B,0x89,0x38,0x12,0x00,0x00}, CTR_PLAYERFILL_ENTRY},
    {"low-connection-entry", SiteKind::FunctionEntry, 0x0065F5A0u, 0u, 5u, 5u,
     {0xA1,0x60,0x81,0xCE,0x00}, CTR_LOW_CONN_ENTRY},
    {"low-data-entry", SiteKind::FunctionEntry, 0x0065B360u, 0u, 5u, 5u,
     {0x83,0xEC,0x7C,0x53,0x55}, CTR_LOW_DATA_ENTRY},
    {"low-state7-entry", SiteKind::FunctionEntry, 0x006426D0u, 0u, 5u, 5u,
     {0xA1,0x60,0x81,0xCE,0x00}, CTR_LOW_STATE7_ENTRY},
    {"low-state6-entry", SiteKind::FunctionEntry, 0x006426F0u, 0u, 5u, 5u,
     {0xA1,0x60,0x81,0xCE,0x00}, CTR_LOW_STATE6_ENTRY},
    {"queue-append-entry", SiteKind::FunctionEntryArgs, 0x0063F1A0u, 0u, 6u, 6u,
     {0x8B,0x44,0x24,0x04,0x85,0xC0}, CTR_APPEND_ENTRY},
    {"queue-chain-entry", SiteKind::FunctionEntryArgs, 0x0063F380u, 0u, 6u, 6u,
     {0x8B,0x44,0x24,0x04,0x85,0xC0}, CTR_CHAIN_ENTRY},
#endif
};
#endif
constexpr unsigned siteCount = sizeof(sites) / sizeof(sites[0]);
#ifndef RA3_LINK_PROBE_SELFTEST
static_assert(siteCount == 34, "regenerate link_probe_spec.h");
#endif
} // namespace linkprobe
