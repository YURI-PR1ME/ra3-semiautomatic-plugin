#pragma once
#include "control.h"
#include "online_room_protocol.h"
#include <map>
#include <set>
#include <array>
#include <algorithm>
#include <vector>
#include <string>
#include <cstdint>
#include <cstring>

namespace merge1 {
using Clock=unsigned long long;
constexpr unsigned limit=20, maxHumans=18;
constexpr size_t maxName=48;
constexpr Clock grace=90000;
constexpr Clock retry=3500;

inline std::wstring wide(const std::string& s) {
    if (s.empty() || s.size()>maxName) return {};
    wchar_t buf[maxName+1]{};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),buf,int(maxName));
    if (!n || buf[0]<=32 || buf[n-1]<=32) return {};
    for (int i=0;i<n;++i) if (buf[i]<32 || buf[i]==127 || buf[i]==0xfeff) return {};
    return std::wstring(buf,n);
}
inline std::string encode(const std::string& s) {
    return roomproto::Base64UrlEncode(reinterpret_cast<const uint8_t*>(s.data()),s.size());
}
// Local wall-clock time in the BattleNet log, compared only within the
// current game process. Ignore partial final lines and older sign-ins.
// NativeDll.dll is normally in RA3BattleNetData\Contents. Resolve the
// sibling Logs directory even if BattleNet was installed outside AppData.
inline std::wstring componentLogDir(const std::wstring& dll) {
    const auto cut=dll.find_last_of(L"\\/");
    if (cut==std::wstring::npos || !cut) return {};
    auto dir=dll.substr(0,cut);
    const auto parent=dir.find_last_of(L"\\/");
    if (parent==std::wstring::npos || !parent) return {};
    if (_wcsicmp(dir.c_str()+parent+1,L"Contents")==0) dir.resize(parent);
    else if (_wcsicmp(dir.c_str()+parent+1,L"RA3BattleNetData")!=0) return {};
    return dir+L"\\Logs";
}
struct SignIn {
    std::string name,stamp;
    const char* status="no-marker";
};
inline SignIn parseSignIn(const std::string& log,const std::string& since) {
    static const std::string marker="] [info] InGameApi setting ingame nickname to ";
    SignIn result;
    if (since.size()!=23) { result.status="no-process-time"; return result; }
    size_t pos=log.compare(0,3,"\xef\xbb\xbf")==0?3:0;
    while (pos<log.size()) {
        size_t end=log.find('\n',pos);
        if (end==std::string::npos) break;
        size_t n=end-pos;
        if (n && log[end-1]=='\r') --n;
        if (n>=24+marker.size() && log[pos]=='[' && log.compare(pos+24,marker.size(),marker)==0) {
            auto stamp=log.substr(pos+1,23);
            if (stamp<since) {
                if (result.stamp.empty()) result.status="older-session";
            } else if (stamp>=result.stamp) {
                result.stamp=stamp;
                result.name=log.substr(pos+24+marker.size(),n-24-marker.size());
                if (wide(result.name).empty()) result.name.clear();
                result.status=result.name.empty()?"invalid-name":"ok";
            }
        }
        pos=end+1;
    }
    return result;
}
inline std::string signedInName(const std::string& log,const std::string& since) {
    return parseSignIn(log,since).name;
}
struct NameChoice {
    std::string name,source;
};
// Never fall back to a different session or a superseded sign-in.
inline NameChoice selectName(const SignIn& current,const SignIn& old,
                             const std::string& manual,const std::string& file) {
    const bool rotated=old.stamp>current.stamp;
    const auto& login=rotated?old:current;
    if (!login.name.empty()) return {login.name,rotated?"battlenet-old":"battlenet"};
    if (!wide(manual).empty()) return {manual,"launcher"};
    if (!wide(file).empty()) return {file,"file"};
    return {};
}
inline bool canonicalId(const std::string& s) {
    std::vector<uint8_t> bytes;
    return s.size()==roomproto::kPlayerIdChars && roomproto::Base64UrlDecode(s,&bytes) &&
           bytes.size()==roomproto::kPlayerIdBytes &&
           roomproto::Base64UrlEncode(bytes.data(),bytes.size())==s;
}
inline bool validHex(const std::string& s,size_t n) {
    return s.size()==n && s.find_first_not_of("0123456789ABCDEF")==std::string::npos;
}
inline bool number(const std::string& s,uint32_t& value) {
    if (s.empty() || s[0]=='0' || s.size()>10) return false;
    uint64_t v=0;
    for (char c:s) {
        if (c<'0' || c>'9') return false;
        v=v*10+unsigned(c-'0');
    }
    if (v>0xffffffffull) return false;
    value=uint32_t(v); return true;
}

