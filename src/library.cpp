#include "library.h"
#include <cmath>
#include <QDate>
#include <QDateTime>
#include <QTimeZone>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {
const char *Schema[] = {
    "CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT)",
    "CREATE TABLE IF NOT EXISTS folders (path TEXT PRIMARY KEY)",
    // One row per film (per distinct file content). file_time is the file's modified time: the socket doesn't give the
    // recording's own date yet. protocol is the viewer's socket protocol that indexed it.
    "CREATE TABLE IF NOT EXISTS films (id INTEGER PRIMARY KEY, sha256 TEXT UNIQUE NOT NULL, size INTEGER, length REAL,"
    " file_time TEXT, indexed_at TEXT, protocol INTEGER, index_version INTEGER, event_count INTEGER)",
    // Every place a film file was found. error: why it couldn't be indexed (film_id is then null).
    "CREATE TABLE IF NOT EXISTS files (path TEXT PRIMARY KEY, film_id INTEGER REFERENCES films(id) ON DELETE SET NULL,"
    " size INTEGER, mtime TEXT, seen_at TEXT, error TEXT)",
    // What the viewer's events command reported (see event_line.h for which field holds what).
    "CREATE TABLE IF NOT EXISTS events (id INTEGER PRIMARY KEY, film_id INTEGER NOT NULL REFERENCES films(id) ON DELETE CASCADE,"
    " t REAL, kind TEXT, actor TEXT, target TEXT, text TEXT, detail TEXT, number INTEGER, actor_id INTEGER, target_id INTEGER, raw TEXT)",
    "CREATE INDEX IF NOT EXISTS events_film ON events(film_id, t)",
    "CREATE INDEX IF NOT EXISTS events_actor ON events(actor COLLATE NOCASE)",
    "CREATE INDEX IF NOT EXISTS events_target ON events(target COLLATE NOCASE)",
    "CREATE INDEX IF NOT EXISTS events_kind ON events(kind)",
    "CREATE INDEX IF NOT EXISTS files_film ON files(film_id)",
    "INSERT OR IGNORE INTO meta VALUES ('schema_version', '1')",
};
// Schema 2: full-text search over names and messages. FTS5 with the trigram tokenizer matches any part of a word
// (as LIKE '%...%' does) through an index, case-insensitively; it needs 3 characters or more. It indexes the events
// table itself (external content), kept in step by the triggers, so nothing is stored twice.
const char *Fts[] = {
    "CREATE VIRTUAL TABLE IF NOT EXISTS events_fts USING fts5(actor, target, text, content='events', content_rowid='id',"
    " tokenize='trigram')",
    "CREATE TRIGGER IF NOT EXISTS events_fts_insert AFTER INSERT ON events BEGIN"
    " INSERT INTO events_fts(rowid, actor, target, text) VALUES (new.id, new.actor, new.target, new.text); END",
    "CREATE TRIGGER IF NOT EXISTS events_fts_delete AFTER DELETE ON events BEGIN"
    " INSERT INTO events_fts(events_fts, rowid, actor, target, text) VALUES ('delete', old.id, old.actor, old.target, old.text); END",
    "CREATE TRIGGER IF NOT EXISTS events_fts_update AFTER UPDATE ON events BEGIN"
    " INSERT INTO events_fts(events_fts, rowid, actor, target, text) VALUES ('delete', old.id, old.actor, old.target, old.text);"
    " INSERT INTO events_fts(rowid, actor, target, text) VALUES (new.id, new.actor, new.target, new.text); END",
    "INSERT INTO events_fts(events_fts) VALUES ('rebuild')",   // the events already there (a schema 1 library)
    "UPDATE meta SET value = '2' WHERE key = 'schema_version'",
};
// Schema 3: landings taken apart (event_line.h parseLanding), so sorties can be found by aircraft and kills. Filled
// from the landing events already stored when a schema 2 library is opened.
const char *Landings[] = {
    "CREATE TABLE IF NOT EXISTS landings (event_id INTEGER PRIMARY KEY REFERENCES events(id) ON DELETE CASCADE,"
    " film_id INTEGER NOT NULL REFERENCES films(id) ON DELETE CASCADE, t REAL, pilot TEXT, outcome TEXT,"
    " victories INTEGER, damage INTEGER, aircraft TEXT, squad TEXT)",
    "CREATE INDEX IF NOT EXISTS landings_film ON landings(film_id, t)",
    "CREATE INDEX IF NOT EXISTS landings_pilot ON landings(pilot COLLATE NOCASE)",
    "CREATE INDEX IF NOT EXISTS events_film_kind ON events(film_id, kind, t)",
};
// Schema 4: the deep pass. kill_near: for each kill, whether the killer or victim is in the film around it, and how
// far from the recorder; films.recorder (who recorded it, when the deep pass could tell) and deep_at.
const char *Deep[] = {
    "ALTER TABLE films ADD COLUMN deep_at TEXT",
    "ALTER TABLE films ADD COLUMN recorder TEXT",
    "CREATE TABLE IF NOT EXISTS kill_near (event_id INTEGER PRIMARY KEY REFERENCES events(id) ON DELETE CASCADE,"
    " film_id INTEGER NOT NULL REFERENCES films(id) ON DELETE CASCADE, in_film INTEGER, distance REAL,"
    " killer_distance REAL, victim_distance REAL, killer_is_recorder INTEGER, victim_is_recorder INTEGER)",
    "CREATE INDEX IF NOT EXISTS kill_near_film ON kill_near(film_id)",
    "UPDATE meta SET value = '4' WHERE key = 'schema_version'",
};
// Schema 5: special events (FSO) from aceshigh.events. Their arenas hide who shot whom, so a film has no kill credits;
// the frame's public log has them. event_frames: the site's frame list; event_logs: each frame's log as the API gave it
// (fetched once). films.event_id / recorded_at: the frame the player confirmed and the film's real start (UTC);
// event_id 0 = "none of these". events.source 'event': imported from the frame's log (undone by deleting them);
// a film's own "- shot down X" given its killer from the log keeps detail 'was -' so it can be put back.
const char *Events5[] = {
    "CREATE TABLE IF NOT EXISTS event_frames (source_id INTEGER PRIMARY KEY, event_type TEXT, title TEXT, campaign TEXT,"
    " event_date TEXT, listed_at TEXT)",
    "CREATE TABLE IF NOT EXISTS event_logs (source_id INTEGER PRIMARY KEY, json TEXT, fetched_at TEXT)",
    "ALTER TABLE films ADD COLUMN event_id INTEGER",
    "ALTER TABLE films ADD COLUMN recorded_at TEXT",
    "ALTER TABLE events ADD COLUMN source TEXT",
    "UPDATE meta SET value = '5' WHERE key = 'schema_version'",
};
// Schema 6: the film's own facts (`film`, `roster`). film_time: UTC start of the recording by the recording PC's clock,
// or when the cut was made for a cut film. facts_at: when they were read; NULL = still to do.
const char *Facts6[] = {
    "ALTER TABLE films ADD COLUMN film_time TEXT",
    "ALTER TABLE films ADD COLUMN cut INTEGER",
    "ALTER TABLE films ADD COLUMN terrain TEXT",
    "ALTER TABLE films ADD COLUMN game_version TEXT",
    "ALTER TABLE films ADD COLUMN recorder_id INTEGER",
    "ALTER TABLE films ADD COLUMN facts_at TEXT",
    "CREATE TABLE IF NOT EXISTS roster (id INTEGER PRIMARY KEY, film_id INTEGER NOT NULL REFERENCES films(id) ON DELETE CASCADE,"
    " pilot_id INTEGER, pilot TEXT, country TEXT, aircraft TEXT, first REAL, last REAL, squad TEXT, is_recorder INTEGER)",
    "CREATE INDEX IF NOT EXISTS roster_film ON roster(film_id, first)",
    "CREATE INDEX IF NOT EXISTS roster_pilot ON roster(pilot COLLATE NOCASE, film_id)",
    "CREATE INDEX IF NOT EXISTS films_terrain ON films(terrain COLLATE NOCASE)",
    "UPDATE meta SET value = '6' WHERE key = 'schema_version'",
};
// Schema 7: how hard each kill was (shot_score.h). films.shots_at: when its kills were measured; NULL = still to do.
const char *Shots7[] = {
    "ALTER TABLE films ADD COLUMN shots_at TEXT",
    "CREATE TABLE IF NOT EXISTS kill_shot (event_id INTEGER PRIMARY KEY REFERENCES events(id) ON DELETE CASCADE,"
    " film_id INTEGER NOT NULL REFERENCES films(id) ON DELETE CASCADE, score REAL, role TEXT, weapon TEXT, hits INTEGER, hit_t REAL,"
    " lead REAL, yards REAL, crossing REAL, angle REAL, my_g REAL, target_g REAL, my_climb REAL, target_climb REAL)",
    "CREATE INDEX IF NOT EXISTS kill_shot_film ON kill_shot(film_id)",
    "UPDATE meta SET value = '7' WHERE key = 'schema_version'",
};
// Schema 8: films.map_missing (Library::MapState): whether the viewer had the film's map when it last opened the film.
const char *Map8[] = {
    "ALTER TABLE films ADD COLUMN map_missing INTEGER",
    "UPDATE meta SET value = '8' WHERE key = 'schema_version'",
};
// Schema 9: films.arena and kill_feed (1 on, 0 off), which films hold from game 3.08 Patch 2 on; NULL = not in the film.
// A film from such a game read before they were kept has its facts read again.
const char *Arena9[] = {
    "ALTER TABLE films ADD COLUMN arena TEXT",
    "ALTER TABLE films ADD COLUMN kill_feed INTEGER",
    "UPDATE films SET facts_at = NULL WHERE game_version >= '3.08.2'",
    "UPDATE meta SET value = '9' WHERE key = 'schema_version'",
};
// Schema 10: matching events by itself. films.event_tried: when it last looked for the film's event, or 'never' again;
// event_auto: 1 = AHDB made the match.
const char *Match10[] = {
    "ALTER TABLE films ADD COLUMN event_tried TEXT",
    "ALTER TABLE films ADD COLUMN event_auto INTEGER",
    "UPDATE meta SET value = '10' WHERE key = 'schema_version'",
};

// Schema 11: films whose event wasn't found are looked for once more. Until 0.3.2 the logs of events uploaded to the new
// aceshigh.events (since September 2026) couldn't be read. Matches the player undid stay undone.
const char *Again11[] = {
    "UPDATE films SET event_tried = NULL WHERE event_id IS NULL AND event_tried <> 'never'",
    "UPDATE meta SET value = '11' WHERE key = 'schema_version'",
};

