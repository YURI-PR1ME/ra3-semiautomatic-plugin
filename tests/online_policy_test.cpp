#include "online_world.h"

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
