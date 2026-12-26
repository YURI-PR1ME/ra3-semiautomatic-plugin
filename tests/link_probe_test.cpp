#include "world.h"
#include "../src/link_probe_spec.h"
#include <cstring>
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
    for (const auto &site : linkprobe::sites) {
        if (site.kind == linkprobe::SiteKind::CallFixed) {
            unsigned char code[5]{};
            assert(read(site.pc, code, sizeof code));
            assert((code[0] == 0xe8 || code[0] == 0xe9));
            assert(std::memcmp(code, site.code, sizeof code) == 0);
            U rel = 0;
            std::memcpy(&rel, code + 1, sizeof rel);
            assert(site.pc + 5 + rel == site.target);
        } else if (site.kind == linkprobe::SiteKind::CallDynamic) {
            unsigned char op = 0;
            assert(read(site.pc, &op, 1));
            assert(op == site.code[0]);
        } else {
            std::vector<unsigned char> code(site.copyLen);
            assert(read(site.pc, code.data(), code.size()));
            assert(std::memcmp(code.data(), site.code, site.copyLen) == 0);
        }
    }
    printf("PASS: %u 1.12 linkprobe call sites and function prologues match\n",
           unsigned(linkprobe::siteCount));
    return 0;
}