// Schema 12: events.what, for the host messages that are moments of their own (they stay kind 'system' too):
//   crash, bail      actor: whoever recorded the film
//   assist           actor: the same, target: who went down (a special event's log gives these as kind 'assist')
//   collision        actor and target. Each PC judges for itself: detail is both (each saw it), own (only the recorder's did, and
//                    the film doesn't say who the other was) or other (only the other pilot's did)
//   capture          a base taken; detail: the country that took it
const char *Moments12[] = {
    "ALTER TABLE events ADD COLUMN what TEXT",
    "CREATE INDEX events_what ON events(film_id, what, t) WHERE what IS NOT NULL",
    "UPDATE meta SET value = '12' WHERE key = 'schema_version'",
};
// The host names the recorder too when his own PC saw it ("You have collided." and "Steely has collided with you."), the other
// pilot only when his did; the two come within 2 s of each other (81 collisions, 2 Jan 2027).
#define COLLIDED "substr(o.text, 1, instr(o.text, ' has collided with you') - 1)"
#define RECORDER "(SELECT recorder FROM films WHERE id = events.film_id)"
const char *MarkMoments[] = {
    "UPDATE events SET what = NULL, actor = NULL, target = NULL, detail = NULL WHERE what IS NOT NULL AND kind = 'system'%1",
    "UPDATE events SET what = 'crash', actor = " RECORDER " WHERE kind = 'system' AND text LIKE 'You have crashed%'%1",
    "UPDATE events SET what = 'bail', actor = " RECORDER " WHERE kind = 'system' AND text LIKE 'You bailed%'%1",
    "UPDATE events SET what = 'assist', actor = " RECORDER ", target = TRIM(substr(text, 11)) WHERE kind = 'system' AND text LIKE 'Assist on %'%1",
    "UPDATE events SET what = 'capture', detail = TRIM(substr(text, instr(text, ' captured by the ') + 17), ' .') WHERE kind = 'system' AND text LIKE '% has been captured by the %'%1",
    "UPDATE events SET what = 'collision', actor = " RECORDER ", target = (SELECT " COLLIDED " FROM events o WHERE o.film_id = events.film_id"
    " AND o.kind = 'system' AND o.text LIKE '% has collided with you%' AND o.t BETWEEN events.t - 3 AND events.t + 3"
    " AND " COLLIDED " <> COALESCE(" RECORDER ", '') COLLATE NOCASE ORDER BY o.t LIMIT 1)"
    " WHERE kind = 'system' AND text LIKE 'You have collided%'%1",
    "UPDATE events SET detail = CASE WHEN target IS NULL THEN 'own' ELSE 'both' END WHERE what = 'collision'%1",
    "UPDATE events SET what = 'collision', detail = 'other', actor = substr(text, 1, instr(text, ' has collided with you') - 1), target = " RECORDER
    " WHERE kind = 'system' AND text LIKE '% has collided with you%' AND NOT EXISTS (SELECT 1 FROM events o WHERE o.film_id = events.film_id"
    " AND o.kind = 'system' AND o.text LIKE 'You have collided%' AND o.t BETWEEN events.t - 3 AND events.t + 3)%1",
};
bool nameMoments(QSqlQuery &q, qint64 film = 0) {   // one film, or all
    for (const char *sql : MarkMoments)
        if (!q.exec(QString(sql).replace("%1", film ? " AND film_id = " + QString::number(film) : QString()))) return false;
    return true;
}
// The viewer's names for a gun somebody mans at a field or on a ship, and for a pilot under his parachute: not what he flew.
#define NOT_FLOWN "('Gun Ship or Field', 'Chute')"
QString likePart(const QString &w) { return "%" + QString(w).replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%"; }
// A UTC time from the library as the player's own clock shows it: "YYYY-MM-DD HH:MM".
QString localTime(const QString &utc) {
    const QDateTime t = QDateTime::fromString(utc, Qt::ISODate);
    return t.isValid() ? t.toLocalTime().toString("yyyy-MM-dd HH:mm") : QString();
}
QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }
QVariant orNullInt(int n) { return n < 0 ? QVariant() : QVariant(n); }
QVariant orNullStr(const QString &v) { return v.isEmpty() ? QVariant() : QVariant(v); }
bool insertLanding(QSqlQuery &q, qint64 eventId, qint64 filmId, double t, const QString &pilot, const QString &text) {
    const Landing l = parseLanding(text);
    q.prepare("INSERT OR REPLACE INTO landings (event_id, film_id, t, pilot, outcome, victories, damage, aircraft, squad)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
    q.addBindValue(eventId); q.addBindValue(filmId); q.addBindValue(t); q.addBindValue(pilot); q.addBindValue(l.outcome);
    q.addBindValue(orNullInt(l.victories)); q.addBindValue(orNullInt(l.damage)); q.addBindValue(orNullStr(l.aircraft));
    q.addBindValue(orNullStr(l.squad));
    return q.exec();
}
// "YYYY-MM-DD", a day on the player's own calendar -> the ISO text the films table keeps (UTC); to is the whole day, so
// the next day's start.
QString dayStart(const QString &d, int addDays = 0) {
    const QDate day = QDate::fromString(d.trimmed().left(10), Qt::ISODate);
    return day.isValid() ? day.addDays(addDays).startOfDay().toUTC().toString(Qt::ISODate) : QString();
}
}

