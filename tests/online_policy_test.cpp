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

int main() {
    OnlineWorld w;
    auto read = [&](U at, void* out, size_t n) { return w.read(at, out, n); };
    const online::Match ma{1, 2, w.a, w.aiA, w.mgrA};
    const online::Match mb{1, 3, w.b, w.aiB, w.mgrB};
    assert(online::current(read, ma));
    assert(online::current(read, mb));
    auto bad = ma;
    bad.index = 3;
    assert(!online::current(read, bad));
    bad = ma;
    bad.ai = 0;
    assert(!online::current(read, bad));

    for (U g = 0; g < 100; ++g) {
        const bool expected = g >= online::groupReserve && g <= online::groupPause;
        assert(online::eventGroup(g) == expected);
    }

    handoff::Teams ta{}, tb{};
    assert(online::teams(read, ma, ta));
    assert(online::teams(read, mb, tb));
    assert(ta.manual == w.manualA && ta.automatic == w.autoA);
    assert(tb.manual == w.manualB && tb.automatic == w.autoB);

    const U unitObject = 0x100000;
    sel::Item u = w.unit(1001, unitObject, w.a, w.autoA);
    handoff::Control control{};
    U transfers = 0;
    auto invoke = [&](U player, U object, bool give, U id, U before, U target) {
        (void)player; (void)id; (void)before; (void)target;
        w.put(object + 0x414, give ? w.autoA : w.manualA);
        ++transfers;
    };

    auto box = boxOf(&u, 1, w.a);
    auto result = online::apply(read, ma, box, handoff::Action::Take, control, invoke);
    assert(result.changed == 1 && !result.failed && !result.expired);
    assert(transfers == 1);
    assert(control.count == 1);
    assert(w.get(unitObject + 0x414) == w.manualA);

    // A new selection snapshot reflects the new manual team.
    u.team = w.manualA;
    box = boxOf(&u, 1, w.a);
    result = online::apply(read, ma, box, handoff::Action::Give, control, invoke);
    assert(result.changed == 1 && !result.failed && !result.expired);
    assert(transfers == 2);
    assert(control.count == 0);
    assert(w.get(unitObject + 0x414) == w.autoA);

    // Reserve the remote slot's unit; its own AI teams are used.
    const U remoteObject = 0x300000;
    sel::Item remote = w.unit(2001, remoteObject, w.b, w.autoB);
    handoff::Control remoteControl{};
    U remoteTransfers = 0;
    auto remoteInvoke = [&](U player, U object, bool give, U id, U before, U target) {
        (void)player; (void)id; (void)before; (void)target;
        w.put(object + 0x414, give ? w.autoB : w.manualB);
        ++remoteTransfers;
    };
    auto remoteBox = boxOf(&remote, 1, w.b);
    result = online::apply(read, mb, remoteBox, handoff::Action::Take, remoteControl, remoteInvoke);
    assert(result.changed == 1 && remoteTransfers == 1 && remoteControl.count == 1);
    assert(control.count == 0);
    assert(w.get(remoteObject + 0x414) == w.manualB);

    // Production inheritance: a building in the list adds the new unit and
    // requests a deferred transfer to the manual team.
    const U buildingObject = 0x200000;
    sel::Item bld = w.building(3001, buildingObject, w.a, w.autoA);
    box = boxOf(&bld, 1, w.a);
    result = online::apply(read, ma, box, handoff::Action::Take, control, invoke);
    assert(result.changed == 1 && control.count == 1);
    const U newUnitObject = 0x280000;
    sel::Item created = w.unit(1002, newUnitObject, w.a, w.autoA);
    const online::Born born = online::inherit(read, ma, buildingObject, newUnitObject, control);
    assert(born.assigned && born.needTransfer);
    assert(born.unit.id == created.id && born.producer == 3001);
    assert(control.count == 2);

    // Slot selection comes from each slot's own producer list and the unit's
    // owner, not from a call-site player argument. Put the unrelated slot
    // first to ensure the scan continues to the owner.
    struct PolicySlot {
        bool active = false;
        online::Match match{};
        handoff::Control control{};
    };
    PolicySlot policySlots[2]{};
    policySlots[0].active = true;
    policySlots[0].match = mb;
    policySlots[0].control = remoteControl;
    policySlots[1].active = true;
    policySlots[1].match = ma;
    policySlots[1].control = control;
    sel::Item secondUnit = w.unit(1004, 0x290000, w.a, w.autoA);
    online::Born multiple{};
    const U ownerSlot = online::inheritFirst(read, policySlots, 2,
                                              buildingObject, secondUnit.object,
                                              multiple);
    assert(ownerSlot == ma.index && multiple.assigned);
    assert(multiple.unit.id == secondUnit.id && multiple.producer == 3001);
    assert(policySlots[0].control.count == remoteControl.count);
    assert(policySlots[1].control.count == control.count + 1);

    // X+S-style box from the whole list: the building is forgotten. The
    // just-born unit is still in the automatic team, so pruning removes it
    // from the list without a native team transfer.
    handoff::Box all{};
    assert(online::boxFromList(read, ma, control, all) == 2);
    transfers = 0;
    result = online::apply(read, ma, all, handoff::Action::Give, control, invoke);
    assert(result.changed == 1 && transfers == 0 && control.count == 0);
    assert(w.get(newUnitObject + 0x414) == w.autoA);

    // A normal manual unit is returned through the native transfer path for
    // an X+S-style command.
    sel::Item manualUnit = w.unit(1003, 0x380000, w.a, w.autoA);
    box = boxOf(&manualUnit, 1, w.a);
    result = online::apply(read, ma, box, handoff::Action::Take, control, invoke);
    assert(result.changed == 1 && control.count == 1);
    handoff::Box normal{};
    assert(online::boxFromList(read, ma, control, normal) == 1);
    transfers = 0;
    result = online::apply(read, ma, normal, handoff::Action::Give, control, invoke);
    assert(result.changed == 1 && transfers == 1 && control.count == 0);
    assert(w.get(0x380000 + 0x414) == w.autoA);

    // The second slot's list was not affected by the first slot's actions.
    assert(remoteControl.count == 1);
    std::printf("online policy test: ok\n");
    return 0;
}
