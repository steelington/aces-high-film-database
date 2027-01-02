#include "event_match.h"
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTime>
#include <algorithm>
#include <cmath>

// The site's logs come in two vocabularies. Events from the old site have an action made from the sentence ("sortie_start",
// "kill", "death"); events uploaded since have the game's own event name ("Start Flight"), and how a flight ended in data1.
// The sentences are the same in both. Everything here uses the first; the site itself pairs them this way too.
static QString actionOf(const QJsonObject &line) {
    static const QHash<QString, QString> events{{"Start Flight", "sortie_start"}, {"Kill Awarded", "kill"}, {"Man. Kill Awarded", "kill"},
                                                {"Assist Awarded", "assist"}, {"Object Destroyed", "ground_kill"}};
    static const QHash<QString, QString> endings{{"LandedOnRunway", "landed"}, {"Landed", "landed"}, {"Killed", "death"}, {"Exploded", "death"},
                                                 {"Crashed", "death"}, {"Captured", "death"}, {"Bailed", "bailed"}, {"Ditched", "ditched"}};
    const QString action = line["action"].toString();
    return action == "End Flight" ? endings.value(line["data1"].toString(), action) : events.value(action, action);
}

Frame parseFrame(const QJsonObject &r) {
    Frame f;
    const QJsonObject ev = r["event"].toObject();
    f.id = ev["source_id"].toInteger();
    f.title = ev["display_title"].toString(ev["title"].toString());
    const QString date = ev["event_date"].toString();   // "YYYY-MM-DD HH:MM:SS", Central
    f.date = QDate::fromString(date.left(10), Qt::ISODate);
    const QTime start = QTime::fromString(date.mid(11, 8), "HH:mm:ss");
    f.startSecs = start.isValid() ? start.msecsSinceStartOfDay() / 1000.0 : 20 * 3600;
    for (const QJsonValue &p : r["participants"].toArray()) f.roster << p["pilot"].toString().toLower();
    for (const QJsonValue &v : r["log"].toArray()) {
        const QTime t = QTime::fromString(v["time"].toString(), "HH:mm:ss");
        if (!t.isValid()) continue;
        double secs = t.msecsSinceStartOfDay() / 1000.0;
        if (secs < f.startSecs - 4 * 3600) secs += 86400;   // after midnight
        f.lines << FrameLine{v["pilot"].toString(), actionOf(v.toObject()), v["text"].toString(), secs};
    }
    f.ok = f.date.isValid() && !f.lines.isEmpty();
    return f;
}

MatchScore matchFrame(const QVector<Anchor> &anchors, const Frame &frame) {
    QHash<QString, QVector<const FrameLine *>> byPilot;
    for (const FrameLine &l : frame.lines)
        if (l.action == "death" || l.action == "landed" || l.action == "ditched" || l.action == "bailed") byPilot[l.pilot.toLower()] << &l;
    // Each pair (film moment, log line of the same pilot and kind) votes for an offset, in 4 s bins.
    QHash<qint64, QSet<int>> votes;
    QHash<qint64, QVector<double>> offsets;
    for (int i = 0; i < anchors.size(); ++i)
        for (const FrameLine *l : byPilot.value(anchors[i].pilot)) {
            if (l->action != anchors[i].action) continue;
            const double o = l->secs - anchors[i].t;
            const qint64 b = qint64(std::floor(o / 4));
            votes[b] << i; offsets[b] << o;
        }
    MatchScore best;
    for (auto it = votes.cbegin(); it != votes.cend(); ++it) {
        QSet<int> agree = it.value() + votes.value(it.key() + 1);   // a neighbouring bin too: the clocks differ by a second or two
        if (agree.size() <= best.agree) continue;
        QSet<QString> pilots; for (int i : agree) pilots << anchors[i].pilot;
        QVector<double> os = offsets.value(it.key()) + offsets.value(it.key() + 1);
        std::sort(os.begin(), os.end());
        best = {int(agree.size()), int(pilots.size()), os[os.size() / 2]};
    }
    return best;
}

QVector<Imported> frameEvents(const Frame &frame, double offset, double length) {
    static const QRegularExpression shot(R"(^Shot down an? (.+) flown by (.+)\.$)"), awarded(R"(^Awarded kill as (.+) crashes in an? (.+)\.$)"),
        downBy(R"(^Was shot down by\s+(.+?)\s*(?:\((?:exploded|crashed)\))?\s*(?:and captured)?\.?$)"),
        helps(R"(^Helps (.+) shoot down (.+)\.$)"), departed(R"(^Departed from Field #\d+ in an? (.+)$)");
    QVector<Imported> out;
    auto inFilm = [&](double secs, double *t) { *t = secs - offset; return *t >= -5 && *t <= length + 5; };
    QVector<Imported> deaths;
    QVector<const FrameLine *> lines;   // in time order, all pilots: a landing takes the aircraft of his last takeoff
    for (const FrameLine &l : frame.lines) lines << &l;
    std::stable_sort(lines.begin(), lines.end(), [](const FrameLine *a, const FrameLine *b) { return a->secs < b->secs; });
    QHash<QString, QString> flying;
    for (const FrameLine *lp : lines) {
        const FrameLine &l = *lp;
        if (l.action == "sortie_start") { const QRegularExpressionMatch m = departed.match(l.text); if (m.hasMatch()) flying[l.pilot.toLower()] = m.captured(1); }
        double t; if (!inFilm(l.secs, &t)) continue;
        if (l.action == "kill") {
            QRegularExpressionMatch m = shot.match(l.text);
            if (m.hasMatch()) out << Imported{t, "kill", l.pilot, m.captured(2), l.text, m.captured(1)};
            else if ((m = awarded.match(l.text)).hasMatch()) out << Imported{t, "kill", l.pilot, m.captured(1), l.text, m.captured(2)};
        } else if (l.action == "assist") {
            if (const QRegularExpressionMatch m = helps.match(l.text); m.hasMatch()) out << Imported{t, "assist", l.pilot, m.captured(2), l.text, m.captured(1)};
        } else if (l.action == "death") {
            const QRegularExpressionMatch m = downBy.match(l.text);
            if (m.hasMatch() && !m.captured(1).trimmed().isEmpty()) deaths << Imported{t, "kill", m.captured(1).trimmed(), l.pilot, l.text, {}};
        } else if (l.action == "sortie_start") {
            const QRegularExpressionMatch m = departed.match(l.text);
            out << Imported{t, "takeoff", l.pilot, {}, m.hasMatch() ? m.captured(1) : l.text, {}};
        } else if (l.action == "landed" || l.action == "ditched" || l.action == "bailed") {
            out << Imported{t, "land", l.pilot, {}, l.text, l.action, flying.value(l.pilot.toLower())};
        }
    }
    // A death the killer's own log lines don't already give (killed by someone whose kill line is missing).
    for (const Imported &d : deaths) {
        bool known = false;
        for (const Imported &k : out)
            if (k.kind == "kill" && k.target.compare(d.target, Qt::CaseInsensitive) == 0 && k.actor.compare(d.actor, Qt::CaseInsensitive) == 0
                && std::abs(k.t - d.t) < 15) { known = true; break; }
        if (!known) out << d;
    }
    std::sort(out.begin(), out.end(), [](const Imported &a, const Imported &b) { return a.t < b.t; });
    return out;
}
