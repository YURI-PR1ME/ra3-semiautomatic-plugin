#include "world.h"
#include "../src/link_probe_sites.h"
#include <fstream>
#include <vector>

int main(int argc, char **argv) {
    assert(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    assert(input.good());
    std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {});
    auto read = [&](U addr, void *dest, size_t size) {
        if (addr < sel::base || addr - sel::base + size > bytes.size()) return false;
        std::memcpy(dest, bytes.data() + addr - sel::base, size);
        return true;
    };
    auto call = [&](U pc, U target, const char *name) {
        unsigned char op = 0;
        U rel = 0;
        assert(read(pc, &op, 1) && op == 0xe8);
        assert(read(pc + 1, &rel, 4));
        assert(pc + 5 + rel == target);
        (void)name;
    };
    using namespace linkprobe_sites;
    call(collectPc, collectTarget, "collect");
    call(channelPc, channelTarget, "channel1");
    call(sendPc, sendTarget, "send");
    call(recvPacketPc, recvPacketTarget, "recv-packet");
    call(recvBatchPc, recvBatchTarget, "recv-batch");
    puts("PASS: 1.12 network command call sites match the linkprobe table");
    return 0;
}
