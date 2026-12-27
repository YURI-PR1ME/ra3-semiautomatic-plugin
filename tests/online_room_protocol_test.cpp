#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/online_room_protocol.h"

using namespace roomproto;

static bool WideDecode(const std::string& wire, const std::wstring& suffix,
                       DecodedMessage* out, std::string* canonical) {
    std::wstring wide(wire.begin(), wire.end());
    wide += suffix;
    return DecodeWideMessage(wide.data(), wide.size(), out, canonical);
}

int main() {
    assert(Crc32("123456789") == 0xCBF43926u);
    assert(Hex32(0xCBF43926u) == "CBF43926");
    assert(Crc32("") == 0);

    const uint8_t tail[] = {0xFB, 0xFF};
    assert(Base64UrlEncode(tail, sizeof(tail)) == "-_8");
    const uint8_t hi[] = {'h', 'i'};
    assert(Base64UrlEncode(hi, sizeof(hi)) == "aGk");
    std::vector<uint8_t> decoded;
    assert(Base64UrlDecode("aGk", &decoded) && decoded.size() == 2 &&
           decoded[0] == 'h' && decoded[1] == 'i');
    assert(Base64UrlDecode("-_8", &decoded) && decoded.size() == 2 &&
           decoded[0] == 0xFB && decoded[1] == 0xFF);
    assert(!Base64UrlDecode("a", &decoded));

    assert(ValidConfigCode("000"));
    assert(ValidConfigCode("003"));
    assert(ValidConfigCode("010"));
    assert(ValidConfigCode("102"));
    assert(ValidConfigCode("113"));
    assert(!ValidConfigCode("114"));
    assert(!ValidConfigCode("123"));
    assert(!ValidConfigCode("200"));
    assert(!ValidConfigCode("99"));
    assert(!ValidConfigCode("0102"));

    uint8_t idBytes[kPlayerIdBytes] = {};
    for (size_t i = 0; i < sizeof(idBytes); ++i) idBytes[i] = uint8_t(i);
    const std::string playerId = Base64UrlEncode(idBytes, sizeof(idBytes));
    assert(playerId.size() == kPlayerIdChars);
    uint8_t roundBytes[kRoundIdBytes] = {};
    for (size_t i = 0; i < sizeof(roundBytes); ++i)
        roundBytes[i] = uint8_t(0xA0 + i);
    const std::string roundId = Base64UrlEncode(roundBytes, sizeof(roundBytes));
    assert(roundId.size() == kRoundIdChars);
    const std::string nickname = "P-abcde";

    DecodedMessage out;
    std::string wire;
    const std::string hello = BuildHello(playerId, nickname, roundId);
    assert(hello.size() <= kMaxMessageBytes);
    assert(DecodeMessage(hello, &out, nullptr));
    assert(out.kind == 'H' && out.playerId == playerId &&
           out.roundId == roundId && out.nicknameUtf8 == nickname);

    for (unsigned enabled = 0; enabled <= 1; ++enabled) {
        for (unsigned mode = 0; mode <= 1; ++mode) {
            for (unsigned difficulty = 0; difficulty <= 3; ++difficulty) {
                char code[4]{};
                std::snprintf(code, sizeof(code), "%u%u%u", enabled, mode,
                              difficulty);
                assert(ValidConfigCode(code));
                const std::string config =
                    BuildConfig(playerId, nickname, roundId, 9, code);
                assert(config.size() <= kMaxMessageBytes);
                assert(DecodeMessage(config, &out, nullptr));
                assert(out.kind == 'C' && out.configCode == code &&
                       out.version == 9 &&
                       out.playerId == playerId && out.roundId == roundId);
                assert(WideDecode(config, L"", &out, &wire));
                assert(wire == config && out.configCode == code);
                assert(WideDecode(config, L"\u4e2dxyz", &out, &wire));
                assert(wire == config && out.configCode == code);
            }
        }
    }

    // The memory scanner sees rows with trailing display noise. Only the
    // eight CRC hex digits and everything before them belong to the message.
    assert(WideDecode(hello, L"\u4e2d|extra", &out, &wire));
    assert(wire == hello && out.kind == 'H');

    std::wstring wide(hello.begin(), hello.end());
    const size_t cut = wide.size() - 8;
    wide[cut] = L'0';
    DecodedMessage rejected;
    std::string rejectedWire;
    assert(!DecodeWideMessage(wide.data(), wide.size(), &rejected,
                              &rejectedWire));

    std::wstring truncated(hello.begin(), hello.begin() + 30);
    assert(!DecodeWideMessage(truncated.data(), truncated.size(), &rejected,
                              &rejectedWire));

    std::string changed = BuildConfig(playerId, nickname, roundId, 3, "102");
    changed[changed.size() - 1] =
        changed[changed.size() - 1] == '0' ? '1' : '0';
    assert(!DecodeMessage(changed, &out, nullptr));

    std::puts("PASS room receiver protocol");
    return 0;
}