bool Library::open(const QString &file, QString *error) {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSqlDatabase db = QSqlDatabase::contains(m_conn) ? QSqlDatabase::database(m_conn) : QSqlDatabase::addDatabase("QSQLITE", m_conn);
    db.setDatabaseName(file);
    if (!db.open()) { if (error) *error = db.lastError().text(); return false; }
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL"); q.exec("PRAGMA foreign_keys=ON");
    for (const char *s : Schema)
        if (!q.exec(s)) { if (error) *error = q.lastError().text(); return false; }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 2) {
        db.transaction();
        for (const char *s : Fts)
            if (!q.exec(s)) { if (error) *error = "full-text search: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 3) {
        db.transaction();
        for (const char *sql : Landings)
            if (!q.exec(sql)) { if (error) *error = "landings: " + q.lastError().text(); db.rollback(); return false; }
        QSqlQuery land("SELECT id, film_id, t, actor, text FROM events WHERE kind = 'land'", db);
        QSqlQuery ins(db);
        while (land.next())
            insertLanding(ins, land.value(0).toLongLong(), land.value(1).toLongLong(), land.value(2).toDouble(),
                          land.value(3).toString(), land.value(4).toString());
        q.exec("UPDATE meta SET value = '3' WHERE key = 'schema_version'");
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 4) {
        db.transaction();
        for (const char *sql : Deep)
            if (!q.exec(sql)) { if (error) *error = "deep pass tables: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 5) {
        db.transaction();
        for (const char *sql : Events5)
            if (!q.exec(sql)) { if (error) *error = "event tables: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 6) {
        db.transaction();
        for (const char *sql : Facts6)
            if (!q.exec(sql)) { if (error) *error = "film facts: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 7) {
        db.transaction();
        for (const char *sql : Shots7)
            if (!q.exec(sql)) { if (error) *error = "shots: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 8) {
        db.transaction();
        for (const char *sql : Map8)
            if (!q.exec(sql)) { if (error) *error = "maps: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 9) {
        db.transaction();
        for (const char *sql : Arena9)
            if (!q.exec(sql)) { if (error) *error = "arenas: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 10) {
        db.transaction();
        for (const char *sql : Match10)
            if (!q.exec(sql)) { if (error) *error = "matching: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 11) {
        db.transaction();
        for (const char *sql : Again11)
            if (!q.exec(sql)) { if (error) *error = "matching again: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    q.exec("SELECT value FROM meta WHERE key = 'schema_version'");
    if (q.next() && q.value(0).toInt() < 12) {
        db.transaction();
        bool ok = true;
        for (const char *sql : Moments12) ok = ok && q.exec(sql);
        if (!ok || !nameMoments(q)) { if (error) *error = "moments: " + q.lastError().text(); db.rollback(); return false; }
        db.commit();
    }
    m_file = file;
    return true;
}

// Protocol 15 quotes the arena's name and adds killfeed at the end; both are "-" in every film made before the
// game that writes them (3.08 Patch 2). offline, unquoted, is offline practice.
FilmFacts parseFilmFacts(const QStringList &film, const QStringList &roster) {
    static const QRegularExpression filmRe(R"re(^film (.+) length ([\d.]+) version (\S+) recorded (\S+) cut ([01]) terrain (\S+) arena (?:"([^"]*)"|(\S+)) recorder (\d+|-) "(.*)"(?: killfeed (on|off|-))?$)re"),
        playerRe(R"re(^player (\d+) "(.*)" country (\S+) plane "(.*)" first ([\d.]+) last ([\d.]+) squad "(.*)"( recorder)?$)re");
    FilmFacts f;
    const auto m = filmRe.match(film.value(0));
    if (!m.hasMatch()) return f;
    auto known = [](const QString &v) { return v == "-" ? QString() : v; };
    f.ok = true; f.version = known(m.captured(3)); f.recorded = known(m.captured(4)); f.cut = m.captured(5) == "1";
    f.terrain = known(m.captured(6)); f.recorderId = m.captured(9) == "-" ? -1 : m.captured(9).toInt(); f.recorder = known(m.captured(10));
    f.arena = m.captured(8) == "offline" ? QString(Library::Offline) : m.captured(7);
    f.killFeed = m.captured(11) == "on" ? 1 : m.captured(11) == "off" ? 0 : -1;
    for (const QString &line : roster) {
        const auto p = playerRe.match(line);
        if (p.hasMatch()) f.roster << RosterLine{p.captured(1).toInt(), p.captured(2), known(p.captured(3)), p.captured(4), p.captured(7).simplified(),
                                                 p.captured(5).toDouble(), p.captured(6).toDouble(), !p.captured(8).isEmpty()};
    }
    return f;
}

bool Library::needsFacts(qint64 film) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT 1 FROM films WHERE id = ? AND facts_at IS NULL"); q.addBindValue(film);
    return q.exec() && q.next();
}

bool Library::storeFacts(qint64 film, const FilmFacts &f) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("DELETE FROM roster WHERE film_id = ?"); q.addBindValue(film); q.exec();
    q.prepare("UPDATE films SET film_time = ?, cut = ?, terrain = ?, game_version = ?, recorder_id = ?, recorder = COALESCE(?, recorder),"
              " arena = ?, kill_feed = ?, facts_at = ? WHERE id = ?");
    q.addBindValue(orNullStr(f.recorded)); q.addBindValue(f.cut ? 1 : 0); q.addBindValue(orNullStr(f.terrain));
    q.addBindValue(orNullStr(f.version)); q.addBindValue(orNullInt(f.recorderId)); q.addBindValue(orNullStr(f.recorder));
    q.addBindValue(orNullStr(f.arena)); q.addBindValue(orNullInt(f.killFeed));
    q.addBindValue(now()); q.addBindValue(film);
    if (!q.exec()) { db.rollback(); return false; }
    q.prepare("INSERT INTO roster (film_id, pilot_id, pilot, country, aircraft, first, last, squad, is_recorder) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
    for (const RosterLine &r : f.roster) {
        q.addBindValue(film); q.addBindValue(r.id); q.addBindValue(r.pilot); q.addBindValue(orNullStr(r.country)); q.addBindValue(orNullStr(r.aircraft));
        q.addBindValue(r.first); q.addBindValue(r.last); q.addBindValue(orNullStr(r.squad)); q.addBindValue(r.recorder ? 1 : 0);
        if (!q.exec()) { db.rollback(); return false; }
    }
    if (!nameMoments(q, film)) { db.rollback(); return false; }
    return db.commit();
}

QHash<qint64, QJsonObject> Library::marks(const QStringList &pilots, qint64 film) const {
    QHash<qint64, QJsonObject> out;
    QStringList q; for (int i = 0; i < pilots.size(); ++i) q << "?";
    if (q.isEmpty()) return out;
    QSqlQuery e(QSqlDatabase::database(m_conn));
    e.prepare(QString("SELECT film_id, t, actor, target, LOWER(actor) IN (%1), LOWER(target) IN (%1) FROM events WHERE kind = 'kill'"
                      " AND (LOWER(actor) IN (%1) OR LOWER(target) IN (%1))%2 ORDER BY film_id, t").arg(q.join(","), film ? " AND film_id = ?" : ""));
    for (int i = 0; i < 4; ++i) for (const QString &p : pilots) e.addBindValue(p.trimmed().toLower());
    if (film) e.addBindValue(film);
    if (!e.exec()) return out;
    QHash<qint64, QPair<QJsonArray, QJsonArray>> found;
    while (e.next()) {
        auto &f = found[e.value(0).toLongLong()];
        if (e.value(4).toBool()) f.first.append(QJsonObject{{"t", e.value(1).toDouble()}, {"who", e.value(3).toString()}});
        if (e.value(5).toBool()) f.second.append(QJsonObject{{"t", e.value(1).toDouble()}, {"who", e.value(2).toString()}});
    }
    for (auto i = found.cbegin(); i != found.cend(); ++i) out[i.key()] = QJsonObject{{"kills", i->first}, {"deaths", i->second}};
    // And his assists, his crashes and bailouts (not the crash of being shot down), and his collisions.
    e.prepare(QString("SELECT film_id, t, COALESCE(what, kind), actor, target, LOWER(COALESCE(actor, '')) IN (%1), detail FROM events WHERE (kind = 'assist' OR what IN ('assist', 'crash', 'bail', 'collision'))"
                      " AND (LOWER(actor) IN (%1) OR LOWER(target) IN (%1))%2 ORDER BY film_id, t").arg(q.join(","), film ? " AND film_id = ?" : ""));
    for (int i = 0; i < 3; ++i) for (const QString &p : pilots) e.addBindValue(p.trimmed().toLower());
    if (film) e.addBindValue(film);
    if (!e.exec()) return out;
    QHash<qint64, QHash<QString, QJsonArray>> more;
    while (e.next()) {
        const qint64 id = e.value(0).toLongLong(); const double t = e.value(1).toDouble(); const QString what = e.value(2).toString(); const bool his = e.value(5).toBool();
        QJsonObject m{{"t", t}, {"who", e.value(his ? 4 : 3).toString()}};
        if (what == "assist") { if (his) more[id]["assists"].append(m); continue; }
        if (what == "collision") { more[id]["collisions"].append(m); continue; }
        bool shot = false;
        for (const QJsonValue &d : std::as_const(found[id].second)) { const double since = t - d["t"].toDouble(); shot = shot || (since < (what == "bail" ? 30 : 3) && since > -3); }
        if (!shot) { m["who"] = what; more[id]["crashes"].append(m); }
    }
    for (auto i = more.cbegin(); i != more.cend(); ++i) for (auto k = i->cbegin(); k != i->cend(); ++k) out[i.key()][k.key()] = k.value();
    return out;
}

QStringList Library::maps() const {
    QStringList out; QSqlQuery q("SELECT DISTINCT terrain FROM films WHERE terrain IS NOT NULL ORDER BY terrain COLLATE NOCASE", QSqlDatabase::database(m_conn));
    while (q.next()) out << q.value(0).toString();
    return out;
}

QStringList Library::arenas() const {
    QStringList out; QSqlQuery q("SELECT DISTINCT arena FROM films WHERE arena IS NOT NULL ORDER BY arena COLLATE NOCASE", QSqlDatabase::database(m_conn));
    while (q.next()) out << q.value(0).toString();
    return out;
}

QJsonArray Library::filmRoster(const QJsonObject &f, QString *error) const {
    const qint64 film = f.contains("film") ? f["film"].toInteger() : filmByPath(f["path"].toString());
    if (!film) { if (error) *error = "that film isn't in the library"; return {}; }
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT pilot, country, aircraft, first, last, squad, is_recorder FROM roster WHERE film_id = ? ORDER BY is_recorder DESC, first, pilot COLLATE NOCASE");
    q.addBindValue(film);
    QJsonArray out;
    if (q.exec()) while (q.next())
        out.append(QJsonObject{{"pilot", q.value(0).toString()}, {"country", q.value(1).toString()}, {"aircraft", q.value(2).toString()},
                               {"first", q.value(3).toDouble()}, {"last", q.value(4).toDouble()}, {"squad", q.value(5).toString()},
                               {"recorder", q.value(6).toBool()}});
    return out;
}

QStringList Library::folders() const {
    QStringList out; QSqlQuery q("SELECT path FROM folders ORDER BY path", QSqlDatabase::database(m_conn));
    while (q.next()) out << q.value(0).toString();
    return out;
}

// One way to write a folder: no slash at the end (but a whole drive keeps its own), so it is listed once.
static QString folderPath(const QString &path) { return QDir::toNativeSeparators(QDir::cleanPath(QDir::fromNativeSeparators(path))); }
static bool isUnder(const QString &file, const QString &folder) {
    const QString f = folderPath(folder);
    return file.startsWith(f.endsWith(QDir::separator()) ? f : f + QDir::separator(), Qt::CaseInsensitive);
}

void Library::addFolder(const QString &path) {
    const QString folder = folderPath(path);
    for (const QString &f : folders()) if (folderPath(f).compare(folder, Qt::CaseInsensitive) == 0) return;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR IGNORE INTO folders VALUES (?)"); q.addBindValue(folder); q.exec();
}

void Library::removeFolder(const QString &path) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("DELETE FROM folders WHERE path = ? OR path = ?"); q.addBindValue(QDir::toNativeSeparators(path)); q.addBindValue(folderPath(path)); q.exec();
}

bool Library::fileKnown(const QString &path, qint64 size, const QString &mtime) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT 1 FROM files f JOIN films m ON m.id = f.film_id WHERE f.path = ? AND f.size = ? AND f.mtime = ?"
              " AND f.error IS NULL AND m.index_version = ?");
    q.addBindValue(path); q.addBindValue(size); q.addBindValue(mtime); q.addBindValue(IndexVersion);
    return q.exec() && q.next();
}

bool Library::sizeKnown(qint64 size) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT 1 FROM files WHERE size = ? LIMIT 1"); q.addBindValue(size);
    return q.exec() && q.next();
}

qint64 Library::filmBySha(const QString &sha) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT id FROM films WHERE sha256 = ? AND index_version = ?");
    q.addBindValue(sha); q.addBindValue(IndexVersion);
    return q.exec() && q.next() ? q.value(0).toLongLong() : 0;
}

void Library::recordFile(const QString &path, qint64 filmId, qint64 size, const QString &mtime, const QString &error) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO files (path, film_id, size, mtime, seen_at, error) VALUES (?, ?, ?, ?, ?, ?)");
    q.addBindValue(path); q.addBindValue(filmId > 0 ? QVariant(filmId) : QVariant());
    q.addBindValue(size); q.addBindValue(mtime); q.addBindValue(now());
    q.addBindValue(error.isEmpty() ? QVariant() : QVariant(error));
    q.exec();
}

qint64 Library::storeFilm(const QString &sha, qint64 size, const QString &fileTime, double length, int protocol,
                          const QVector<EventLine> &events) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("DELETE FROM films WHERE sha256 = ?"); q.addBindValue(sha); q.exec();   // an older index of the same film
    q.prepare("INSERT INTO films (sha256, size, length, file_time, indexed_at, protocol, index_version, event_count)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    q.addBindValue(sha); q.addBindValue(size); q.addBindValue(length); q.addBindValue(fileTime); q.addBindValue(now());
    q.addBindValue(protocol); q.addBindValue(IndexVersion); q.addBindValue(int(events.size()));
    if (!q.exec()) { db.rollback(); return 0; }
    const qint64 id = q.lastInsertId().toLongLong();
    QVariantList film, t, kind, actor, target, text, detail, number, actorId, targetId, raw;
    auto orNull = [](const QString &s) { return s.isEmpty() ? QVariant() : QVariant(s); };
    auto idOrNull = [](int n) { return n < 0 ? QVariant() : QVariant(n); };
    for (const EventLine &e : events) {
        film << id; t << e.t; kind << e.kind; actor << orNull(e.actor); target << orNull(e.target); text << orNull(e.text);
        detail << orNull(e.detail); number << idOrNull(e.number); actorId << idOrNull(e.actorId); targetId << idOrNull(e.targetId);
        raw << e.raw;
    }
    q.prepare("INSERT INTO events (film_id, t, kind, actor, target, text, detail, number, actor_id, target_id, raw)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    for (const QVariantList &l : {film, t, kind, actor, target, text, detail, number, actorId, targetId, raw}) q.addBindValue(l);
    if (!events.isEmpty() && !q.execBatch()) { db.rollback(); return 0; }
    QSqlQuery land(db), ins(db);
    land.prepare("SELECT id, t, actor, text FROM events WHERE film_id = ? AND kind = 'land'"); land.addBindValue(id); land.exec();
    while (land.next())
        if (!insertLanding(ins, land.value(0).toLongLong(), id, land.value(1).toDouble(), land.value(2).toString(), land.value(3).toString())) {
            db.rollback(); return 0;
        }
    db.commit();
    return id;
}

int Library::forgetMissing(const QStringList &seenPaths, const QStringList &underFolders) {
    const QSet<QString> seen(seenPaths.begin(), seenPaths.end());
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    QSqlQuery q("SELECT path FROM files", db);
    QStringList gone;
    while (q.next()) {
        const QString p = q.value(0).toString();
        if (seen.contains(p)) continue;
        for (const QString &f : underFolders)
            if (isUnder(p, f)) { gone << p; break; }
    }
    QSqlQuery d(db);
    d.prepare("DELETE FROM files WHERE path = ?");
    for (const QString &p : gone) { d.addBindValue(p); d.exec(); }
    return int(gone.size());
}

// Is it a special event film? One from 3.08 Patch 2 on says so itself: recorded in a special events arena ("Special Events1
// Arena"; Steely, 31 Dec 2026), or with the kill feed off; offline is never one. An older one is judged by its own kill
// messages (not those filled in from an event log): one naming its killer means the feed was on.
#define IS_OFFLINE "COALESCE(m.arena, '') = 'Offline'"
#define EVENT_ARENA "COALESCE(m.arena, '') LIKE 'Special Events%'"
const char *EventFilm = "(CASE WHEN " IS_OFFLINE " THEN 0 WHEN " EVENT_ARENA " THEN 1 WHEN m.kill_feed IS NOT NULL THEN m.kill_feed = 0 ELSE NOT EXISTS"
    " (SELECT 1 FROM events WHERE film_id = m.id AND kind = 'kill' AND actor <> '-' AND source IS NULL) END)";
// Does it certainly hide who shot whom: the feed was off, or an older film has a kill with its killer hidden. An older film
// with neither kind of kill message may be an event, or just had no kills in it.
const char *SurelyEvent = "(CASE WHEN " IS_OFFLINE " THEN 0 WHEN m.kill_feed IS NOT NULL THEN m.kill_feed = 0 WHEN " EVENT_ARENA " THEN 1 ELSE EXISTS"
    " (SELECT 1 FROM events WHERE film_id = m.id AND kind = 'kill' AND actor = '-' AND source IS NULL) END)";

// Its kills by whoever recorded it: the only ones a film has the hits for.
const char *OwnKill = "e.kind = 'kill' AND e.actor <> '-' AND (e.actor_id = m.recorder_id OR LOWER(e.actor) = LOWER(m.recorder))";
// Films whose kills are still to be measured.
const char *ShotsToDo = "m.shots_at IS NULL AND m.facts_at IS NOT NULL AND EXISTS (SELECT 1 FROM events e WHERE e.film_id = m.id AND %1)";

QJsonObject Library::counts() const {
    QSqlQuery q(QString("SELECT (SELECT COUNT(*) FROM films), (SELECT COUNT(*) FROM files WHERE error IS NULL),"
                " (SELECT COUNT(*) FROM files WHERE error IS NOT NULL), (SELECT COUNT(*) FROM events),"
                " (SELECT COUNT(*) FROM events WHERE kind = 'kill'), (SELECT COUNT(*) FROM films WHERE deep_at IS NOT NULL),"
                " (SELECT COUNT(*) FROM films WHERE facts_at IS NULL),"
                " (SELECT COUNT(*) FROM films m WHERE m.event_id IS NULL AND %1 AND %2),"
                " (SELECT COUNT(*) FROM films m WHERE COALESCE(m.map_missing, 0) = 0 AND %3), (SELECT COUNT(*) FROM kill_shot),"
                " (SELECT COUNT(*) FROM films m WHERE m.map_missing = 1 AND %3), (SELECT COUNT(DISTINCT m.terrain) FROM films m WHERE m.map_missing = 1 AND %3)").arg(EventFilm, SurelyEvent, QString(ShotsToDo).arg(OwnKill)),
                QSqlDatabase::database(m_conn));
    if (!q.next()) return {};
    QSqlQuery u(QSqlDatabase::database(m_conn));          // films not read at all for want of a terrain file
    u.prepare("SELECT COUNT(*) FROM files WHERE error = ?"); u.addBindValue(QString::fromLatin1(NeedsMap));
    const int unread = u.exec() && u.next() ? u.value(0).toInt() : 0;
    return {{"films", q.value(0).toInt()}, {"files", q.value(1).toInt()}, {"failed", q.value(2).toInt()},
            {"events", q.value(3).toInt()}, {"kills", q.value(4).toInt()}, {"deep", q.value(5).toInt()}, {"needFacts", q.value(6).toInt()},
            {"eventsUnmatched", q.value(7).toInt()}, {"needShots", q.value(8).toInt()}, {"shots", q.value(9).toInt()},
            {"needMaps", q.value(10).toInt() + unread}, {"mapsToGet", q.value(11).toInt() + (unread ? 1 : 0)}};   // certain special event films not matched to their event yet
}

// What a film row's date is: recorded (the film's own start, or a matched event's), cut (when the cut was made), or
// file (only the file's date is known: a copied film may carry the date it was copied).
static const char *DateIs = "CASE WHEN m.recorded_at IS NOT NULL THEN 'recorded' WHEN m.film_time IS NULL THEN 'file' WHEN m.cut = 1 THEN 'cut' ELSE 'recorded' END";
// Its map and arena filters.
static void placeFilter(const QJsonObject &f, QStringList &where, QVariantList &binds) {
    if (const QString t = f["map"].toString().trimmed(); !t.isEmpty()) { where << "m.terrain = ? COLLATE NOCASE"; binds << t; }
    if (const QString a = f["arena"].toString().trimmed(); !a.isEmpty()) { where << "m.arena = ? COLLATE NOCASE"; binds << a; }
}
// The film's path for playing: the most recently seen place it is still recorded at.
static const char *PathOf = "(SELECT path FROM files WHERE film_id = m.id AND error IS NULL ORDER BY seen_at DESC LIMIT 1)";

// Only these kinds: what a host message is (crash, assist...) is asked for like a kind.
static void kindFilter(const QJsonObject &f, QStringList &where, QVariantList &binds) {
    QStringList kinds, marks;
    for (const QJsonValue &k : f["kinds"].toArray()) if (!k.toString().isEmpty()) { kinds << k.toString(); marks << "?"; }
    if (kinds.isEmpty()) return;
    where << QString("(e.kind IN (%1) OR e.what IN (%1))").arg(marks.join(","));
    for (int i = 0; i < 2; ++i) for (const QString &k : kinds) binds << k;
}

QJsonArray Library::search(const QJsonObject &f, QString *error) const {
    QStringList where; QVariantList binds;
    // Words: every word must be somewhere in the event's names or text, in any case. Words of 3 characters or more go
    // through the full-text index (one MATCH for all of them); shorter ones, which a trigram index can't hold, are
    // looked for directly.
    QStringList ftsWords;
    for (const QString &w : f["text"].toString().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
        if (w.size() >= 3) { ftsWords << "\"" + QString(w).replace("\"", "\"\"") + "\""; continue; }
        where << "(e.actor LIKE ? ESCAPE '\\' OR e.target LIKE ? ESCAPE '\\' OR e.text LIKE ? ESCAPE '\\')";
        const QString like = "%" + QString(w).replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%";
        binds << like << like << like;
    }
    if (!ftsWords.isEmpty()) {
        where.prepend("e.id IN (SELECT rowid FROM events_fts WHERE events_fts MATCH ?)");
        binds.prepend(ftsWords.join(" AND "));
    }
    const QString pilot = f["pilot"].toString().trimmed();
    if (!pilot.isEmpty()) { where << "(e.actor = ? COLLATE NOCASE OR e.target = ? COLLATE NOCASE)"; binds << pilot << pilot; }
    if (f["mine"].toBool()) {
        QStringList who;
        for (const QJsonValue &v : f["pilots"].toArray()) who << v.toString().trimmed();
        QStringList ors;
        for (const char *side : {"e.actor", "e.target"}) for (const QString &n : who) { ors << QString("%1 = ? COLLATE NOCASE").arg(side); binds << n; }
        where << "(" + (ors.isEmpty() ? QString("0") : ors.join(" OR ")) + ")";
    }
    kindFilter(f, where, binds);
    if (const QString from = dayStart(f["from"].toString()); !from.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) >= ?"; binds << from; }
    if (const QString to = dayStart(f["to"].toString(), 1); !to.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) < ?"; binds << to; }
    placeFilter(f, where, binds);
    const int limit = qBound(1, f["limit"].toInt(500), 5000);
    // Near me (needs the deep pass): kills in the film within maxDistance feet of the recorder (default 10,000); other kinds as they are.
    if (f["nearOnly"].toBool()) {
        where << "(e.kind <> 'kill' OR e.id IN (SELECT event_id FROM kill_near WHERE in_film = 1 AND (distance IS NULL OR distance <= ?)))";
        binds << f["maxDistance"].toDouble(10000);
    }
    // shots: only kills that were measured, hardest first (or by one measure), each with its numbers. The one who recorded
    // the film shot them all, so mine is "by one of my names".
    static const QHash<QString, QString> measures{{"hardest", "s.score"}, {"lead", "s.lead"}, {"range", "s.yards"}, {"crossing", "s.crossing"}};
    const bool shots = f["shots"].toBool();
    if (shots) {
        if (f["mine"].toBool()) {
            QStringList ors; for (const QJsonValue &v : f["pilots"].toArray()) { ors << "?"; binds << v.toString().trimmed().toLower(); }
            where << "LOWER(e.actor) IN (" + ors.join(",") + ")";
        }
        if (const QString g = f["guns"].toString(); !g.isEmpty()) { where << "s.role = ?"; binds << g; }
    }
    const QString newest = "COALESCE(m.recorded_at, m.film_time, m.file_time) DESC, e.film_id, e.t, e.id";
    const QString sql = QString("SELECT e.id, e.film_id, e.t, COALESCE(e.what, e.kind), e.actor, e.target, e.text, e.detail, e.number, COALESCE(m.recorded_at, m.film_time, m.file_time), m.length, %1,"
                                " (SELECT distance FROM kill_near WHERE event_id = e.id), m.deep_at IS NOT NULL, m.terrain, %4"
                                "%5 FROM events e JOIN films m ON m.id = e.film_id%6%2 ORDER BY %7 LIMIT %3")
                            .arg(PathOf, where.isEmpty() ? QString() : " WHERE " + where.join(" AND ")).arg(limit).arg(DateIs,
                                 shots ? ", s.score, s.role, s.weapon, s.hits, s.lead, s.yards, s.crossing, s.angle, s.my_g, s.target_g, s.my_climb, s.target_climb" : "",
                                 shots ? " JOIN kill_shot s ON s.event_id = e.id" : "",
                                 shots ? measures.value(f["sort"].toString(), "s.score") + " DESC, " + newest : newest);
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(sql);
    for (const QVariant &b : binds) q.addBindValue(b);
    QJsonArray out;
    if (!q.exec()) { if (error) *error = "search failed: " + q.lastError().text(); return out; }
    while (q.next()) {
        QJsonObject o{{"id", q.value(0).toLongLong()}, {"film", q.value(1).toLongLong()}, {"t", q.value(2).toDouble()},
                               {"kind", q.value(3).toString()}, {"actor", q.value(4).toString()}, {"target", q.value(5).toString()},
                               {"text", q.value(6).toString()}, {"detail", q.value(7).toString()},
                               {"number", q.value(8).isNull() ? -1 : q.value(8).toInt()}, {"fileTime", q.value(9).toString()},
                               {"length", q.value(10).toDouble()}, {"path", q.value(11).toString()},
                               {"distance", q.value(12).isNull() ? -1.0 : q.value(12).toDouble()}, {"deep", q.value(13).toBool()},
                               {"map", q.value(14).toString()}, {"dateIs", q.value(15).toString()}, {"date", localTime(q.value(9).toString())}};
        if (shots) {
            auto n = [&q](int i, double k = 1) { return std::round(q.value(i).toDouble() * k) / k; };
            o["shot"] = QJsonObject{{"score", n(16)}, {"role", q.value(17).toString()}, {"weapon", q.value(18).toString()}, {"hits", q.value(19).toInt()},
                                    {"lead", n(20, 10)}, {"yards", n(21)}, {"crossing", n(22)}, {"angle", n(23)}, {"myG", n(24, 10)}, {"targetG", n(25, 10)},
                                    {"myClimb", n(26)}, {"targetClimb", n(27)}};
        }
        out.append(o);
    }
    return out;
}

// Kills as a sortie shows them: the victories landed, or his kill messages where those are more.
static int killsShown(const QJsonObject &sortie) { return qMax(sortie["victories"].toInt(), int(sortie["kills"].toArray().size())); }

// Rows (newest first) put in another order, then cut to the limit. What a row doesn't have goes last, whichever way round;
// rows that are equal stay newest first. desc: by default the way a player would want it (most, longest, newest; A to Z).
static QJsonArray sorted(QVector<QJsonObject> rows, const QString &key, const QJsonObject &f, int limit) {
    static const QStringList words{"map", "arena", "aircraft", "recorder", "type", "version", "file"};
    static const QHash<QString, QString> fields{{"date", "fileTime"}, {"kills", "myKills"}, {"best", "myBest"}, {"sorties", "mySorties"}};
    const bool text = words.contains(key), desc = f["desc"].toBool(!text);
    if (key != "date" || !desc) {
        auto value = [&key](const QJsonObject &o) -> QVariant {
            if (key == "kills" && o.contains("outcome")) return o.contains("killsKnown") ? QVariant() : QVariant(killsShown(o));   // a sortie
            if (key == "type") return o.contains("cut") ? QVariant(o["cut"].toBool() ? "Clip" : "Full") : QVariant();
            if (key == "file") return o["path"].toString().section('\\', -1).toLower();
            const QJsonValue v = o[fields.value(key, key)];
            return v.isString() ? QVariant(v.toString().toLower()) : v.isDouble() ? QVariant(v.toDouble()) : QVariant();
        };
        QVector<QPair<QVariant, int>> order;
        for (int i = 0; i < rows.size(); ++i) order << qMakePair(value(rows[i]), i);
        std::stable_sort(order.begin(), order.end(), [desc](const auto &x, const auto &y) {
            const bool nx = x.first.isNull() || x.first == QVariant(QString()), ny = y.first.isNull() || y.first == QVariant(QString());
            if (nx || ny) return !nx && ny;
            const auto c = QVariant::compare(x.first, y.first);
            return desc ? c == QPartialOrdering::Greater : c == QPartialOrdering::Less;
        });
        QVector<QJsonObject> in; for (const auto &o : order) in << rows[o.second];
        rows = in;
    }
    QJsonArray out;
    for (const QJsonObject &o : rows) { if (out.size() >= limit) break; out.append(o); }
    return out;
}

QJsonArray Library::films(const QJsonObject &f) const {
    QStringList where{"1"}; QVariantList binds;
    for (const QString &w : f["name"].toString().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
        where << "EXISTS (SELECT 1 FROM files WHERE film_id = m.id AND path LIKE ? ESCAPE '\\')";
        binds << "%" + QString(w).replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%";
    }
    if (const QString r = f["recorder"].toString().trimmed(); !r.isEmpty()) { where << "m.recorder = ? COLLATE NOCASE"; binds << r; }
    placeFilter(f, where, binds);
    const QString pilot = f["pilot"].toString().trimmed(), plane = f["aircraft"].toString().trimmed();
    if (!pilot.isEmpty() || !plane.isEmpty()) {
        // One roster line must fit both: that pilot in that aircraft. No pilot: the one who recorded the film.
        QString one = "EXISTS (SELECT 1 FROM roster r WHERE r.film_id = m.id";
        if (!pilot.isEmpty()) { one += " AND r.pilot = ? COLLATE NOCASE"; binds << pilot; }
        else if (!f["everyone"].toBool()) one += " AND r.is_recorder = 1";
        if (!plane.isEmpty()) { one += " AND r.aircraft LIKE ? ESCAPE '\\'"; binds << likePart(plane); }
        where << one + ")";
    }
    if (const QString s = f["squad"].toString().trimmed(); !s.isEmpty()) {
        where << "EXISTS (SELECT 1 FROM roster r WHERE r.film_id = m.id AND r.squad LIKE ? ESCAPE '\\')"; binds << likePart(s);
    }
    if (const QString t = f["type"].toString(); t == "cut" || t == "full") { where << "m.cut = ?"; binds << (t == "cut" ? 1 : 0); }
    if (f["eventFilms"].toString() == "unknown")   // special event films nobody has said which frame they are
        where << QString("m.event_id IS NULL AND %1").arg(EventFilm);
    if (const QString from = dayStart(f["from"].toString()); !from.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) >= ?"; binds << from; }
    if (const QString to = dayStart(f["to"].toString(), 1); !to.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) < ?"; binds << to; }
    const int limit = qBound(1, f["limit"].toInt(500), 100000);
    const QString sort = f["sort"].toString("date");
    // The player's own flying in each film, from the same sorties My sorties lists (names: his pilot names).
    struct Mine { int kills = 0, best = 0, sorties = 0; };
    QHash<qint64, Mine> mine;
    const bool named = !f["names"].toArray().isEmpty();
    QHash<qint64, QJsonObject> when;
    if (named) { QStringList who; for (const QJsonValue &v : f["names"].toArray()) who << v.toString(); when = marks(who); }
    if (named) for (const QJsonValue &v : sorties({{"pilots", f["names"]}, {"limit", 1000000}})) {
        Mine &m = mine[v["film"].toInteger()];
        const int n = killsShown(v.toObject());
        m.kills += n; m.best = qMax(m.best, n); ++m.sorties;
    }
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QString("SELECT m.id, m.length, COALESCE(m.recorded_at, m.film_time, m.file_time), m.event_count, %1,"
                      " (SELECT COUNT(*) FROM events WHERE film_id = m.id AND kind = 'kill'),"
                      " (SELECT COUNT(*) FROM files WHERE film_id = m.id AND error IS NULL), m.recorder, m.deep_at IS NOT NULL,"
                      " (SELECT COUNT(*) FROM kill_near WHERE film_id = m.id AND in_film = 1), m.event_id,"
                      " (SELECT title FROM event_frames WHERE source_id = m.event_id),"
                      " %4, m.recorded_at, m.terrain, m.game_version, m.cut, m.film_time, %5, m.facts_at IS NOT NULL,"
                      // what whoever recorded it flew, in order, each once
                      " (SELECT GROUP_CONCAT(aircraft, ', ') FROM (SELECT aircraft FROM roster WHERE film_id = m.id AND is_recorder = 1"
                      "   AND aircraft NOT IN " NOT_FLOWN " GROUP BY aircraft ORDER BY MIN(first))),"
                      " (SELECT COUNT(DISTINCT pilot) FROM roster WHERE film_id = m.id), %6, m.arena, m.event_auto"
                      " FROM films m WHERE %2 ORDER BY COALESCE(m.recorded_at, m.film_time, m.file_time) DESC LIMIT %3").arg(PathOf, where.join(" AND ")).arg(sort == "date" && f["desc"].toBool(true) ? limit : -1)   // another order: all of them, sorted below
                 .arg(EventFilm, DateIs, SurelyEvent));
    for (const QVariant &b : binds) q.addBindValue(b);
    QVector<QJsonObject> rows;
    if (!q.exec()) return {};
    while (q.next()) {
        QJsonObject o{{"film", q.value(0).toLongLong()}, {"length", q.value(1).toDouble()}, {"fileTime", q.value(2).toString()},
                      {"events", q.value(3).toInt()}, {"path", q.value(4).toString()}, {"kills", q.value(5).toInt()},
                      {"copies", q.value(6).toInt()}, {"recorder", q.value(7).toString()}, {"deep", q.value(8).toBool()},
                      {"killsInFilm", q.value(9).toInt()}, {"eventFilm", q.value(12).toBool()},
                      {"date", localTime(q.value(2).toString())}, {"dateIs", q.value(18).toString()}, {"map", q.value(14).toString()},
                      {"version", q.value(15).toString()}, {"aircraft", q.value(20).toString()}, {"pilots", q.value(21).toInt()},
                      {"facts", q.value(19).toBool()}, {"killersHidden", q.value(12).toBool() && q.value(22).toBool()}};
        if (!q.value(16).isNull()) o["cut"] = q.value(16).toBool();
        if (!q.value(23).isNull()) o["arena"] = q.value(23).toString();
        if (q.value(24).toBool()) o["eventAuto"] = true;
        if (!q.value(17).isNull()) o["filmTime"] = q.value(17).toString();
        // event: the special event frame the player confirmed (0: none of them); recordedAt: the film's real start, UTC
        if (!q.value(10).isNull()) o["event"] = q.value(10).toLongLong();
        if (!q.value(11).isNull()) o["eventTitle"] = q.value(11).toString();
        if (!q.value(13).isNull()) o["recordedAt"] = q.value(13).toString();
        if (named) {
            // A film that hides who shot whom, or has no kill messages, may be a special event: until it is matched (or he
            // says it is none, event 0) his kills in it aren't known, which isn't the same as none.
            const Mine m = mine.value(o["film"].toInteger());
            const bool known = m.kills > 0 || !o.value("eventFilm").toBool() || o.value("event").toInteger() > 0
                               || (o.contains("event") && !o.value("killersHidden").toBool());   // value(): [] would add an empty "event"
            o["mySorties"] = m.sorties;
            o["marks"] = when.value(o.value("film").toInteger());
            if (known) { o["myKills"] = m.kills; o["myBest"] = m.best; } else o["killsKnown"] = false;
        }
        rows << o;
    }
    return sorted(rows, sort, f, limit);
}

// What the landing's pilot was in then, by the roster, for a landing message that doesn't name it.
static const char *FlownAtLanding = "(SELECT r.aircraft FROM roster r WHERE r.film_id = l.film_id AND r.pilot = l.pilot COLLATE NOCASE"
    " AND r.aircraft NOT IN " NOT_FLOWN " AND r.first <= l.t AND r.last >= l.t - 30 ORDER BY r.last DESC LIMIT 1)";

QJsonArray Library::sorties(const QJsonObject &f, QString *error) const {
    QStringList where{"1"}; QVariantList binds;
    QStringList pilots;
    for (const QJsonValue &v : f["pilots"].toArray()) if (!v.toString().trimmed().isEmpty()) pilots << v.toString().trimmed();
    if (!pilots.isEmpty()) {
        QStringList ors;
        for (const QString &p : pilots) { ors << "l.pilot = ? COLLATE NOCASE"; binds << p; }
        where << "(" + ors.join(" OR ") + ")";
    }
    if (const QString a = f["aircraft"].toString().trimmed(); !a.isEmpty()) {
        where << QString("COALESCE(l.aircraft, %1) LIKE ? ESCAPE '\\'").arg(FlownAtLanding);
        binds << likePart(a);
    }
    // minKills counts what a sortie shows: the landing's victories, or his kill messages where those are more (a landing
    // can say only "landed"). So it is applied to the finished sorties, and the query takes them all.
    const int minKills = f["minKills"].toInt(0);
    if (const QString o = f["outcome"].toString().trimmed(); !o.isEmpty()) { where << "l.outcome = ?"; binds << o; }
    if (const QString from = dayStart(f["from"].toString()); !from.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) >= ?"; binds << from; }
    if (const QString to = dayStart(f["to"].toString(), 1); !to.isEmpty()) { where << "COALESCE(m.recorded_at, m.film_time, m.file_time) < ?"; binds << to; }
    placeFilter(f, where, binds);
    const int limit = qBound(1, f["limit"].toInt(200), 1000000);
    const QString sort = f["sort"].toString("date");
    const int most = minKills > 0 || sort != "date" || !f["desc"].toBool(true) ? -1 : limit;   // -1: SQLite's "no limit"
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    QSqlQuery q(db);
    q.prepare(QString("SELECT l.film_id, l.t, l.pilot, l.outcome, l.victories, l.damage, COALESCE(l.aircraft, %4), l.squad, COALESCE(m.recorded_at, m.film_time, m.file_time), m.length, %1,"
                      // the sortie began after his previous landing, his last death, crash or bail, or his takeoff (a special event's log has
                      // them; not one in the last 5 s: that is his next, the log's clock a little early), whichever came last
                      " MAX(COALESCE((SELECT MAX(p.t) FROM landings p WHERE p.film_id = l.film_id AND p.pilot = l.pilot COLLATE NOCASE AND p.t < l.t), -1),"
                      "     COALESCE((SELECT MAX(d.t) FROM events d WHERE d.film_id = l.film_id AND d.kind = 'kill' AND d.target = l.pilot COLLATE NOCASE AND d.t < l.t), -1),"
                      "     COALESCE((SELECT MAX(u.t) FROM events u WHERE u.film_id = l.film_id AND u.kind = 'takeoff' AND u.actor = l.pilot COLLATE NOCASE AND u.t < l.t - 5), -1),"
                      "     COALESCE((SELECT MAX(c.t) FROM events c WHERE c.film_id = l.film_id AND c.what IN ('crash', 'bail') AND c.actor = l.pilot COLLATE NOCASE AND c.t < l.t - 5), -1)), m.terrain, %5"
                      " FROM landings l JOIN films m ON m.id = l.film_id%2 ORDER BY COALESCE(m.recorded_at, m.film_time, m.file_time) DESC, l.film_id, l.t LIMIT %3")
                  .arg(PathOf, " WHERE " + where.join(" AND ")).arg(most).arg(FlownAtLanding, DateIs));
    for (const QVariant &b : binds) q.addBindValue(b);
    if (!q.exec()) { if (error) *error = "sortie search failed: " + q.lastError().text(); return {}; }
    QSqlQuery k(db);
    k.prepare("SELECT t, target FROM events WHERE film_id = ? AND kind = 'kill' AND actor = ? COLLATE NOCASE AND t > ? AND t <= ? ORDER BY t");
    auto killsOf = [&k](qint64 film, const QString &pilot, double since, double until, double *first) {
        k.addBindValue(film); k.addBindValue(pilot); k.addBindValue(since); k.addBindValue(until); k.exec();
        QJsonArray kills; *first = -1;
        while (k.next()) {
            if (*first < 0) *first = k.value(0).toDouble();
            kills.append(QJsonObject{{"t", k.value(0).toDouble()}, {"victim", k.value(1).toString()}});
        }
        return kills;
    };
    QVector<QJsonObject> rows;
    QHash<QString, int> lastOf;   // film|pilot -> its latest row: a landing told in two messages is one sortie
    while (q.next()) {
        const qint64 film = q.value(0).toLongLong(); const double landed = q.value(1).toDouble();
        const QString pilot = q.value(2).toString(), key = QString::number(film) + "|" + pilot.toLower();
        if (lastOf.contains(key) && landed - rows[lastOf[key]]["landedAt"].toDouble() < 5) {
            // "landed 2 victories in a B-17G" + "landed 1780 damage in a B-17G", or + "landed successfully"
            QJsonObject &o = rows[lastOf[key]];
            if (!q.value(4).isNull()) o["victories"] = q.value(4).toInt();
            if (!q.value(5).isNull()) o["damage"] = q.value(5).toInt();
            if (o["aircraft"].toString().isEmpty()) o["aircraft"] = q.value(6).toString();
            if (o["squad"].toString().isEmpty()) o["squad"] = q.value(7).toString();
            continue;
        }
        double first; const QJsonArray kills = killsOf(film, pilot, q.value(11).toDouble(), landed, &first);
        QJsonObject o{{"film", film}, {"landedAt", landed}, {"end", landed}, {"pilot", pilot}, {"outcome", q.value(3).toString()},
                      {"aircraft", q.value(6).toString()}, {"squad", q.value(7).toString()}, {"fileTime", q.value(8).toString()},
                      {"length", q.value(9).toDouble()}, {"path", q.value(10).toString()}, {"kills", kills},
                      {"map", q.value(12).toString()}, {"dateIs", q.value(13).toString()}, {"date", localTime(q.value(8).toString())},
                      // where Play starts: just before his first kill of the sortie, or before the landing if the film saw none
                      {"start", first >= 0 ? first : qMax(0.0, landed - 60)}};
        if (!q.value(4).isNull()) o["victories"] = q.value(4).toInt();
        if (!q.value(5).isNull()) o["damage"] = q.value(5).toInt();
        lastOf[key] = int(rows.size());
        rows << o;
    }
    // A sortie with no landing message: he was shot down (or the film ended) after some kills. Only for named pilots
    // (the player's own names, or one asked for). What he flew: a special event's log says (his
    // takeoffs, imported from aceshigh.events), or else the film's roster at that moment (empty if he was never near the
    // filmer): with an aircraft asked for, only the sorties where it is known can match.
    const QString outcome = f["outcome"].toString().trimmed(), wantPlane = f["aircraft"].toString().trimmed();
    if (!pilots.isEmpty()) {
        QStringList who; QVariantList wb;
        for (const QString &p : pilots) { who << "?"; wb << p.toLower(); }
        QString dates; QVariantList db2;
        if (const QString from = dayStart(f["from"].toString()); !from.isEmpty()) { dates += " AND COALESCE(m.recorded_at, m.film_time, m.file_time) >= ?"; db2 << from; }
        if (const QString to = dayStart(f["to"].toString(), 1); !to.isEmpty()) { dates += " AND COALESCE(m.recorded_at, m.film_time, m.file_time) < ?"; db2 << to; }
        QStringList place; placeFilter(f, place, db2); for (const QString &w : place) dates += " AND " + w;
        QSqlQuery fl(db);
        fl.prepare("SELECT aircraft FROM roster WHERE film_id = ? AND pilot = ? COLLATE NOCASE AND aircraft NOT IN " NOT_FLOWN
                   " AND first <= ? AND last >= ? ORDER BY last DESC LIMIT 1");
        auto flown = [&fl](qint64 film, const QString &pilot, double from, double to) {
            fl.addBindValue(film); fl.addBindValue(pilot); fl.addBindValue(to); fl.addBindValue(from);
            return fl.exec() && fl.next() ? fl.value(0).toString() : QString();
        };
        // Every kill by or of these pilots, and their landings, in film and time order.
        QSqlQuery e(db);
        e.prepare(QString("SELECT x.film_id, x.t, x.what, x.pilot, x.other, COALESCE(m.recorded_at, m.film_time, m.file_time), m.length, %1, m.terrain, %4 FROM ("
                          " SELECT film_id, t, 'kill' AS what, LOWER(actor) AS pilot, target AS other FROM events WHERE kind = 'kill' AND LOWER(actor) IN (%2)"
                          " UNION ALL SELECT film_id, t, 'death', LOWER(target), actor FROM events WHERE kind = 'kill' AND LOWER(target) IN (%2)"
                          " UNION ALL SELECT film_id, t, 'land', LOWER(pilot), NULL FROM landings WHERE LOWER(pilot) IN (%2)"
                          " UNION ALL SELECT film_id, t, 'assist', LOWER(actor), target FROM events WHERE (kind = 'assist' OR what = 'assist') AND LOWER(actor) IN (%2)"
                          " UNION ALL SELECT film_id, t, 'down', LOWER(actor), what FROM events WHERE what IN ('crash', 'bail') AND LOWER(actor) IN (%2)"
                          " UNION ALL SELECT film_id, t, 'takeoff', LOWER(actor), text FROM events WHERE kind = 'takeoff' AND LOWER(actor) IN (%2)"
                          ") x JOIN films m ON m.id = x.film_id WHERE 1%3"
                          // in the same second: a kill is the old flight's, one who ditched and was credited to someone ditched, and a takeoff starts the next
                          " ORDER BY x.film_id, x.pilot, x.t, CASE x.what WHEN 'kill' THEN 0 WHEN 'assist' THEN 0 WHEN 'land' THEN 1 WHEN 'death' THEN 2 WHEN 'down' THEN 3 ELSE 4 END").arg(PathOf, who.join(","), dates, DateIs));
        for (int i = 0; i < 6; ++i) for (const QVariant &v : wb) e.addBindValue(v);
        for (const QVariant &v : db2) e.addBindValue(v);
        if (e.exec()) {
            // With a special event's takeoffs a flight's kills run from one takeoff to the next: one credited just after he was shot
            // down, or landed, is still that flight's. Without them, the next flight starts at his death or landing.
            QJsonObject cur; QJsonArray kills; QString curKey, plane, downBy;
            bool takeoffs = false; double downAt = -1, landedAt = -1, lastDeath = -1; int assists = 0;
            QString downHow;
            auto close = [&](const QString &how, double t) {
                // from 5 s before his last kill to the end: the kill message comes a few seconds after the fight
                if (!kills.isEmpty() && plane.isEmpty())
                    plane = flown(cur["film"].toInteger(), cur["pilot"].toString(), kills.last()["t"].toDouble() - 5, how == "film ended" ? kills.last()["t"].toDouble() : t);
                if (!kills.isEmpty() && (wantPlane.isEmpty() || plane.contains(wantPlane, Qt::CaseInsensitive))) {
                    cur["kills"] = kills; cur["outcome"] = how; cur["end"] = qMax(t, kills.last()["t"].toDouble()); cur["start"] = kills.first()["t"].toDouble();
                    cur["aircraft"] = plane;
                    if (how == "shot down") cur["shotDownBy"] = downBy; else cur.remove("shotDownBy");
                    if (assists) cur["assists"] = assists; else cur.remove("assists");
                    rows << cur;
                }
                kills = {}; plane.clear(); downAt = -1; assists = 0;
            };
            // A landed (or ditched) sortie is listed above: its assists, and all its kills where the takeoffs say which those are.
            auto landed = [&](const QJsonObject &film, double t, bool all) {
                const QString pilot = curKey.section('|', 1);
                if (all || assists) for (QJsonObject &o : rows) {
                    if (o["film"] != film["film"] || std::abs(o["landedAt"].toDouble(-100) - t) > 5 || o["pilot"].toString().toLower() != pilot) continue;
                    if (assists) o["assists"] = assists;
                    if (all) { o["kills"] = kills; if (!kills.isEmpty()) o["start"] = kills.first()["t"].toDouble(); }
                    break;
                }
                kills = {}; plane.clear(); assists = 0;
            };
            // The flight before a takeoff, or the last one in the film. next: that takeoff, or -1.
            auto endFlight = [&](const QJsonObject &film, double next) {
                if (landedAt >= 0) landed(film, landedAt, true);   // also when someone was credited with him
                else if (downAt >= 0) close(downHow, downAt);
                else if (next >= 0) close("didn't land", next);   // crashed with nobody credited, or left the arena
                else close("film ended", film["length"].toDouble());
                downAt = landedAt = -1;
            };
            QJsonObject film;
            while (e.next()) {
                const QString key = e.value(0).toString() + "|" + e.value(3).toString();
                if (key != curKey) { if (!curKey.isEmpty()) endFlight(film, -1); curKey = key; plane.clear(); takeoffs = false; lastDeath = -1; assists = 0; }
                film = QJsonObject{{"film", e.value(0).toLongLong()}, {"fileTime", e.value(5).toString()}, {"length", e.value(6).toDouble()},
                                   {"path", e.value(7).toString()}, {"map", e.value(8).toString()}, {"dateIs", e.value(9).toString()},
                                   {"date", localTime(e.value(5).toString())}};
                const QString what = e.value(2).toString(); const double t = e.value(1).toDouble();
                if (what == "kill") {
                    if (kills.isEmpty()) { cur = film; cur["pilot"] = e.value(3).toString(); }
                    kills.append(QJsonObject{{"t", t}, {"victim", e.value(4).toString()}});
                } else if (what == "assist") { ++assists;
                } else if (what == "takeoff") { endFlight(film, t); takeoffs = true; plane = e.value(4).toString(); }
                else if (what == "land") {       // a landed sortie: listed above, with its kills
                    if (!takeoffs) landed(film, t, false); else if (landedAt < 0) landedAt = t;
                } else if (what == "down") {     // the host's word for it; after being shot down (or landing) it is the same end
                    const bool bail = e.value(4).toString() == "bail";
                    if (landedAt >= 0 || downAt >= 0 || (lastDeath >= 0 && t - lastDeath < (bail ? 30 : 3))) continue;
                    downHow = bail ? "bailed" : "crashed"; downAt = t;
                    if (!takeoffs) close(downHow, t);
                } else {
                    if (downAt >= 0 && downHow == "shot down") close(downHow, downAt);
                    downBy = e.value(4).toString(); downHow = "shot down"; downAt = lastDeath = t;
                    if (!takeoffs) close(downHow, t);
                }
            }
            if (!curKey.isEmpty()) endFlight(film, -1);
        }
        // the pilot's name as he wrote it, not lower case
        for (QJsonObject &o : rows) for (const QString &p : pilots) if (o["pilot"].toString().compare(p, Qt::CaseInsensitive) == 0) o["pilot"] = p;
    }
    if (!outcome.isEmpty()) rows.removeIf([&outcome](const QJsonObject &o) { return o["outcome"].toString() != outcome; });
    if (minKills > 0) rows.removeIf([minKills](const QJsonObject &o) { return killsShown(o) < minKills; });
    std::sort(rows.begin(), rows.end(), [](const QJsonObject &x, const QJsonObject &y) {
        if (x["fileTime"].toString() != y["fileTime"].toString()) return x["fileTime"].toString() > y["fileTime"].toString();
        if (x["film"].toInteger() != y["film"].toInteger()) return x["film"].toInteger() < y["film"].toInteger();
        return x["start"].toDouble() < y["start"].toDouble();
    });
    // No kills in a film that is or may be a special event not matched to its event: not known, rather than none (as in films()).
    QSet<qint64> hidden;
    QSqlQuery h(QString("SELECT m.id FROM films m WHERE %1 AND (m.event_id IS NULL OR (m.event_id = 0 AND %2))").arg(EventFilm, SurelyEvent), db);
    while (h.next()) hidden << h.value(0).toLongLong();
    for (QJsonObject &o : rows) if (killsShown(o) == 0 && hidden.contains(o["film"].toInteger())) o["killsKnown"] = false;
    return sorted(rows, sort, f, limit);
}

QJsonArray Library::filmEvents(const QJsonObject &f, QString *error) const {
    QStringList where{"1"}; QVariantList binds;
    if (f.contains("film")) { where << "e.film_id = ?"; binds << f["film"].toVariant(); }
    else if (const QString p = f["path"].toString(); !p.isEmpty()) {
        where << "e.film_id = (SELECT film_id FROM files WHERE path = ? COLLATE NOCASE)"; binds << QDir::toNativeSeparators(p);
    } else { if (error) *error = "give a film (id) or its path"; return {}; }
    kindFilter(f, where, binds);
    // Only what the recorder's film shows of him: his kills, who shot him down, his landings, and the host telling him
    // he crashed, collided or bailed. The rest of the arena's kill messages are mostly far away and not in the film.
    QStringList who;
    for (const QJsonValue &v : f["pilots"].toArray()) if (!v.toString().trimmed().isEmpty()) who << v.toString().trimmed().toLower();
    // Near: his own events (as mine) plus the kills the deep pass found in the film within maxDistance of him.
    if (f["near"].toBool()) {
        QString names;
        for (const QString &n : who) { names += names.isEmpty() ? "?" : ",?"; }
        QStringList near{QString("(e.what IN ('crash', 'bail', 'collision', 'assist')%1)").arg(who.isEmpty() ? "" : " AND e.actor IS NULL"),
                         "(e.kind = 'kill' AND e.id IN (SELECT event_id FROM kill_near WHERE in_film = 1 AND (distance IS NULL OR distance <= ?)))"};
        binds << f["maxDistance"].toDouble(10000);
        if (!who.isEmpty()) {
            near << "((e.kind IN ('kill', 'land', 'takeoff', 'assist') OR e.what IS NOT NULL) AND (LOWER(e.actor) IN (" + names + ") OR LOWER(e.target) IN (" + names + ")))";
            for (int i = 0; i < 2; ++i) for (const QString &n : who) binds << n;
        }
        where << "(" + near.join(" OR ") + ")";
    } else if (f["mine"].toBool()) {
        QString names;
        for (const QString &n : who) { names += names.isEmpty() ? "?" : ",?"; }
        QStringList mine{QString("(e.what IN ('crash', 'bail', 'collision', 'assist')%1)").arg(who.isEmpty() ? "" : " AND e.actor IS NULL")};
        if (!who.isEmpty()) {
            mine << "((e.kind IN ('kill', 'land', 'takeoff', 'assist') OR e.what IS NOT NULL) AND (LOWER(e.actor) IN (" + names + ") OR LOWER(e.target) IN (" + names + ")))";
            for (int i = 0; i < 2; ++i) for (const QString &n : who) binds << n;
        }
        where << "(" + mine.join(" OR ") + ")";
    }
    if (f.contains("fromT")) { where << "e.t >= ?"; binds << f["fromT"].toDouble(); }
    if (f.contains("toT")) { where << "e.t <= ?"; binds << f["toT"].toDouble(); }
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QString("SELECT e.t, COALESCE(e.what, e.kind), e.actor, e.target, e.text, e.detail, e.number, (SELECT distance FROM kill_near WHERE event_id = e.id)"
                      " FROM events e WHERE %1 ORDER BY e.t, e.id LIMIT %2")
                  .arg(where.join(" AND ")).arg(qBound(1, f["limit"].toInt(2000), 20000)));
    for (const QVariant &b : binds) q.addBindValue(b);
    QJsonArray out;
    if (!q.exec()) { if (error) *error = "film events failed: " + q.lastError().text(); return out; }
    while (q.next()) {
        QJsonObject o{{"t", q.value(0).toDouble()}, {"kind", q.value(1).toString()}};
        if (!q.value(2).isNull()) o["actor"] = q.value(2).toString();
        if (!q.value(3).isNull()) o["target"] = q.value(3).toString();
        if (!q.value(4).isNull()) o["text"] = q.value(4).toString();
        if (!q.value(5).isNull()) o["detail"] = q.value(5).toString();
        if (!q.value(6).isNull()) o["number"] = q.value(6).toInt();
        if (!q.value(7).isNull()) o["distance"] = q.value(7).toDouble();
        out.append(o);
    }
    return out;
}

QStringList Library::myNames() const {
    QSqlQuery q("SELECT value FROM meta WHERE key = 'my_names'", QSqlDatabase::database(m_conn));
    return q.next() ? q.value(0).toString().split(',', Qt::SkipEmptyParts) : QStringList();
}

void Library::setMyNames(const QStringList &names) {
    QStringList clean;
    for (const QString &n : names) if (!n.trimmed().isEmpty() && !clean.contains(n.trimmed(), Qt::CaseInsensitive)) clean << n.trimmed();
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO meta VALUES ('my_names', ?)"); q.addBindValue(clean.join(',')); q.exec();
}

void Library::setMap(qint64 film, MapState state) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("UPDATE films SET map_missing = ? WHERE id = ?"); q.addBindValue(int(state)); q.addBindValue(film); q.exec();
}

QList<qint64> Library::filmsNeedingShots(bool maps) const {
    QList<qint64> out;
    QSqlQuery q(QString("SELECT m.id FROM films m WHERE %1 AND EXISTS (SELECT 1 FROM files WHERE film_id = m.id AND error IS NULL)%2"
                        " ORDER BY COALESCE(m.recorded_at, m.film_time, m.file_time) DESC").arg(QString(ShotsToDo).arg(OwnKill), maps ? "" : " AND COALESCE(m.map_missing, 0) = 0"),
                QSqlDatabase::database(m_conn));
    while (q.next()) out << q.value(0).toLongLong();
    return out;
}

QVector<ShotKill> Library::shotKillsOf(qint64 film) const {
    QVector<ShotKill> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    // A kill from an event's log has no aircraft ids: the victim's is the roster's, for the time he was in the film.
    q.prepare(QString("SELECT e.id, e.t, COALESCE(e.target_id, (SELECT r.pilot_id FROM roster r WHERE r.film_id = e.film_id AND r.pilot = e.target COLLATE NOCASE"
                      " AND r.first <= e.t + 5 AND r.last >= e.t - 60 ORDER BY r.last DESC LIMIT 1)), e.source IS NOT NULL"
                      " FROM events e JOIN films m ON m.id = e.film_id WHERE e.film_id = ? AND %1 ORDER BY e.t").arg(OwnKill));
    q.addBindValue(film);
    if (q.exec()) while (q.next())
        if (!q.value(2).isNull()) out << ShotKill{q.value(0).toLongLong(), q.value(1).toDouble(), q.value(2).toInt(), q.value(3).toBool()};
    return out;
}

bool Library::storeShots(qint64 film, const QVector<Shot> &shots) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("DELETE FROM kill_shot WHERE film_id = ?"); q.addBindValue(film); q.exec();
    q.prepare("INSERT INTO kill_shot (event_id, film_id, score, role, weapon, hits, hit_t, lead, yards, crossing, angle, my_g, target_g, my_climb, target_climb)"
              " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    for (const Shot &s : shots) {
        if (!s.ok) continue;
        q.addBindValue(s.eventId); q.addBindValue(film); q.addBindValue(s.score); q.addBindValue(s.role); q.addBindValue(s.weapon); q.addBindValue(s.hits);
        for (double v : {s.t, s.lead, s.yards, s.crossing, s.angle, s.myG, s.targetG, s.myClimb, s.targetClimb}) q.addBindValue(v);
        if (!q.exec()) { db.rollback(); return false; }
    }
    q.prepare("UPDATE films SET shots_at = ? WHERE id = ?"); q.addBindValue(now()); q.addBindValue(film);
    if (!q.exec()) { db.rollback(); return false; }
    return db.commit();
}

