#pragma once
#include "tactics.h"

// A marker is an ordinary player ground order. No network buffers, arbitrary
// arguments, pointer values or generated commands are used for correlation.
namespace linktrace {
using U=std::uint32_t;
enum Stage : unsigned { Append, Chain, Collect, Route, Dispatch, Stages };
constexpr const char *names[Stages]={"append","chain","collect","route","dispatch"};
constexpr long limit=2048;
struct Marker {
    U index=0,kind=0,x=0,y=0;
};

// Use one validated snapshot of the message header for both observers.
template<class Read>
bool readHeader(Read read,U message,U human,U ai,Stage stage,orders::Header &h) {
    if (!sel::valid(message) || !sel::valid(human) || ai==human) return false;
    if (!read(message+8,&h,sizeof h) || h.index<2 || h.index>=20 ||
        !h.count || h.count>h.capacity || !sel::valid(h.args)) return false;
    // During insertion or dequeue the backlink may be empty. Only accept it
    // there when the observed queue or the player call site supplies identity.
    return h.queue==human || (!h.queue && stage!=Dispatch && stage!=Collect);
}

// Compare the two IEEE-754 words exactly. Repeated destinations are ambiguous
// and are excluded by the paired report. Ignore padding, Z and local pointers.
template<class Read>
bool moveArgs(Read read,const orders::Header &h,Marker &out) {
    out={};
    if ((h.kind!=tactics::move && h.kind!=tactics::advance) || h.count>255) return false;
    orders::Arg arg{};
    if (!read(h.args,&arg,sizeof arg) || arg.type!=7) return false;
    if ((arg.value&0x7f800000u)==0x7f800000u || (arg.y&0x7f800000u)==0x7f800000u)
        return false;
    out={h.index,h.kind,arg.value,arg.y};
    return true;
}
} // namespace linktrace
