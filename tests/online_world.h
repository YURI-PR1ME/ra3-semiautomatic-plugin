#pragma once
#include "../src/online_policy.h"
#include <cassert>
#include <cstdio>
#include <map>

using U = sel::U;

// A two-human-slot model. The local-player shortcut at PlayerList+0x28 is
// deliberately left empty: online slots must validate their own list entry.
struct OnlineWorld {
    std::map<U, unsigned char> mem;
    U list = 0x10000;
    U a = 0x20000, b = 0x22000;
    U aiA = 0x30000, aiB = 0x32000;
    U mgrA = 0x40000, mgrB = 0x42000;
    U manualA = 0x50000, manualB = 0x52000;
    U autoA = 0x60000, autoB = 0x62000;
    U protoA = 0x70000, protoB = 0x72000;
    U unitType = 0x80000, buildingType = 0x82000;

    void put(U at, U value) {
        for (U i = 0; i < 4; ++i)
            mem[at + i] = static_cast<unsigned char>(value >> (8 * i));
    }
    bool read(U at, void* out, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const auto it = mem.find(at + U(i));
            if (it == mem.end()) return false;
            static_cast<unsigned char*>(out)[i] = it->second;
        }
        return true;
    }
    U get(U at) const {
        U value = 0;
        for (U i = 0; i < 4; ++i) {
            const auto it = mem.find(at + i);
            if (it == mem.end()) return 0xffffffffu;
            value |= U(it->second) << (8 * i);
        }
        return value;
    }
    void team(U team, U proto, U owner) {
        put(team + 4, proto);
        put(proto + 8, owner);
    }
    OnlineWorld() {
        put(sel::players, list);
        put(list + 0x28, 0);
        put(list + 0x30 + 4 * 2, a);
        put(list + 0x30 + 4 * 3, b);
        put(a + 0x20, 2);
        put(b + 0x20, 3);
        put(a + 0x8c, aiA);
        put(a + 0x90, mgrA);
        put(b + 0x8c, aiB);
        put(b + 0x90, mgrB);
        put(a + 0xac, autoA);
        put(b + 0xac, autoB);
        put(aiA + 0x10, manualA);
        put(aiB + 0x10, manualB);
        team(manualA, protoA, a);
        team(autoA, protoA, a);
        team(manualB, protoB, b);
        team(autoB, protoB, b);
        put(unitType + 0xc0, 1u << 10); // infantry
        put(buildingType + 0xc0, 1u << 9); // structure
        put(buildingType + 0xd8, 1u << 15); // yard
    }

    sel::Item unit(U id, U object, U owner, U teamId) {
        U type = unitType, drawable = object + 0x1000;
        put(object, handoff::objectVt);
        put(object + 4, type);
        put(object + 0xcc, 0);
        put(object + 0xdc, id);
        put(object + 0xf4, drawable);
        put(object + 0x374, object + 0x200);
        put(object + 0x414, teamId);
        put(object + 0x418, owner);
        put(drawable + 0x138, object);
        put(drawable + 0x13c, 0x4000);
        sel::Item item{};
        item.drawable = drawable;
        item.object = object;
        item.id = id;
        item.team = teamId;
        item.owner = owner;
        item.vtable = handoff::objectVt;
        item.back = drawable;
        item.marked = 1;
        return item;
    }

    sel::Item building(U id, U object, U owner, U teamId) {
        U type = buildingType, drawable = object + 0x1000;
        put(object, handoff::objectVt);
        put(object + 4, type);
        put(object + 0xcc, 0);
        put(object + 0xdc, id);
        put(object + 0xf4, drawable);
        put(object + 0x310, 1);
        put(object + 0x3c0, 1);
        put(object + 0x414, teamId);
        put(object + 0x418, owner);
        put(drawable + 0x138, object);
        put(drawable + 0x13c, 0x4000);
        sel::Item item{};
        item.drawable = drawable;
        item.object = object;
        item.id = id;
        item.team = teamId;
        item.owner = owner;
        item.vtable = handoff::objectVt;
        item.back = drawable;
        item.marked = 1;
        return item;
    }
};

static handoff::Box boxOf(const sel::Item* rows, U count, U player) {
    handoff::Box box{};
    box.local = player;
    box.count = count;
    for (U i = 0; i < count; ++i) box.rows[i] = rows[i];
    return box;
}
