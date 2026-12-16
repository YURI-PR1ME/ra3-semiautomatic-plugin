#pragma once
// Included inside namespace orders. Only the match thread owns TaskState.
// The UI posts one serial-tagged click and reads an atomic status snapshot.
struct TaskState {
    bool enabled=false;
    tactics::Mission mission{};
    tactics::Squad observed{};
    Ids recipients{},delivered{};
    void *queued=nullptr,*delivering=nullptr;
    U expected=0,lastFrame=0,revision=0,queuedRevision=0;
    U pausedFrame=0;
    bool suspended=false;
};
static TaskState task;
static volatile LONG taskClick=0, taskView=0;
static void publishTask() {
    auto &m=task.mission;
    U view=task.enabled ? 1u | U(m.waiting)<<1 | U(m.phase)<<4 |
                          U(m.notice)<<8 | m.squad.count<<12 : 0u;
    InterlockedExchange(&taskView,LONG(view));
}
static void resetTactics() {
    task={};
    InterlockedExchange(&taskClick,0);
    publishTask();
}
static void enableTactics() {
    task.enabled=tacticalBuild(hotkeys::readGame);
    Log("tactics: match=%u supported=%u",local.serial,U(task.enabled));
    publishTask();
}
static bool taskClock(U &frame);
static bool taskMember(handoff::Ref);
static void pauseTactics(bool pause) {
    auto &m=task.mission;
    if (pause) {
        if (task.queued && task.queuedRevision==task.revision) m.send=true;
        ++task.revision;
        m.cancel(tactics::Notice::Normal);
        task.suspended=m.phase!=tactics::Phase::Idle && taskClock(task.pausedFrame);
    } else if (task.suspended) {
        U frame=0;
        if (taskClock(frame)) m.started+=frame-task.pausedFrame;
        task.suspended=false;
        // Rights may have changed during the pause.
        m.squad.prune(taskMember);
        if (!m.squad.count) m.end(tactics::Notice::Empty);
    }
    InterlockedExchange(&taskClick,0);
    publishTask();
}
static bool taskMember(handoff::Ref r) {
    if (g_ctrl->curMode==MODE_SELECTED) {
        const auto *grant=hotkeys::delegated.find(r.id);
        if (!grant || grant->role!=handoff::Role::Unit || grant->object!=r.object) return false;
    } else if (hotkeys::control.has(r)) return false;
    return tactics::fighter(hotkeys::readGame,local.player,r);
}
static bool taskClock(U &frame) {
    U logic=0;
    return handoff::word(hotkeys::readGame,gameLogic,logic) && sel::valid(logic) &&
           handoff::word(hotkeys::readGame,logic+0x50,frame);
}
static bool taskFocused() {
    return hotkeys::foregroundGame() && !hotkeys::pressed(VK_ESCAPE);
}
static void taskInput() {
    using tactics::Command;
    const auto now=U(GetTickCount());
    auto &m=task.mission;
    const U click=U(InterlockedExchange(&taskClick,0));
    if (!click && m.waiting==Command::None) return;
    const bool focused=taskFocused();
    m.expire(focused,now);
    if (focused && click && (click>>4)==(local.serial&0x0fffffffu)) {
        Command op=Command(click&15);
        if (op==Command::Free) ++task.revision;
        if (op>=Command::Assault && op<=Command::Free) m.click(op,now);
        else m.cancel(tactics::Notice::Cancelled);
        Log("tactics: click=%u waiting=%u phase=%u",U(op),U(m.waiting),U(m.phase));
    }
    publishTask();
}
static void collectSquad(tactics::Squad &out) {
    auto add=[&](handoff::Ref ref) {
        if (taskMember(ref)) out.remember(ref);
    };
    if (g_ctrl->curMode==MODE_SELECTED) {
        const auto &list=hotkeys::delegated;
        for (U i=0;i<list.count;++i) add(list.tracked[i]);
    } else {
        // Only friendly identities already seen in native AI groups, plus
        // explicitly selected AI-owned fighters. Never enumerate the world.
        task.observed.prune(taskMember);
        out=task.observed;
        sel::Snapshot s{};
        if (sel::sample(hotkeys::readGame,s)==sel::ready && s.local==local.player) {
            for (U i=0;i<s.count;++i) {
                auto &x=s.rows[i];
                if (x.marked && x.owner==local.player && x.back==x.drawable)
                    add({x.id,x.object});
            }
        }
    }
}
// Only an explicitly armed task can consume a normal local pointer order.
// The native dispatcher ignores the empty original command group. A separate
// AI message will use its own roster and leave Player's selection untouched.
static bool captureTarget(void *msg,U kind,U queue) {
    using namespace tactics;
    if (!task.enabled || g_ctrl->aiPaused || !pointerOrder(kind) || !queue ||
        (!taskClick && task.mission.waiting==Command::None)) return false;
    U human=0;
    if (!handoff::word(hotkeys::readGame,humanQueue,human) || queue!=human) return false;
    taskInput();
    auto &m=task.mission;
    if (m.waiting==Command::None) return false;
    Header h{}; Target target{}; U frame=0;
    if (!SafeRead(static_cast<char*>(msg)+8,&h) || h.index!=local.index || h.kind!=kind ||
        !handoff::current(hotkeys::readGame,hotkeys::match) || !taskClock(frame) ||
        !decode(hotkeys::readGame,h,m.waiting,target)) {
        m.cancel(Notice::Invalid);
        Log("tactics: rejected target kind=%03X",kind);
    } else {
        Squad members{};
        collectSquad(members);
        if (m.start(hotkeys::readGame,members,target,frame)) ++task.revision;
        Log("tactics: target kind=%03X object=%u members=%u phase=%u",kind,
            target.id,members.count,U(m.phase));
    }
    publishTask();
    return true;
}

