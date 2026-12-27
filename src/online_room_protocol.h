#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

// Wire format for the lobby chat sender test.
//
//   HELLO : ADJ1|H|<player-id>|<nickname-b64url>|<round-id>|<crc32>
//   CONFIG: ADJ1|C|<player-id>|<nickname-b64url>|<round-id>|<version>|<code>|<crc32>
//
// player-id is 16 random bytes encoded base64url without padding. round-id is
// the first 8 bytes of FNV-1a 64 over the sorted room member names, also
// base64url. nickname is UTF-8 encoded base64url and is limited on the wire to
// 16 UTF-8 bytes so the whole line stays compact. Every field in the message
// is printable ASCII. crc32 covers the line before the final '|'.
namespace roomproto {

constexpr char kProtocolTag[] = "ADJ1";
constexpr size_t kPlayerIdBytes = 16;
constexpr size_t kPlayerIdChars = 22; // ceil(16 * 4 / 3), no padding
constexpr size_t kRoundIdBytes = 8;
constexpr size_t kRoundIdChars = 11; // ceil(8 * 4 / 3), no padding
constexpr size_t kMaxNicknameBytes = 16;
constexpr size_t kMaxMessageBytes = 160;

inline char HexDigit(unsigned value) {
    return value < 10 ? char('0' + value) : char('A' + (value - 10));
}

inline std::string Hex32(uint32_t value) {
    std::string out(8, '0');
    for (int i = 7; i >= 0; --i) {
        out[(size_t)i] = HexDigit(value & 0xFu);
        value >>= 4;
    }
    return out;
}

inline int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline std::string Base64UrlEncode(const uint8_t* bytes, size_t size) {
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((size * 4 + 2) / 3);
    size_t i = 0;
    while (i + 3 <= size) {
        const uint32_t value = (uint32_t(bytes[i]) << 16) |
                               (uint32_t(bytes[i + 1]) << 8) |
                               uint32_t(bytes[i + 2]);
        out.push_back(alphabet[(value >> 18) & 63]);
        out.push_back(alphabet[(value >> 12) & 63]);
        out.push_back(alphabet[(value >> 6) & 63]);
        out.push_back(alphabet[value & 63]);
        i += 3;
    }
    if (i + 1 == size) {
        const uint32_t value = uint32_t(bytes[i]) << 16;
        out.push_back(alphabet[(value >> 18) & 63]);
        out.push_back(alphabet[(value >> 12) & 63]);
    } else if (i + 2 == size) {
        const uint32_t value = (uint32_t(bytes[i]) << 16) |
                               (uint32_t(bytes[i + 1]) << 8);
        out.push_back(alphabet[(value >> 18) & 63]);
        out.push_back(alphabet[(value >> 12) & 63]);
        out.push_back(alphabet[(value >> 6) & 63]);
    }
    return out;
}

inline bool Base64UrlDecode(const std::string& text, std::vector<uint8_t>* out) {
    if (!out) return false;
    out->clear();
    if (text.empty()) return true;
    if (text.size() % 4 == 1) return false;
    unsigned value = 0;
    int bits = 0;
    for (char c : text) {
        unsigned digit = 0;
        if (c >= 'A' && c <= 'Z') digit = unsigned(c - 'A');
        else if (c >= 'a' && c <= 'z') digit = unsigned(c - 'a' + 26);
        else if (c >= '0' && c <= '9') digit = unsigned(c - '0' + 52);
        else if (c == '-') digit = 62;
        else if (c == '_') digit = 63;
        else return false;
        value = (value << 6) | digit;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out->push_back(uint8_t((value >> bits) & 0xFFu));
        }
    }
    return bits == 0 || bits == 2 || bits == 4;
}

inline uint32_t Crc32(const std::string& data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

inline bool ValidConfigCode(const std::string& code) {
    if (code.size() != 3) return false;
    for (char c : code) {
        if (c < '0' || c > '9') return false;
    }
    return code[0] <= '1' && code[1] <= '1' && code[2] <= '3';
}

inline std::string TruncateUtf8(const std::string& text, size_t limit) {
    if (text.size() <= limit) return text;
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0u) == 0x80u) {
        --end;
    }
    return text.substr(0, end);
}

