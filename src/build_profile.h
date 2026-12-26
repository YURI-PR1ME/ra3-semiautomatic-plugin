#pragma once
#include <cstdint>

// Compile-time build profile. Define RA3_BUILD_RETAIL=1 for the retail 1.12
// executable (TimeDateStamp 0x4A53BB67); the default is the Steam 1.12
// executable (TimeDateStamp 0x50185C01). Function bodies are the same source,
// so every address below is paired by function and in-function offset.
#ifndef RA3_BUILD_RETAIL
#define RA3_BUILD_RETAIL 0
#endif

namespace ra3build {
using U = std::uint32_t;
constexpr bool retail = RA3_BUILD_RETAIL != 0;

constexpr const wchar_t *label = retail ? L"零售 1.12" : L"Steam 1.12";
constexpr const char *tag = retail ? "retail-2009" : "steam-2012";
constexpr U stamp = retail ? 0x4A53BB67u : 0x50185C01u;

// Selection and player identity.
constexpr U selectionGlobal = retail ? 0x00CDB73Cu : 0x00CE08DCu;
constexpr U players = retail ? 0x00CE8C9Cu : 0x00CEDE2Cu;
constexpr U selectionCheck = retail ? 0x00541AFCu : 0x0058311Cu;
constexpr U objectVt = retail ? 0x00C4DB60u : 0x00C54BB0u;
constexpr U objectVtFirst = retail ? 0x006FC130u : 0x0073A540u;

// Team transfer entry and its helper calls.
constexpr U entry = retail ? 0x00838820u : 0x008769C0u;
constexpr U entryExternalCall = retail ? 0x00583AA1u : 0x005C51C1u;
constexpr U helper7EC5A0 = retail ? 0x007AE280u : 0x007EC5A0u;
constexpr U helper916310 = retail ? 0x008D8880u : 0x00916310u;
constexpr U helper90B050 = retail ? 0x008CD630u : 0x0090B050u;

// Match setup.
constexpr U createAI = retail ? 0x00844850u : 0x008828C0u;
constexpr U teamSetup = retail ? 0x00855240u : 0x008931C0u;

// Message dispatch, queues and native helpers.
constexpr U dispatch = retail ? 0x004F23E0u : 0x00533CF0u;
constexpr U playerFill = retail ? 0x00838C40u : 0x00876DE0u;
constexpr U resolve = retail ? 0x008351F0u : 0x00873360u;
constexpr U addObject = retail ? 0x008217C0u : 0x0085F950u;
constexpr U release = retail ? 0x00416830u : 0x00416A00u;
constexpr U makeAiOrder = retail ? 0x00880E90u : 0x008BE470u;
constexpr U addPoint = retail ? 0x00603060u : 0x00641EA0u;
constexpr U addId = retail ? 0x006002C0u : 0x0063F140u;
constexpr U addInt = retail ? 0x00600240u : 0x0063F0C0u;
constexpr U humanQueue = retail ? 0x00CE2FBCu : 0x00CE814Cu;
constexpr U aiQueue = retail ? 0x00CE2FC0u : 0x00CE8150u;
constexpr U gameLogic = retail ? 0x00CD8CE4u : 0x00CDDE84u;
constexpr U queueBlock = retail ? 0x004F85EBu : 0x00539F1Bu;
constexpr U messageTable = retail ? 0x004F5C54u : 0x00537564u;
constexpr U kindTable = retail ? 0x00BDF9E8u : 0x00BDF9E0u;
constexpr U gameLogicSite = retail ? 0x008A0A7Au : 0x008DE0DAu;

// Helpers whose call instructions are part of the dispatch contract.
constexpr U teamHelper = retail ? 0x004D54A0u : 0x00517670u;
constexpr U playerLookup = retail ? 0x00838C60u : 0x00876E00u;
constexpr U teamDataFunc = retail ? 0x0083ECC0u : 0x0087CC30u;
constexpr U teamSelectFunc = retail ? 0x0083BC30u : 0x00879CE0u;
constexpr U aiSelect1 = retail ? 0x00883210u : 0x008C0840u;
constexpr U aiSelect2 = retail ? 0x00896980u : 0x008D3FE0u;
constexpr U resolveHelper = retail ? 0x006FC4C0u : 0x0073A8D0u;
constexpr U addGroupFunc = retail ? 0x00835390u : 0x00873500u;
constexpr U producerCheck = retail ? 0x00717A60u : 0x00755EB0u;
constexpr U makeOrderHelper1 = retail ? 0x00600320u : 0x0063F1A0u;
constexpr U makeOrderHelper2 = retail ? 0x00600190u : 0x0063F010u;
constexpr U argHelper = retail ? 0x006001D0u : 0x0063F050u;
constexpr U producerArgHelper = retail ? 0x006001A0u : 0x0063F020u;
constexpr U call86B280 = retail ? 0x0082D110u : 0x0086B280u;
constexpr U commandFunc = retail ? 0x008C5850u : 0x009031D0u;
constexpr U prodCall1 = retail ? 0x008CA440u : 0x00907DC0u;
constexpr U prodCall2 = retail ? 0x008C0AB0u : 0x008FE310u;
constexpr U prodCall3 = retail ? 0x008D7390u : 0x00914E20u;

// Four-byte windows that contain a build-specific data address.
constexpr U releaseHead = retail ? 0xCD7598A1u : 0xCD7518A1u;
constexpr U teamDataCheck1 = retail ? 0x00BC71E8u : 0x00BC71D4u;
constexpr U teamDataCheck2 = retail ? 0x00BC71ECu : 0x00BC71D8u;

// Test-only anchors for the stock renderer and revision data checks.
constexpr U fogFunc = retail ? 0x00542DF0u : 0x00584410u;
constexpr U fogDecideFunc = retail ? 0x0083EED0u : 0x0087CE40u;
constexpr U fogCallTarget = retail ? 0x006FBA90u : 0x00739EA0u;
constexpr U revisionFunc = retail ? 0x007A8B70u : 0x00742EF0u;
constexpr U fogDataSlot = retail ? 0x00C5A0ECu : 0x00C61074u;
constexpr U displayFunc = retail ? 0x007CD840u : 0x0080BB60u;

// Unit-production completion notification inside the production update:
// call site and its original target (a tiny function taking producer and
// new unit). The bytes around both sites are identical in the two builds.
constexpr U bornCall = retail ? 0x007BB3ABu : 0x007F96FBu;
constexpr U bornTarget = retail ? 0x00771F40u : 0x007B0420u;
constexpr U bornContext = 0xCD8B5256u; // push esi; push edx; mov ecx, ebp
constexpr U bornHead0 = 0x0424448Bu;   // mov eax, [esp+4]
constexpr U bornHead1 = 0x0380808Bu;   // mov eax, [eax+0x380]

// Online alpha-1 hooks and command injection. The UI command queue is the
// same queue the native save-team action writes before the game copies
// commands into humanQueue. The per-frame recorder tick runs before that
// frame's humanQueue collection.
constexpr U uiQueue = retail ? 0x00CE2FB8u : 0x00CE8148u;
constexpr U makeUiOrder = retail ? 0x0060C4A0u : 0x0064B300u;
constexpr U tickEntry = retail ? 0x00625CE0u : 0x00664C10u;

// CreateAI uses this global map to resolve a player's team before it
// allocates an AIPlayerManager. Observer/commentator player slots can have
// a human-looking Player without a map entry; calling CreateAI on them sets
// Player+0x8C but leaves Player+0x90 empty. Preflight with the same lookup
// so those slots are skipped before any mutation.
constexpr U aiManagerMap = retail ? 0x00CE98F0u : 0x00CEEA80u;
constexpr U aiManagerLookup = retail ? 0x00890BB0u : 0x008CE1B0u;
} // namespace ra3build
