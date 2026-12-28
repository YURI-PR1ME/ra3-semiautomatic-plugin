// Merge-only adapter. No additional engine entry points are installed.
// The panel and timer can request actions. Only a dispatched human event
// changes a mission; clocks and player validation run on the game thread.
static void publishTactics() {
    const bool live=merge1::tacticalSupport && localSlotCurrent();
    InterlockedExchange(&orders::taskView,live?LONG(g_slots[g_localIndex].task.view()):0);
}

static void requestTactics(U frame) {
    using namespace onlineTask;
    if (!merge1::tacticalSupport) return;
    Slot& s=g_slots[g_localIndex];
    if (orders::taskPending && frame-g_pendingAt>=150) {
        Log("online: task-timeout seq=%u frame=%u slot=%u tag=%08X",
            g_matchSerial,frame,g_localIndex,U(orders::taskPending));
        InterlockedExchange(&orders::taskPending,0);
        InterlockedExchange(&orders::taskError,1);
    }
    const bool focus=g_panelVisible && foregroundGame() && !pressed(VK_ESCAPE);
    if (!focus) InterlockedExchange(&g_cancelAim,1);
    if (orders::taskPending) return;
    const bool cancel=InterlockedExchange(&g_cancelAim,0)!=0;
    const U click=U(InterlockedExchange(&orders::taskClick,0));
    if (s.paused || !g_ctrl || g_ctrl->state!=SETUP_READY) return;
    Command op=Command::None;
    if (!cancel) {
        if (!click || (click>>4)!=(g_matchSerial&0x0fffffffu)) return;
        op=Command(click&15);
        if (op>Command::Free) return;
    }
    if (op==Command::None && !s.task.aiming()) return;
    if (op==s.task.mission.waiting) op=Command::None;
    U data[maxExtra+1]{};
    U count=1;
    // Explicitly selected extras are sampled once on the sender. The
    // simulation only sees their IDs when this event comes back to all peers.
    if (op!=Command::Free && op!=Command::None && !s.selected) {
        sel::Snapshot view{};
        if (sel::sample(readGame,view)==sel::ready && view.local==s.match.player) {
            orders::Ids seen{};
            for (U i=0;i<view.count;++i) {
                const auto& x=view.rows[i];
                if (!x.marked || x.owner!=s.match.player || x.back!=x.drawable ||
                    !x.id || x.id==0xffffffffu || seen.contains(x.id)) continue;
                if (count>maxExtra) {
                    InterlockedExchange(&orders::taskError,2);
                    Log("online: task-input-limit seq=%u frame=%u slot=%u",g_matchSerial,frame,g_localIndex);
                    return;
                }
                seen.add(x.id);
                data[count++]=x.id;
            }
        }
    }
    g_clickSerial=g_clickSerial%65535+1;
    data[0]=tag(g_clickSerial,op);
    if (!enqueuePending(group,data,count)) {
        InterlockedExchange(&orders::taskError,1);
        return;
    }
    g_pendingAt=frame;
    InterlockedExchange(&orders::taskPending,LONG(data[0]));
    InterlockedExchange(&orders::taskError,0);
    Log("online: task-input seq=%u frame=%u slot=%u op=%u tag=%08X extra=%u",
        g_matchSerial,frame,s.match.index,U(op),data[0],count-1);
}

static bool acceptTactics(U msg,const orders::Header& h) {
    using namespace onlineTask;
    Click click;
    const auto result=parse(readGame,h,click);
    if (result==Parse::Other) return false;
    const U one=1,frame=gameFrame();
    if (!SafeWrite(msg+0x14,&one,sizeof one) || result!=Parse::Valid) {
        Log("online: task-invalid seq=%u frame=%u slot=%u",g_matchSerial,frame,h.index);
        return true;
    }
    auto& s=g_slots[h.index];
    auto& task=s.task;
    if (h.index==g_localIndex)
        InterlockedCompareExchange(&orders::taskPending,0,LONG(click.word));
    const auto op=click.command();
    const bool apply=merge1::tacticalSupport && s.active && !s.paused &&
        task.lastWord!=click.word && online::current(readGame,s.match);
    if (apply) {
        g_uiLastSlot.store(h.index);
        g_uiLastGroup.store(256+U(op));
        g_uiLastFrame.store(frame);
        g_uiEvents.fetch_add(1);
        task.lastWord=click.word;
        task.click(op,frame);
        if (task.aiming() && !s.selected && click.extra.size) {
            handoff::Box box{};
            resolveSelection(click.extra.data,click.extra.size,s.match.player,box);
            for (U i=0;i<box.count;++i) {
                Ref ref{box.rows[i].id,box.rows[i].object};
                if (member(readGame,s,ref)) task.picked.remember(ref);
            }
        }
        s.record(frame); s.record(click.word); s.record(hash(task.picked));
    }
    Log("online: task-click seq=%u frame=%u slot=%u op=%u tag=%08X applied=%d picked=%u trace=%08X",
        g_matchSerial,frame,h.index,U(op),click.word,int(apply),task.picked.count,hash(task.picked));
    publishTactics();
    return true;
}

