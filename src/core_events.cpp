// Special events (event_match.h): which aceshigh.events frame a film is, suggested, then confirmed by the player.
//   eventSuggest {film | path, from?, to?}  frames that could be it, best first (needs the film's hidden-killer kills)
//                                           startsWith: the frame's log puts the film's start where the film itself does
//   eventConfirm {film | path, event}       the player's choice (event 0 = none of them): imports the frame's log
//   eventClear   {film | path}              undo
//   fsoStats     {}, setFsoStats {path?}    the FSOStats database FSO logs are read from: look again; connect, disconnect
//   matchEvents  {}                         the same without asking, where exactly one frame surely fits
#include "core.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSqlDatabase>
#include <QSqlQuery>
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

// Steely's FSOStats app keeps every FSO log in its own database, fetched from the same API. A frame it has needn't be asked for
// again. The file is only read, never written. Used: the frames with both sides' logs (another side's may have come since).
#define FSO_FRAMES " FROM events e WHERE e.event_type = 'FSO' AND e.one_sided = 0 AND EXISTS (SELECT 1 FROM log_entries l WHERE l.event_id = e.event_id)"

// Where the installed app keeps it.
QString fsoStatsDefault() {
    const QString env = qEnvironmentVariable("AHDB_FSOSTATS");
    return QDir::toNativeSeparators(env.isEmpty() ? qEnvironmentVariable("LOCALAPPDATA") + "/FSOStats/fsostats.db" : env);
}

bool withFsoStats(const QString &file, const std::function<void(QSqlDatabase &)> &read) {
    if (file.isEmpty() || !QFileInfo(file).isFile()) return false;
    bool opened;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "fsostats");
        db.setDatabaseName(file); db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=500");
        opened = db.open();
        if (opened) read(db);
    }
    QSqlDatabase::removeDatabase("fsostats");
    return opened;
}

// What is in it: {path, logs, latest} or {path, error}.
QJsonObject fsoStatsInfo(const QString &file) {
    QJsonObject o{{"path", file}};
    if (!QFileInfo(file).isFile()) { o["error"] = "The FSOStats database isn't there: " + file; return o; }
    QString error = "That isn't an FSOStats database. Choose fsostats.db.";
    withFsoStats(file, [&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (q.exec("SELECT COUNT(*), MAX(e.event_date)" FSO_FRAMES) && q.next()) {
            if (q.value(0).toInt() == 0) { error = "That FSOStats database has no FSO logs in it yet. Press Update in FSOStats, then try again."; return; }
            error.clear(); o["logs"] = q.value(0).toInt(); o["latest"] = q.value(1).toString().left(10);
        } else if (q.exec("SELECT raw_text FROM log_entries LIMIT 1")) error = "That database is from an older FSOStats. Update FSOStats, start it once, then try again.";
    });
    if (!error.isEmpty()) o["error"] = error;
    return o;
}

// One frame's log as the API's reply, with what parseFrame reads; empty: ask the site.
QByteArray fsoStatsLog(const QString &file, qint64 id) {
    QByteArray out;
    withFsoStats(file, [&](QSqlDatabase &db) {
        QSqlQuery q(db); QJsonObject event; QJsonArray roster, log;
        q.prepare("SELECT e.event_date, e.title" FSO_FRAMES " AND e.event_id = ?"); q.addBindValue(id);
        if (q.exec() && q.next()) event = {{"source_id", id}, {"event_type", "FSO"}, {"event_date", q.value(0).toString()}, {"title", q.value(1).toString()}};
        q.prepare("SELECT side, squad, pilot FROM participants WHERE event_id = ?"); q.addBindValue(id);
        if (!event.isEmpty() && q.exec()) while (q.next()) roster.append(QJsonObject{{"side", q.value(0).toString()}, {"squad", q.value(1).toString()}, {"pilot", q.value(2).toString()}});
        q.prepare("SELECT side, pilot, seq, timestamp, action, raw_text FROM log_entries WHERE event_id = ? ORDER BY side, pilot, seq"); q.addBindValue(id);
        if (!roster.isEmpty() && q.exec()) while (q.next())
            log.append(QJsonObject{{"side", q.value(0).toString()}, {"pilot", q.value(1).toString()}, {"seq", q.value(2).toInt()},
                                   {"time", q.value(3).toString()}, {"action", q.value(4).toString()}, {"text", q.value(5).toString()}});
        if (!log.isEmpty()) out = QJsonDocument(QJsonObject{{"api", 1}, {"from", "FSOStats"}, {"event", event}, {"participants", roster}, {"log", log}}).toJson(QJsonDocument::Compact);
    });
    return out;
}
}

