#pragma once
#include <cwchar>
#include <cwctype>

namespace corona {
inline bool sameName(const wchar_t *a,const wchar_t *b,size_t length) {
    for (size_t i=0;i<length;++i) {
        if (!a[i] || !b[i] || std::towlower(a[i])!=std::towlower(b[i])) return false;
    }
    return true;
}
// The tested client supplies -modConfig <path> -config <path>. An unquoted
// directory may contain spaces. A launch without -modConfig is the Steam
// stock game; the exact tested Corona configuration selects Corona mode.
// Any other or ambiguous configuration is refused instead of guessed.
enum class Edition { Stock, Corona, Unsupported };
inline bool mentionsModConfig(const wchar_t *line) {
    constexpr wchar_t option[]=L"-modConfig";
    for (const wchar_t *s=line;*s;++s) {
        if (towlower(*s)!=towlower(option[0])) continue;
        bool same=true;
        for (size_t i=1;i<sizeof(option)/sizeof(*option)-1;++i) {
            if (!s[i] || towlower(s[i])!=towlower(option[i])) { same=false; break; }
        }
        if (same) return true;
    }
    return false;
}
inline Edition detect(const wchar_t *line) {
    if (!line) return Edition::Unsupported;
    const bool mentions=mentionsModConfig(line);
    if (!mentions) return Edition::Stock;
    bool found=false;
    for (const wchar_t *s=line;*s;) {
        while (iswspace(*s)) ++s;
        const wchar_t *token=s;
        bool quote=false;
        while (*s && (quote || !iswspace(*s))) {
            if (*s==L'"') quote=!quote;
            ++s;
        }
        if (quote) return Edition::Unsupported;
        if (s-token!=10 || !sameName(token,L"-modConfig",10)) continue;
        if (found) return Edition::Unsupported;
        while (iswspace(*s)) ++s;
        const bool quoted=*s==L'"';
        if (quoted) ++s;
        const wchar_t *leaf=s;
        for (;*s && *s!=L'"';++s) {
            if (!quoted && iswspace(*s) && s[1]==L'-') break;
            if (*s==L'\\' || *s==L'/') leaf=s+1;
        }
        if (quoted!=(*s==L'"')) return Edition::Unsupported;
        const wchar_t *end=s;
        if (!quoted) while (end>leaf && iswspace(end[-1])) --end;
        constexpr wchar_t file[]=L"corona_3.259.skudef";
        if (end-leaf!=int(sizeof(file)/sizeof(*file))-1 ||
            !sameName(leaf,file,end-leaf)) return Edition::Unsupported;
        if (quoted) { ++s; if (*s && !iswspace(*s)) return Edition::Unsupported; }
        found=true;
    }
    return found ? Edition::Corona : Edition::Unsupported;
}
inline bool launch(const wchar_t *line) { return detect(line)==Edition::Corona; }

// Stable UI/log codes for this build. No native game data crosses the UI channel.
enum Reason {
    Ok, PlayerIndex, PlayerList, PlayerMismatch, Selection, HumanQueue, AiQueue,
    Dispatch, Recipients, PlayerGroup, TeamData, AiSelection, TeamSelect,
    Resolve, AddGroup, Commands, Connection, Production, UnsupportedMod, DispatchArgs, DispatchReturn,
    HumanRoute, QueueIdentity, AiRoute
};
inline const char *name(Reason reason) {
    constexpr const char *names[]={"ok","player-index","player-list","player-mismatch",
        "selection","human-queue","ai-queue","dispatch","recipients","player-group",
        "team-data","ai-selection","team-select","resolver","group-list","commands",
        "connection","production","mod","dispatch-args","dispatch-return",
        "human-route","queue-identity","ai-route"};
    static_assert(sizeof(names)/sizeof(*names)==AiRoute+1);
    return reason>=Ok && reason<=AiRoute ? names[reason] : "unknown";
}
inline const wchar_t *message(long reason) {
    switch (reason) {
        case PlayerIndex: return L"玩家编号未确认";
        case PlayerList: return L"玩家列表未就绪";
        case PlayerMismatch: return L"玩家归属不匹配";
        case Selection: return L"选择接口不兼容";
        case HumanQueue: return L"玩家指令队列不兼容";
        case HumanRoute: return L"玩家指令来源未确认";
        case QueueIdentity: return L"玩家与 AI 队列未能区分";
        case AiRoute: return L"AI 指令接收方未确认";
        case AiQueue: return L"AI 指令队列不兼容";
        case Dispatch: return L"指令分发不兼容";
        case DispatchArgs: return L"分发参数不兼容";
        case DispatchReturn: return L"分发返回不兼容";
        case Recipients: return L"指令接收组不兼容";
        case PlayerGroup: return L"玩家选组不兼容";
        case TeamData: return L"数字编队不兼容";
        case AiSelection: return L"AI 选组不兼容";
        case TeamSelect: return L"编队选择不兼容";
        case Resolve: return L"单位识别不兼容";
        case AddGroup: return L"命令组不兼容";
        case Commands: return L"移动或停止指令不兼容";
        case Connection: return L"指挥隔离初始化失败";
        case Production: return L"生产接口不兼容";
        case UnsupportedMod: return L"未确认运行环境（仅支持原版 1.12 与日冕 3.259）";
        default: return L"指挥隔离未就绪";
    }
}
}