#ifdef RA3_ORDERS_TEST
static void *(*testPost)(U,const tactics::Target&)=nullptr;
static void *postTask(U kind,const tactics::Target &target) {
    return testPost ? testPost(kind,target) : nullptr;
}
#else
// Use the native skirmish queue and its typed argument builders. Its owner
// allocates, dispatches and destroys the message. No retained argument pointers.
static void *postTask(U kind,const tactics::Target &target) {
    using Make=void* (__attribute__((thiscall)) *)(void*,U);
    using Number=void (__attribute__((thiscall)) *)(void*,U);
    using Vector=void (__attribute__((thiscall)) *)(void*,const tactics::Point*);
    const U manager=hotkeys::match.manager;
    U owner=0,queue=0;
    if (!handoff::word(hotkeys::readGame,manager+0x8a8,owner) || owner!=local.player ||
        !handoff::word(hotkeys::readGame,aiQueue,queue) || !sel::valid(queue)) return nullptr;
    void *msg=reinterpret_cast<Make>(makeAiOrder)(reinterpret_cast<void*>(manager),kind);
    if (!msg) return nullptr;
    if (kind==tactics::attack) {
        reinterpret_cast<Number>(addId)(msg,target.id);
    } else if (kind!=tactics::stop) {
        reinterpret_cast<Vector>(addPoint)(msg,&target.point);
        if (kind==tactics::guard) reinterpret_cast<Number>(addInt)(msg,0);
    }
    return msg;
}
#endif

static void tacticalPulse() {
    using namespace tactics;
    if (!task.enabled || !active() || g_ctrl->aiPaused) return;
    taskInput();
    auto &m=task.mission;
    if (m.phase==Phase::Idle || task.queued) return;
    U frame=0;
    if (!taskClock(frame) || frame==task.lastFrame) return;
    task.lastFrame=frame;
    if (!handoff::current(hotkeys::readGame,hotkeys::match)) {
        m.end(Notice::Failed); publishTask(); return;
    }
    m.step(hotkeys::readGame,taskMember,frame);
    if (m.send) {
        Target payload=m.target;
        if (m.phase==Phase::Rally) payload.point=m.rally;
        task.expected=m.kind();
        task.queuedRevision=task.revision;
        task.queued=postTask(task.expected,payload);
        m.send=false;
        if (!task.queued) m.end(Notice::Failed);
        Log("tactics: post kind=%03X count=%u frame=%u ok=%u",task.expected,
            m.squad.count,frame,U(task.queued!=nullptr));
    }
    publishTask();
}
static bool dispatchTask(const Engine &e,void *logic,void *msg,U flag,const Header &h) {
    using namespace tactics;
    if (!task.enabled || !task.queued || task.queued!=msg) return false;
    task.queued=nullptr;
    // A queued message cancelled by pause/replacement must never fall back
    // to the AI's incidental selection, even after an immediate resume.
    if (task.queuedRevision!=task.revision || g_ctrl->aiPaused) return true;
    auto &m=task.mission;
    U queue=0;
    if (h.kind!=task.expected || h.kind!=m.kind() || !h.queue ||
        !handoff::word(hotkeys::readGame,aiQueue,queue) || h.queue!=queue ||
        !handoff::current(hotkeys::readGame,hotkeys::match)) {
        m.end(Notice::Failed); publishTask(); return true;
    }
    m.squad.prune(taskMember);
    task.recipients.size=0;
    for (U i=0;i<m.squad.count;++i) task.recipients.add(m.squad.tracked[i].id);
    task.delivered.size=0;
    if (task.recipients.size) {
        void *previous=local.inFlight;
        local.inFlight=task.delivering=msg;
        e.process(logic,msg,flag);
        task.delivering=nullptr;
        local.inFlight=previous;
    }
    Log("tactics: delivered kind=%03X eligible=%u filled=%u",h.kind,m.squad.count,task.delivered.size);
    if (m.phase==Phase::Release) m.end(Notice::Normal);
    else if (!task.delivered.size) m.end(Notice::Empty);
    else m.squad.prune([](handoff::Ref r){return task.delivered.contains(r.id);});
    publishTask();
    return true;
}
