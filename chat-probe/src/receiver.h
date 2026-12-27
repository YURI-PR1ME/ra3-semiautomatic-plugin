#pragma once
#include "chat_probe_protocol.h"
#include <set>

namespace chatprobe {
// Only the chat row's final field may be interpreted as an ADJ1 message.
// The prefix, if any, is display text, never an authenticated player name.
inline bool ReadRow(const std::string& row, DecodedMessage& msg, std::string& why) {
    why.clear();
    size_t pos=row.rfind("ADJ1|");
    if(pos==std::string::npos) return false;
    if(pos && std::string(" \t:]>").find(row[pos-1])==std::string::npos &&
       !(pos>=3 && row.compare(pos-3,3,"：")==0)) return false;
    size_t end=row.find_last_not_of(" \t\r\n");
    if(end-pos+1>kMaxMessageBytes) {why="long";return false;}
    const auto wire=row.substr(pos,end-pos+1);
    if(!DecodeMessage(wire,&msg,&why))return false;
    const auto canonical=msg.kind=='H'?BuildHello(msg.playerId,msg.nicknameUtf8,msg.roundId):
        BuildConfig(msg.playerId,msg.nicknameUtf8,msg.roundId,msg.version,msg.configCode);
    std::vector<uint8_t> bytes;
    for (const std::string* id : {&msg.playerId,&msg.roundId}) {
        if(!Base64UrlDecode(*id,&bytes) || Base64UrlEncode(bytes.data(),bytes.size())!=*id) {
            why="id";return false;
        }
    }
    if(canonical!=wire || msg.nicknameUtf8.empty() ||
       msg.nicknameUtf8.find_first_of("\r\n\t\0",0,4)!=std::string::npos) {
        why="fields";return false;
    }
    return true;
}

struct Receiver {
    DecodedMessage peer;
    std::set<std::string> retired;
    bool conflict=false;
    unsigned accepted=0;
    void recheck() {
        peer={}; conflict=false;
    }
    const char* apply(const DecodedMessage& m,const std::string& self) {
        if(m.playerId==self)return "self";
        if(retired.count(m.playerId+"|"+m.roundId))return "old-round";
        // This panel deliberately only accepts one other player.
        if(!peer.playerId.empty() && m.playerId!=peer.playerId) {
            conflict=true; return "multiple";
        }
        if(!peer.playerId.empty() && m.roundId!=peer.roundId) {
            if(retired.size()>=64){conflict=true;return "limit";}
            retired.insert(peer.playerId+"|"+peer.roundId);
            recheck();
        }
        if(m.kind=='H') {
            if(peer.kind)return "duplicate";
            peer=m;return "hello";
        }
        if(peer.version>m.version)return "older";
        if(peer.version==m.version) {
            if(peer.payload==m.payload)return "duplicate";
            conflict=true;return "conflict";
        }
        peer=m;
        ++accepted;
        return "config";
    }
};

// Only tail rows from the room list are sampled. Baseline existing rows on
// entry. At a rolling history limit use suffix/prefix overlap, not row index.
struct RowWindow {
    bool ready=false;
    int count=0;
    std::vector<std::string> previous;
    size_t firstNew(int n,const std::vector<std::string>& rows) {
        size_t start=rows.size();
        if(ready && n>=count) {
            if(n>count) start=rows.size()-std::min<size_t>(n-count,rows.size());
            else {
                size_t k=std::min(previous.size(),rows.size());
                while(k && !std::equal(previous.end()-k,previous.end(),rows.begin()))--k;
                start=k;
                // A lazy text binding may populate a row a tick after the
                // model grows. Do not replay unchanged older lines.
                if(!k) {
                    while(start<rows.size() && start<previous.size() &&
                          previous[start]==rows[start])++start;
                }
            }
        }
        ready=true; count=n; previous=rows;
        return start;
    }
};

inline int ReadCount(const std::string& s) {
    if(s.empty() || s.size()>4 || s.find_first_not_of("0123456789")!=std::string::npos)return -1;
    return std::stoi(s);
}
} // namespace chatprobe