struct Profile {
    std::string id, round, name, code;
    uint32_t version=0;
    bool valid() const {
        return canonicalId(id) && validHex(round,16) && !wide(name).empty() &&
               roomproto::ValidConfigCode(code) && version!=0;
    }
    std::string row() const {
        return id+"|"+round+"|"+std::to_string(version)+"|"+code+"|"+encode(name);
    }
    OnlineSettings settings() const {
        return {code[0]-'0',code[1]-'0',code[2]-'0'};
    }
};
struct Packet {
    Profile player;
    char kind=0;
    std::string tag;
    uint32_t serial=0;
};
inline bool tagOk(const std::string& s) {
    return s.size()==roomproto::kRoundIdChars &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
}
inline std::string wire(const Packet& m) {
    const bool confirm=m.kind=='A'||m.kind=='R';
    if ((!confirm && m.kind!='C' && m.kind!='H') || !m.player.valid() ||
        (confirm?!tagOk(m.tag):m.tag!="-") || !m.serial) return {};
    auto s=std::string("ADJ2|")+m.kind+"|"+m.player.row()+"|"+m.tag+"|"+std::to_string(m.serial);
    s+="|"+roomproto::Hex32(roomproto::Crc32(s));
    return s.size()<=roomproto::kMaxMessageBytes ? s : std::string{};
}
// A chat row can contain extra text after the eight hex digits.
inline bool decode(const wchar_t* p,size_t n,Packet& out,std::string& raw) {
    if (!p) return false;
    std::string line;
    int bars=0,tail=0;
    for (size_t i=0;i<n && i<roomproto::kMaxMessageBytes;++i) {
        if (p[i]<32 || p[i]>126) return false;
        line+=char(p[i]);
        if (p[i]=='|') { if (++bars>9) return false; }
        else if (bars==9 && ++tail==8) break;
    }
    if (tail!=8) return false;
    const auto f=roomproto::SplitFields(line);
    if (f.size()!=10 || f[0]!="ADJ2" || f[1].size()!=1 ||
        f[9]!=roomproto::Hex32(roomproto::Crc32(line.substr(0,line.size()-9)))) return false;
    Packet m;
    m.kind=f[1][0]; m.player.id=f[2]; m.player.round=f[3]; m.player.code=f[5]; m.tag=f[7];
    std::vector<uint8_t> bytes;
    if (!number(f[4],m.player.version) || !number(f[8],m.serial) ||
        !roomproto::Base64UrlDecode(f[6],&bytes) || bytes.empty() || bytes.size()>maxName) return false;
    m.player.name.assign(bytes.begin(),bytes.end());
    if (wire(m)!=line) return false;
    raw=line; out=m; return true;
}