inline std::string NicknameField(const std::string& nicknameUtf8) {
    const std::string trimmed = TruncateUtf8(nicknameUtf8, kMaxNicknameBytes);
    return Base64UrlEncode(reinterpret_cast<const uint8_t*>(trimmed.data()),
                           trimmed.size());
}

inline std::string BuildHello(const std::string& playerId,
                              const std::string& nicknameUtf8,
                              const std::string& roundId) {
    const std::string payload = std::string(kProtocolTag) + "|H|" + playerId +
                                "|" + NicknameField(nicknameUtf8) + "|" + roundId;
    return payload + "|" + Hex32(Crc32(payload));
}

inline std::string BuildConfig(const std::string& playerId,
                               const std::string& nicknameUtf8,
                               const std::string& roundId,
                               uint32_t version,
                               const std::string& code) {
    const std::string payload = std::string(kProtocolTag) + "|C|" + playerId +
                                "|" + NicknameField(nicknameUtf8) + "|" + roundId +
                                "|" + std::to_string(version) + "|" + code;
    return payload + "|" + Hex32(Crc32(payload));
}

inline std::string RosterRoundId(const std::vector<std::string>& names) {
    std::vector<std::string> sorted = names;
    std::sort(sorted.begin(), sorted.end());
    uint64_t hash = 1469598103934665603ull;
    for (const auto& name : sorted) {
        for (unsigned char c : name) {
            hash ^= c;
            hash *= 1099511628211ull;
        }
        hash ^= 0x1Fu;
        hash *= 1099511628211ull;
    }
    uint8_t bytes[kRoundIdBytes] = {};
    for (size_t i = 0; i < kRoundIdBytes; ++i) {
        bytes[i] = uint8_t((hash >> (56 - i * 8)) & 0xFFu);
    }
    return Base64UrlEncode(bytes, sizeof(bytes));
}

inline bool RosterAddsParticipant(const std::vector<std::string>& before,
                                  const std::vector<std::string>& after) {
    std::map<std::string, unsigned> oldCounts;
    std::map<std::string, unsigned> newCounts;
    for (const auto& name : before) ++oldCounts[name];
    for (const auto& name : after) ++newCounts[name];
    for (const auto& entry : newCounts) {
        const auto it = oldCounts.find(entry.first);
        const unsigned oldCount = it == oldCounts.end() ? 0 : it->second;
        if (entry.second > oldCount) return true;
    }
    return false;
}

struct DecodedMessage {
    char kind = 0; // 'H' or 'C'
    std::string playerId;
    std::string nicknameUtf8;
    std::string roundId;
    uint32_t version = 0;
    std::string configCode;
    std::string payload;
};

inline std::vector<std::string> SplitFields(const std::string& text) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find('|', start);
        if (pos == std::string::npos) {
            fields.push_back(text.substr(start));
            break;
        }
        fields.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

