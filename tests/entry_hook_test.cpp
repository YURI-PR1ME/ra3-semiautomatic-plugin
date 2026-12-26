#include "../src/online_adjutant.cpp"
#include <cassert>
#include <cstdio>

static volatile LONG g_handlerCalls = 0;
static U g_handlerMessage = 0;
static void __attribute__((force_align_arg_pointer)) testHandler() {
    InterlockedIncrement(&g_handlerCalls);
}
static void __attribute__((force_align_arg_pointer)) messageHandler(void* msg) {
    g_handlerMessage = U(uintptr_t(msg));
}

static void* codePage(const unsigned char* code, size_t size) {
    auto* page = static_cast<unsigned char*>(VirtualAlloc(
        nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!page) return nullptr;
    std::memcpy(page, code, size);
    FlushInstructionCache(GetCurrentProcess(), page, size);
    return page;
}

int main() {
    // Ordinary prologue: five one-byte instructions, then a function that
    // returns 1234. The entry hook must call the handler and then execute the
    // copied prologue followed by the rest of the target.
    static const unsigned char ordinary[] = {
        0x90, 0x90, 0x90, 0x90, 0x90,
        0xb8, 0xd2, 0x04, 0x00, 0x00, 0xc3};
    unsigned char* target = static_cast<unsigned char*>(
        codePage(ordinary, sizeof ordinary));
    assert(target);
    using Fn = int (__attribute__((cdecl)) *)();
    auto call = reinterpret_cast<Fn>(uintptr_t(target));
    assert(call() == 1234);
    EntryHook hook{};
    assert(buildEntryHook(hook, U(uintptr_t(target)), 5, ordinary, false,
                          reinterpret_cast<void*>(&testHandler)));
    assert(call() == 1234);
    assert(g_handlerCalls == 1);
    assert(buildEntryHook(hook, U(uintptr_t(target)), 5, ordinary, false,
                          reinterpret_cast<void*>(&testHandler)));
    assert(call() == 1234);
    assert(g_handlerCalls == 2);

    // Existing detour: an E9 at the target must be chained, not shadowed.
    static const unsigned char forwardCode[] = {
        0xb8, 0x16, 0x16, 0x00, 0x00, 0xc3};
    unsigned char* forward = static_cast<unsigned char*>(
        codePage(forwardCode, sizeof forwardCode));
    assert(forward);
    static const unsigned char detour[] = {
        0xe9, 0, 0, 0, 0, 0xcc, 0xcc, 0xcc};
    unsigned char* chained = static_cast<unsigned char*>(
        codePage(detour, sizeof detour));
    assert(chained);
    const U rel = U(uintptr_t(forward)) - U(uintptr_t(chained)) - 5;
    std::memcpy(chained + 1, &rel, sizeof rel);
    FlushInstructionCache(GetCurrentProcess(), chained, sizeof detour);
    auto chainFn = reinterpret_cast<Fn>(uintptr_t(chained));
    assert(chainFn() == 0x1616);
    EntryHook chainedHook{};
    assert(buildEntryHook(chainedHook, U(uintptr_t(chained)), 5, detour, false,
                          reinterpret_cast<void*>(&testHandler)));
    assert(chainFn() == 0x1616);
    assert(g_handlerCalls == 3);

    // Function-entry stack argument: dispatch entry reads the command at
    // [esp+4] (after pushfd/pushad that is [esp+0x28]).
    static const unsigned char argCode[] = {
        0x8b, 0x44, 0x24, 0x04, 0xc3}; // mov eax,[esp+4]; ret
    unsigned char* argTarget = static_cast<unsigned char*>(
        codePage(argCode, sizeof argCode));
    assert(argTarget);
    using ArgFn = int (__attribute__((cdecl)) *)(U);
    auto argCall = reinterpret_cast<ArgFn>(uintptr_t(argTarget));
    assert(argCall(0x12345678) == 0x12345678);
    EntryHook argHook{};
    assert(buildEntryHook(argHook, U(uintptr_t(argTarget)), 5, argCode, true,
                          reinterpret_cast<void*>(&messageHandler)));
    assert(argCall(0x12345678) == 0x12345678);
    assert(g_handlerMessage == 0x12345678);

    std::printf("entry hook test: ok\n");
    return 0;
}
