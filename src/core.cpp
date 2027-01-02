#include "core.h"
#include "viewer_process.h"
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSettings>
#include <QTimer>
#include <QUrl>

Core::Core(const QString &dbFile, QObject *parent) : QObject(parent), m_indexer(&m_lib, &m_link) {
    if (!m_lib.open(dbFile, &m_dbError)) m_dbError = "Couldn't open the library " + dbFile + ": " + m_dbError;
    m_counts = m_lib.counts(); m_maps = m_lib.maps(); m_arenas = m_lib.arenas(); readFsoStats(); if (m_dbError.isEmpty()) addAssists();
    // Every status line also goes to library.log beside the library file, with the time: what happened during a long
    // indexing run can be read afterwards.
    m_log.setFileName(QFileInfo(dbFile).absoluteDir().filePath("library.log"));
    m_log.open(QIODevice::Append | QIODevice::Text);
    connect(this, &Core::message, this, [this](const QString &text) {
        if (!m_log.isOpen()) return;
        m_log.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz ") + text + "\n").toUtf8());
        m_log.flush();
    });
    m_viewerPath = QSettings().value("viewerPath").toString();
    if (m_viewerPath.isEmpty() || !QFileInfo::exists(m_viewerPath)) m_viewerPath = ViewerProcess::find().value(0);
    connect(&m_link, &ViewerLink::connectedChanged, this, [this](bool on) {
        m_waiting.clear();
        emit changed();
    });
    connect(&m_link, &ViewerLink::waitingForUser, this, [this](const QString &q) {
        if (m_indexer.running() && m_indexer.questions() != Indexer::Ask) return;   // the watch below answers it
        m_waiting = q;
        if (!m_viewerPath.isEmpty()) ViewerProcess::show(m_viewerPath);   // the question is in the viewer's window
        emit message("The film viewer is asking: " + q + " (answer it in the viewer)");
        emit changed();
    });
    connect(&m_link, &ViewerLink::log, this, &Core::message);
    connect(&m_indexer, &Indexer::changed, this, [this] { if (!m_indexer.running()) { m_counts = m_lib.counts(); m_maps = m_lib.maps(); m_arenas = m_lib.arenas(); m_link.release(); } emit changed(); });
    connect(&m_indexer, &Indexer::finished, this, [this] { matchEvents(); });
    connect(&m_indexer, &Indexer::filmIndexed, this, [this] { m_waiting.clear(); m_counts = m_lib.counts(); });
    connect(&m_indexer, &Indexer::message, this, &Core::message);
    // While indexing, the viewer's message boxes are answered as they come up: indexing needs no terrain (Steely,
    // 21 Dec 2026: a player has the terrains of the films they recorded, and the viewer asks again when they play one).
    // No for a download, OK for "not on the download server". Every half second for the whole run, because a box can
    // follow a box without the socket saying so (the 64-bit beta hung on a second one, 21 Dec).
    // Measuring moves through the film, which can crash the viewer when the terrain isn't there, so
    // the indexer leaves such films until the player has agreed to the downloads: then the answer is Yes. For one film the
    // player asked for himself, the question is left to him.
    // WORKAROUND until the viewer can open a film without asking.
    m_questions.setInterval(500);
    connect(&m_questions, &QTimer::timeout, this, [this] {
        if (!m_indexer.running() || m_viewerPath.isEmpty()) { m_questions.stop(); return; }
        if (m_indexer.questions() == Indexer::Ask) return;
        const QString answered = ViewerProcess::answerQuestion(m_viewerPath, m_indexer.questions() == Indexer::Yes);
        if (!answered.isEmpty()) { ++m_declined; emit message("Indexing: answered the viewer: " + answered); }
    });
    m_indexer.setRestart([this](const QString &why, std::function<void(bool)> done) { restartViewer(why, std::move(done)); });
}

QString Core::tooOld() {
    return "This film viewer is too old to add films: it can't say when a film was recorded, on which map, or who flew what. "
           "Update Aces High III, then start its viewer again. Searching and playing still work.";
}

