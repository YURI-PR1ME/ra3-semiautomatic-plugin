#pragma once
#include "orders.h"
#include "corona_dispatch.h"

namespace orders {
constexpr U aiDispatchCall=0x539f57, dispatch=0x533cf0;
constexpr U fillCall=0x533d75, playerFill=0x876de0;
constexpr U resolve=0x873360, addObject=0x85f950, release=0x416a00;
constexpr U aiQueue=0xce8150, humanQueue=0xce814c;
constexpr U teamLock=0x228;
constexpr U gameLogic=0xcdde84, makeAiOrder=0x8be470, addPoint=0x641ea0;
constexpr U addId=0x63f140,addInt=0x63f0c0;

// Keep the command panel optional. An unexpected command layout must not
// disable 1.9 handoffs or make a call through an unverified entry point.
template<class Read>
bool tacticalBuild(Read read) {
    auto check=[&](U at,U expected) {
        U value=0;
        return read(at,&value,4) && value==expected;
    };
    auto call=[&](U at,U target) {
        unsigned char op=0;
        return read(at,&op,1) && op==0xe8 && check(at+1,target-at-5);
    };
    return check(makeAiOrder,0x746a5756) && check(0x8be496,aiQueue) &&
           call(0x8be49b,0x63f1a0) && check(0x8be4a6,0x8a8) && call(0x8be4b0,0x63f010) &&
           check(0x8de0da,gameLogic) && check(0x8de0de,0x8950518b) &&
           call(addPoint,0x63f050) && check(0x641eba,0x000700c7) &&
           call(addId,0x63f050) && check(0x63f14c,0x000400c7) &&
           call(addInt,0x63f050) && check(0x63f0cc,0x000000c7) &&
           call(0x9034be,makeAiOrder) && call(0x9034ce,addId) && call(0x9034f4,addPoint) &&
           check(0x537564+4*(0x20d-0x1f8),0x535c07) && check(0x535c07,0x840fdb85) &&
           check(0x537564+4*(0x215-0x1f8),0x53502f) && check(0x53502f,0x840fdb85) &&
           check(0x537564+4*(0x218-0x1f8),0x5353b1) && call(0x5353f7,0x86b280) &&
           check(0x537564+4*(0x21a-0x1f8),0x53548f) &&
           check(0xbdf9e0+5*8+4,5) && check(0xbdf9e0+260*8+4,260);
}

// Steam 1.12 producer argument, production interface and yard-only placement.
template<class Read>
bool productionBuild(Read read) {
    auto check=[&](U at,U expected) {
        U value=0;
        return read(at,&value,4) && value==expected;
    };
    auto call=[&](U at,U target) {
        unsigned char op=0;
        return read(at,&op,1) && op==0xe8 && check(at+1,target-at-5);
    };
    auto producer=[&](U msg,U pc) {
        return check(0x537564+4*(msg-0x1f8),pc) && check(pc,0xce8b006a) &&
               call(pc+4,0x63f020);
    };
    return producer(queueUnit,0x535ea5) && producer(queueStructure,0x536219) &&
           producer(placeStructure,0x5363ee) &&
           call(0x535f48,0x755eb0) && call(0x5362ad,0x755eb0) && call(0x5364b2,0x755eb0) &&
           check(0x755eb6,0x310) && check(0x755ebf,0x3c0) &&
           check(0x536490,0xd8) && check(0x536494,0xf60fe9c1) &&
           check(0xbdf9e0+8*207+4,207) &&
           call(0x907e61,0x63f140) && call(0x8fe3b9,0x63f140) && call(0x91520e,0x63f140);
}

template<class Read, class Owner=decltype(&corona::owner)>
corona::Reason checkIsolation(Read read,U dispatchTarget=dispatch,U fillTarget=playerFill,
                              Owner identify=corona::owner) {
    auto check=[&](U at,U expected) {
        U v=0;
        return read(at,&v,4) && v==expected;
    };
    auto call=[&](U at,U expected) {
        unsigned char op=0;
        return read(at,&op,1) && op==0xe8 && check(at+1,expected-at-5);
    };
    // Validate both queues, register convention at group construction,
    // selection storage and every native helper this version calls directly.
    if (!sel::supported(read)) return corona::Selection;
    if (!(check(0x539f1d,humanQueue) && call(0x539f2d,dispatch))) return corona::HumanQueue;
    if (!(
        check(0x539f47,aiQueue) && check(0x8be496,aiQueue) &&
        check(0x539f53,0xcf8b5600) && call(aiDispatchCall,dispatchTarget))) return corona::AiQueue;
    if (!corona::compatible(corona::provider(read,dispatch,identify))) return corona::Dispatch;
    if (!check(0x533cf9,0xa824b48b) || !check(0x533cfd,0x33000002)) return corona::DispatchArgs;
    if (!check(0x537558,0x0298c481) || !check(0x53755e,0x8d0008c2)) return corona::DispatchReturn;
    if (!(check(0x533d14,0x8b10468b) && check(0x533d6d,0xcf8b53d8) &&
        check(0x533d71,0x5c245c89) && call(fillCall,fillTarget))) return corona::Recipients;
    if (!(check(playerFill+2,groupOffset) && check(0x5176c6,groupOffset) &&
        call(0x53422c,0x876e00) && call(0x5342e5,0x517670))) return corona::PlayerGroup;
    if (!(call(0x536f21,0x87cc30) && check(0x87cc47,teamLock) &&
        check(0x87cc52,0xbc71d4) && check(0x87cc71,0xbc71d8) &&
        check(0x87cc56,0xc176048d) && check(0x87cc5f,teamBase))) return corona::TeamData;
    if (!(check(0x8c0856,0x01f568) && check(0x8c08be,0x021468) &&
        check(0x8d40bf,0x01fb68) && check(0x8d4116,0x021468))) return corona::AiSelection;
    if (!(call(0x87ccff,0x517670) && call(0x5176f6,0x876e00) &&
        call(0x5176fd,0x879ce0) && check(0x879d38,groupOffset))) return corona::TeamSelect;
    if (!(check(resolve,0x8008ec83) && check(0x873427,0x2b0c438b) &&
        call(0x8734b0,0x73a8d0) && check(0x8734f6,0x0008c208))) return corona::Resolve;
    if (!(call(0x873524,resolve) && call(0x87353c,addObject) && call(0x87354d,release) &&
        check(addObject,0x5324ec83) && check(release,0xcd7518a1))) return corona::AddGroup;
    if (!(check(0x537564+4*(0x214-0x1f8),0x53502f) &&
        check(0x537564+4*(0x21a-0x1f8),0x53548f))) return corona::Commands;
    return corona::Ok;
}
template<class Read>
bool stockSupported(Read read,U dispatchTarget=dispatch,U fillTarget=playerFill) {
    auto check=[&](U at,U expected) {
        U v=0;
        return read(at,&v,4) && v==expected;
    };
    auto call=[&](U at,U expected) {
        unsigned char op=0;
        return read(at,&op,1) && op==0xe8 && check(at+1,expected-at-5);
    };
    // The stock Steam 1.12 contract: the dispatcher must still begin with its
    // original stack frame. A hooked entry is only accepted by the Corona path.
    return sel::supported(read) &&
        check(0x539f1d,humanQueue) && call(0x539f2d,dispatch) &&
        check(0x539f47,aiQueue) && check(0x8be496,aiQueue) &&
        check(0x539f53,0xcf8b5600) && call(aiDispatchCall,dispatchTarget) &&
        check(dispatch,0x0298ec81) && check(0x533cf9,0xa824b48b) &&
        check(0x53755e,0x8d0008c2) &&
        check(0x533d14,0x8b10468b) && check(0x533d6d,0xcf8b53d8) &&
        check(0x533d71,0x5c245c89) && call(fillCall,fillTarget) &&
        check(playerFill+2,groupOffset) && check(0x5176c6,groupOffset) &&
        call(0x53422c,0x876e00) && call(0x5342e5,0x517670) &&
        call(0x536f21,0x87cc30) && check(0x87cc47,teamLock) &&
        check(0x87cc52,0xbc71d4) && check(0x87cc71,0xbc71d8) &&
        check(0x87cc56,0xc176048d) && check(0x87cc5f,teamBase) &&
        check(0x8c0856,0x01f568) && check(0x8c08be,0x021468) &&
        check(0x8d40bf,0x01fb68) && check(0x8d4116,0x021468) &&
        call(0x87ccff,0x517670) && call(0x5176f6,0x876e00) &&
        call(0x5176fd,0x879ce0) && check(0x879d38,groupOffset) &&
        check(resolve,0x8008ec83) && check(0x873427,0x2b0c438b) &&
        call(0x8734b0,0x73a8d0) && check(0x8734f6,0x0008c208) &&
        call(0x873524,resolve) && call(0x87353c,addObject) && call(0x87354d,release) &&
        check(addObject,0x5324ec83) && check(release,0xcd7518a1) &&
        check(0x537564+4*(0x214-0x1f8),0x53502f) &&
        check(0x537564+4*(0x21a-0x1f8),0x53548f);
}

// Set once at DLL load from the game's command line. Tests select a mode
// explicitly. Stock is the default for the standalone test programs.
inline bool coronaMode = false;

template<class Read, class Owner=decltype(&corona::owner)>
bool supported(Read read,U dispatchTarget=dispatch,U fillTarget=playerFill,
               Owner identify=corona::owner) {
    return coronaMode ?
        checkIsolation(read,dispatchTarget,fillTarget,identify)==corona::Ok :
        stockSupported(read,dispatchTarget,fillTarget);
}
} // namespace orders
