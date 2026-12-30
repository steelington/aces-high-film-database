#include "indexer.h"
#include "event_line.h"
#include "deep_pass.h"
#include "library.h"
#include "viewer_link.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <algorithm>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTimer>
#include <QtConcurrent>
#include <QtMath>

namespace {
QString sha256Of(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    if (!h.addData(&f)) return {};
    return QString::fromLatin1(h.result().toHex());
}
}

Indexer::Indexer(Library *lib, ViewerLink *link, QObject *parent) : QObject(parent), m_lib(lib), m_link(link) {
    connect(&m_hash, &QFutureWatcher<QString>::finished, this, &Indexer::hashed);
    connect(&m_walk, &QFutureWatcher<QStringList>::finished, this, &Indexer::found);
}

QJsonObject Indexer::progress() const {
    const int found = m_phase == "finding" && m_walking ? m_walking->load() : m_found;
    // Time left for phase 2, from the films read so far (restarts included, as they are part of the run).
    const double each = m_read > 0 ? m_readSecs / m_read : 4.0;
    const double deepEach = m_deepDone > 0 ? m_deepSecs / m_deepDone : 60.0;
    return {{"running", m_running}, {"phase", m_phase}, {"found", found}, {"checked", m_checked}, {"toRead", m_toRead},
            {"deep", m_deep}, {"deepTotal", m_deepTotal}, {"deepDone", m_deepDone}, {"deepFailed", m_deepFailed},
            {"shotsTotal", m_shotsTotal}, {"shotsDone", m_shotsDone}, {"shotsFailed", m_shotsFailed}, {"shotsKills", m_shotsKills},
            {"shotsSecondsLeft", m_phase == "shots" && m_shotsDone ? m_shotsSecs / m_shotsDone * (m_shotsTotal - m_shotsDone) : 0.0},
            {"deepSecondsLeft", m_phase == "deep" ? deepEach * (m_deepTotal - m_deepDone) : 0.0},
            {"read", m_read}, {"indexed", m_indexed}, {"updated", m_updated}, {"skipped", m_skipped}, {"failed", m_failed}, {"left", m_left}, {"leftNewer", m_leftNewer}, {"current", m_current},
            {"lastSeconds", m_secs}, {"secondsLeft", m_phase == "reading" ? each * (m_toRead - m_read) : 0.0},
            {"viewerRestarts", m_restarts}, {"maps", m_maps}, {"withoutMap", m_noMap}, {"unreachable", m_unreached}, {"recycleEvery", m_recycleEvery}};
}

void Indexer::start(const QStringList &folders, bool deep, bool maps, const QDate &from, const QDate &to) {
    if (m_running) return;
    m_from = from; m_to = to; m_left = m_leftNewer = 0;
    m_maps = maps; m_noMap = 0; m_doomed = false;
    m_shotsTotal = m_shotsDone = m_shotsFailed = m_shotsKills = 0; m_shotsSecs = 0;
    m_deep = deep; m_deepOnly.clear(); m_deepTotal = m_deepDone = m_deepFailed = 0; m_deepSecs = 0;
    m_files.clear(); m_seen.clear(); m_new.clear(); m_factsQueued.clear(); m_folders = folders;
    m_found = m_checked = m_toRead = m_read = m_indexed = m_updated = m_skipped = m_failed = m_opens = m_restarts = 0;
    m_readSecs = 0; m_current.clear();
    m_running = true; m_stopping = false; m_phase = "finding";
    // The walk can take a while on a big NAS folder: a worker thread, counting as it goes.
    m_walking = std::make_shared<std::atomic<int>>(0);
    auto counter = m_walking;
    m_reached = std::make_shared<QStringList>();
    m_walk.setFuture(QtConcurrent::run([folders, counter, reached = m_reached] {
        QList<QPair<qint64, QString>> dated;
        for (const QString &folder : folders) {
            if (!QFileInfo(folder).isDir()) continue;   // a share that is off: seconds, once
            QDirIterator it(folder, {"*.ahf"}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) { const QFileInfo f = it.nextFileInfo(); dated << qMakePair(-f.lastModified().toMSecsSinceEpoch(), QDir::toNativeSeparators(f.filePath())); counter->store(int(dated.size())); }
            if (QFileInfo(folder).isDir()) *reached << folder;
        }
        std::sort(dated.begin(), dated.end());   // newest first: a run stopped early has the films wanted most
        QStringList files;
        for (const auto &f : std::as_const(dated)) files << f.second;
        return files;
    }));
    emit message(QString("Finding films in %1 folder(s) and their subfolders...").arg(folders.size()));
    emit changed();
}

