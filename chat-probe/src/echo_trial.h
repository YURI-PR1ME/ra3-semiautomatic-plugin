#pragma once
#include "chat_probe_protocol.h"

namespace chatprobe {
inline std::string EchoDigits(const std::string& code,const unsigned char* random) {
    std::string s="747";
    for(int i=0;i<5;i++)s+=char('2'+random[i]%8);
    s+=code;
    int mod=0;
    for(char c:s)mod=(mod*10+c-'0')%97;
    int check=98-(mod*100)%97;
    s+=char('0'+check/10);s+=char('0'+check%10);
    return s;
}
inline std::string FormatDigits(const std::string& d) {
    return d.substr(0,3)+" "+d.substr(3,5)+" "+d.substr(8,3)+" "+d.substr(11);
}
// No matching on a chat model token, input buffer, send log or row count.
// A result must contain the complete current trial's payload at a boundary.
inline bool EchoLine(std::string row,const std::string& expected) {
    if(expected.empty() || row.empty() || row.size()>2048)return false;
    // Some controls use a decimal character list. Decode only well-formed runs.
    if(row.find(',')!=std::string::npos &&
       row.find_first_not_of("0123456789,")==std::string::npos) {
        std::string decoded;int value=0,n=0;
        row+=',';
        for(char c:row) {
            if(c==',') {
                if(!n || value>65535)return false;
                decoded+=value<=127?char(value):value==0xff1a?':':'?';
                value=0;n=0;
            } else {
                if(++n>5)return false;
                value=value*10+(c-'0');
            }
        }
        row=decoded;
    }
    auto end=row.find_last_not_of(" \r\n\t");
    if(end==std::string::npos)return false;
    row.resize(end+1);
    if(row.size()<expected.size())return false;
    size_t start=row.size()-expected.size();
    return !row.compare(start,expected.size(),expected) &&
        (!start || std::string(" \t:]>").find(row[start-1])!=std::string::npos ||
         (start>=3 && row.compare(start-3,3,"：")==0));
}
// The list model stores a comma + color after a display value. Only
// discard the documented suffix, never arbitrary text after the CRC.
inline std::string ModelValue(const std::string& s) {
    const auto c=s.rfind(',');
    if(c==std::string::npos || c+1>=s.size() || s.size()-c>12 ||
       s.find(',')!=c)return s;
    size_t i=c+1;
    if(s[i]=='-')++i;
    if(i==s.size() || s.find_first_not_of("0123456789",i)!=std::string::npos)return s;
    return s.substr(0,c);
}
struct EchoTrial {
    std::string round,code,wire,digits,source="-",kind="-";
    uint64_t sentAt=0,digitAt=0;
    int base=-1,digitBase=-1,matchRow=-1;
    bool valid=true;
    void observeCount(int count) {
        if(sentAt && count>=0 && (count<base || (digitAt && count<digitBase)))valid=false;
    }
    bool accept(int row,const std::string& s,const std::string& method) {
        if(!valid || !sentAt || base<0 || row<base || kind=="C")return false;
        if(EchoLine(s,wire))kind="C";
        else if(digitAt && digitBase>=0 && row>=digitBase && kind=="-" &&
                !digits.empty() && (EchoLine(s,FormatDigits(digits)) || EchoLine(s,digits)))kind="N";
        else return false;
        source=method;matchRow=row;
        return true;
    }
};
} // namespace chatprobe
