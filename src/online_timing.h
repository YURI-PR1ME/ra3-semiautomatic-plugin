#pragma once
#include "control.h"
#include "online_preset.h"
#include <cstddef>
#include <cwchar>
#include <cstring>

namespace timing {
// 32-bit Player prefix supplied by the game developer. A present field alone
// does not establish a usable name.
struct PlayerPrefix {
    unsigned header[4], definitionHolder, playerName, scriptName, unknown;
    unsigned playerIndex, playerTemplateTypeId;
};
static_assert(offsetof(PlayerPrefix,playerName)==0x14 &&
              offsetof(PlayerPrefix,playerIndex)==0x20 &&
              offsetof(PlayerPrefix,playerTemplateTypeId)==0x24);

// Optional local comparison only. Two exact ASCII aliases, no truncation.
// Never return arbitrary game text, and never use this result for control.
struct NameMatch { const char* label; int prefix; };
struct Names {
    wchar_t text[2][33]{};
    bool active=false;
    bool parse(const char* data,size_t length) {
        *this={};
        size_t pos=0;
        for (int row=0;row<2;++row) {
            size_t n=0;
            while (pos<length && data[pos]!='\n' && data[pos]!='\r') {
                unsigned char c=data[pos++];
                if (n>=32 || c<33 || c>126) return false;
                text[row][n++]=wchar_t(c);
            }
            if (!n) return false;
            if (pos<length && data[pos]=='\r') ++pos;
            if (pos<length && data[pos]=='\n') ++pos;
        }
        return active=pos==length && std::wcscmp(text[0],text[1])!=0;
    }
    template<class Read>
    NameMatch identify(Read read,unsigned field) const {
        static_assert(sizeof(wchar_t)==2);
        if (!active) return {"off",-1};
        if (!sel::valid(field)) return {"unavailable",-1};
        NameMatch found{"none",-1};
        // Test only direct UTF-16 or one of three small string headers.
        // Match the final NUL too, including when one alias prefixes another.
        for (unsigned header : {0u,2u,4u,8u}) {
            for (int row=0;row<2;++row) {
                wchar_t value[33]{};
                const size_t bytes=(std::wcslen(text[row])+1)*sizeof(wchar_t);
                if (!read(field+header,value,bytes) || std::memcmp(value,text[row],bytes)) continue;
                if (found.prefix>=0) return {"ambiguous",-1};
                found={row?"B":"A",int(header)};
            }
        }
        return found;
    }
};

struct Observation {
    unsigned name=0, index=0;
    bool nameRead=false, indexRead=false;
    const char* automatic="unreadable";
};
template<class Read>
Observation observe(Read read,unsigned player) {
    Observation o{};
    if (!sel::valid(player)) return o;
    o.indexRead=handoff::word(read,player+offsetof(PlayerPrefix,playerIndex),o.index);
    o.nameRead=handoff::word(read,player+offsetof(PlayerPrefix,playerName),o.name);
    unsigned automatic=0;
    if (handoff::word(read,player+0xac,automatic))
        o.automatic=!automatic?"absent":!sel::valid(automatic)?"invalid":
            handoff::ownedTeam(read,automatic,player)?"owned":"unconfirmed";
    return o;
}

// Plan value 0 is a lifecycle stage. It must never mean a logic tick at frame 0.
constexpr LONG baseline=0, last=60, advance=0x100;
constexpr LONG target(LONG plan) { return plan & ~advance; }
constexpr bool valid(LONG plan) { return target(plan)>=baseline && target(plan)<=last; }
constexpr LONG following(LONG plan) {
    return (plan & advance) && target(plan)<last ? plan+1 : plan;
}
inline void describe(LONG value, wchar_t (&out)[32]) {
    if (value<0) std::swprintf(out,32,L"尚未测试");
    else if (value==baseline) std::swprintf(out,32,L"建队前");
    else std::swprintf(out,32,L"第 %ld 帧",value);
}
inline bool choose(CtrlBlock* block, DWORD pid,LONG plan) {
    if (!block || block->magic!=CTRL_MAGIC || block->version!=STATUS_VERSION ||
        !pid || block->process!=LONG(pid) || block->installed!=1 || !valid(plan)) return false;
    InterlockedExchange(&block->timingPlan,plan);
    return true;
}
// A single atomic preference for the NEXT eligible game, even when the
// launcher was closed. The selected phase for THIS game never changes.
inline LONG latch(CtrlBlock& block) {
    LONG plan;
    do {
        plan=block.timingPlan;
        if (!valid(plan)) return -1;
    } while (InterlockedCompareExchange(&block.timingPlan,following(plan),plan)!=plan);
    InterlockedExchange(&block.timingCurrent,target(plan));
    return plan;
}

enum class Step { None, Create, Missed };
struct Schedule {
    unsigned goal=0;
    bool pending=false;
    Step arm(unsigned selected) {
        goal=selected;
        pending=goal!=baseline;
        return pending ? Step::None : Step::Create;
    }
    Step tick(unsigned frame) {
        if (!pending || frame<goal) return Step::None;
        pending=false; // consume before entering CreateAI
        return frame==goal ? Step::Create : Step::Missed;
    }
    // Give all delayed runs the same observation interval as the baseline.
    bool sample(unsigned frame) const {
        if (frame<goal) return false;
        const unsigned age=frame-goal;
        return age<=1 || age==30 || age==300 || frame==30 || frame%300==0;
    }
};
} // namespace timing