void Indexer::startDeep(const QList<qint64> &films) {
    if (m_running) return;
    m_deep = true; m_deepOnly = films; m_maps = false; m_noMap = 0; m_doomed = false;
    m_found = m_checked = m_toRead = m_read = m_indexed = m_updated = m_skipped = m_failed = m_opens = m_restarts = 0;
    m_deepTotal = m_deepDone = m_deepFailed = 0; m_deepSecs = 0; m_current.clear(); m_seen.clear(); m_folders.clear();
    m_shotsTotal = m_shotsDone = m_shotsFailed = m_shotsKills = 0; m_shotsSecs = 0;
    m_running = true; m_stopping = false;
    nextPhase();   // straight to the deep phase
}

void Indexer::stop() { if (m_running) { m_stopping = true; emit message("Stopping..."); } }

void Indexer::found() {
    m_files = m_walk.result(); m_found = int(m_files.size());
    QStringList missing;
    for (const QString &f : m_folders) if (!m_reached->contains(f)) missing << f;
    m_lib->setUnreachable(missing);
    emit message(QString("%1 films found").arg(m_found)
                 + (missing.isEmpty() ? QString() : " (not reachable now: " + missing.join(", ") + ")"));
    m_unreached = QJsonArray::fromStringList(missing);
    m_phase = "checking"; emit changed();
    check();
}

// Phase 1, one file at a time.
void Indexer::check() {
    if (m_stopping || m_checked >= m_files.size()) {
        if (m_stopping) { done(); return; }
        m_phase = "reading"; m_toRead = int(m_new.size()); m_current.clear();
        emit message(QString("%1 film(s) to read: %2 new, %3 already known but without their date, map and pilots%4")
                         .arg(m_toRead).arg(m_toRead - m_factsQueued.size()).arg(m_factsQueued.size())
                         .arg(m_left ? QString("; %1 left out by date").arg(m_left) : QString()));
        emit changed();
        QTimer::singleShot(0, this, &Indexer::read);
        return;
    }
    m_current = m_files.at(m_checked);
    m_seen << m_current;
    const QFileInfo fi(m_current);
    m_size = fi.size();
    m_mtime = fi.lastModified().toUTC().toString(Qt::ISODate);
    if (m_lib->fileKnown(m_current, m_size, m_mtime)) { known(m_lib->filmByPath(m_current)); return; }
    const QDate day = fi.lastModified().date();
    m_outside = (m_from.isValid() && day < m_from) || (m_to.isValid() && day > m_to);
    if (m_outside && !m_lib->sizeKnown(m_size)) { leaveOut(); return; }
    m_hash.setFuture(QtConcurrent::run(sha256Of, m_current));
}

void Indexer::leaveOut() {
    ++m_left;
    if (m_to.isValid() && QFileInfo(m_current).lastModified().date() > m_to) ++m_leftNewer;
    finishFile();
}

void Indexer::hashed() {
    m_sha = m_hash.result();
    if (m_sha.isEmpty()) { fail("couldn't read the file"); return; }
    if (const qint64 id = m_lib->filmBySha(m_sha)) {   // the same film somewhere else: one more place for it
        m_lib->recordFile(m_current, id, m_size, m_mtime);
        known(id); return;
    }
    if (m_outside) { leaveOut(); return; }
    m_new.enqueue({m_current, m_sha, m_mtime, m_size});
    finishFile();
}

