#pragma once
// The player's film library: one SQLite file (by default in the app's data folder). It holds only what the viewer
// reported about each film, plus where the film files are. Films are known by the SHA-256 of the whole file, so a film
// copied to several folders is indexed once and listed with every place it is.
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>
#include "event_line.h"
#include "deep_pass.h"
#include "shot_score.h"
#include "event_match.h"

// What the viewer's `film` and `roster` commands say about a film (socket protocol 14 on). A field
// the film doesn't hold is empty. recorded is UTC, from the recording PC's own clock; for a cut film it is when the cut
// was made, and version is the viewer that cut it.
struct RosterLine { int id = -1; QString pilot, country, aircraft, squad; double first = 0, last = 0; bool recorder = false; };
struct FilmFacts {
    bool ok = false, cut = false;
    QString version, recorded, terrain, recorder;
    QString arena;                  // its name in the game's arena list, Library::Offline, or empty: not in the film (before 3.08 Patch 2)
    int recorderId = -1, killFeed = -1;   // killFeed: 1 on, 0 off (a special event), -1 not in the film
    QVector<RosterLine> roster;
};
FilmFacts parseFilmFacts(const QStringList &film, const QStringList &roster);

class Library {
public:
    // Bump when what an index holds changes: films indexed with an older version are indexed again.
    static constexpr int IndexVersion = 1;
    static constexpr const char *Offline = "Offline";   // the arena of a film recorded offline

    bool open(const QString &file, QString *error = nullptr);
    QString file() const { return m_file; }

    QStringList folders() const;
    void addFolder(const QString &path);
    void removeFolder(const QString &path);

    // A file whose path, size and modified time are already recorded (and whose film is up to date) needs no work.
    bool fileKnown(const QString &path, qint64 size, const QString &mtime) const;
    // The film with this hash, if it is indexed at the current IndexVersion; 0 if not.
    qint64 filmBySha(const QString &sha) const;
    void recordFile(const QString &path, qint64 filmId, qint64 size, const QString &mtime, const QString &error = {});
    qint64 storeFilm(const QString &sha, qint64 size, const QString &fileTime, double length, int protocol,
                     const QVector<EventLine> &events);
    // The film's facts: stored with a new film, or on their own for one indexed before the viewer gave them (its events,
    // deep pass and event match stay as they are).
    bool storeFacts(qint64 film, const FilmFacts &facts);
    bool needsFacts(qint64 film) const;
    // Who was in the film, in what, from when to when (path or film id): the viewer's roster, in time order.
    QJsonArray filmRoster(const QJsonObject &filters, QString *error = nullptr) const;
    // When these pilots shot someone down and were shot down, by film (one, or all): {kills: [{t, who}], deaths: [{t, who}]}.
    QHash<qint64, QJsonObject> marks(const QStringList &pilots, qint64 film = 0) const;
    QStringList maps() const;   // every map in the library, by name
    QStringList arenas() const; // and every arena
    // Files under a folder that are no longer there: dropped from the list (their films stay while another copy is known).
    bool sizeKnown(qint64 size) const;   // a file of this size is in the library: a new path may be the same film, moved
    int forgetMissing(const QStringList &seenPaths, const QStringList &underFolders);