struct Seat {
    unsigned slot=0;
    std::wstring name;
};
using Profiles=std::map<std::string,Profile>;
// Set once before the room worker starts. Mixed builds or different
// tactical command capabilities must never confirm the same roster.
inline bool tacticalSupport=false;
inline std::string digest(const Profiles& players) {
    std::vector<std::string> rows{tacticalSupport?"merge2.tactics":"merge2.no-tactics"};
    for (const auto& pair:players) rows.push_back(pair.second.row());
    return roomproto::RosterRoundId(rows);
}
struct Snapshot {
    Profiles players;
    std::string self,tag;
    Clock sealed=0,closed=0;
    unsigned generation=0;
};
struct Table {
    std::array<OnlineSettings,limit> cfg{};
    std::array<std::string,limit> ids{};
    unsigned mask=0, enabled=0;
    std::string tag;
};
// Build into a temporary. Even disabled humans must be present and matched.
inline const char* bindTable(const Snapshot& snap,const std::vector<Seat>& seats,
                             unsigned local,Table& out) {
    if (seats.size()<2 || seats.size()>maxHumans || snap.players.size()!=seats.size())
        return "roster-count";
    if (snap.tag!=digest(snap.players)) return "snapshot-digest";
    std::map<std::wstring,const Profile*> byName;
    for (auto& pair:snap.players) {
        const auto& m=pair.second;
        if (!m.valid() || m.id!=pair.first) return "invalid-profile";
        if (!byName.emplace(wide(m.name),&m).second) return "duplicate-name";
    }
    Table t; t.tag=snap.tag;
    for (const auto& seat:seats) {
        const unsigned i=seat.slot;
        if (i<2 || i>=limit || (t.mask&(1u<<i))) return "invalid-slot";
        auto found=byName.find(seat.name);
        if (found==byName.end()) return "unmatched-name";
        const Profile& m=*found->second;
        if ((local==i)!=(m.id==snap.self)) return "self-mismatch";
        t.mask|=1u<<i;
        t.ids[i]=m.id;
        t.cfg[i]=m.settings();
        if (t.cfg[i].enabled) t.enabled|=1u<<i;
        byName.erase(found);
    }
    if (local>=limit || !(t.mask&(1u<<local)) || !byName.empty()) return "missing-local";
    out=t; return nullptr;
}
template<class Read>
inline bool readName(Read read,unsigned player,unsigned expected,std::wstring& out) {
    // The timing experiment confirmed a direct UTF-16 string. Never try
    // prefix matches or fallback to another slot when this view fails.
    unsigned field=0,index=0;
    if (player<0x10000 || player>0xffffefff || !read(player+0x20,&index,4) ||
        index!=expected || !read(player+0x14,&field,4) || field<0x10000 ||
        field>0xffffefff || (field&1)) return false;
    wchar_t value[maxName+1]{};
    for (unsigned i=0;i<=maxName;++i) {
        if (!read(field+i*2,value+i,2)) return false;
        if (!value[i]) {
            if (!i) return false;
            out.assign(value,i);
            return true;
        }
    }
    return false;
}