// A film already in the library: nothing to do, unless it was indexed before the viewer gave the film's facts.
void Indexer::known(qint64 film) {
    if (m_lib->needsFacts(film) && !m_factsQueued.contains(film)) {
        m_factsQueued.insert(film);
        m_new.enqueue({m_current, {}, m_mtime, m_size, film});
    } else ++m_skipped;
    finishFile();
}

// The next file from the event loop, not from here: thousands of known files in a row would otherwise nest calls.
void Indexer::finishFile() {
    if (m_phase == "shots") { ++m_shotsDone; emit changed(); QTimer::singleShot(0, this, &Indexer::shotsNext); return; }
    if (m_phase == "deep") { ++m_deepDone; emit changed(); QTimer::singleShot(0, this, &Indexer::deepNext); return; }
    if (m_phase == "checking") { ++m_checked; emit changed(); QTimer::singleShot(0, this, &Indexer::check); return; }
    ++m_read; emit changed(); QTimer::singleShot(0, this, &Indexer::read);
}

// Phase 2, one new film at a time.
void Indexer::read() {
    if (m_stopping || m_new.isEmpty()) { done(); return; }
    const NewFilm n = m_new.dequeue();
    m_current = n.path; m_sha = n.sha; m_size = n.size; m_mtime = n.mtime; m_factsFor = n.factsFor;
    m_retried = false;
    emit changed();
    if (const qint64 id = m_factsFor ? 0 : m_lib->filmBySha(m_sha)) {   // a second copy of a film added earlier in this run
        m_lib->recordFile(m_current, id, m_size, m_mtime);
        ++m_skipped; finishFile(); return;
    }
    m_resume = [this] { readFilm(); };
    if (!m_link->connected()) { freshViewerThen("the film viewer isn't connected"); return; }
    if (viewerIsDue()) {
        freshViewerThen(dueWhy());
        return;
    }
    readFilm();
}

void Indexer::done() {
    if (!m_stopping) {
        m_phase = "shots";
        m_shotsQueue.clear();
        for (qint64 id : m_lib->filmsNeedingShots(m_maps)) if (!m_lib->pathOfFilm(id).isEmpty()) m_shotsQueue.enqueue(id);   // on a drive that is off: next time
        m_shotsTotal = int(m_shotsQueue.size());
        if (m_shotsTotal) emit message(QString("Shots: %1 film(s) with kills to measure").arg(m_shotsTotal));
        emit changed();
        QTimer::singleShot(0, this, &Indexer::shotsNext);
        return;
    }
    nextPhase();
}

// Is the opened film without its map? The reply says so for a map that is old or missing. For a map whose shared terrain
// set (terrset02.res) is missing only the question does, and once that is answered No the viewer crashes at its next command.
bool Indexer::mapNotThere(const QString &opened) {
    if (opened.contains("not on this computer")) return true;
    if (questions() == Yes || !m_link->asked().contains("terrain set")) return false;
    m_doomed = questions() == No;
    return m_doomed;
}

// The opened film's map isn't on this PC (its reply says so): moving through it can crash the viewer, so it isn't measured.
bool Indexer::withoutMap(qint64 film, const QString &opened) {
    const bool missing = mapNotThere(opened);
    m_lib->setMap(film, !missing ? Library::MapThere : m_maps ? Library::MapNotToBeHad : Library::MapMissing);
    if (missing) { ++m_noMap; emit message(QFileInfo(m_current).fileName() + ": its map isn't on this PC, so it wasn't measured"); }
    return missing;
}

// Phase 3, one film at a time.
void Indexer::shotsNext() {
    if (m_stopping || m_shotsQueue.isEmpty()) { nextPhase(); return; }
    m_shotsId = m_shotsQueue.dequeue();
    m_current = m_lib->pathOfFilm(m_shotsId);
    m_retried = false;
    emit changed();
    if (m_current.isEmpty()) { ++m_shotsFailed; emit message("Shots: a film has no copy that can be reached now"); finishFile(); return; }
    m_resume = [this] { shotsFilm(); };
    if (!m_link->connected()) { freshViewerThen("the film viewer isn't connected"); return; }
    if (viewerIsDue()) {
        freshViewerThen(dueWhy());
        return;
    }
    shotsFilm();
}

