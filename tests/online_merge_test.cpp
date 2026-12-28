#define RA3_ONLINE_BETA 1
#define RA3_ONLINE_MERGE 1
#include "../src/online_merge.h"
#include "online_world.h"
#include <cassert>
#include <iostream>
#include <fstream>
using namespace merge1;

static Profile user(int i,std::string name,std::string code="102",int gen=1) {
    return {encode(std::string(16,char('A'+i))),roomproto::Hex32(gen)+roomproto::Hex32(i),
            name,code,1};
}
static Packet roundTrip(const Packet& m) {
    const std::string s=wire(m);
    assert(!s.empty() && s.size()<=160);
    std::wstring line(s.begin(),s.end());
    line+=L"chat tail";
    Packet clone;std::string raw;
    assert(decode(line.data(),line.size(),clone,raw));
    assert(raw==s && wire(clone)==s);
    assert(!decode(line.data(),s.size()-1,clone,raw));
    line[1]=L'X';
    assert(!decode(line.data(),line.size(),clone,raw));
    return clone;
}
static void pump(std::vector<Visit>& v,Clock& now,int ticks=15,bool drop=false) {
    // Reverse scan order, one round of missing packets, different entry times.
    for (int t=0;t<ticks;t++) {
        std::vector<Packet> batch;
        now+=600;
        for (auto& w:v) {
            Packet m=w.next(now);
            if (!m.kind) continue;
            batch.push_back(roundTrip(m));
            w.sent(m,now);
        }
        for (size_t i=0;i<v.size();++i) {
            for (auto it=batch.rbegin();it!=batch.rend();++it) {
                if (drop && (t==0 || (i==0 && t==2))) continue;
                if (it->player.id!=v[i].self) v[i].receive(*it,now);
            }
        }
    }
}
static void verifyPair(std::string a,std::string b,bool swap) {
    Clock time=123;
    auto one=user(1,"Alpha",a),two=user(2,"Alpha1",b);
    std::vector<Visit> v(2);
    v[0].start(1,one); v[1].start(7,two);
    pump(v,time,16,true);
    assert(v[0].complete() && v[1].complete() && v[0].tag==v[1].tag);
    std::vector<Seat> seats{{swap?9u:2u,L"Alpha"},{swap?2u:9u,L"Alpha1"}};
    Table result[2];
    for (int i=0;i<2;++i) {
        if (!i) v[i].close(time);
        Snapshot snap;
        assert(!v[i].take(time+2000,i?b:a,snap));
        assert(v[i].take(time+4000,i?b:a,snap));
        assert(!bindTable(snap,seats,seats[i].slot,result[i]));
        Table wrong;
        assert(bindTable(snap,seats,seats[1-i].slot,wrong));
        assert(bindTable(snap,{{2,L"Alpha"},{9,L"Alpha"}},seats[i].slot,wrong));
        assert(bindTable(snap,{{2,L"Alpha"}},2,wrong));
        assert(!wrong.mask && !wrong.enabled);
    }
    for (const auto& table:result) {
        assert(table.mask==((1u<<9)|(1u<<2)));
        assert(table.ids[seats[0].slot]==one.id && table.ids[seats[1].slot]==two.id);
        assert(table.cfg[seats[0].slot].code()==one.settings().code());
        assert(table.cfg[seats[1].slot].code()==two.settings().code());
        assert(table.enabled==((a[0]=='1'?1u<<seats[0].slot:0u)|(b[0]=='1'?1u<<seats[1].slot:0u)));
    }
}
int main(int argc,char** argv) {
    static_assert(STATUS_VERSION==49 && sizeof(wchar_t)==2);
    const std::string stamp="2026-12-27 23:45:54.044";
    const std::string prefix="["+stamp+"] [info] InGameApi setting ingame nickname to ";
    assert(signedInName(prefix+"Alpha\r\n",stamp)=="Alpha");
    assert(signedInName(prefix+"Alpha\r\n","2026-12-27 23:45:54.045").empty());
    assert(signedInName(prefix+"Alpha\r\n"+prefix+"Beta\n"+prefix+"Partial",stamp)=="Beta");
    assert(signedInName(prefix+std::string(49,'X')+"\n",stamp).empty());
    assert(componentLogDir(L"D:\\Games\\RA3BattleNetData\\Contents\\NativeDll.dll")==
           L"D:\\Games\\RA3BattleNetData\\Logs");
    assert(componentLogDir(L"D:\\Games\\RA3BattleNetData\\NativeDll.dll")==
           L"D:\\Games\\RA3BattleNetData\\Logs");
    assert(componentLogDir(L"NativeDll.dll").empty());
    auto archived=parseSignIn(prefix+"Alpha\r\n",stamp);
    auto fresh=parseSignIn("[2026-12-27 23:45:54.045] [info] InGameApi setting ingame nickname to Beta\r\n",stamp);
    assert(selectName({},archived,"Manual","File").name=="Alpha");
    assert(selectName({},archived,"","").source=="battlenet-old");
    assert(selectName(fresh,archived,"","").name=="Beta");
    assert(selectName(parseSignIn(prefix+"Old\n","2026-12-28 00:00:01.000"),{},"","").name.empty());
    assert(selectName({},{},"Manual","File").name=="Manual");
    assert(selectName({},{},"","File").name=="File");
    assert(selectName({},{},"","Alpha\nBeta").name.empty());
    assert(parseSignIn("\xef\xbb\xbf"+prefix+"Alpha\n",stamp).name=="Alpha");
    CtrlBlock ctrl{};
    ctrl.magic=CTRL_MAGIC; ctrl.version=STATUS_VERSION; ctrl.process=123; ctrl.installed=1;
    char fallback[52]{};
    assert(!SetFallbackName(&ctrl,1,"Incorrect"));
    assert(!SetFallbackName(&ctrl,123,std::string(49,'A').c_str()));
    assert(SetFallbackName(&ctrl,123,"Alpha") && ReadFallbackName(&ctrl,fallback));
    assert(std::string(fallback)=="Alpha");
    ctrl.nameBusy=1;
    assert(!SetFallbackName(&ctrl,123,"Beta") && !ReadFallbackName(&ctrl,fallback));
    ctrl.nameBusy=0;
    assert(SetFallbackName(&ctrl,123,"") && ReadFallbackName(&ctrl,fallback) && !fallback[0]);
    if (argc==3) {
        std::ifstream log(argv[1],std::ios::binary),refs(argv[2]);
        std::string name; std::getline(refs,name);
        const std::string lines((std::istreambuf_iterator<char>(log)),{});
        assert(!name.empty() && signedInName(lines,"2026-12-27 23:45:35.000")==name);
        puts("PASS: archived sign-in equals prior in-game alias");
    }
    OnlineWorld world;
    auto read=[&](U addr,void* dst,size_t n){return world.read(addr,dst,n);};
    std::wstring text;
    world.put(world.a+0x14,0x14000);
    assert(!readName(read,world.a,2,text));
    const wchar_t sample[]=L"Alpha1";
    for(unsigned j=0;j<sizeof(sample);++j) world.mem[0x14000+j]=reinterpret_cast<const unsigned char*>(sample)[j];
    assert(readName(read,world.a,2,text) && text==sample);
    assert(!readName(read,world.a,3,text));
    std::vector<std::string> all;
    for (int e=0;e<2;e++) for (int m=0;m<2;m++) for (int d=0;d<4;d++)
        all.push_back(std::to_string(e)+std::to_string(m)+std::to_string(d));
    for (auto& a:all) for (auto& b:all) for (bool swap:{true,false}) verifyPair(a,b,swap);
    auto a=user(1,"Alpha"),b=user(2,"Alpha1","113"),c=user(3,u8"副官乙","003");
    Profiles pair{{a.id,a},{b.id,b}};
    const auto unsupported=digest(pair);
    tacticalSupport=true;
    assert(unsupported!=digest(pair));
    // Delayed name, peer already done advertising. The unnamed client can
    // receive, then uses its latest preference to start a normal exchange.
    Clock now=10;
    auto missing=b; missing.name.clear();
    std::vector<Visit> pending(2);
    pending[0].start(1,a); pending[1].start(1,missing);
    pump(pending,now,28);
    assert(pending[1].waitingName() && pending[1].people.count(a.id));
    assert(!pending[1].next(now).kind && !pending[1].complete());
    auto noName=pending[1]; Snapshot unused;
    assert(std::string(noName.take(now,b.code,unused))=="local-name-unavailable");
    missing.code="102"; ++missing.version;
    pending[1].update(missing);
    assert(!pending[1].next(now).kind);
    missing.name=b.name;
    pending[1].attach(missing);
    assert(pending[1].next(now).kind=='H');
    pump(pending,now,25);
    assert(pending[0].complete() && pending[1].complete() && pending[0].tag==pending[1].tag);
    assert(pending[0].people.at(b.id).code=="102");
    pending[1].start(2,missing);
    assert(pending[1].people.size()==1 && !pending[1].complete());
    auto duplicateOnAttach=missing;
    duplicateOnAttach.name.clear();
    auto& late=pending[1]; late.start(3,duplicateOnAttach);
    assert(late.receive({a,'H',"-",1},now));
    duplicateOnAttach.name=a.name;
    late.attach(duplicateOnAttach);
    assert(!late.error.empty() && !late.next(now).kind);
    puts("PASS: merge1.1 custom install, log rotation, name fallback, late recovery in room, stale and duplicate names");
    std::vector<Visit> group(2);
    group[0].start(1,a);pump(group,now,3);
    group[1].start(2,b);pump(group,now);
    assert(group[0].complete() && group[1].complete());
    // One end can miss the last confirmation, even while the other is
    // ready. Never let its incomplete table create a subset of the slots.
    Visit left,right;
    left.start(1,a); right.start(1,b);
    for (int i=0;i<4;++i) {
        now+=600;
        Packet x=roundTrip(left.next(now)),y=roundTrip(right.next(now));
        left.sent(x,now); right.sent(y,now);
        if (x.kind!='R') assert(right.receive(x,now));
        assert(left.receive(y,now));
    }
    assert(left.complete() && !right.complete());
    Snapshot partial;
    Visit missed=right;
    assert(missed.take(now,b.code,partial) && partial.players.empty());
    now+=retry;
    Packet resend=roundTrip(left.next(now));
    assert(resend.kind=='R');
    left.sent(resend,now);
    assert(right.receive(resend,now) && right.complete());
    const std::string before=group[0].tag;
    group.emplace_back();group[2].start(5,c);pump(group,now);
    for (auto& w:group) assert(w.complete() && w.tag!=before && w.tag==group[0].tag);
    Profile changed=b; changed.code="102";changed.version=2;
    group[1].update(changed);assert(!group[1].complete());
    pump(group,now);
    for (auto& w:group) {
        assert(w.complete() && w.people.at(b.id).code=="102");
        assert(!w.receive({b,'C',"-",7},now));
    }
    auto oldRound=changed;
    changed=user(2,"Alpha1","113",7); group[1].start(10,changed);
    pump(group,now);
    for(auto& w:group) {
        assert(w.complete() && w.people.at(b.id).round==changed.round);
        assert(!w.receive({oldRound,'H',"-",1},now));
    }
    Snapshot s; Table table;
    auto expired=group[0]; expired.close(now); assert(expired.take(now+grace+1,"102",s));
    auto mismatch=group[1];assert(mismatch.take(now,"102",s));
    auto conflict=group[0];auto bad=changed;bad.code="000";
    assert(!conflict.receive({bad,'C',"-",22},now) && !conflict.complete());
    auto incomplete=group[0]; incomplete.ready.clear();assert(incomplete.take(now,"102",s));
    std::vector<Seat> seats{{2,L"Alpha1"},{7,L"副官乙"},{10,L"Alpha"}};
    assert(!group[0].take(now,"102",s) && !bindTable(s,seats,10,table));
    assert(table.cfg[7].enabled==0 && table.cfg[2].code()==113);
    const auto okTag=table.tag;
    s.tag="bad";assert(bindTable(s,seats,10,table) && table.tag==okTag);
    Visit duplicate;duplicate.start(2,a);
    assert(!duplicate.receive({user(2,"Alpha"),'C',"-",1},now) && !duplicate.error.empty());
    auto longest=user(7,std::string(48,'B'));longest.version=0xffffffffu;
    roundTrip({longest,'R',roomproto::RosterRoundId({"abc"}),0xffffffffu});
    longest.name+="Z";assert(wire({longest,'H',"-",1}).empty());
    std::vector<Visit> full(maxHumans);
    for (unsigned i=0;i<maxHumans;++i) full[i].start(i+1,user(i,"player"+std::to_string(i)));
    pump(full,now,9);
    for (auto& w:full) assert(w.complete() && w.tag==full[0].tag);
    puts("PASS: merge1 512 two-client permutations, mixed/disabled, names, wires, late join, rejoin, stale, conflicting, snapshots and 18 simulated clients");
}