QList<qint64> Library::filmsNeedingDeep(const QList<qint64> &only, bool maps) const {
    QList<qint64> out;
    QSqlQuery q(QString("SELECT m.id FROM films m WHERE m.deep_at IS NULL AND EXISTS %1%2 ORDER BY COALESCE(m.recorded_at, m.film_time, m.file_time) DESC")
                    .arg("(SELECT 1 FROM files WHERE film_id = m.id AND error IS NULL)", maps || !only.isEmpty() ? "" : " AND COALESCE(m.map_missing, 0) = 0"), QSqlDatabase::database(m_conn));
    while (q.next()) if (only.isEmpty() || only.contains(q.value(0).toLongLong())) out << q.value(0).toLongLong();
    return out;
}

qint64 Library::filmByPath(const QString &path) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT film_id FROM files WHERE path = ? COLLATE NOCASE AND film_id IS NOT NULL"); q.addBindValue(QDir::toNativeSeparators(path));
    return q.exec() && q.next() ? q.value(0).toLongLong() : 0;
}

QString Library::pathOfFilm(qint64 film) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT path FROM files WHERE film_id = ? AND error IS NULL ORDER BY seen_at DESC"); q.addBindValue(film);
    if (!q.exec()) return {};
    while (q.next()) {
        const QString p = q.value(0).toString();
        bool off = false; for (const QString &f : m_unreachable) off = off || isUnder(p, f);
        if (!off && QFileInfo::exists(p)) return p;
    }
    return {};
}