void Indexer::shotsFilm() {
    m_shotsTimer.start(); ++m_opens; m_windows.clear(); m_shots.clear();
    m_link->send("open " + m_current, [this](const QStringList &l, bool err) {
        static const QRegularExpression re(R"(^opened .+ length ([\d.]+) s in)");
        QString opened; for (const QString &x : l) if (x.startsWith("opened ")) opened = x;
        const auto m = re.match(opened);
        if (err || !m.hasMatch()) { shotsLost(l.value(0, "the viewer didn't open it")); return; }
        if (withoutMap(m_shotsId, opened)) { finishFile(); return; }
        const double length = m.captured(1).toDouble();
        m_link->send("events impact", [this, length](const QStringList &ev, bool err2) {
            if (err2) { shotsLost(ev.value(0, "the viewer didn't list the hits")); return; }
            m_windows = shotWindows(m_lib->shotKillsOf(m_shotsId), parseImpacts(ev), length);
            shotsKill();
        }, 600000);
    }, 60 * 60000);   // a map to download can take a while
}

// The film's next kill: both aircraft around his hits. Stopping leaves the film for next time.
void Indexer::shotsKill() {
    if (m_stopping) { finishFile(); return; }
    if (m_shots.size() == m_windows.size()) {
        if (!m_lib->storeShots(m_shotsId, m_shots)) { ++m_shotsFailed; emit message("Shots: couldn't save them in the library"); finishFile(); return; }
        const double secs = m_shotsTimer.elapsed() / 1000.0; m_secs = secs; m_shotsSecs += secs;
        int ok = 0; for (const Shot &s : m_shots) ok += s.ok;
        m_shotsKills += ok;
        emit message(QString("Shots: %1: %2 kill(s) measured (%3 s)").arg(QFileInfo(m_current).fileName()).arg(ok).arg(secs, 0, 'f', 1));
        emit filmIndexed(); finishFile(); return;
    }
    const ShotWindow &w = m_windows.at(m_shots.size());
    m_link->send(QString("tracks %1 %2 0.1").arg(w.from, 0, 'f', 2).arg(w.to, 0, 'f', 2), [this](const QStringList &lines, bool err) {
        if (err) { shotsLost(lines.value(0, "the viewer didn't give the tracks")); return; }
        m_shots << measureShot(m_windows.at(m_shots.size()), lines);
        shotsKill();
    }, 10 * 60000);
}

void Indexer::shotsLost(const QString &error) {
    if (!m_link->connected() && !m_retried && m_restart) {
        m_retried = true;
        emit message(QFileInfo(m_current).fileName() + ": " + error + " - the link was lost, trying it once more");
        freshViewerThen("the link to the viewer was lost");
        return;
    }
    ++m_shotsFailed; emit message("Shots: " + QFileInfo(m_current).fileName() + ": " + error); finishFile();
}

void Indexer::nextPhase() {
    if (m_deep && !m_stopping && m_phase != "deep") {
        m_phase = "deep";
        m_deepQueue.clear();
        for (qint64 id : m_lib->filmsNeedingDeep(m_deepOnly, m_maps)) m_deepQueue.enqueue(id);
        m_deepTotal = int(m_deepQueue.size());
        emit message(QString("Deep pass: %1 film(s) to check for what happened near the recorder").arg(m_deepTotal));
        emit changed();
        QTimer::singleShot(0, this, &Indexer::deepNext);
        return;
    }
    finish();
}

