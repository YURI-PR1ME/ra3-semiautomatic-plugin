#pragma once
#include "build_profile.h"
#include <cstdint>

// Call sites used by the linkprobe test build. Each site is an E8 call; the
// test build replaces the relative target with a logging trampoline that
// forwards to the unchanged original function.
#if RA3_BUILD_RETAIL
#define LINK_PROBE_COLLECT_PC       0x00625D16
#define LINK_PROBE_COLLECT_TARGET   0x00624F40
#define LINK_PROBE_CHANNEL_PC       0x0062107B
#define LINK_PROBE_CHANNEL_TARGET   0x0061F930
#define LINK_PROBE_SEND_PC          0x0061FA06
#define LINK_PROBE_SEND_TARGET      0x00603920
#define LINK_PROBE_RECV_PACKET_PC   0x00624873
#define LINK_PROBE_RECV_BATCH_PC    0x006246B4
#define LINK_PROBE_RECV_TARGET      0x00620A00
#else
#define LINK_PROBE_COLLECT_PC       0x00664C46
#define LINK_PROBE_COLLECT_TARGET   0x00663E70
#define LINK_PROBE_CHANNEL_PC       0x0065FFAB
#define LINK_PROBE_CHANNEL_TARGET   0x0065E810
#define LINK_PROBE_SEND_PC          0x0065E8E6
#define LINK_PROBE_SEND_TARGET      0x00642760
#define LINK_PROBE_RECV_PACKET_PC   0x006637A3
#define LINK_PROBE_RECV_BATCH_PC    0x006635E4
#define LINK_PROBE_RECV_TARGET      0x0065F930
#endif

namespace linkprobe_sites {
using U = std::uint32_t;
// The recorder singleton is 0xCE8160 in Steam and 0xCE2FD0 in retail. Only
// GameLogic is currently needed at runtime; the others document the path.
constexpr U recorder = ra3build::retail ? 0x00CE2FD0u : 0x00CE8160u;
constexpr U humanQueue = ra3build::retail ? 0x00CE2FBCu : 0x00CE814Cu;
constexpr U aiQueue = ra3build::retail ? 0x00CE2FC0u : 0x00CE8150u;
constexpr U gameLogic = ra3build::gameLogic;

constexpr U collectPc = LINK_PROBE_COLLECT_PC;
constexpr U collectTarget = LINK_PROBE_COLLECT_TARGET;
constexpr U channelPc = LINK_PROBE_CHANNEL_PC;
constexpr U channelTarget = LINK_PROBE_CHANNEL_TARGET;
constexpr U sendPc = LINK_PROBE_SEND_PC;
constexpr U sendTarget = LINK_PROBE_SEND_TARGET;
constexpr U recvPacketPc = LINK_PROBE_RECV_PACKET_PC;
constexpr U recvPacketTarget = LINK_PROBE_RECV_TARGET;
constexpr U recvBatchPc = LINK_PROBE_RECV_BATCH_PC;
constexpr U recvBatchTarget = LINK_PROBE_RECV_TARGET;
} // namespace linkprobe_sites