// The native pointer order has already travelled over the same game stream.
// Consume it only for its own armed slot, never the AI queue or another human.
static bool captureTactics(Slot& s,void* msg,U queue,U kind) {
    if (!merge1::tacticalSupport || !s.task.aiming() || !tactics::pointerOrder(kind)) return false;
    U human=0;
    orders::Header h{};
    if (!queue || !wordGame(ra3build::humanQueue,&human) || queue!=human ||
        !SafeRead(static_cast<const unsigned char*>(msg)+8,&h) || h.kind!=kind ||
        h.queue!=human || !online::current(readGame,s.match)) return false;
    auto& task=s.task;
    const U frame=gameFrame(),op=U(task.mission.waiting),prev=task.version;
    if (!task.capture(readGame,s,h,frame)) return false;
    const auto& m=task.mission;
    const bool started=task.version!=prev;
    U coords[3]{};
    if (started) std::memcpy(coords,&m.target.point,sizeof coords);
    const U trace=onlineTask::hash(m.squad);
    s.record(frame); s.record(op); s.record(trace);
    for (auto w:coords) s.record(w);
    Log("online: task-target seq=%u frame=%u slot=%u op=%u kind=%03X started=%d phase=%u notice=%u target=%u xyz=%08X,%08X,%08X members=%u trace=%08X",
        g_matchSerial,frame,h.index,op,kind,int(started),U(m.phase),U(m.notice),
        started?m.target.id:0,coords[0],coords[1],coords[2],m.squad.count,trace);
    publishTactics();
    return true;
}

static void tickTactics(U frame) {
    if (!merge1::tacticalSupport) return;
    for (U i=2;i<kMaxSlots;++i) {
        Slot& s=g_slots[i];
        if (!s.active || s.paused) continue;
        auto& task=s.task;
        auto& m=task.mission;
        if (task.expire(frame))
            Log("online: task-expire seq=%u frame=%u slot=%u",g_matchSerial,frame,i);
        if (task.queued) {
            if (!task.overdue && frame-task.queuedAt>=90) {
                task.overdue=true;
                Log("online: task-timeout seq=%u frame=%u slot=%u kind=%03X",g_matchSerial,frame,i,task.queuedKind);
            }
            continue;
        }
        if (m.phase==tactics::Phase::Idle) continue;
        if (!online::current(readGame,s.match)) { m.end(tactics::Notice::Failed); continue; }
        const auto before=m.phase;
        auto allow=[&](handoff::Ref r){ return onlineTask::member(readGame,s,r); };
        const bool posted=task.pulse(readGame,allow,frame,[&](U kind,const tactics::Target& aim){
            return orders::postForPlayer(readGame,s.match.manager,s.match.player,kind,aim);
        });
        if (posted) {
            s.record(frame); s.record(task.queuedKind); s.record(onlineTask::hash(m.squad));
            Log("online: task-post seq=%u frame=%u slot=%u kind=%03X members=%u trace=%08X ok=%d",
                g_matchSerial,frame,i,task.queuedKind,m.squad.count,onlineTask::hash(m.squad),int(task.queued!=nullptr));
        } else if (before!=m.phase) {
            Log("online: task-end seq=%u frame=%u slot=%u notice=%u",g_matchSerial,frame,i,U(m.notice));
        }
    }
    publishTactics();
}

template<class Forward>
static bool dispatchTactics(Slot& s,void* msg,const orders::Header& h,Forward forward) {
    auto& task=s.task;
    if (!task.queued || msg!=task.queued) return false;
    task.queued=nullptr;
    const U frame=gameFrame();
    if (s.paused || task.queuedVersion!=task.version) {
        Log("online: task-obsolete seq=%u frame=%u slot=%u kind=%03X",g_matchSerial,frame,h.index,h.kind);
        return true;
    }
    U queue=0;
    if (!task.validDelivery(h.kind) || !h.queue ||
        !wordGame(ra3build::aiQueue,&queue) || queue!=h.queue) {
        task.mission.end(tactics::Notice::Failed);
        Log("online: task-invalid seq=%u frame=%u slot=%u kind=%03X",g_matchSerial,frame,h.index,h.kind);
        publishTactics();
        return true;
    }
    task.prepare([&](handoff::Ref r){return onlineTask::member(readGame,s,r);});
    if (task.recipients.size) {
        auto* previousMsg=g_inFlightMsg;
        auto* previousSlot=g_inFlightSlot;
        g_inFlightSlot=&s;
        g_inFlightMsg=task.delivering=msg;
        forward();
        task.delivering=nullptr;
        g_inFlightMsg=previousMsg;
        g_inFlightSlot=previousSlot;
    }
    U trace=0;
    for (U i=0;i<task.delivered.size;++i) trace=trace*16777619u+task.delivered.data[i];
    Log("online: task-deliver seq=%u frame=%u slot=%u kind=%03X eligible=%u filled=%u trace=%08X",
        g_matchSerial,frame,h.index,h.kind,task.recipients.size,task.delivered.size,trace);
    task.finish();
    publishTactics();
    return true;
}
