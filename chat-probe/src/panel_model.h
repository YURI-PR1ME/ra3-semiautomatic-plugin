#pragma once
#include "chat_probe_protocol.h"
#include <sstream>
namespace chatprobe {
struct PanelModel {
    std::string state="opening",self="-",ownCode="-",nick="-",code="-",tag="-";
    uint32_t ownVersion=0,version=0;
    int sent=0,notices=0,rows=-1,bad=0,echoes=0,joins=0,accepted=0,draft=0;
    bool update(const std::string& line,unsigned long pid) {
        // Require the structured record at the start of the log payload.
        // Other lines (including input echoes and SENT) are never parsed.
        std::string header=" pid="+std::to_string(pid)+" tid=";
        if(line.size()<32 || line.compare(24,header.size(),header)!=0)return false;
        auto pos=line.find_first_not_of("0123456789",24+header.size());
        if(pos==std::string::npos || line.compare(pos,7," VIEW6 ")!=0)return false;
        std::istringstream in(line.substr(pos+7));
        PanelModel next;
        if(!(in>>next.state>>next.self>>next.ownCode>>next.ownVersion
                >>next.nick>>next.code>>next.version>>next.tag
                >>next.sent>>next.notices>>next.rows>>next.bad>>next.echoes
                >>next.joins>>next.accepted>>next.draft))return false;
        if(next.state=="config" && (!ValidConfigCode(next.code) || next.version==0 ||
            next.nick=="-" || next.tag.size()!=6))return false;
        *this=next;
        return true;
    }
};
}
