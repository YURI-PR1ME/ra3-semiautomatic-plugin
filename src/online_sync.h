#pragma once
#include "control.h"
#include "online_policy.h"

// A game-thread-only exchange over the existing ordered UI event transport.
// Never seed the received table from the launcher. Even the local offer and
// confirmation must come back through the same dispatch as every other slot.
namespace online {
constexpr U groupSettings = 84;
static_assert(groupSettings > groupPause && groupSettings <= orders::maxTeam);
struct ConfigExchange {
    static constexpr U limit=20, commitFrame=30;
    static constexpr U offerTag=0x62000000u, confirmTag=0x63000000u;
    static constexpr U validSlots=(1u<<limit)-4;
    struct Message {
        U data[4]{}, count=0;
        bool same(const Message& m) const {
            if (count!=m.count || count>4) return false;
            for (U i=0;i<count;++i) if (data[i]!=m.data[i]) return false;
            return true;
        }
    };
    enum class Decision { Waiting, Commit, Abort, Closed };
    U targets=0, local=0, received=0, confirmed=0;
    OnlineSettings own{}, table[limit]{};
    bool waiting=false;
    const char *failure=nullptr;

    static bool tagged(U value) {
        const U tag=value & 0xff000000u;
        return tag==offerTag || tag==confirmTag;
    }
    static U bits(OnlineSettings p) {
        return U(p.enabled)*8u + U(p.mode)*4u + U(p.difficulty);
    }
    static OnlineSettings unpack(U n) {
        return {LONG((n>>3)&1),LONG((n>>2)&1),LONG(n&3)};
    }
    bool member(U slot) const {
        return slot>=2 && slot<limit && (targets & (1u<<slot));
    }
    bool start(U mask,U me,OnlineSettings p) {
        *this=ConfigExchange{};
        targets=mask; local=me; own=p;
        waiting=member(me) && !(mask & ~validSlots) && p.valid();
        return waiting;
    }
    void fail(const char* reason) {
        if (waiting && !failure) failure=reason;
    }
    Message offer() const {
        return {{offerTag | (targets<<4) | bits(own)},1};
    }
    // Exact echo of the roster and one nibble per participant in ascending
    // slot order. No host, addresses, wall time, shared sequence or digest.
    Message confirmation() const {
        Message out{{confirmTag | targets},1};
        U n=0;
        for (U i=2;i<limit;++i) if (member(i)) {
            if (n%6==0) {
                const U j=out.count++;
                out.data[j]=(0x64u+j)<<24;
            }
            out.data[out.count-1]|=bits(table[i])<<(4*(n%6));
            ++n;
        }
        return out;
    }
    Message outgoing(U frame) const {
        if (!waiting || failure) return {};
        // Repeat each phase once, including when a sender saw its own echo.
        if (frame==1 || frame==9) return offer();
        if ((frame==14 || frame==21) && received==targets) return confirmation();
        return {};
    }
    void accept(U frame,U sender,const Message& m) {
        if (!waiting || failure || !frame || frame>=commitFrame) return;
        if (!member(sender)) { fail("roster"); return; }
        const U flag=1u<<sender;
        if (m.count==1 && (m.data[0]&~15u)==(offerTag | (targets<<4))) {
            const auto p=unpack(m.data[0]);
            if ((sender==local && bits(p)!=bits(own)) ||
                ((received & flag) && bits(p)!=bits(table[sender]))) {
                fail("conflicting-offer"); return;
            }
            table[sender]=p;
            received|=flag;
        } else if (m.count>=2 && m.data[0]==(confirmTag | targets)) {
            // A peer that hasn't seen this complete table must never commit.
            if (frame<14 || received!=targets || !m.same(confirmation())) {
                fail("different-table"); return;
            }
            confirmed|=flag;
        } else fail("wrong-roster-or-format");
    }
    Decision tick(U frame) {
        if (!waiting) return Decision::Closed;
        if (frame<commitFrame) return Decision::Waiting;
        if (frame!=commitFrame) fail("missed-frame");
        if (received!=targets) fail("missing-offer");
        if (confirmed!=targets) fail("missing-confirmation");
        waiting=false;
        return failure ? Decision::Abort : Decision::Commit;
    }
};
} // namespace online
