#pragma once
#include "orders.h"
#include "corona_dispatch.h"
#include "build_profile.h"

namespace orders {
constexpr U dispatch=ra3build::dispatch, playerFill=ra3build::playerFill;
constexpr U resolve=ra3build::resolve, addObject=ra3build::addObject, release=ra3build::release;
constexpr U aiQueue=ra3build::aiQueue, humanQueue=ra3build::humanQueue;
constexpr U teamLock=0x228;
constexpr U gameLogic=ra3build::gameLogic, makeAiOrder=ra3build::makeAiOrder,
                addPoint=ra3build::addPoint;
constexpr U addId=ra3build::addId,addInt=ra3build::addInt;
constexpr U queueBlock=ra3build::queueBlock, messageTable=ra3build::messageTable,
                kindTable=ra3build::kindTable;
constexpr U fillCall=dispatch+0x85;
constexpr U aiDispatchCall=queueBlock+0x3c;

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
    return check(makeAiOrder,0x746a5756) && check(makeAiOrder+0x26,aiQueue) &&
           call(makeAiOrder+0x2b,ra3build::makeOrderHelper1) && check(makeAiOrder+0x36,0x8a8) &&
           call(makeAiOrder+0x40,ra3build::makeOrderHelper2) &&
           check(ra3build::gameLogicSite,gameLogic) && check(ra3build::gameLogicSite+4,0x8950518b) &&
           call(addPoint,ra3build::argHelper) && check(addPoint+0x1a,0x000700c7) &&
           call(addId,ra3build::argHelper) && check(addId+0xc,0x000400c7) &&
           call(addInt,ra3build::argHelper) && check(addInt+0xc,0x000000c7) &&
           call(ra3build::commandFunc+0x2ee,makeAiOrder) &&
           call(ra3build::commandFunc+0x2fe,addId) &&
           call(ra3build::commandFunc+0x324,addPoint) &&
           check(messageTable+4*(0x20d-0x1f8),dispatch+0x1f17) &&
           check(dispatch+0x1f17,0x840fdb85) &&
           check(messageTable+4*(0x215-0x1f8),dispatch+0x133f) &&
           check(dispatch+0x133f,0x840fdb85) &&
           check(messageTable+4*(0x218-0x1f8),dispatch+0x16c1) &&
           call(dispatch+0x1707,ra3build::call86B280) &&
           check(messageTable+4*(0x21a-0x1f8),dispatch+0x179f) &&
           check(kindTable+5*8+4,5) && check(kindTable+260*8+4,260);
}