void Core::withViewer(std::function<void(const QString &)> then) {
    if (m_link.connected()) { then({}); return; }
    m_link.connectToViewer();
    struct Step { QElapsedTimer t; bool started = false; };
    auto st = std::make_shared<Step>(); st->t.start();
    auto tick = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> self = tick;
    auto give = [this, then](const QString &e) { m_link.release(); setBusy({}); then(e); };
    *tick = [this, st, self, then, give] {
        if (m_link.connected()) { then({}); return; }
        // A viewer may be running under another name (the test viewer): it gets a moment to answer before one is started.
        if (!st->started && (ViewerProcess::running(m_viewerPath) || st->t.elapsed() > 700)) {
            if (m_viewerPath.isEmpty() || !QFileInfo::exists(m_viewerPath)) {
                give("The film viewer wasn't found. Choose ahfilm.exe under Film viewer, at the bottom of the page with your films folders and names."); return;
            }
            if (!ViewerProcess::running(m_viewerPath)) {
                if (ViewerProcess::gameRunning()) { give("Close Aces High first: the film viewer can't start while the game is running."); return; }
                setBusy("Starting the film viewer...");
                if (!ViewerProcess::startMinimised(m_viewerPath)) { give("The film viewer couldn't be started: " + m_viewerPath + ". Check it under Film viewer, on the page with your films folders and names."); return; }
            } else setBusy("Connecting to the film viewer...");
            st->started = true;
        }
        if (st->t.elapsed() > 60000) { give("The film viewer didn't answer. Close it, make sure Aces High is closed, and try again."); return; }
        if (auto t = self.lock()) QTimer::singleShot(250, this, [t] { (*t)(); });
    };
    QTimer::singleShot(100, this, [tick] { (*tick)(); });
}

void Core::startWork(const std::function<void()> &start, Done done) {
    setBusy("Starting the film viewer...");
    withViewer([this, start, done](const QString &e) {
        if (!e.isEmpty()) { done({}, e); return; }
        setBusy({});
        if (viewerTooOld()) { m_link.release(); done({}, tooOld()); return; }
        if (!m_viewerPath.isEmpty()) ViewerProcess::minimise(m_viewerPath);   // reading films needs no picture
        start();
        m_questions.start();
        done(m_indexer.progress(), {});
    });
}

QJsonObject Core::filmPage(qint64 film) const {
    if (!film) return {};
    QJsonObject o = m_lib.filmInfo(film);
    o["marks"] = m_lib.marks(m_lib.myNames(), film).value(film);
    return o;
}

// The game's own films folder, beside the viewer's (<install>/ah64/ahfilm.exe), offered until it is added.
QString Core::suggestedFolder() const {
    if (m_viewerPath.isEmpty()) return {};
    const QString f = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(m_viewerPath).absolutePath() + "/../films"));
    return QFileInfo(f).isDir() && !m_lib.folders().contains(f, Qt::CaseInsensitive) ? f : QString();
}

// Quit the viewer over its socket, wait for it to close (ended at once after 15 s), start it minimised and wait up to
// a minute for its link. Used by indexing only, where the viewer shows nothing anyway.
void Core::restartViewer(const QString &why, std::function<void(bool)> done) {
    Q_UNUSED(why);
    if (m_viewerPath.isEmpty()) { done(false); return; }
    if (m_link.connected()) m_link.send("quit");
    struct Step { QElapsedTimer t; bool ended = false, started = false; };
    auto st = std::make_shared<Step>(); st->t.start();
    // The timers own the next step (a shared_ptr each); the step only holds a weak_ptr to itself, so it is freed when
    // the last timer has fired, never while it runs.
    auto tick = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> self = tick;
    auto again = [this, self] { if (auto t = self.lock()) QTimer::singleShot(250, this, [t] { (*t)(); }); };
    *tick = [this, st, again, done]() {
        const qint64 ms = st->t.elapsed();
        if (!st->started) {
            if (ViewerProcess::running(m_viewerPath)) {
                if (ms > 15000 && !st->ended) {   // it didn't close when asked: end it
                    st->ended = true;
                    emit message("The film viewer didn't close when asked: ending it");
                    ViewerProcess::stop(m_viewerPath);
                }
                if (ms > 25000) { emit message("The film viewer couldn't be closed"); done(false); return; }
                again();
                return;
            }
            if (!ViewerProcess::startMinimised(m_viewerPath)) {
                emit message("Couldn't start " + m_viewerPath); done(false); return;
            }
            st->started = true; st->t.restart();
        }
        if (m_link.connected()) {
            ViewerProcess::minimise(m_viewerPath);
            emit message(QString("The film viewer was restarted (%1 s)").arg(st->t.elapsed() / 1000.0, 0, 'f', 1));
            done(true); return;
        }
        if (st->t.elapsed() > 60000) { emit message("The film viewer didn't answer after starting"); done(false); return; }
        m_link.connectToViewer();
        again();
    };
    (*tick)();
}