void Core::fetchJson(const QString &path, std::function<void(const QJsonObject &, const QString &)> done) {
    // One request at a time, 0.6 s apart (the site's limit is 2 a second).
    const qint64 clock = QDateTime::currentMSecsSinceEpoch(), wait = qMax<qint64>(0, m_lastFetch + 600 - clock);
    m_lastFetch = clock + wait;   // this one's turn is taken: two callers can't pick the same
    QTimer::singleShot(wait, this, [this, path, done] {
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
    // Each request's answer holds the next step, which only knows itself weakly: it is freed after the last one, and two
    // listings at once don't disturb each other.
    auto next = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> self = next;
    *next = [this, done, self](int i) {
        if (i == EventTypes.size()) { m_lib.setMeta("frames_listed_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)); done({}); return; }
        emit message("Listing " + EventTypes[i] + " frames on aceshigh.events");
        fetchJson("/events/" + EventTypes[i], [this, i, done, n = self.lock()](const QJsonObject &r, const QString &e) {
            if (!e.isEmpty()) { done(e); return; }
            m_lib.storeFrames(r["events"].toArray());
            (*n)(i + 1);
        });
    };
    (*next)(0);
}

// The library's "fsostats": empty = the installed app's, if there is one; "off" = the player disconnected it; or the file he chose.
void Core::readFsoStats() {
    const QString chosen = m_lib.metaValue("fsostats"), installed = fsoStatsDefault();
    m_fsoStats = chosen == "off" || (chosen.isEmpty() && !QFileInfo(installed).isFile()) ? QJsonObject() : fsoStatsInfo(chosen.isEmpty() ? installed : chosen);
    const QDir folder = QFileInfo(m_fsoStats.contains("path") ? m_fsoStats["path"].toString() : installed).absoluteDir();
    if (folder.exists()) m_fsoStats["folder"] = QUrl::fromLocalFile(folder.absolutePath()).toString();   // where the window's browse box starts
}

void Core::withFrameLogs(const QList<qint64> &ids, std::function<void(const QString &)> done) {
    QList<qint64> missing;
    int local = 0;
    for (qint64 id : ids) {
        if (!m_lib.frameLog(id).isEmpty()) continue;
        const QByteArray log = fsoStatsLog(m_fsoStats["path"].toString(), id);
        if (log.isEmpty()) missing << id; else { m_lib.storeFrameLog(id, log); ++local; }
    }
    if (local) emit message(QString("%1 frame log(s) taken from FSOStats on this PC").arg(local));
    auto next = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> self = next;
    *next = [this, missing, done, self](int i) {
        if (i == missing.size()) { done({}); return; }
        emit message(QString("Fetching frame %1 from aceshigh.events (%2 of %3)").arg(missing[i]).arg(i + 1).arg(missing.size()));
        fetchJson("/event/" + QString::number(missing[i]), [this, missing, i, done, n = self.lock()](const QJsonObject &r, const QString &e) {
            if (!e.isEmpty()) { done(e); return; }
            if (!r["log"].toArray().isEmpty())   // no log yet: asked again next time
                m_lib.storeFrameLog(missing[i], QJsonDocument(r).toJson(QJsonDocument::Compact));
            (*n)(i + 1);
        });
    };
    (*next)(0);
}

static QString recordedAt(const Frame &f, double offset) {
    // offset: seconds after the frame day's midnight (Central) at film time 0
    return QDateTime(f.date, QTime(0, 0), QTimeZone("America/Chicago")).addMSecs(qint64(offset * 1000)).toUTC().toString(Qt::ISODate);
}

// Does this suggested event fit well enough to be taken without asking? The recorder is on its roster, two or more of the
// film's own moments are in its log, and those put the film's start within 10 minutes of where the film's own clock does.
// (31 Dec 2026, 37 films of FSOs, scenarios and combat challenges: the right event was at most 3 minutes off, the next
// evening's at least 18 hours. A single moment can line up by chance.)
static bool fits(const QJsonObject &frame) { return frame["recorderFlew"].toBool() && frame["startsWith"].toBool(); }
static bool sure(const QJsonObject &frame) { return fits(frame) && frame["agree"].toInt() >= 2; }

// Films matched before 0.3.2 get their log's assists too, from the log kept then. Once.
void Core::addAssists() {
    if (!m_lib.metaValue("event_assists").isEmpty()) return;
    for (qint64 film : m_lib.filmsWithoutAssists()) {
        const QJsonObject info = m_lib.filmInfo(film);
        const Frame f = parseFrame(QJsonDocument::fromJson(m_lib.frameLog(info["event"].toInteger())).object());
        const MatchScore s = f.ok ? matchFrame(m_lib.anchorsOf(film), f) : MatchScore();
        if (s.agree > 0) m_lib.addEventAssists(film, frameEvents(f, s.offset, info["length"].toDouble()));
    }
    m_lib.setMeta("event_assists", "1");
}

void Core::matchEvents(Done done) {
    if (!done) done = [](const QJsonObject &, const QString &) {};
    if (m_matching) { done({}, "AHDB is already matching films to their events."); return; }
    const QList<qint64> films = m_lib.filmsToMatch();
    if (films.isEmpty()) { done({{"looked", 0}, {"matched", QJsonArray()}}, {}); return; }
    m_matching = true; m_matchTotal = int(films.size());
    matchNext(films, {}, 0, done);
}

void Core::matchNext(QList<qint64> films, QJsonArray matched, int looked, Done done) {
    auto end = [this, matched, looked, done](const QString &error) {
        m_matching = false;
        if (!error.isEmpty()) emit message("Matching events: " + error);
        if (!matched.isEmpty()) for (const QJsonValue &v : matched) m_matched << QFileInfo(v["path"].toString()).fileName() + ": " + v["title"].toString();
        m_counts = m_lib.counts(); emit changed();
        done({{"looked", looked}, {"matched", matched}}, error);
    };
    if (films.isEmpty()) { end({}); return; }
    m_matchDone = m_matchTotal - int(films.size()); emit changed();
    const qint64 film = films.takeFirst();
    if (m_lib.filmInfo(film).contains("event")) { matchNext(films, matched, looked, done); return; }   // the player was quicker
    call("eventSuggest", {{"film", film}}, [=](const QJsonObject &r, const QString &error) {
        // The site can't be reached: the rest wait for next time too.
        if (error.startsWith("aceshigh.events")) { end(error); return; }
        m_lib.setEventTried(film);
        QList<QJsonObject> could;
        for (const QJsonValue &v : r["frames"].toArray()) if (fits(v.toObject())) could << v.toObject();
        const QJsonObject info = m_lib.filmInfo(film);
        if (could.size() != 1 || !sure(could[0]) || info.contains("event")) {
            if (!info.contains("event")) emit message(QFileInfo(info["path"].toString()).fileName() + ": no single event is a sure match, so it is left to the player");
            matchNext(films, matched, looked + 1, done); return;
        }
        const QJsonObject frame = could[0];
        call("eventConfirm", {{"film", film}, {"event", frame["event"]}}, [=](const QJsonObject &, const QString &e) {
            QJsonArray m = matched;
            if (e.isEmpty()) { m_lib.setEventAuto(film); m.append(QJsonObject{{"film", film}, {"path", info["path"]}, {"event", frame["event"]}, {"title", frame["title"]}}); }
            matchNext(films, m, looked + 1, done);
        });
    });
}

bool Core::callEvents(const QString &method, const QJsonObject &p, Done done) {
    if (method == "fsoStats" || method == "setFsoStats") {   // setFsoStats {path}: connect that database; no path: disconnect
        if (method == "setFsoStats") {
            QString path = p["path"].toString();
            if (path.startsWith("file:")) path = QUrl(path).toLocalFile();
            path = QDir::toNativeSeparators(path);
            if (!path.isEmpty()) if (const QString e = fsoStatsInfo(path)["error"].toString(); !e.isEmpty()) { done({}, e); return true; }   // what was connected stays
            m_lib.setMeta("fsostats", path.isEmpty() ? "off" : path);
        }
        readFsoStats(); emit changed(); done(m_fsoStats, {}); return true;
    }
    if (method == "matchEvents") { matchEvents(done); return true; }
    if (method != "eventSuggest" && method != "eventConfirm" && method != "eventClear") return false;
    auto fail = [done](const QString &e) { done({}, e); };
    qint64 film = p["film"].toInteger();
    if (!film && p.contains("path")) film = m_lib.filmByPath(p["path"].toString());
    const QJsonObject info = film ? m_lib.filmInfo(film) : QJsonObject();
    if (info.isEmpty()) { fail("that film isn't in the library"); return true; }

    if (method == "eventClear") { m_lib.clearFilmEvent(film); m_lib.setEventTried(film, true); m_counts = m_lib.counts(); emit changed(); done({{"film", m_lib.filmInfo(film)}}, {}); return true; }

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