    QJsonObject counts() const;
    // Search. Filters (all optional): text (words, each found anywhere in the names or the message, any case), pilot
    // (either side of a kill, the landing pilot, the chat sender), mine with pilots (any of these names), kinds (list), limit. Newest films first, then film time.
    QJsonArray search(const QJsonObject &filters, QString *error = nullptr) const;
    // Films, newest first. Filters (all optional): name (words, each somewhere in a path of the film: its file name or
    // folder, any case), recorder, map, arena, pilot (in the film's roster), aircraft (part of the name; flown by pilot if one is
    // given, else by whoever recorded the film, or by anyone with everyone: true), squad (someone of it in the film),
    // type (full or cut), from / to (YYYY-MM-DD, local days), limit. names (the player's own) adds his kills, best sortie
    // and sorties in each, and marks: when he shot down, was shot down, helped, crashed (or bailed) and collided. sort: date, kills, best, sorties, length, pilots, map, arena, recorder, aircraft, type, version, file.
    // Dates everywhere: when the film was recorded (or cut); the file's date only where the film has none (dateIs).
    QJsonArray films(const QJsonObject &filters = {}) const;
    // Sorties: a landing message (it names the aircraft and the kills) with that pilot's kills before it in the film,
    // since his previous landing or his last death; a landing told in two messages (victories + damage) is one sortie.
    // For named pilots, sorties with no landing too (outcome "shot down", "crashed", "bailed", "film ended" or "didn't land"; aircraft unknown). Filters (all optional): pilots (list; empty = everyone), aircraft (part of the name,
    // any case), minKills (landed victories, or his kill messages if more), outcome, from / to (YYYY-MM-DD), limit. Newest films first, or
    // sort: date, kills, damage, aircraft, map; desc turns any sort round.
    QJsonArray sorties(const QJsonObject &filters, QString *error = nullptr) const;
    // One film's events in order (path or film id), optionally only some kinds and a stretch of film time; mine (with
    // pilots): only his kills, deaths, landings and crash / collision / bail messages, what his film shows.
    QJsonArray filmEvents(const QJsonObject &filters, QString *error = nullptr) const;
    // The player's own pilot names (several: IDs change over the years). Sorties default to them.
    // How hard each kill was (shot_score.h): the films with kills by whoever recorded them, still to measure; those kills.
    // maps: also those that need their map downloaded first (left out otherwise: the viewer can crash without it).
    QList<qint64> filmsNeedingShots(bool maps = false) const;
    static constexpr const char *NeedsMap = "its map needs a terrain file that isn't on this PC yet";   // a file's error, until it is downloaded
    enum MapState { MapThere = 0, MapMissing = 1, MapNotToBeHad = 2 };   // the last: it was asked for and still isn't there
    void setMap(qint64 film, MapState state);
    QVector<ShotKill> shotKillsOf(qint64 film) const;
    bool storeShots(qint64 film, const QVector<Shot> &shots);
    // The deep pass (deep_pass.h): films still to do (newest first; only those, if given), what it needs of a film,
    // and its results. A film indexed again loses them (its events are new).
    QList<qint64> filmsNeedingDeep(const QList<qint64> &only = {}, bool maps = false) const;
    qint64 filmByPath(const QString &path) const;
    bool deepDone(qint64 film) const;
    QString pathOfFilm(qint64 film) const;
    // Folders that can't be reached now (a NAS that is off): asking for a file there takes seconds each, so they are not asked.
    void setUnreachable(const QStringList &folders) { m_unreachable = folders; }
    QVector<KillRef> killsOf(qint64 film) const;
    bool storeDeep(qint64 film, const DeepResult &r);
    QStringList myNames() const;
    // Special events (event_match.h). eventFilm: recorded in a special events arena or with the kill feed off; for a film that doesn't say, one with no
    // kill message naming its killer. frames: aceshigh.events' list, kept;
    // frameLog: a frame's API reply, fetched once. setFilmEvent: the frame the player confirmed (0 = none of them) with
    // its log on the film's clock; clearFilmEvent undoes it.
    bool eventFilm(qint64 film) const;
    QVector<Anchor> anchorsOf(qint64 film) const;
    QJsonObject filmInfo(qint64 film) const;   // fileTime, length, recorder, event (id), eventTitle, recordedAt
    void storeFrames(const QJsonArray &apiEvents);
    QJsonArray framesBetween(const QDate &from, const QDate &to) const;
    QString metaValue(const QString &key) const;
    void setMeta(const QString &key, const QString &value);
    QByteArray frameLog(qint64 id) const;
    void storeFrameLog(qint64 id, const QByteArray &json);
    bool setFilmEvent(qint64 film, qint64 eventId, const QString &recordedAt, const QVector<Imported> &events, QString *error = nullptr);
    void clearFilmEvent(qint64 film);
    // Films AHDB may match to their event by itself (Core::matchEvents): full films that are or may be from a special
    // event (eventFilm), with their own date, not matched yet. Each is looked at once; one recorded in the last 30 days again an hour later at the earliest, as its
    // log may not have been on the site yet. never: a match the player undid isn't made again.
    QList<qint64> filmsToMatch() const;
    QList<qint64> filmsWithoutAssists() const;   // matched before 0.3.2, which was the first to keep a log's assists
    void addEventAssists(qint64 film, const QVector<Imported> &events);
    void setEventTried(qint64 film, bool never = false);
    void setEventAuto(qint64 film);   // AHDB made the match, not the player
    void setMyNames(const QStringList &names);

private:
    QStringList m_unreachable;
    QString m_file;
    QString m_conn = "library";
};
