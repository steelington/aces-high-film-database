// Special events (event_match.h): which aceshigh.events frame a film is, suggested, then confirmed by the player.
//   eventSuggest {film | path, from?, to?}  frames that could be it, best first (needs the film's hidden-killer kills)
//                                           startsWith: the frame's log puts the film's start where the film itself does
//   eventConfirm {film | path, event}       the player's choice (event 0 = none of them): imports the frame's log
//   eventClear   {film | path}              undo
#include "core.h"
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <algorithm>

namespace {
// Every type the site keeps logs for (FSOSTATS parser.EVENT_TYPES): all run in the special events arenas.
const QStringList EventTypes{"FSO", "Snapshot", "KOTH", "SEC", "Scenario", "TDI", "HMS", "CC", "FE", "SnS", "SDL"};
const int MaxFrames = 24;   // frames looked at for one suggestion: the site asks for no more than 2 requests a second

QString apiBase() {
    const QString env = qEnvironmentVariable("AHDB_EVENTS_API");
    return env.isEmpty() ? QStringLiteral("https://aceshigh.events/logs/api") : env;
}
}

void Core::fetchJson(const QString &path, std::function<void(const QJsonObject &, const QString &)> done) {
    // One request at a time, 0.6 s apart (the site's limit is 2 a second).
    const qint64 wait = qMax<qint64>(0, m_lastFetch + 600 - QDateTime::currentMSecsSinceEpoch());
    QTimer::singleShot(wait, this, [this, path, done] {
        m_lastFetch = QDateTime::currentMSecsSinceEpoch();
        QNetworkRequest rq(QUrl(apiBase() + path));
        rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AHDB/" AHDB_VERSION));
        rq.setTransferTimeout(30000);
        QNetworkReply *r = m_net.get(rq);
        connect(r, &QNetworkReply::finished, this, [r, done, path] {
            r->deleteLater();
            if (r->error() != QNetworkReply::NoError) { done({}, "aceshigh.events: " + r->errorString()); return; }
            QJsonParseError pe;
            const QJsonDocument d = QJsonDocument::fromJson(r->readAll(), &pe);
            if (!d.isObject()) { done({}, "aceshigh.events sent no JSON for " + path); return; }
            if (d.object()["api"].toInt() != 1) { done({}, "aceshigh.events: an API version this AHDB doesn't know; update AHDB"); return; }
            done(d.object(), {});
        });
    });
}

