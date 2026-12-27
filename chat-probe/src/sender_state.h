#pragma once
#include "chat_probe_protocol.h"
#include <deque>
#include <utility>

namespace chatprobe {
struct Outbound {
    std::string message;
    char kind = 0;
    std::string reason;
    unsigned attempts = 0;
};
enum class Event { None, Initial, Join, Shrink, Refresh };
struct Sender {
    using Names = std::vector<std::string>;
    Names current, candidate;
    std::string round;
    uint64_t since = 0;
    bool stable = false, pending = false, announced = false;
    std::deque<Outbound> queue;

    void suspend() {
        candidate.clear();
        stable = false;
        pending = false;
    }
    // A missing or changing roster cannot authorize queued sends. Bind
    // each queued payload to the last stable multiset of player names.
    Event observe(Names names, uint64_t now, uint64_t quiet) {
        if (names.empty()) { suspend(); return Event::None; }
        std::sort(names.begin(), names.end());
        if (!pending || names != candidate) {
            candidate = std::move(names);
            since = now;
            pending = true;
            stable = false;
            return Event::None;
        }
        if (now < since || now - since < quiet) return Event::None;
        stable = true;
        if (current == candidate) return Event::None;
        const bool initial = current.empty();
        const bool added = RosterAddsParticipant(current, candidate);
        const bool unfinished = !queue.empty();
        queue.clear();
        current = candidate;
        round = RosterRoundId(current);
        if (initial || !announced) return Event::Initial;
        if (added) return Event::Join;
        return unfinished ? Event::Refresh : Event::Shrink;
    }
    bool enqueue(std::string msg, char kind, const std::string& why) {
        // Only one HELLO and the most recent CONFIG can still be relevant.
        for (auto& old : queue) {
            if (old.message == msg) return false;
            if (old.kind == kind) {
                old = {std::move(msg), kind, why, 0};
                return true;
            }
        }
        queue.push_back({std::move(msg), kind, why, 0});
        return true;
    }
    void invalidateSettings() {
        queue.clear();
        announced = false;
    }
    void completed() {
        if (queue.empty()) return;
        if (queue.front().kind == 'H') announced = true;
        queue.pop_front();
    }
};
inline bool ChatHasDraft(const std::string& value) {
    return !value.empty() && value != "0";
}
} // namespace chatprobe