inline bool DecodeMessage(const std::string& text, DecodedMessage* out,
                          std::string* error) {
    if (error) error->clear();
    if (!out) return false;
    const std::vector<std::string> fields = SplitFields(text);
    if (fields.size() < 5 || fields[0] != kProtocolTag) {
        if (error) *error = "bad-tag";
        return false;
    }
    if (fields[1] != "H" && fields[1] != "C") {
        if (error) *error = "bad-kind";
        return false;
    }
    const bool isHello = fields[1] == "H";
    if (fields.size() != (isHello ? 6u : 8u)) {
        if (error) *error = "bad-field-count";
        return false;
    }
    const std::string& crc = fields.back();
    if (crc.size() != 8) {
        if (error) *error = "bad-crc-length";
        return false;
    }
    for (char c : crc) {
        if (HexValue(c) < 0) {
            if (error) *error = "bad-crc";
            return false;
        }
    }
    const size_t cut = text.size() - 8 - 1;
    const std::string payload = text.substr(0, cut);
    if (Crc32(payload) != (uint32_t)std::stoul(crc, nullptr, 16)) {
        if (error) *error = "crc-mismatch";
        return false;
    }
    if (fields[2].size() != kPlayerIdChars ||
        fields[4].size() != kRoundIdChars) {
        if (error) *error = "bad-id-length";
        return false;
    }
    std::vector<uint8_t> idBytes;
    std::vector<uint8_t> roundBytes;
    if (!Base64UrlDecode(fields[2], &idBytes) ||
        idBytes.size() != kPlayerIdBytes ||
        !Base64UrlDecode(fields[4], &roundBytes) ||
        roundBytes.size() != kRoundIdBytes) {
        if (error) *error = "bad-id";
        return false;
    }
    std::vector<uint8_t> nickBytes;
    if (!Base64UrlDecode(fields[3], &nickBytes) ||
        nickBytes.size() > kMaxNicknameBytes) {
        if (error) *error = "bad-nickname";
        return false;
    }
    if (!isHello && !ValidConfigCode(fields[6])) {
        if (error) *error = "bad-config-code";
        return false;
    }
    out->kind = fields[1][0];
    out->playerId = fields[2];
    out->nicknameUtf8.assign(nickBytes.begin(), nickBytes.end());
    out->roundId = fields[4];
    if (isHello) {
        out->version = 0;
        out->configCode.clear();
    } else {
        try {
            out->version = (uint32_t)std::stoul(fields[5]);
        } catch (...) {
            if (error) *error = "bad-version";
            return false;
        }
        if (out->version == 0) {
            if (error) *error = "bad-version";
            return false;
        }
        out->configCode = fields[6];
    }
    out->payload = payload;
    return true;
}

// Reads a message from a wide chat buffer. The game may leave UTF-16 chat-row
// noise after the CRC; only the canonical fields through the eight CRC hex
// digits are consumed. This is the entry point used by the memory scanner.
inline bool DecodeWideMessage(const wchar_t* wide, size_t chars,
                              DecodedMessage* out, std::string* wire) {
    if (!wide || !out || !wire || chars < 32) return false;
    size_t pos = 0;
    auto Field = [&](std::string* field, size_t limit) -> bool {
        field->clear();
        while (pos < chars && wide[pos] != L'|') {
            if (field->size() >= limit) return false;
            const wchar_t c = wide[pos++];
            if (c < 0x20 || c > 0x7e) return false;
            field->push_back(static_cast<char>(c));
        }
        if (pos >= chars || wide[pos] != L'|') return false;
        ++pos;
        return !field->empty();
    };
    auto Crc = [&](std::string* crc) -> bool {
        if (pos + 8 > chars) return false;
        crc->clear();
        for (int i = 0; i < 8; ++i) {
            const wchar_t c = wide[pos++];
            if (c < 0x20 || c > 0x7e) return false;
            *crc += static_cast<char>(c);
        }
        return true;
    };
    std::string fields[8];
    if (!Field(&fields[0], 16) || !Field(&fields[1], 2)) return false;
    const bool hello = fields[1] == "H";
    if (!hello && fields[1] != "C") return false;
    if (!Field(&fields[2], 32) || !Field(&fields[3], 32) ||
        !Field(&fields[4], 16)) return false;
    if (hello) {
        if (!Crc(&fields[5])) return false;
    } else {
        if (!Field(&fields[5], 16) || !Field(&fields[6], 8) ||
            !Crc(&fields[7])) return false;
    }
    const size_t count = hello ? 6 : 8;
    std::string joined;
    for (size_t i = 0; i < count; ++i) {
        if (i) joined.push_back('|');
        joined += fields[i];
    }
    if (joined.size() > kMaxMessageBytes) return false;
    DecodedMessage decoded;
    std::string error;
    if (!DecodeMessage(joined, &decoded, &error) ||
        decoded.kind != (hello ? 'H' : 'C')) return false;
    *out = decoded;
    *wire = joined;
    return true;
}

} // namespace roomproto
