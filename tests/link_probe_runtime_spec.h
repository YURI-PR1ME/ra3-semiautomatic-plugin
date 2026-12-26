#pragma once
// Synthetic sites used only by link_probe_runtime_test. The test maps one
// RWX page at 0x20000000 and writes the matching functions there.
inline constexpr SiteSpec sites[] = {
    {"selftest-entry", SiteKind::FunctionEntry, 0x20000100u, 0u, 7u, 7u,
     {0x8B,0x44,0x24,0x04,0x83,0xC0,0x01}, CTR_LOW_STATE7_ENTRY},
    {"selftest-args", SiteKind::FunctionEntryArgs, 0x20000200u, 0u, 6u, 6u,
     {0x89,0x0D,0x00,0x04,0x00,0x20}, CTR_APPEND_ENTRY},
    {"selftest-call", SiteKind::CallFixed, 0x20000300u, 0x20000380u, 0u, 5u,
     {0xE8,0x7B,0x00,0x00,0x00}, CTR_COLLECT_CALL},
    {"selftest-chain", SiteKind::FunctionEntry, 0x20000500u, 0u, 6u, 6u,
     {0xB8,0x07,0x00,0x00,0x00,0xC3}, CTR_LOW_STATE6_ENTRY},
    {"selftest-dispatch", SiteKind::FunctionEntry, 0x20000800u, 0u, 6u, 6u,
     {0x89,0x0D,0x00,0x04,0x00,0x20}, CTR_DISPATCH_ENTRY},
    {"selftest-route", SiteKind::CallDynamic, 0x20000900u, 0u, 0u, 1u,
     {0xE8}, CTR_PLAYER_ROUTE},
#ifdef RA3_LINK_TIMING
    {"selftest-list", SiteKind::FunctionEntryArgs, 0x20000f00u, 0u, 6u, 6u,
     {0x89,0x0D,0x00,0x04,0x00,0x20}, CTR_CHAIN_ENTRY},
#endif
};
