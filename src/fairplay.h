#pragma once
#include "handoff.h"

// Match-entry anti-cheat guard. The plugin must not join a match when another
// active human player is on a different faction template. This is deliberately
// a pure policy reader so the decision can be tested without the game.
namespace fairplay {
using handoff::U;
using handoff::word;

constexpr U slots = 20;
constexpr U listLocal = 0x28;
constexpr U listPlayers = 0x30;
constexpr U playerIndex = 0x20;
constexpr U playerTemplate = 0x10;
constexpr U playerType = 0x2C;
constexpr U playerAi = 0x8C;
// Slots 0 and 1 are the engine's neutral/civilian players. RA3 gives human
// players indices starting at 2 (the local player is index 2 in the test logs).
constexpr U firstHumanSlot = 2;

struct Human {
    U index = 0;
    U object = 0;
    U templateObject = 0;
};
struct Report {
    bool checked = false;
    bool blocked = false;
    U localTemplate = 0;
    U localIndex = 0;
    U humanCount = 0;
    U unknownCount = 0;
    U offenderIndex = 0;
    U offenderTemplate = 0;
    Human humans[slots]{};
};

// Reads the live PlayerList. "type" at Player+0x2C is the engine's human/AI
// selector (0 for humans; Player::createAI writes its AI type there). A
// non-null AIPlayer at +0x8C is also excluded. Faction identity is the
// PlayerTemplate pointer at Player+0x10; team and colour are never consulted.
template<class Read>
Report inspect(Read read, U list, U local) {
    Report result{};
    if (!list || !local || !sel::valid(list) || !sel::valid(local)) return result;
    U localTemplate = 0;
    if (!word(read, local + playerTemplate, localTemplate) || !localTemplate)
        return result;
    U localIndex = 0;
    word(read, local + playerIndex, localIndex);
    result.localTemplate = localTemplate;
    result.localIndex = localIndex;

    U seen = 0;
    for (U slot = 0; slot < slots; ++slot) {
        U object = 0;
        if (!word(read, list + listPlayers + 4 * slot, object) ||
            !sel::valid(object) || object == local) continue;
        U index = 0, type = 0, ai = 0, templ = 0;
        if (!word(read, object + playerIndex, index) ||
            index < firstHumanSlot || index >= slots) continue;
        if (index == localIndex && localIndex >= firstHumanSlot) continue;
        if (!word(read, object + playerType, type) || type != 0) continue;
        if (!word(read, object + playerAi, ai) || ai != 0) continue;
        const U bit = 1u << index;
        if (seen & bit) continue;
        if (!word(read, object + playerTemplate, templ)) continue;
        seen |= bit;
        Human &human = result.humans[result.humanCount++];
        human = {index, object, templ};
        if (!templ) {
            ++result.unknownCount;
            continue;
        }
        if (templ != localTemplate && !result.blocked) {
            result.blocked = true;
            result.offenderIndex = index;
            result.offenderTemplate = templ;
        }
    }
    result.checked = true;
    return result;
}
} // namespace fairplay
