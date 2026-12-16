#pragma once
#include "handoff.h"

// Only the local skirmish AI gets a private set. The player's current group,
// UI, shortcuts and all remote players stay entirely under engine control.
namespace orders {
using sel::U;
constexpr U create=0x1f5, destroy=0x1f8, removeIds=0x1f9;
constexpr U saveTeam=0x1fa, selectTeam=0x1fb, addTeam=0x1fc, removeTeam=0x1fd;
constexpr U selectAll=0x22a;
constexpr U maxTeam=0x54, teamBase=0x248, teamStride=0x30;
constexpr U groupOffset=0x1238;
static_assert(teamBase+(maxTeam+1)*teamStride==groupOffset);

struct Header { U queue, kind, index, count, capacity, args; }; // message + 8
struct Arg { U type, value, y, z; };
static_assert(sizeof(Arg)==16 && sizeof(Header)==24);
enum class Result { Forward, Consumed, Invalid };

constexpr U queueUnit=0x205, queueStructure=0x207, placeStructure=0x209;
constexpr U cancelUnit=0x206, cancelStructure=0x208, sell=0x20a;
inline bool productionOrder(U kind) {
    return kind==queueUnit || kind==queueStructure || kind==placeStructure;
}
struct Production { U producer=0, product=0; };

// The native queue and placement handlers resolve arg 0 as the producer ID.
// The selection preceding one of these messages may refer to unrelated units.
template<class Read>
bool productionArgs(const Header &h,Read read,Production &out) {
    out={};
    if (!productionOrder(h.kind) || !sel::valid(h.args) ||
        h.count<3 || h.count>255 || h.count>h.capacity ||
        h.args>0xffffffffu-h.count*sizeof(Arg)) return false;
    Arg args[255];
    if (!read(h.args,args,h.count*sizeof(Arg)) || args[0].type!=4 ||
        !args[0].value || args[0].value==0xffffffffu || args[1].type!=0) return false;
    if (h.kind==queueUnit) {
        if (h.count!=4 || args[2].type!=2 || args[3].type!=0) return false;
    } else {
        if (args[2].type!=0) return false;
        if (h.kind==queueStructure) {
            if (h.count!=3) return false;
        } else {
            // Number of sites followed by (position, rotation) pairs.
            const U sites=args[2].value;
            if (sites>126 || h.count!=3+2*sites) return false;
            for (U i=3;i<h.count;i+=2)
                if (args[i].type!=7 || args[i+1].type!=1) return false;
        }
    }
    out={args[0].value,args[1].value};
    return true;
}

struct Ids {
    U size=0;
    U data[sel::limit]{};
    bool contains(U id) const {
        for (U i=0;i<size;++i) if (data[i]==id) return true;
        return false;
    }
    bool add(U id) {
        if (!id || id==0xffffffffu) return false;
        if (contains(id)) return true;
        if (size==sel::limit) return false;
        data[size++]=id;
        return true;
    }
    void erase(U id) {
        for (U i=0;i<size;++i) if (data[i]==id) {
            --size;
            std::memmove(data+i,data+i+1,(size-i)*sizeof(U));
            return;
        }
    }
};

inline bool writesSelection(U kind) {
    return (kind>=create && kind<=removeIds) || kind==selectTeam ||
           kind==addTeam || kind==selectAll;
}
// Only commands that consume the dispatcher's filtered unit group. Production,
// placement, sale, powers, team writes and unknown/direct commands default off.
inline bool unitOrder(U kind) {
    switch (kind) {
        case 0x20d: case 0x20e: case 0x210: case 0x211:
        case 0x214: case 0x215: case 0x216: case 0x21a: case 0x21b:
        case 0x21c: case 0x22c: case 0x236: case 0x238: case 0x239: case 0x23a:
            return true;
        default: return false;
    }
}
inline bool traceOrder(U k) {
    return (k>=0x20d && k<=0x21c) || k==0x22c || k==0x236 ||
           (k>=0x238 && k<=0x23a) || (k>=0x1fe && k<=0x201);
}

// Called under the same player team lock as the native SELECT_TEAM.
// Only copy IDs. Never use the engine's cached Object* vector after unlocking.
template<class Read>
bool teamIds(Read read,U player,U slot,Ids &out) {
    if (!sel::valid(player) || slot>maxTeam) return false;
    U range[3]{};
    if (!read(player+teamBase+slot*teamStride+8,range,sizeof range)) return false;
    U first=range[0], last=range[1], end=range[2];
    if (first==last) return true;
    if (!sel::valid(first) || !sel::valid(last) || last<first || last>end ||
        (last-first)/4>sel::limit) return false;
    U ids[sel::limit];
    if (!read(first,ids,last-first)) return false;
    for (U i=0;i<(last-first)/4;++i) if (!out.add(ids[i])) return false;
    return true;
}

struct Selection {
    Ids ids{};
    bool valid=true;
    void clear() { ids.size=0; valid=true; }
    Result invalidate() { ids.size=0; valid=false; return Result::Invalid; }

    // The current AI emits both CREATE_SELECTED_GROUP and SELECT_TEAM. Do not
    // turn a failed replacement into an order against the previous selection.
    template<class Read,class Team>
    Result accept(const Header &h,Read read,Team team) {
        if (!writesSelection(h.kind)) return Result::Forward;
        if (h.kind==destroy) { clear(); return Result::Consumed; }
        if (h.kind==selectAll || h.count>h.capacity || h.count>255 ||
            !h.count || !sel::valid(h.args)) return invalidate();
        Arg args[255];
        if (!read(h.args,args,h.count*sizeof(Arg))) return invalidate();
        if (h.kind==selectTeam || h.kind==addTeam) {
            if (h.count!=1 || args[0].type!=0 || args[0].value>maxTeam)
                return invalidate();
            if (h.kind==selectTeam) clear();
            if (!valid || !team(args[0].value,ids)) return invalidate();
            return Result::Consumed;
        }
        U start=0;
        if (h.kind!=removeIds) {
            if (h.count<2 || args[0].type!=2 || args[1].type!=2)
                return invalidate();
            if (args[0].value & 255) clear(); // native bool is one byte
            start=2;
        }
        if (!valid) return invalidate();
        for (U i=start;i<h.count;++i) {
            if (args[i].type!=4) return invalidate();
            if (h.kind==removeIds) ids.erase(args[i].value);
            else if (!ids.add(args[i].value)) return invalidate();
        }
        return Result::Consumed;
    }
};

// Being in the original team alone does not establish a manual handoff.
// Buildings and production commands must continue to work.
inline bool recipient(const Ids &ids,const handoff::Control &manual,U player,
                      U object,U id,U owner) {
    if (!object || owner!=player || !ids.contains(id)) return false;
    return !manual.has({id,object});
}
} // namespace orders
