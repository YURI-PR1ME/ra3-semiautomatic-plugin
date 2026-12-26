#pragma once
#include "link_probe_input.h"
#include "selection.h"

namespace probeinput {
// Only numeric IDs of the current selection live in the panel thread.
// No addresses, IDs, coordinates or keyboard states go into the tap log.
struct Group {
    bool known=false;
    U count=0;
    U ids[sel::limit]{};
    static Group capture(sel::State state,const sel::Snapshot& s) {
        Group g;
        if (state!=sel::ready || s.count>sel::limit || !s.local) return g;
        g.known=true;
        if (s.owned!=s.count || s.objects!=s.count) return g;
        g.count=s.count;
        for (U i=0;i<g.count;++i) g.ids[i]=s.rows[i].id;
        return g;
    }
    bool same(const Group &b) const {
        return known && b.known && count==b.count &&
               !std::memcmp(ids,b.ids,count*sizeof(U));
    }
};
enum class Choice { Stable, Changed, Empty, Unknown, Rapid };
inline const char* label(Choice c) {
    switch(c) {
        case Choice::Stable: return "stable";
        case Choice::Changed: return "changed";
        case Choice::Empty: return "empty";
        case Choice::Rapid: return "rapid";
        default: return "unknown";
    }
}

// Enter a click with the last *idle* selection. Checking only at button
// down can mistake an immediate unit selection for a destination click.
struct Classic {
    U round=0, sampledAt=0, lastClick=0, pending=0, releasedAt=0;
    U stable=0, excluded=0, uncertain=0;
    Group idle{}, before{};
    bool idleValid=false, pressing=false, hasClick=false;
    Choice provisional=Choice::Unknown;
    static constexpr U settleMs=150, idleMs=120, spacingMs=3000;
    bool ready(U now) const {
        return idleValid && idle.known && idle.count && !pressing && !pending &&
               (!hasClick || now-lastClick>=spacingMs);
    }
    Choice classify(const Group& after) const {
        if (!before.known || !after.known) return Choice::Unknown;
        if (!before.same(after)) return Choice::Changed;
        return before.count ? Choice::Stable : Choice::Empty;
    }
    template<class Read, class Emit>
    void observe(const Sampler& s,Result result,Stamp now,Read read,Emit emit) {
        if (round!=s.round) { *this=Classic{}; round=s.round; }
        bool have=false;
        auto refresh=[&](){
            if (!have) { idle=read(); sampledAt=now.ms; have=idleValid=true; }
        };
        if (pending && (!s.primed || s.held || now.ms-releasedAt>=settleMs)) {
            Choice c=provisional;
            if (!s.primed) c=Choice::Unknown;
            else if (s.held) c=Choice::Rapid;
            else {
                refresh();
                if (c==Choice::Stable || c==Choice::Empty) c=classify(idle);
            }
            if (c==Choice::Stable) ++stable;
            else if (c==Choice::Changed || c==Choice::Empty) ++excluded;
            else ++uncertain;
            emit(pending,c);
            pending=0;
        }
        if (!s.primed) {
            pressing=idleValid=false;
            before=Group{}; idle=Group{};
            return;
        }
        if (s.held) {
            if (!pressing) {
                before=idleValid && now.ms-sampledAt<=idleMs+maxGapMs ? idle : Group{};
                pressing=hasClick=true;
                lastClick=now.ms;
            }
            return;
        }
        pressing=false;
        if (result==Result::Complete) {
            refresh();
            provisional=classify(idle);
            pending=s.accepted;
            lastClick=releasedAt=now.ms;
        } else if (!idleValid || now.ms-sampledAt>=idleMs) refresh();
    }
};
} // namespace probeinput