void Core::openHelp() {
    const QString page = QDir(QCoreApplication::applicationDirPath()).filePath("help/index.html");
    if (!QFileInfo::exists(page) || !QDesktopServices::openUrl(QUrl::fromLocalFile(page)))
        emit answered("help", {}, "The help couldn't be opened: it should be at " + QDir::toNativeSeparators(page) + ".");
}

QStringList Core::methods() const {
    return {"status", "findViewer", "setViewer", "startViewer", "addFolder", "removeFolder", "index", "stopIndex", "setAddRange", "mapsLater", "openUpdate", "search", "sorties",
            "filmEvents", "filmRoster", "setMyNames", "films", "play", "deepPass", "eventSuggest", "eventConfirm", "eventClear", "matchEvents", "fsoStats", "setFsoStats"};
}

QJsonObject Core::addRange() const { return QJsonDocument::fromJson(m_lib.metaValue("add_range").toUtf8()).object(); }

QString Core::readRange(const QJsonObject &range, QDate *from, QDate *to) {
    *from = *to = {};
    if (const int months = range["months"].toInt(); months > 0) { *from = QDate::currentDate().addMonths(-months); return {}; }
    const QString a = range["from"].toString(), b = range["to"].toString();
    *from = QDate::fromString(a, Qt::ISODate); *to = QDate::fromString(b, Qt::ISODate);
    if ((!a.isEmpty() && !from->isValid()) || (!b.isEmpty() && !to->isValid())) return "Dates are written YYYY-MM-DD.";
    if (from->isValid() && to->isValid() && *from > *to) return "The first date is after the second one.";
    return {};
}

QJsonObject Core::state() const {
    return {{"connected", m_link.connected()}, {"protocol", m_link.protocol()}, {"viewerPath", m_viewerPath},
            {"viewerTooOld", viewerTooOld()}, {"viewerFound", !m_viewerPath.isEmpty() && QFileInfo::exists(m_viewerPath)},
            {"busy", m_busy}, {"suggestedFolder", suggestedFolder()}, {"maps", QJsonArray::fromStringList(m_maps)}, {"arenas", QJsonArray::fromStringList(m_arenas)}, {"matched", QJsonArray::fromStringList(m_matched)}, {"matching", m_matching ? m_matchTotal : 0}, {"matchingDone", m_matchDone}, {"fsoStats", m_fsoStats}, {"addRange", addRange()},
            {"waiting", m_waiting}, {"folders", QJsonArray::fromStringList(m_lib.folders())}, {"indexing", m_indexer.progress()},
            {"counts", m_counts}, {"db", m_lib.file()}, {"dbError", m_dbError},
            {"questionsDeclined", m_declined}, {"mapsLater", QSettings().value("mapsLater", 0).toInt()}, {"myNames", QJsonArray::fromStringList(m_lib.myNames())},
            {"today", QDate::currentDate().toString(Qt::ISODate)}, {"version", AHDB_VERSION}, {"update", m_update}};
}

void Core::invoke(const QString &method, const QVariantMap &params, const QString &tag) {
    call(method, QJsonObject::fromVariantMap(params), [this, tag](const QJsonObject &r, const QString &e) {
        if (!e.isEmpty()) emit message(e);
        emit answered(tag, r.toVariantMap(), e);
    });
}