void Indexer::finish() {
    const bool complete = !m_stopping;
    if (complete) {
        const int gone = m_folders.isEmpty() ? 0 : m_lib->forgetMissing(m_seen, *m_reached);
        if (gone) emit message(QString("%1 film file(s) no longer there were dropped from the list").arg(gone));
    }
    m_running = false; m_stopping = false; m_current.clear(); m_phase.clear();
    emit message(QString("Indexing %1: %2 added, %3 brought up to date, %4 already known, %5 couldn't be read")
                     .arg(complete ? "done" : "stopped").arg(m_indexed).arg(m_updated).arg(m_skipped).arg(m_failed)
                 + (m_deep ? QString("; deep pass %1 of %2 films").arg(m_deepDone).arg(m_deepTotal) : QString()));
    emit changed();
    emit finished();
}

// Phase 4, one film at a time.
void Indexer::deepNext() {
    if (m_stopping || m_deepQueue.isEmpty()) { finish(); return; }
    m_deepId = m_deepQueue.dequeue();
    m_current = m_lib->pathOfFilm(m_deepId);
    m_retried = false;
    emit changed();
    if (m_current.isEmpty()) { ++m_deepFailed; emit message("Deep pass: a film has no copy that can be reached now"); finishFile(); return; }
    m_resume = [this] { deepFilm(); };
    if (!m_link->connected()) { freshViewerThen("the film viewer isn't connected"); return; }
    if (viewerIsDue()) {
        freshViewerThen(dueWhy());
        return;
    }
    deepFilm();
}

void Indexer::deepFilm() {
    auto timer = std::make_shared<QElapsedTimer>(); timer->start();
    ++m_opens;
    auto lostOrFail = [this](const QString &error) {
        if (!m_link->connected() && !m_retried && m_restart) {
            m_retried = true;
            emit message(QFileInfo(m_current).fileName() + ": " + error + " - the link was lost, trying it once more");
            freshViewerThen("the link to the viewer was lost");
            return;
        }
        ++m_deepFailed; emit message("Deep pass: " + QFileInfo(m_current).fileName() + ": " + error); finishFile();
    };
    m_link->send("open " + m_current, [this, timer, lostOrFail](const QStringList &l, bool err) {
        static const QRegularExpression re(R"(^opened .+ length ([\d.]+) s in)");
        QString opened; for (const QString &x : l) if (x.startsWith("opened ")) opened = x;
        const auto m = re.match(opened);
        if (err || !m.hasMatch()) { lostOrFail(l.value(0, "the viewer didn't open it")); return; }
        if (withoutMap(m_deepId, opened)) { ++m_deepFailed; finishFile(); return; }
        const QString range = "tracks 0 " + m.captured(1) + " 2";   // the film's own length: tracks must be inside it
        m_link->send(range, [this, timer, lostOrFail](const QStringList &lines, bool err2) {
            if (err2) { lostOrFail(lines.value(0, "the viewer didn't give the tracks")); return; }
            const DeepResult r = analyseTracks(lines, m_lib->killsOf(m_deepId));
            if (!m_lib->storeDeep(m_deepId, r)) { lostOrFail("couldn't save it in the library"); return; }
            m_secs = timer->elapsed() / 1000.0; m_deepSecs += m_secs;
            int in = 0; for (const KillNear &k : r.kills) in += k.inFilm;
            emit message(QString("Deep pass: %1: %2 of %3 kills in the film (%4 s)").arg(QFileInfo(m_current).fileName())
                             .arg(in).arg(r.kills.size()).arg(m_secs, 0, 'f', 1));
            emit filmIndexed();
            finishFile();
        }, 30 * 60000);
    }, 60 * 60000);   // a map to download can take a while
}

// The open film's facts: when it was recorded, the map, the game version, who recorded it, and everyone in it.
void Indexer::readFacts(std::function<void(const FilmFacts &)> then, std::function<void(const QString &)> failed) {
    m_link->send("film", [this, then, failed](const QStringList &film, bool err) {
        if (err) { failed(film.value(0, "the viewer didn't say when it was recorded")); return; }
        m_link->send("roster", [film, then, failed](const QStringList &roster, bool err2) {
            if (err2) { failed(roster.value(0, "the viewer didn't say who was in it")); return; }
            const FilmFacts f = parseFilmFacts(film, roster);
            if (!f.ok) { failed("the viewer's film line isn't one AHDB knows: " + film.value(0)); return; }
            then(f);
        }, 120000);
    }, 60000);
}