QVector<KillRef> Library::killsOf(qint64 film) const {
    QVector<KillRef> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT id, t, actor_id, target_id FROM events WHERE film_id = ? AND kind = 'kill' ORDER BY t"); q.addBindValue(film);
    if (q.exec()) while (q.next())
        out << KillRef{q.value(0).toLongLong(), q.value(1).toDouble(), q.value(2).isNull() ? -1 : q.value(2).toInt(),
                       q.value(3).isNull() ? -1 : q.value(3).toInt()};
    return out;
}

bool Library::storeDeep(qint64 film, const DeepResult &r) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("DELETE FROM kill_near WHERE film_id = ?"); q.addBindValue(film); q.exec();
    q.prepare("INSERT INTO kill_near (event_id, film_id, in_film, distance, killer_distance, victim_distance, killer_is_recorder,"
              " victim_is_recorder) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    auto feet = [](double d) { return d < 0 ? QVariant() : QVariant(d); };
    QHash<QString, int> recorder;   // who the recorder is: the names on his side of kills
    QSqlQuery names(db);
    names.prepare("SELECT actor, target FROM events WHERE id = ?");
    for (const KillNear &k : r.kills) {
        q.addBindValue(k.eventId); q.addBindValue(film); q.addBindValue(k.inFilm ? 1 : 0); q.addBindValue(feet(k.nearest()));
        q.addBindValue(feet(k.killerFeet)); q.addBindValue(feet(k.victimFeet));
        q.addBindValue(k.killerIsRecorder ? 1 : 0); q.addBindValue(k.victimIsRecorder ? 1 : 0);
        if (!q.exec()) { db.rollback(); return false; }
        if (k.killerIsRecorder || k.victimIsRecorder) {
            names.addBindValue(k.eventId);
            if (names.exec() && names.next()) {
                const QString n = names.value(k.killerIsRecorder ? 0 : 1).toString();
                if (!n.isEmpty() && n != "-" && n.compare("you", Qt::CaseInsensitive) != 0) ++recorder[n];
            }
        }
    }
    QString who; int most = 0;
    for (auto it = recorder.cbegin(); it != recorder.cend(); ++it) if (it.value() > most) { most = it.value(); who = it.key(); }
    q.prepare("UPDATE films SET deep_at = ?, recorder = COALESCE(recorder, ?) WHERE id = ?");
    q.addBindValue(now()); q.addBindValue(who.isEmpty() ? QVariant() : QVariant(who)); q.addBindValue(film);
    if (!q.exec()) { db.rollback(); return false; }
    return db.commit();
}

