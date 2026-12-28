#pragma once
// Included inside namespace orders by the solo and online dispatchers.
// Use the native skirmish queue and its typed argument builders. Its owner
// allocates, dispatches and destroys the message. No retained argument pointers.
template<class Read>
static void *postForPlayer(Read read,U manager,U player,U kind,const tactics::Target &target) {
    using Make=void* (__attribute__((thiscall)) *)(void*,U);
    using Number=void (__attribute__((thiscall)) *)(void*,U);
    using Vector=void (__attribute__((thiscall)) *)(void*,const tactics::Point*);
    U owner=0,queue=0;
    if (!handoff::word(read,manager+0x8a8,owner) || owner!=player ||
        !handoff::word(read,aiQueue,queue) || !sel::valid(queue)) return nullptr;
    void *msg=reinterpret_cast<Make>(makeAiOrder)(reinterpret_cast<void*>(manager),kind);
    if (!msg) return nullptr;
    if (kind==tactics::attack) {
        reinterpret_cast<Number>(addId)(msg,target.id);
    } else if (kind!=tactics::stop) {
        reinterpret_cast<Vector>(addPoint)(msg,&target.point);
        if (kind==tactics::guard) reinterpret_cast<Number>(addInt)(msg,0);
    }
    return msg;
}