// Stock 1.12 producer argument, production interface and yard-only placement.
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
        return check(messageTable+4*(msg-0x1f8),pc) && check(pc,0xce8b006a) &&
               call(pc+4,ra3build::producerArgHelper);
    };
    return producer(queueUnit,dispatch+0x21b5) && producer(queueStructure,dispatch+0x2529) &&
           producer(placeStructure,dispatch+0x26fe) &&
           call(dispatch+0x2258,ra3build::producerCheck) &&
           call(dispatch+0x25bd,ra3build::producerCheck) &&
           call(dispatch+0x27c2,ra3build::producerCheck) &&
           check(ra3build::producerCheck+6,0x310) &&
           check(ra3build::producerCheck+0xf,0x3c0) &&
           check(dispatch+0x27a0,0xd8) && check(dispatch+0x27a4,0xf60fe9c1) &&
           check(kindTable+8*207+4,207) &&
           call(ra3build::prodCall1+0xa1,addId) &&
           call(ra3build::prodCall2+0xa9,addId) &&
           call(ra3build::prodCall3+0x3ee,addId);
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
    if (!(check(queueBlock+2,humanQueue) && call(queueBlock+0x12,dispatch)))
        return corona::HumanQueue;
    if (!(
        check(queueBlock+0x2c,aiQueue) && check(makeAiOrder+0x26,aiQueue) &&
        check(queueBlock+0x38,0xcf8b5600) && call(aiDispatchCall,dispatchTarget)))
        return corona::AiQueue;
    if (!corona::compatible(corona::provider(read,dispatch,identify))) return corona::Dispatch;
    if (!check(dispatch+9,0xa824b48b) || !check(dispatch+0xd,0x33000002))
        return corona::DispatchArgs;
    if (!check(dispatch+0x3868,0x0298c481) || !check(dispatch+0x386e,0x8d0008c2))
        return corona::DispatchReturn;
    if (!(check(dispatch+0x24,0x8b10468b) && check(dispatch+0x7d,0xcf8b53d8) &&
        check(dispatch+0x81,0x5c245c89) && call(fillCall,fillTarget)))
        return corona::Recipients;
    if (!(check(playerFill+2,groupOffset) && check(ra3build::teamHelper+0x56,groupOffset) &&
        call(dispatch+0x53c,ra3build::playerLookup) &&
        call(dispatch+0x5f5,ra3build::teamHelper))) return corona::PlayerGroup;
    if (!(call(dispatch+0x3231,ra3build::teamDataFunc) &&
        check(ra3build::teamDataFunc+0x17,teamLock) &&
        check(ra3build::teamDataFunc+0x22,ra3build::teamDataCheck1) &&
        check(ra3build::teamDataFunc+0x41,ra3build::teamDataCheck2) &&
        check(ra3build::teamDataFunc+0x26,0xc176048d) &&
        check(ra3build::teamDataFunc+0x2f,teamBase))) return corona::TeamData;
    if (!(check(ra3build::aiSelect1+0x16,0x01f568) &&
        check(ra3build::aiSelect1+0x7e,0x021468) &&
        check(ra3build::aiSelect2+0xdf,0x01fb68) &&
        check(ra3build::aiSelect2+0x136,0x021468))) return corona::AiSelection;
    if (!(call(ra3build::teamDataFunc+0xcf,ra3build::teamHelper) &&
        call(ra3build::teamHelper+0x86,ra3build::playerLookup) &&
        call(ra3build::teamHelper+0x8d,ra3build::teamSelectFunc) &&
        check(ra3build::teamSelectFunc+0x58,groupOffset))) return corona::TeamSelect;
    if (!(check(resolve,0x8008ec83) && check(resolve+0xc7,0x2b0c438b) &&
        call(resolve+0x150,ra3build::resolveHelper) &&
        check(resolve+0x196,0x0008c208))) return corona::Resolve;
    if (!(call(ra3build::addGroupFunc+0x24,resolve) &&
        call(ra3build::addGroupFunc+0x3c,addObject) &&
        call(ra3build::addGroupFunc+0x4d,release) &&
        check(addObject,0x5324ec83) && check(release,ra3build::releaseHead)))
        return corona::AddGroup;
    if (!(check(messageTable+4*(0x214-0x1f8),dispatch+0x133f) &&
        check(messageTable+4*(0x21a-0x1f8),dispatch+0x179f)))
        return corona::Commands;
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
    // The stock 1.12 contract: the dispatcher must still begin with its
    // original stack frame. A hooked entry is only accepted by the Corona path.
    return sel::supported(read) &&
        check(queueBlock+2,humanQueue) && call(queueBlock+0x12,dispatch) &&
        check(queueBlock+0x2c,aiQueue) && check(makeAiOrder+0x26,aiQueue) &&
        check(queueBlock+0x38,0xcf8b5600) && call(aiDispatchCall,dispatchTarget) &&
        check(dispatch,0x0298ec81) && check(dispatch+9,0xa824b48b) &&
        check(dispatch+0x386e,0x8d0008c2) &&
        check(dispatch+0x24,0x8b10468b) && check(dispatch+0x7d,0xcf8b53d8) &&
        check(dispatch+0x81,0x5c245c89) && call(fillCall,fillTarget) &&
        check(playerFill+2,groupOffset) && check(ra3build::teamHelper+0x56,groupOffset) &&
        call(dispatch+0x53c,ra3build::playerLookup) &&
        call(dispatch+0x5f5,ra3build::teamHelper) &&
        call(dispatch+0x3231,ra3build::teamDataFunc) &&
        check(ra3build::teamDataFunc+0x17,teamLock) &&
        check(ra3build::teamDataFunc+0x22,ra3build::teamDataCheck1) &&
        check(ra3build::teamDataFunc+0x41,ra3build::teamDataCheck2) &&
        check(ra3build::teamDataFunc+0x26,0xc176048d) &&
        check(ra3build::teamDataFunc+0x2f,teamBase) &&
        check(ra3build::aiSelect1+0x16,0x01f568) &&
        check(ra3build::aiSelect1+0x7e,0x021468) &&
        check(ra3build::aiSelect2+0xdf,0x01fb68) &&
        check(ra3build::aiSelect2+0x136,0x021468) &&
        call(ra3build::teamDataFunc+0xcf,ra3build::teamHelper) &&
        call(ra3build::teamHelper+0x86,ra3build::playerLookup) &&
        call(ra3build::teamHelper+0x8d,ra3build::teamSelectFunc) &&
        check(ra3build::teamSelectFunc+0x58,groupOffset) &&
        check(resolve,0x8008ec83) && check(resolve+0xc7,0x2b0c438b) &&
        call(resolve+0x150,ra3build::resolveHelper) &&
        check(resolve+0x196,0x0008c208) &&
        call(ra3build::addGroupFunc+0x24,resolve) &&
        call(ra3build::addGroupFunc+0x3c,addObject) &&
        call(ra3build::addGroupFunc+0x4d,release) &&
        check(addObject,0x5324ec83) && check(release,ra3build::releaseHead) &&
        check(messageTable+4*(0x214-0x1f8),dispatch+0x133f) &&
        check(messageTable+4*(0x21a-0x1f8),dispatch+0x179f);
}

// Production completion notification: the call site must remain the one that
// passes the producer and the new unit to the notification function. The
// hook is optional for the core contract and is installed separately.
template<class Read>
bool bornSupported(Read read,U target=ra3build::bornTarget) {
    unsigned char op=0;
    U rel=0,context=0,head0=0,head1=0;
    return read(ra3build::bornCall-4,&context,4) && context==ra3build::bornContext &&
           read(ra3build::bornCall,&op,1) && op==0xe8 &&
           read(ra3build::bornCall+1,&rel,4) &&
           U(ra3build::bornCall+5+rel)==target &&
           read(ra3build::bornTarget,&head0,4) && head0==ra3build::bornHead0 &&
           read(ra3build::bornTarget+4,&head1,4) && head1==ra3build::bornHead1;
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