void Indexer::readFilm() {
    auto timer = std::make_shared<QElapsedTimer>(); timer->start();
    // A viewer that has to ask its user something (a terrain to download) waits for an answer: allow ten minutes.
    ++m_opens;
    // A link lost on the way (the viewer closed or crashed): a fresh viewer, and this film once more.
    auto lostOrFail = [this](const QString &error) {
        if (!m_link->connected() && !m_retried && m_restart) {
            m_retried = true;
            emit message(QFileInfo(m_current).fileName() + ": " + error + " - the link was lost, trying it once more");
            freshViewerThen("the link to the viewer was lost");
            return;
        }
        fail(error);
    };
    m_link->send("open " + m_current, [this, timer, lostOrFail](const QStringList &l, bool err) {
        static const QRegularExpression re(R"(^opened .+ length ([\d.]+) s in)");
        // the reply can start with "waiting for the user: ..." (a terrain question) before "opened ..."
        QString opened; for (const QString &x : l) if (x.startsWith("opened ")) opened = x;
        const auto m = re.match(opened);
        if (err || !m.hasMatch()) { lostOrFail(l.value(0, "the viewer didn't open it")); return; }
        const double length = m.captured(1).toDouble();
        const bool noMap = mapNotThere(opened);
        if (m_doomed) { fail(Library::NeedsMap); return; }
        if (m_factsFor) {
            if (noMap) m_lib->setMap(m_factsFor, Library::MapMissing);
            readFacts([this, timer](const FilmFacts &facts) {
                if (!m_lib->storeFacts(m_factsFor, facts)) { fail("couldn't save it in the library"); return; }
                m_secs = timer->elapsed() / 1000.0; m_readSecs += m_secs;
                ++m_updated; emit filmIndexed(); finishFile();
            }, lostOrFail);
            return;
        }
        m_link->send("events kill,land,system,chat,drop", [this, timer, length, noMap, lostOrFail](const QStringList &ev, bool err2) {
            if (err2) { lostOrFail(ev.value(0, "the viewer didn't list its events")); return; }
            QVector<EventLine> events;
            for (const QString &line : ev) if (line.startsWith("event ")) events << parseEventLine(line);
            readFacts([this, timer, length, noMap, events](const FilmFacts &facts) {
                const qint64 id = m_lib->storeFilm(m_sha, m_size, m_mtime, length, m_link->protocol(), events);
                if (!id || !m_lib->storeFacts(id, facts)) { fail("couldn't save it in the library"); return; }
                if (noMap) m_lib->setMap(id, Library::MapMissing);
                m_lib->recordFile(m_current, id, m_size, m_mtime);
                m_secs = timer->elapsed() / 1000.0; m_readSecs += m_secs;
                ++m_indexed; emit filmIndexed(); finishFile();
            }, lostOrFail);
        }, 600000);
    }, 600000);
}

void Indexer::fail(const QString &error) {
    // A film already in the library stays there as it was; its facts are tried again next time.
    if (!m_factsFor) m_lib->recordFile(m_current, 0, m_size, m_mtime, error);
    emit message(QFileInfo(m_current).fileName() + ": " + error);
    ++m_failed; finishFile();
}


void Indexer::freshViewerThen(const QString &why) {
    if (!m_restart) { fail(why); m_stopping = true; return; }
    emit message("Indexing: " + why);
    m_restart(why, [this](bool ok) {
        if (!ok) {
            m_stopping = true;
            if (m_phase == "shots") { ++m_shotsFailed; finishFile(); }
            else if (m_phase == "deep") { ++m_deepFailed; finishFile(); } else fail("the film viewer couldn't be started again");
            return;
        }
        ++m_restarts; m_opens = 0; m_doomed = false;
        if (m_resume) m_resume(); else readFilm();
    });
}
