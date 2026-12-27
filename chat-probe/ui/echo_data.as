// Optional AS2 source for an owner-built room UI. Bind once at setup
// after chatComponent is initialized. The stock UI has no such method.
// Only report a trial marker, never return the contents of an ordinary row.
function bindEcho08(chat) {
    if (chat == undefined || chat.uiScrollingTextBox == undefined) return false;
    chat.adjEcho08Data = function(row) {
        var n = Number(row);
        if (this.m_chatMode != 1 || n < 0 || n > 1023 || n != Math.floor(n))
            return "D8:invalid";
        var list = this.uiScrollingTextBox;
        if (list == undefined || list.m_entryClips == undefined ||
            n >= list.m_entryClips.length || n >= list.getGreatestColumnDataCount())
            return "D8:missing";
        var entry = list.m_entryClips[n];
        if (entry == undefined || entry.m_elementList == undefined)
            return "D8:missing";
        var cell = entry.m_elementList[0];
        if (cell == undefined || typeof(cell.getData) != "function")
            return "D8:missing";
        var record = cell.getData();
        if (record == undefined || record.data == undefined) return "D8:empty";
        var s = String(record.data);
        if (s.length == 0) return "D8:empty";
        if (s.indexOf("$CHAT_TEXT_") == 0) return "D8:token";
        var pos = s.lastIndexOf("ADJ1|C|");
        if (pos < 0) pos = s.lastIndexOf("747 ");
        if (pos < 0 || s.length-pos > 160) return "D8:value";
        if (pos > 0 && " :：]>".indexOf(s.charAt(pos-1)) < 0) return "D8:value";
        return "D8:line:" + s.substr(pos);
    };
    return true;
}