// A visit has a unique local round. Every ADJ2 packet includes its sender's
// full current profile, even when an acknowledgement is seen before HELLO.
// A confirms the complete sorted table. R states that A was seen from all.
// Both are observations of delivery, not a server-side start barrier.
struct Visit {
    Profiles people;
    std::string self,tag,error;
    std::map<std::string,std::set<std::string>> ack,ready;
    Clock lastSent=0,sealedAt=0,closedAt=0;
    unsigned generation=0,tx=0,attempts=0,helloRetries=0;
    bool hello=false,announce=false,ackSent=false,readySent=false,consumed=false;
    bool complete() const { return !consumed && error.empty() && sealedAt!=0; }
    bool seen(const std::map<std::string,std::set<std::string>>& votes,const std::string& id) const {
        auto i=votes.find(tag);
        return i!=votes.end() && i->second.count(id);
    }
    size_t count(const std::map<std::string,std::set<std::string>>& votes) const {
        size_t n=0;
        for (auto& e:people) if (e.first!=self && seen(votes,e.first)) ++n;
        return n;
    }
    bool all(const std::map<std::string,std::set<std::string>>& votes) const {
        return people.size()>=2 && count(votes)+1==people.size();
    }
    void fail(const char* why) { error=why; sealedAt=0; }
    void rebuild() {
        tag=digest(people); ackSent=readySent=false; sealedAt=0; attempts=0;
        std::set<std::string> names;
        for (auto& it:people)
            if (!names.insert(it.second.name).second) fail("duplicate-name");
    }
    // Receive peer announcements while the local sign-in is pending.
    // No placeholder name, vote or AI can leave this state.
    bool waitingName() const { return generation && !people.count(self); }
    void attach(const Profile& own) {
        if (consumed || closedAt || !error.empty() || !waitingName()) return;
        if (!own.valid() || own.id!=self) { fail("bad-local"); return; }
        if (people.size()>=maxHumans) { fail("too-many"); return; }
        people[own.id]=own; rebuild();
    }
    void start(unsigned gen,const Profile& own) {
        *this=Visit{};
        generation=gen; self=own.id;
        if (!canonicalId(self)) { fail("bad-local"); return; }
        if (!own.name.empty()) attach(own);
    }
    void close(Clock now) {
        if (!closedAt) closedAt=now;
    }
    void update(const Profile& own) {
        if (consumed || closedAt || !error.empty()) return;
        if (waitingName()) {
            if (!own.name.empty()) attach(own);
            return;
        }
        if (!own.valid() || own.id!=self || own.round!=people[self].round ||
            own.version<=people[self].version || own.name!=people[self].name) {
            fail("local-change"); return;
        }
        people[self]=own; rebuild(); announce=true;
    }
    void check(Clock now) {
        if (!sealedAt && error.empty() && !consumed && !closedAt &&
            ackSent && readySent && all(ack) && all(ready)) sealedAt=now;
    }
    bool receive(const Packet& m,Clock now) {
        const Profile& p=m.player;
        if (!generation || !error.empty() || consumed || closedAt ||
            p.id==self || !p.valid() || wire(m).empty()) return false;
        auto it=people.find(p.id);
        if (it!=people.end()) {
            const Profile& old=it->second;
            if (p.round<old.round || (p.round==old.round && p.version<old.version)) return false;
            if (p.round==old.round && (p.name!=old.name ||
                (p.version==old.version && p.code!=old.code))) {
                fail("conflicting-profile"); return false;
            }
        } else if (people.size()>=maxHumans) { fail("too-many"); return false; }
        const bool changed=it==people.end() || p.row()!=it->second.row();
        if (changed) {
            people[p.id]=p; rebuild();
            if (!error.empty()) return false;
        }
        if (m.kind=='H') announce=true;
        if (m.kind=='A' || m.kind=='R') {
            if (ack.size()>=128 && !ack.count(m.tag)) { fail("excess-votes"); return false; }
            ack[m.tag].insert(p.id);
            if (m.kind=='R') ready[m.tag].insert(p.id);
        }
        check(now); return true;
    }
    Packet next(Clock now) const {
        if (self.empty() || closedAt || consumed || !error.empty() || !people.count(self)) return {};
        char kind=0;
        if (!hello) kind='H';
        else if (announce) kind='C';
        else if (people.size()==1 && helloRetries<2 && now>=lastSent+retry) kind='H';
        else if (people.size()>1 && !ackSent) kind='A';
        else if (all(ack) && !readySent) kind='R';
        else if (now>=lastSent+retry && attempts<3 && people.size()>1 &&
                 (!sealedAt || attempts==0)) kind=readySent?'R':'A';
        if (!kind) return {};
        return Packet{people.at(self),kind,(kind=='A'||kind=='R')?tag:"-",tx+1};
    }
    void sent(const Packet& m,Clock now) {
        if (consumed || closedAt || m.player.id!=self || !people.count(self) ||
            m.player.row()!=people.at(self).row()) return;
        lastSent=now; tx=m.serial;
        if (m.kind=='H') { if (hello) ++helloRetries; else announce=true; hello=true; }
        if (m.kind=='C') announce=false;
        if (m.tag==tag && (m.kind=='A'||m.kind=='R')) {
            bool& flag=m.kind=='A'?ackSent:readySent;
            if (flag) ++attempts; else attempts=0;
            flag=true;
        }
        check(now);
    }
    const char* take(Clock now,const std::string& code,Snapshot& dst) {
        if (consumed) return "already-used";
        consumed=true;
        if (!generation) return "no-room";
        if (!error.empty()) return "room-conflict";
        if (closedAt && (now<closedAt || now-closedAt>grace)) return "snapshot-expired";
        if (waitingName()) return "local-name-unavailable";
        if (!people.count(self) || people.at(self).code!=code) return "local-config-changed";
        if (!sealedAt || !all(ack) || !all(ready)) return "room-incomplete";
        dst={people,self,tag,sealedAt,closedAt,generation};
        return nullptr;
    }
};
} // namespace merge1
