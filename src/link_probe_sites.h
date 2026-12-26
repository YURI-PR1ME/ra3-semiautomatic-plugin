#pragma once
#include "build_profile.h"
#include <cstdint>

// Runtime game globals shared by the linkprobe readers. All code addresses
// and the expected prologues are in link_probe_spec.h.
namespace linkprobe_sites {
using U = std::uint32_t;
constexpr U recorder = ra3build::retail ? 0x00CE2FD0u : 0x00CE8160u;
constexpr U humanQueue = ra3build::retail ? 0x00CE2FBCu : 0x00CE814Cu;
constexpr U aiQueue = ra3build::retail ? 0x00CE2FC0u : 0x00CE8150u;
constexpr U gameLogic = ra3build::gameLogic;
constexpr U queueBlock = ra3build::queueBlock;
constexpr U dispatch = ra3build::dispatch;
} // namespace linkprobe_sites