void Core::ensureFrames(std::function<void(const QString &)> done, int maxAge) {
    const QDateTime listed = QDateTime::fromString(m_lib.metaValue("frames_listed_at"), Qt::ISODate);
    if (listed.isValid() && listed.secsTo(QDateTime::currentDateTimeUtc()) < maxAge) { done({}); return; }
    auto next = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> self = next;
    *next = [this, done, self](int i) {
        if (i == EventTypes.size()) { m_lib.setMeta("frames_listed_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)); done({}); return; }
        emit message("Listing " + EventTypes[i] + " frames on aceshigh.events");
        fetchJson("/events/" + EventTypes[i], [this, i, done, self](const QJsonObject &r, const QString &e) {
            if (!e.isEmpty()) { done(e); return; }
            m_lib.storeFrames(r["events"].toArray());
            if (auto n = self.lock()) (*n)(i + 1);
        });
    };
    (*next)(0);
    m_keep = next;   // kept alive until the next listing
}

void Core::withFrameLogs(const QList<qint64> &ids, std::function<void(const QString &)> done) {
    QList<qint64> missing;
    for (qint64 id : ids) if (m_lib.frameLog(id).isEmpty()) missing << id;
    auto next = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> self = next;
    *next = [this, missing, done, self](int i) {
        if (i == missing.size()) { done({}); return; }
        emit message(QString("Fetching frame %1 from aceshigh.events (%2 of %3)").arg(missing[i]).arg(i + 1).arg(missing.size()));
        fetchJson("/event/" + QString::number(missing[i]), [this, missing, i, done, self](const QJsonObject &r, const QString &e) {
            if (!e.isEmpty()) { done(e); return; }
            if (!r["log"].toArray().isEmpty())   // no log yet: asked again next time
                m_lib.storeFrameLog(missing[i], QJsonDocument(r).toJson(QJsonDocument::Compact));
            if (auto n = self.lock()) (*n)(i + 1);
        });
    };
    m_keepLogs = next;
    (*next)(0);
}

static QString recordedAt(const Frame &f, double offset) {
    // offset: seconds after the frame day's midnight (Central) at film time 0
    return QDateTime(f.date, QTime(0, 0), QTimeZone("America/Chicago")).addMSecs(qint64(offset * 1000)).toUTC().toString(Qt::ISODate);
}

bool Core::callEvents(const QString &method, const QJsonObject &p, Done done) {
    if (method != "eventSuggest" && method != "eventConfirm" && method != "eventClear") return false;
    auto fail = [done](const QString &e) { done({}, e); };
    qint64 film = p["film"].toInteger();
    if (!film && p.contains("path")) film = m_lib.filmByPath(p["path"].toString());
    const QJsonObject info = film ? m_lib.filmInfo(film) : QJsonObject();
    if (info.isEmpty()) { fail("that film isn't in the library"); return true; }

    if (method == "eventClear") { m_lib.clearFilmEvent(film); m_counts = m_lib.counts(); emit changed(); done({{"film", m_lib.filmInfo(film)}}, {}); return true; }

    if (!m_lib.eventFilm(film)) {
        fail("it was recorded offline, or with the kill feed on (the main arena or another open arena, not a special event):"
             " there is no event log to match");
        return true;
    }
    QStringList names;
    if (!info["recorder"].toString().isEmpty()) names << info["recorder"].toString().toLower();
    for (const QString &n : m_lib.myNames()) if (!names.contains(n.toLower())) names << n.toLower();
    const QVector<Anchor> anchors = m_lib.anchorsOf(film);

    if (method == "eventConfirm") {
        const qint64 id = p["event"].toInteger();
        if (id == 0) {   // none of them: remembered, so it isn't asked again
            if (!m_lib.setFilmEvent(film, 0, {}, {})) { fail("couldn't save that"); return true; }
            m_counts = m_lib.counts(); emit changed();
            done({{"film", m_lib.filmInfo(film)}, {"imported", 0}}, {});
            return true;
        }
        ensureFrames([=](const QString &e) {
            if (!e.isEmpty()) { fail(e); return; }
            withFrameLogs({id}, [=](const QString &e2) {
                if (!e2.isEmpty()) { fail(e2); return; }
                const Frame f = parseFrame(QJsonDocument::fromJson(m_lib.frameLog(id)).object());
                if (!f.ok) { fail(QString("frame %1 has no log on aceshigh.events").arg(id)); return; }
                const MatchScore s = matchFrame(anchors, f);
                if (s.agree == 0) {
                    fail("nothing in the film (deaths, landings) lines up with " + f.title + "'s log, so its times can't be placed on the film");
                    return;
                }
                const QVector<Imported> ev = frameEvents(f, s.offset, info["length"].toDouble());
                QString err;
                if (!m_lib.setFilmEvent(film, id, recordedAt(f, s.offset), ev, &err)) { fail("couldn't import the log: " + err); return; }
                m_counts = m_lib.counts(); emit changed();
                int kills = 0; for (const Imported &x : ev) kills += x.kind == "kill";
                emit message(QString("%1: %2 events from its log (%3 kills)").arg(f.title).arg(ev.size()).arg(kills));
                done({{"film", m_lib.filmInfo(film)}, {"imported", int(ev.size())}, {"kills", kills}, {"agree", s.agree}}, {});
            });
        });
        return true;
    }

    // eventSuggest: the frames between from and to. Default: a day either side of when the film was recorded; for a cut
    // clip (which only knows when it was cut) or a film without its own date, the file's date, so give the dates then.
    QDate from = QDate::fromString(p["from"].toString().left(10), Qt::ISODate), to = QDate::fromString(p["to"].toString().left(10), Qt::ISODate);
    const QDateTime started = info["cut"].toBool() ? QDateTime() : QDateTime::fromString(info["filmTime"].toString(), Qt::ISODate);
    const QDate fileDay = (started.isValid() ? started.toTimeZone(QTimeZone("America/Chicago"))
                                             : QDateTime::fromString(info["fileTime"].toString(), Qt::ISODate)).date();
    if (!from.isValid()) from = to.isValid() ? to : fileDay.addDays(-1);
    if (!to.isValid()) to = p.contains("from") ? from : fileDay.addDays(1);
    // A recent event may have been put on the site minutes ago: a fresh list then.
    const int maxAge = to >= QDate::currentDate().addDays(-30) ? 120 : 86400;
    ensureFrames([=](const QString &e) {
        if (!e.isEmpty()) { fail(e); return; }
        const QJsonArray frames = m_lib.framesBetween(from, to);
        if (frames.size() > MaxFrames) {
            fail(QString("%1 event frames between %2 and %3: give a shorter stretch of dates (up to %4 frames)")
                     .arg(frames.size()).arg(from.toString(Qt::ISODate), to.toString(Qt::ISODate)).arg(MaxFrames));
            return;
        }
        QList<qint64> ids; for (const QJsonValue &v : frames) ids << v["id"].toInteger();
        withFrameLogs(ids, [=](const QString &e2) {
            if (!e2.isEmpty()) { fail(e2); return; }
            QVector<QJsonObject> out;
            for (const QJsonValue &v : frames) {
                const Frame f = parseFrame(QJsonDocument::fromJson(m_lib.frameLog(v["id"].toInteger())).object());
                if (!f.ok) continue;
                bool onRoster = false; for (const QString &n : names) onRoster = onRoster || f.roster.contains(n);
                const MatchScore s = matchFrame(anchors, f);
                QJsonObject o{{"event", f.id}, {"title", f.title}, {"type", v["type"].toString()}, {"date", v["date"].toString()},
                              {"recorderFlew", onRoster}, {"agree", s.agree}, {"pilots", s.pilots}};
                if (s.agree) {
                    o["recordedAt"] = recordedAt(f, s.offset);
                    // Two independent clocks: the film's own start, and the frame log lined up with what happened in it.
                    // The recording PC's clock may be some minutes out.
                    if (started.isValid()) o["startsWith"] = qAbs(started.secsTo(QDateTime::fromString(o["recordedAt"].toString(), Qt::ISODate))) <= 600;
                }
                out << o;
            }
            std::sort(out.begin(), out.end(), [](const QJsonObject &a, const QJsonObject &b) {
                if (a["recorderFlew"].toBool() != b["recorderFlew"].toBool()) return a["recorderFlew"].toBool();
                if (a["startsWith"].toBool() != b["startsWith"].toBool()) return a["startsWith"].toBool();
                return a["agree"].toInt() > b["agree"].toInt();
            });
            QJsonArray arr; for (const QJsonObject &o : out) arr.append(o);
            done({{"film", info}, {"from", from.toString(Qt::ISODate)}, {"to", to.toString(Qt::ISODate)}, {"names", QJsonArray::fromStringList(names)},
                  {"moments", int(anchors.size())}, {"frames", arr}}, {});
        });
    }, maxAge);
    return true;
}