bool Library::deepDone(qint64 film) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT deep_at IS NOT NULL FROM films WHERE id = ?"); q.addBindValue(film);
    return q.exec() && q.next() && q.value(0).toBool();
}

// ---- special events (event_match.h) ----
bool Library::eventFilm(qint64 film) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare(QString("SELECT %1 FROM films m WHERE m.id = ?").arg(EventFilm)); q.addBindValue(film);
    return q.exec() && q.next() && q.value(0).toBool();
}

QVector<Anchor> Library::anchorsOf(qint64 film) const {
    // The film's own timed moments a frame log also has: a death (a kill whose killer is hidden), a landing, a ditching,
    // a bail or a capture. Never the imported ones.
    QVector<Anchor> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT t, kind, actor, target, text FROM events WHERE film_id = ? AND kind IN ('kill', 'land')"
              " AND (source IS NULL OR source <> 'event') ORDER BY t"); q.addBindValue(film);
    if (q.exec()) while (q.next()) {
        const double t = q.value(0).toDouble();
        if (q.value(1).toString() == "kill") {
            if (!q.value(3).toString().isEmpty() && q.value(3).toString() != "-") out << Anchor{q.value(3).toString().toLower(), "death", t};
        } else if (!q.value(2).toString().isEmpty()) {
            const Landing l = parseLanding(q.value(4).toString());
            out << Anchor{q.value(2).toString().toLower(), l.outcome == "ditched" ? "ditched" : l.outcome == "captured" ? "death"
                                                         : l.outcome == "bailed" ? "bailed" : "landed", t};
        }
    }
    return out;
}

