#pragma once
// Indexing: every .ahf film in the library's folders and all their subfolders, in two phases (each with its own
// progress bar in the window):
//   1. finding and checking: walk the folders, then for each file: path, size and modified time already recorded ->
//      nothing to do; else its SHA-256 (read only, never written): already indexed -> just record this place for it;
//      else it is a new film, queued for phase 2.
//   2. adding to the library: the viewer opens each new film (`open`) and reports its events
//      (`events kill,land,system,chat,drop`) and its facts (`film`, `roster`: when it was recorded, the map, who flew
//      what), which are stored. About 4 seconds a film, whatever its length. A film indexed before the viewer gave the
//      facts is opened once more for those alone.
//   3. how hard each kill was (shot_score.h), for films with kills by whoever recorded them: a few seconds a kill.
//   4. (optional) the deep pass, deep_pass.h: which kills happened near the recorder. `tracks` over the whole film:
//      seconds for a short film, about 2 minutes for a 3-hour one. Also on its own, for some films (startDeep).
// It can be stopped and started again: it carries on where it left off, because finished films are skipped.
#include <QDate>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QVector>
#include <atomic>
#include <memory>
#include <QStringList>
#include <functional>

#include "library.h"
#include <QElapsedTimer>
#include <QJsonArray>
class ViewerLink;

class Indexer : public QObject {
    Q_OBJECT
public:
    Indexer(Library *lib, ViewerLink *link, QObject *parent = nullptr);
    bool running() const { return m_running; }
    QJsonObject progress() const;
    // A fresh viewer: quit the running one, start it again and wait for its link; done(false) if that failed.
    using Restart = std::function<void(const QString &why, std::function<void(bool ok)> done)>;
    void setRestart(Restart restart) { m_restart = std::move(restart); }
    // WORKAROUND: the viewer keeps memory from every film it opens, so after this many opens
    // it is restarted. 0 = never.
    void setRecycleEvery(int films) { m_recycleEvery = films; }
    // maps: the player agreed to download the maps his films need, so their kills can be measured.
    // Newest files first. from, to: add only films whose file is from these days (either may be null); films already in the
    // library stay, whatever their date.
    void start(const QStringList &folders, bool deep = false, bool maps = false, const QDate &from = {}, const QDate &to = {});
    // How the viewer's questions (a map to download) are to be answered now. Ask: by the player, in the viewer.
    enum Questions { No, Yes, Ask };
    Questions questions() const { return m_phase == "deep" && !m_deepOnly.isEmpty() ? Ask : m_maps ? Yes : No; }
    // Only the deep pass: these films (empty: every film not done yet).
    void startDeep(const QList<qint64> &films = {});
    void stop();

signals:
    void changed();
    void message(const QString &text);
    void filmIndexed();
    void finished();         // the whole run, or as far as it got when stopped

private:
    struct NewFilm { QString path, sha, mtime; qint64 size = 0, factsFor = 0; };   // factsFor: already in the library, only its facts are missing
    void found();
    void check();
    void hashed();
    void known(qint64 film);
    void read();
    void done();
    void nextPhase();
    bool mapNotThere(const QString &opened);
    bool withoutMap(qint64 film, const QString &opened);
    bool viewerIsDue() const { return m_doomed || (m_recycleEvery > 0 && m_opens >= m_recycleEvery); }
    QString dueWhy() const { return m_doomed ? QString("restarting the viewer: it can't go on without that film's map") : QString("%1 films opened: restarting the viewer to give its memory back").arg(m_opens); }
    void shotsNext();
    void shotsFilm();
    void shotsKill();
    void shotsLost(const QString &error);
    void deepNext();
    void deepFilm();
    void finish();
    void readFilm();
    void readFacts(std::function<void(const FilmFacts &)> then, std::function<void(const QString &)> failed);
    void fail(const QString &error);
    void finishFile();
    void freshViewerThen(const QString &why);

    Library *m_lib;
    ViewerLink *m_link;
    QFutureWatcher<QString> m_hash;
    QFutureWatcher<QStringList> m_walk;
    std::shared_ptr<std::atomic<int>> m_walking;   // films found so far by the folder walk (it runs on a worker thread)
    QStringList m_files, m_seen, m_folders;
    std::shared_ptr<QStringList> m_reached;        // the folders that were there before and after the walk: only their films can be found gone
    QQueue<NewFilm> m_new;
    QString m_phase;                               // finding, checking, reading, deep or empty
    bool m_deep = false, m_maps = false;
    bool m_doomed = false;                         // the viewer was told No to a terrain set: its next command can crash it
    QJsonArray m_unreached;                        // folders that couldn't be reached in this run, for the window
    int m_noMap = 0;                               // films left out of measuring in this run: their map isn't there
    QList<qint64> m_deepOnly;
    QQueue<qint64> m_deepQueue;
    qint64 m_deepId = 0;
    int m_deepTotal = 0, m_deepDone = 0, m_deepFailed = 0;
    double m_deepSecs = 0;
    QQueue<qint64> m_shotsQueue;
    qint64 m_shotsId = 0;
    QVector<ShotWindow> m_windows;                 // this film's kills to measure
    QVector<Shot> m_shots;                         // those measured so far
    int m_shotsTotal = 0, m_shotsDone = 0, m_shotsFailed = 0, m_shotsKills = 0;
    double m_shotsSecs = 0;
    QElapsedTimer m_shotsTimer;
    std::function<void()> m_resume;                // what to do once a restarted viewer is back
    bool m_running = false, m_stopping = false;
    QDate m_from, m_to;
    bool m_outside = false;             // the file being checked is outside those days: wanted only if it is a film already known
    int m_left = 0, m_leftNewer = 0;    // new files left out, and those of them newer than m_to
    void leaveOut();
    int m_found = 0, m_checked = 0, m_toRead = 0, m_read = 0, m_indexed = 0, m_skipped = 0, m_failed = 0, m_updated = 0;
    QString m_current, m_sha, m_mtime;
    qint64 m_size = 0, m_factsFor = 0;
    QSet<qint64> m_factsQueued;                    // one copy of each film is enough for its facts
    double m_secs = 0, m_readSecs = 0;             // the last film's seconds; all films read so far
    Restart m_restart;
    int m_recycleEvery = 20, m_opens = 0, m_restarts = 0;
    bool m_retried = false;
};