void Core::call(const QString &method, const QJsonObject &p, Done done) {
    auto ok = [done](const QJsonObject &r = {}) { done(r, {}); };
    auto fail = [done](const QString &e) { done({}, e); };

    if (method == "status") { ok(state()); return; }
    if (method == "findViewer") { ok({{"found", QJsonArray::fromStringList(ViewerProcess::find())}}); return; }
    if (method == "setViewer" || method == "startViewer") {   // setViewer: only remember which one to use
        QString path = p["path"].toString(m_viewerPath);
        if (path.startsWith("file:")) path = QUrl(path).toLocalFile();
        path = QDir::toNativeSeparators(path);
        if (path.isEmpty() || !QFileInfo::exists(path)) { fail("There is no film viewer at " + path); return; }
        m_viewerPath = path; QSettings().setValue("viewerPath", path);
        emit changed();
        if (method == "setViewer") { ok({{"viewerPath", path}}); return; }
        if (m_indexer.running()) { ok({{"started", path}, {"protocol", m_link.protocol()}}); return; }
        if (!m_busy.isEmpty()) { fail(m_busy + " One moment."); return; }
        withViewer([this, ok, fail, path](const QString &e) {
            if (!e.isEmpty()) { fail(e); return; }
            m_link.release(); setBusy({});
            ok({{"started", path}, {"protocol", m_link.protocol()}, {"tooOldToIndex", viewerTooOld()}});
        });
        return;
    }
    if (method == "addFolder" || method == "removeFolder") {
        QString path = p["path"].toString();
        if (path.startsWith("file:")) path = QUrl(path).toLocalFile();
        if (method == "addFolder" && !QFileInfo(path).isDir()) { fail("no folder at " + path); return; }
        if (method == "addFolder") m_lib.addFolder(path); else m_lib.removeFolder(path);
        emit changed(); ok({{"folders", QJsonArray::fromStringList(m_lib.folders())}});
        return;
    }
    if (method == "index" || method == "deepPass") {
        // deepPass: what happened near the recorder (deep_pass.h), for these films (ids or paths) or every film not done yet.
        if (m_indexer.running()) { fail("AHDB is already adding films."); return; }
        if (!m_busy.isEmpty()) { fail(m_busy + " One moment."); return; }
        if (method == "index") {
            if (m_lib.folders().isEmpty()) { fail("Add a films folder first."); return; }
            if (p.contains("recycleEvery")) m_indexer.setRecycleEvery(p["recycleEvery"].toInt());
            QDate from, to;   // for this run, or as the player chose
            const QString bad = readRange(p.contains("from") || p.contains("to") || p.contains("months") ? p : addRange(), &from, &to);
            if (!bad.isEmpty()) { fail(bad); return; }
            startWork([this, from, to, deep = p["deep"].toBool(), maps = p["maps"].toBool()] { m_indexer.start(m_lib.folders(), deep, maps, from, to); }, done);   // maps: the player agreed to download the maps his films need
            return;
        }
        QList<qint64> films;
        for (const QJsonValue &v : p["films"].toArray()) films << v.toInteger();
        for (const QJsonValue &v : p["paths"].toArray()) {
            const qint64 id = m_lib.filmByPath(v.toString());
            if (!id) { fail("not in the library: " + v.toString()); return; }
            films << id;
        }
        startWork([this, films] { m_indexer.startDeep(films); }, done);
        return;
    }
    if (method == "setAddRange") {   // {} all, {months}, or {from?, to?}
        QDate from, to; QJsonObject keep;
        const QString bad = readRange(p, &from, &to);
        if (!bad.isEmpty()) { fail(bad); return; }
        if (p["months"].toInt() > 0) keep["months"] = p["months"].toInt();
        else { if (from.isValid()) keep["from"] = from.toString(Qt::ISODate); if (to.isValid()) keep["to"] = to.toString(Qt::ISODate); }
        m_lib.setMeta("add_range", QString::fromUtf8(QJsonDocument(keep).toJson(QJsonDocument::Compact)));
        emit changed(); ok(keep); return;
    }
    // "Not now" to the maps: not asked again until more films need one.
    if (method == "mapsLater") { QSettings().setValue("mapsLater", m_counts["needMaps"].toInt()); emit changed(); ok(); return; }
    if (method == "openUpdate") { if (openUpdate()) ok(); else fail("The download page couldn't be opened in your browser."); return; }
    if (method == "stopIndex") { m_indexer.stop(); ok(); return; }
    if (method == "search") {
        QElapsedTimer timer; timer.start();
        // mine: only what the player's own names (or pilots) did or had done to them.
        QJsonObject f = p;
        if (p["mine"].toBool() && f["pilots"].toArray().isEmpty()) {
            f["pilots"] = QJsonArray::fromStringList(m_lib.myNames());
            if (m_lib.myNames().isEmpty()) { fail("Fill in your pilot name first (My films and names), so AHDB knows which kills are yours."); return; }
        }
        QString error; const QJsonArray r = m_lib.search(f, &error);
        if (!error.isEmpty()) fail(error); else ok({{"results", r}, {"ms", timer.nsecsElapsed() / 1e6}});
        return;
    }
    if (method == "sorties") {
        QJsonObject f = p;
        // No pilot given: the player's own names, if set (a sortie is "mine" unless asked about someone else).
        if (f["pilots"].toArray().isEmpty() && !p["everyone"].toBool()) {
            if (const QString one = p["pilot"].toString().trimmed(); !one.isEmpty()) f["pilots"] = QJsonArray{one};
            else f["pilots"] = QJsonArray::fromStringList(m_lib.myNames());
        }
        QString error; const QJsonArray r = m_lib.sorties(f, &error);
        if (!error.isEmpty()) fail(error); else ok({{"sorties", r}, {"pilots", f["pilots"]}});
        return;
    }
    if (method == "filmEvents") {
        QJsonObject f = p;
        // view: mine (his own events), near (+ the kills the deep pass found near him) or arena (everything)
        const QString view = p["view"].toString(p["mine"].toBool() ? "mine" : "arena");
        f["mine"] = view == "mine"; f["near"] = view == "near";
        if (view != "arena" && f["pilots"].toArray().isEmpty()) f["pilots"] = QJsonArray::fromStringList(m_lib.myNames());
        QString error; const QJsonArray r = m_lib.filmEvents(f, &error);
        const qint64 film = f.contains("film") ? f["film"].toInteger() : m_lib.filmByPath(f["path"].toString());
        const bool deep = m_lib.deepDone(film);
        if (!error.isEmpty()) fail(error); else ok({{"events", r}, {"view", view}, {"deep", deep}, {"film", filmPage(film)}});
        return;
    }
    if (method == "filmRoster") {
        QString error; const QJsonArray r = m_lib.filmRoster(p, &error);
        const qint64 film = p.contains("film") ? p["film"].toInteger() : m_lib.filmByPath(p["path"].toString());
        if (!error.isEmpty()) fail(error); else ok({{"roster", r}, {"film", filmPage(film)}});
        return;
    }
    if (method == "setMyNames") {
        QStringList names;
        for (const QJsonValue &v : p["names"].toArray()) names << v.toString();
        if (names.isEmpty()) names = p["names"].toString().split(',', Qt::SkipEmptyParts);
        m_lib.setMyNames(names); emit changed();
        ok({{"myNames", QJsonArray::fromStringList(m_lib.myNames())}});
        return;
    }
    if (callEvents(method, p, done)) return;
    if (method == "films") { QJsonObject f = p; f["names"] = QJsonArray::fromStringList(m_lib.myNames()); ok({{"films", m_lib.films(f)}}); return; }
    if (method == "play") {
        // Open the film in the viewer a little before the moment (a kill message comes a few seconds after the fatal
        // hit), bring the viewer up, and play.
        const QString path = p["path"].toString();
        const double at = qMax(0.0, p["t"].toDouble() - p["lead"].toDouble(10));
        if (m_indexer.running()) { fail("AHDB is still adding films, and the film viewer shows one film at a time. Wait until it's done, or press Stop."); return; }
        if (!m_busy.isEmpty()) { fail(m_busy + " One moment."); return; }
        if (!QFileInfo::exists(path)) { fail("The film isn't at " + path + ". If it's on another PC or a network drive, check that it's switched on. If you moved it, add its new folder and press Add new films."); return; }
        setBusy("Starting the film viewer...");
        // Whatever happens, the viewer is let go at the end: from there on it is the player's.
        auto end = [this, done](const QJsonObject &r, const QString &e) { m_link.release(); setBusy({}); done(r, e); };
        withViewer([this, path, at, end, done](const QString &e) {
            if (!e.isEmpty()) { done({}, e); return; }
            setBusy("Opening " + QFileInfo(path).fileName() + " in the film viewer...");
            auto seekAndPlay = [this, at, end] {
                m_link.send(QString("seek %1 rough").arg(at, 0, 'f', 1), [this, at, end](const QStringList &l, bool err) {
                    if (err) { end({}, l.value(0, "The film viewer couldn't go to that moment.")); return; }
                    if (!m_viewerPath.isEmpty()) ViewerProcess::show(m_viewerPath);
                    m_link.send("play", [end, at](const QStringList &l, bool err) {
                        if (err) end({}, l.value(0, "The film viewer didn't play it.")); else end({{"at", at}}, {});
                    });
                }, 600000);
            };
            // Already open in the viewer: go straight to the moment. (A viewer without `film` says error: open it.)
            m_link.send("film", [this, path, seekAndPlay, end](const QStringList &l, bool err) {
                if (!err && l.value(0).startsWith("film " + path + " length ", Qt::CaseInsensitive)) { seekAndPlay(); return; }
                m_link.send("open " + path, [seekAndPlay, end](const QStringList &l, bool err) {
                    bool opened = false; for (const QString &x : l) opened = opened || x.startsWith("opened ");   // after any "waiting for the user:"
                    if (err || !opened) { end({}, l.value(0, "The film viewer didn't open it.")); return; }
                    seekAndPlay();
                }, 600000);
            });
        });
        return;
    }
    fail("no method " + method);
}