QJsonObject Library::filmInfo(qint64 film) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT m.file_time, m.length, m.recorder, m.event_id, m.recorded_at, f.title, m.film_time, m.cut, m.terrain, m.game_version, " + QString(DateIs) + ","
              " COALESCE(m.recorded_at, m.film_time, m.file_time), m.facts_at IS NOT NULL, " + QString(EventFilm) + ", " + SurelyEvent + ", m.arena, m.event_auto FROM films m"
              " LEFT JOIN event_frames f ON f.source_id = m.event_id WHERE m.id = ?"); q.addBindValue(film);
    if (!q.exec() || !q.next()) return {};
    QJsonObject o{{"film", film}, {"fileTime", q.value(0).toString()}, {"length", q.value(1).toDouble()}, {"path", pathOfFilm(film)}};
    if (!q.value(2).isNull()) o["recorder"] = q.value(2).toString();
    if (!q.value(3).isNull()) o["event"] = q.value(3).toLongLong();
    if (!q.value(4).isNull()) o["recordedAt"] = q.value(4).toString();
    if (!q.value(5).isNull()) o["eventTitle"] = q.value(5).toString();
    if (!q.value(6).isNull()) o["filmTime"] = q.value(6).toString();
    if (!q.value(7).isNull()) o["cut"] = q.value(7).toBool();
    if (!q.value(15).isNull()) o["arena"] = q.value(15).toString();
    if (q.value(16).toBool()) o["eventAuto"] = true;
    o["map"] = q.value(8).toString(); o["version"] = q.value(9).toString();
    o["dateIs"] = q.value(10).toString(); o["date"] = localTime(q.value(11).toString()); o["facts"] = q.value(12).toBool();
    o["eventFilm"] = q.value(13).toBool(); o["killersHidden"] = q.value(13).toBool() && q.value(14).toBool();
    return o;
}

