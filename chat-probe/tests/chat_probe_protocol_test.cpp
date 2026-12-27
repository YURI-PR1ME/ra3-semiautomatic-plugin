#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/chat_probe_protocol.h"

using namespace chatprobe;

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

    assert(TruncateUtf8("AB玩家", 4) == "AB");
    assert(TruncateUtf8("AB玩家", 5) == "AB玩");
    assert(TruncateUtf8("ABCDEF", 4) == "ABCD");

    uint8_t idBytes[kPlayerIdBytes] = {};
    for (size_t i = 0; i < sizeof(idBytes); ++i) idBytes[i] = uint8_t(i);
    const std::string playerId = Base64UrlEncode(idBytes, sizeof(idBytes));
    assert(playerId.size() == kPlayerIdChars);
    const std::string roundId = RosterRoundId({"Alice", "Bob"});
    assert(roundId.size() == kRoundIdChars);
    assert(roundId == RosterRoundId({"Bob", "Alice"}));
    assert(roundId != RosterRoundId({"Alice", "Carol"}));

    const std::string nickname = "测试Player";
    DecodedMessage out;
    std::string error;
    const std::string hello = BuildHello(playerId, nickname, roundId);
    assert(hello.size() <= kMaxMessageBytes);
    assert(DecodeMessage(hello, &out, &error));
    assert(out.kind == 'H');
    assert(out.playerId == playerId);
    assert(out.roundId == roundId);
    assert(out.nicknameUtf8.size() <= kMaxNicknameBytes);
    assert(hello.find("|H|") != std::string::npos);

    const std::string config = BuildConfig(playerId, nickname, roundId, 7, "113");
    assert(config.size() <= kMaxMessageBytes);
    assert(DecodeMessage(config, &out, &error));
    assert(out.kind == 'C');
    assert(out.version == 7);
    assert(out.configCode == "113");
    assert(out.playerId == playerId && out.roundId == roundId);
    assert(config.find("|C|") != std::string::npos);
    assert(config.find("|7|113|") != std::string::npos);

    std::string changed = config;
    changed[changed.size() - 1] =
        changed[changed.size() - 1] == '0' ? '1' : '0';
    assert(!DecodeMessage(changed, &out, &error));
    assert(error == "crc-mismatch");

    assert(RosterAddsParticipant({}, {"A"}));
    assert(RosterAddsParticipant({"A"}, {"A", "B"}));
    assert(RosterAddsParticipant({"A"}, {"A", "A"}));
    assert(!RosterAddsParticipant({"A", "B"}, {"A", "B"}));
    assert(!RosterAddsParticipant({"A", "B"}, {"A"}));
    assert(RosterAddsParticipant({"A", "B"}, {"B", "C"}));
    assert(!RosterAddsParticipant({"A", "B"}, {"B", "A"}));

    std::puts("PASS chat probe protocol");
    return 0;
}
