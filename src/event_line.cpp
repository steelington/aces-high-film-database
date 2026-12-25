#include "event_line.h"
#include <QRegularExpression>

namespace {
// Reads the line one field at a time. A quoted field runs to the next quote followed by a space (or the end); the last
// field of a line runs to the line's last quote, so a quote inside chat text doesn't cut it short.
struct Reader {
    QString s; int i = 0;
    void spaces() { while (i < s.size() && s[i] == ' ') ++i; }
    bool atEnd() { spaces(); return i >= s.size(); }
    QString word() {
        spaces(); const int start = i;
        while (i < s.size() && s[i] != ' ') ++i;
        return s.mid(start, i - start);
    }
    QString quoted(bool last = false) {
        spaces();
        if (i >= s.size() || s[i] != '"') return word();
        const int start = i + 1;
        int end = -1;
        if (last) { const int q = int(s.lastIndexOf('"')); end = q >= start ? q : -1; }
        else for (int j = start; j < s.size(); ++j)
            if (s[j] == '"' && (j + 1 == s.size() || s[j + 1] == ' ')) { end = j; break; }
        if (end < start) { i = s.size(); return s.mid(start); }
        i = end + 1;
        return s.mid(start, end - start);
    }
    int number() { bool ok = false; const int n = word().toInt(&ok); return ok ? n : -1; }
};
}

EventLine parseEventLine(const QString &line) {
    EventLine e; e.raw = line;
    Reader r{line};
    if (r.word() != "event") return e;
    bool ok = false;
    e.t = r.word().toDouble(&ok);
    if (!ok) return e;
    e.kind = r.word();
    if (e.kind == "kill") {
        e.actor = r.quoted(); e.target = r.quoted();
        e.number = r.number(); e.actorId = r.number(); e.targetId = r.number();
    } else if (e.kind == "land") {
        e.actor = r.quoted(); e.text = r.quoted(true);
    } else if (e.kind == "system") {
        e.text = r.quoted(true);
    } else if (e.kind == "chat") {
        e.detail = r.word(); e.actor = r.quoted(); e.text = r.quoted(true);
    } else if (e.kind == "drop") {
        e.actorId = r.number(); e.detail = r.word(); e.text = r.quoted(); e.target = r.word();
    } else {
        e.text = line.mid(r.i).trimmed();   // a kind this version doesn't know: keep the rest as it is
    }
    e.ok = !e.kind.isEmpty();
    return e;
}

Landing parseLanding(const QString &text) {
    Landing l;
    static const QRegularExpression re(R"(^landed (\d+) (victor(?:y|ies)|damage) in an? (.+)$)");
    const auto m = re.match(text.trimmed());
    if (m.hasMatch()) {
        l.outcome = "landed";
        (m.captured(2) == "damage" ? l.damage : l.victories) = m.captured(1).toInt();
        // "<aircraft> of <squad>": aircraft names have no " of ", squad names can ("335th Wings of Eagles").
        const QString rest = m.captured(3).trimmed();
        const int of = int(rest.indexOf(" of "));
        l.aircraft = of < 0 ? rest : rest.left(of);
        if (of >= 0) l.squad = rest.mid(of + 4);
        return l;
    }
    const QString t = text.trimmed().toLower();
    // a frame log's words too (event_match.h): "Arrived Safely at Field #123", "Skillfully ditched.", "Bravely Bailed ..."
    l.outcome = t.contains("ditched") ? "ditched" : t.contains("captured") ? "captured" : t.contains("bailed") ? "bailed"
              : t.startsWith("landed") || t.startsWith("arrived safely") ? "landed" : t;
    return l;
}