void Library::storeFrames(const QJsonArray &events) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("INSERT OR REPLACE INTO event_frames (source_id, event_type, title, campaign, event_date, listed_at) VALUES (?, ?, ?, ?, ?, ?)");
    for (const QJsonValue &v : events) {
        const QJsonObject e = v.toObject();
        q.addBindValue(e["source_id"].toInteger()); q.addBindValue(e["event_type"].toString());
        q.addBindValue(e["display_title"].toString(e["title"].toString())); q.addBindValue(e["campaign"].toString());
        q.addBindValue(e["event_date"].toString()); q.addBindValue(now());
        q.exec();
    }
    db.commit();
}

QJsonArray Library::framesBetween(const QDate &from, const QDate &to) const {
    QJsonArray out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT source_id, event_type, title, event_date FROM event_frames WHERE event_date >= ? AND event_date < ? ORDER BY event_date");
    q.addBindValue(from.toString(Qt::ISODate)); q.addBindValue(to.addDays(1).toString(Qt::ISODate));
    if (q.exec()) while (q.next())
        out.append(QJsonObject{{"id", q.value(0).toLongLong()}, {"type", q.value(1).toString()}, {"title", q.value(2).toString()},
                               {"date", q.value(3).toString()}});
    return out;
}

QString Library::metaValue(const QString &key) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT value FROM meta WHERE key = ?"); q.addBindValue(key);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}
void Library::setMeta(const QString &key, const QString &value) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)"); q.addBindValue(key); q.addBindValue(value); q.exec();
}

QByteArray Library::frameLog(qint64 id) const {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT json FROM event_logs WHERE source_id = ?"); q.addBindValue(id);
    return q.exec() && q.next() ? q.value(0).toByteArray() : QByteArray();
}
void Library::storeFrameLog(qint64 id, const QByteArray &json) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("INSERT OR REPLACE INTO event_logs (source_id, json, fetched_at) VALUES (?, ?, ?)");
    q.addBindValue(id); q.addBindValue(QString::fromUtf8(json)); q.addBindValue(now()); q.exec();
}

static void undoEvent(QSqlQuery &q, qint64 film) {
    q.prepare("DELETE FROM landings WHERE event_id IN (SELECT id FROM events WHERE film_id = ? AND source = 'event')"); q.addBindValue(film); q.exec();
    q.prepare("DELETE FROM events WHERE film_id = ? AND source = 'event'"); q.addBindValue(film); q.exec();
    q.prepare("UPDATE events SET actor = '-', source = NULL WHERE film_id = ? AND source = 'amended' AND kind = 'kill'"); q.addBindValue(film); q.exec();
    q.prepare("UPDATE landings SET aircraft = NULL WHERE event_id IN (SELECT id FROM events WHERE film_id = ? AND source = 'aircraft')");
    q.addBindValue(film); q.exec();
    q.prepare("UPDATE events SET source = NULL WHERE film_id = ? AND source = 'aircraft'"); q.addBindValue(film); q.exec();
    // Whose kills they were changes: measure them (again) at the next "Add new films".
    q.prepare("DELETE FROM kill_shot WHERE film_id = ?"); q.addBindValue(film); q.exec();
    q.prepare("UPDATE films SET shots_at = NULL WHERE id = ?"); q.addBindValue(film); q.exec();
    q.prepare("UPDATE films SET event_id = NULL, recorded_at = NULL, event_auto = NULL WHERE id = ?"); q.addBindValue(film); q.exec();
}

void Library::clearFilmEvent(qint64 film) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    undoEvent(q, film);
    db.commit();
}

QList<qint64> Library::filmsWithoutAssists() const {
    QList<qint64> out;
    QSqlQuery q("SELECT id FROM films m WHERE event_id > 0 AND NOT EXISTS (SELECT 1 FROM events WHERE film_id = m.id AND kind = 'assist')", QSqlDatabase::database(m_conn));
    while (q.next()) out << q.value(0).toLongLong();
    return out;
}

void Library::addEventAssists(qint64 film, const QVector<Imported> &events) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db);
    q.prepare("INSERT INTO events (film_id, t, kind, actor, target, text, detail, source) SELECT ?1, ?2, 'assist', ?3, ?4, ?5, ?6, 'event'"
              " WHERE NOT EXISTS (SELECT 1 FROM events WHERE film_id = ?1 AND what = 'assist' AND LOWER(actor) = LOWER(?3) AND LOWER(target) = LOWER(?4) AND ABS(t - ?2) < 15)");
    for (const Imported &e : events) if (e.kind == "assist") {
        q.bindValue(0, film); q.bindValue(1, e.t); q.bindValue(2, e.actor); q.bindValue(3, e.target); q.bindValue(4, e.text); q.bindValue(5, e.detail);
        q.exec();
    }
    db.commit();
}

QList<qint64> Library::filmsToMatch() const {
    QList<qint64> out;
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("SELECT m.id FROM films m WHERE m.event_id IS NULL AND m.cut = 0 AND m.film_time IS NOT NULL AND " + QString(EventFilm) +
              " AND (m.event_tried IS NULL OR (m.event_tried <> 'never' AND m.event_tried < ? AND m.film_time >= ?))"
              " ORDER BY m.film_time DESC");
    const QDateTime t = QDateTime::currentDateTimeUtc();
    q.addBindValue(t.addSecs(-3600).toString(Qt::ISODate)); q.addBindValue(t.addDays(-30).toString(Qt::ISODate));
    if (q.exec()) while (q.next()) out << q.value(0).toLongLong();
    return out;
}

void Library::setEventTried(qint64 film, bool never) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("UPDATE films SET event_tried = ? WHERE id = ?"); q.addBindValue(never ? QString("never") : now()); q.addBindValue(film); q.exec();
}

void Library::setEventAuto(qint64 film) {
    QSqlQuery q(QSqlDatabase::database(m_conn));
    q.prepare("UPDATE films SET event_auto = 1 WHERE id = ?"); q.addBindValue(film); q.exec();
}

bool Library::setFilmEvent(qint64 film, qint64 eventId, const QString &recordedAt, const QVector<Imported> &events, QString *error) {
    QSqlDatabase db = QSqlDatabase::database(m_conn);
    db.transaction();
    QSqlQuery q(db), find(db), ins(db), land(db);
    undoEvent(q, film);
    auto fail = [&](const QSqlQuery &which) { if (error) *error = which.lastError().text(); db.rollback(); return false; };
    ins.prepare("INSERT INTO events (film_id, t, kind, actor, target, text, detail, source) VALUES (?, ?, ?, ?, ?, ?, ?, 'event')");
    for (const Imported &e : events) {
        if (e.kind == "kill") {
            // The film's own "- shot down X" at that moment gets its killer; any other kill is added.
            find.prepare("SELECT id FROM events WHERE film_id = ? AND kind = 'kill' AND actor = '-' AND source IS NULL"
                         " AND LOWER(target) = LOWER(?) AND ABS(t - ?) < 15 ORDER BY ABS(t - ?) LIMIT 1");
            find.addBindValue(film); find.addBindValue(e.target); find.addBindValue(e.t); find.addBindValue(e.t);
            if (find.exec() && find.next()) {
                q.prepare("UPDATE events SET actor = ?, source = 'amended' WHERE id = ?");
                q.addBindValue(e.actor); q.addBindValue(find.value(0)); if (!q.exec()) return fail(q);
                continue;
            }
            // An event flown with the kill feed on: the film has this kill already, with its killer.
            find.prepare("SELECT 1 FROM events WHERE film_id = ? AND kind = 'kill' AND source IS NULL AND LOWER(actor) = LOWER(?)"
                         " AND LOWER(target) = LOWER(?) AND ABS(t - ?) < 15 LIMIT 1");
            find.addBindValue(film); find.addBindValue(e.actor); find.addBindValue(e.target); find.addBindValue(e.t);
            if (find.exec() && find.next()) continue;
        }
        if (e.kind == "assist") {   // the film has the recorder's own, where the arena shows them
            find.prepare("SELECT 1 FROM events WHERE film_id = ? AND what = 'assist' AND LOWER(actor) = LOWER(?) AND LOWER(target) = LOWER(?) AND ABS(t - ?) < 15 LIMIT 1");
            find.addBindValue(film); find.addBindValue(e.actor); find.addBindValue(e.target); find.addBindValue(e.t);
            if (find.exec() && find.next()) continue;
        }
        if (e.kind == "land") {
            // The film's own landing message for him: give it the aircraft, don't add a second one.
            find.prepare("SELECT id FROM events WHERE film_id = ? AND kind = 'land' AND source IS NULL AND LOWER(actor) = LOWER(?) AND ABS(t - ?) < 20 LIMIT 1");
            find.addBindValue(film); find.addBindValue(e.actor); find.addBindValue(e.t);
            if (find.exec() && find.next()) {
                if (!e.aircraft.isEmpty()) {
                    q.prepare("UPDATE landings SET aircraft = ? WHERE event_id = ? AND aircraft IS NULL");
                    q.addBindValue(e.aircraft); q.addBindValue(find.value(0)); q.exec();
                    if (q.numRowsAffected() > 0) {
                        q.prepare("UPDATE events SET source = 'aircraft' WHERE id = ?"); q.addBindValue(find.value(0)); q.exec();
                    }
                }
                continue;
            }
        }
        ins.addBindValue(film); ins.addBindValue(e.t); ins.addBindValue(e.kind); ins.addBindValue(orNullStr(e.actor));
        ins.addBindValue(orNullStr(e.target)); ins.addBindValue(orNullStr(e.text)); ins.addBindValue(orNullStr(e.detail));
        if (!ins.exec()) return fail(ins);
        if (e.kind == "land") {
            const QString outcome = e.detail == "ditched" ? "ditched" : e.detail == "bailed" ? "bailed" : "landed";
            land.prepare("INSERT OR REPLACE INTO landings (event_id, film_id, t, pilot, outcome, aircraft) VALUES (?, ?, ?, ?, ?, ?)");
            land.addBindValue(ins.lastInsertId()); land.addBindValue(film); land.addBindValue(e.t); land.addBindValue(e.actor);
            land.addBindValue(outcome); land.addBindValue(orNullStr(e.aircraft));
            if (!land.exec()) return fail(land);
        }
    }
    q.prepare("UPDATE films SET event_id = ?, recorded_at = ? WHERE id = ?");
    q.addBindValue(eventId); q.addBindValue(orNullStr(recordedAt)); q.addBindValue(film);
    if (!q.exec()) return fail(q);
    return db.commit();
}
