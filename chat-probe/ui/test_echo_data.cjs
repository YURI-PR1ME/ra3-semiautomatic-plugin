const fs = require("fs");
const vm = require("vm");
const assert = require("node:assert/strict");
const ctx = {};
vm.runInNewContext(fs.readFileSync(__dirname + "/echo_data.as","utf8"),ctx);
let data = "player: 747 44444 102 78";
const cell={data:"wrong",getData(){return {data}}};
const list={getGreatestColumnDataCount(){return 2},m_entryClips:[
    {m_elementList:[{getData(){return {data:"$CHAT_TEXT_LOCAL0"}}}]},
    {m_elementList:[cell]}
]};
const chat={uiScrollingTextBox:list,m_chatMode:1};
assert(ctx.bindEcho08(chat));
assert.equal(chat.adjEcho08Data("1"),"D8:line:747 44444 102 78");
assert.equal(chat.adjEcho08Data(0),"D8:token");
assert.equal(chat.adjEcho08Data(2),"D8:missing");
assert.equal(chat.adjEcho08Data(-1),"D8:invalid");
assert.equal(chat.adjEcho08Data("abc"),"D8:invalid");
data="普通聊天";
assert.equal(chat.adjEcho08Data(1),"D8:value");
data="玩家：ADJ1|C|sample";
assert.equal(chat.adjEcho08Data(1),"D8:line:ADJ1|C|sample");
data=undefined;
assert.equal(chat.adjEcho08Data(1),"D8:empty");
chat.m_chatMode=0;
assert.equal(chat.adjEcho08Data(1),"D8:invalid");
console.log("PASS 0.8 AS2 source under mock UI: returned .data, missing controls, channel, token, ordinary chat");
