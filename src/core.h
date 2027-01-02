#pragma once
// The library's core: the viewer, the folders, indexing, search and playing. Every action is one method, reached from
// the window (invoke) and from the local test/automation API (call, http_api.cpp), so both always offer the same.
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <functional>
#include "indexer.h"
#include "library.h"
#include "viewer_link.h"

class Core : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ stateMap NOTIFY changed)
public:
    using Done = std::function<void(const QJsonObject &result, const QString &error)>;
    // The oldest viewer this can index with: `film` and `roster` came with socket protocol 14.
    // Searching and playing work with any viewer that has the socket.
    static constexpr int NeedsProtocol = 14;
    explicit Core(const QString &dbFile, QObject *parent = nullptr);

    void call(const QString &method, const QJsonObject &params, Done done);
    Q_INVOKABLE void invoke(const QString &method, const QVariantMap &params = {}, const QString &tag = {});
    Q_INVOKABLE QStringList methods() const;
    Q_INVOKABLE void openHelp();        // help/index.html beside the program, in the player's browser

    // core_events.cpp: matches films that are or may be from a special event to it, where exactly one event surely fits. Runs when
    // films have been added and as the program starts; goes online only if there is such a film.
    void matchEvents(Done done = {});
    void checkForUpdate();              // core_update.cpp: once, as the program starts
    static QString newerVersion(const QString &tag, const QString &current);   // the offered version if it is newer, else empty

    QJsonObject state() const;
    QVariantMap stateMap() const { return state().toVariantMap(); }

signals:
    void changed();
    void answered(const QString &tag, const QVariantMap &result, const QString &error);
    void message(const QString &text);

private:
    Library m_lib;
    ViewerLink m_link;
    Indexer m_indexer;
    QString m_update;                   // a newer AHDB's version, once GitHub has said there is one
    bool openUpdate();                  // its page, in the player's browser
    QString m_viewerPath, m_waiting, m_dbError, m_busy;   // m_busy: what the viewer is being asked to do, in words
    QJsonObject m_counts;
    QStringList m_maps, m_arenas;
    int m_declined = 0;
    QFile m_log;
    QTimer m_questions;
    QNetworkAccessManager m_net;
    qint64 m_lastFetch = 0;
    bool m_matching = false;
    int m_matchTotal = 0, m_matchDone = 0;   // films in this run, and how many of them it has looked at
    QJsonObject m_fsoStats;             // the FSOStats database in use: path, logs, latest, or error; no path: none
    void readFsoStats();                // core_events.cpp
    void addAssists();
    QStringList m_matched;              // what matchEvents did, for the window: "film: event"
    void matchNext(QList<qint64> films, QJsonArray matched, int looked, Done done);
    bool callEvents(const QString &method, const QJsonObject &params, Done done);   // core_events.cpp
    void fetchJson(const QString &path, std::function<void(const QJsonObject &, const QString &)> done);
    void ensureFrames(std::function<void(const QString &)> done, int maxAge = 86400);   // maxAge: how old the kept list may be, seconds
    void withFrameLogs(const QList<qint64> &ids, std::function<void(const QString &)> done);
    static QString tooOld();
    bool viewerTooOld() const { return m_link.protocol() > 0 && m_link.protocol() < NeedsProtocol; }   // the last one met
    // The viewer, started (minimised) if it isn't running, and linked: then(error), error empty when it is ready.
    void withViewer(std::function<void(const QString &error)> then);
    void setBusy(const QString &what) { m_busy = what; emit changed(); }
    void startWork(const std::function<void()> &start, Done done);      // indexing or the deep pass, once the viewer is ready
    // Which films to add, by their files' dates: the library's "add_range", {} = all, {months} = the last so many, or {from, to}.
    QJsonObject addRange() const;
    static QString readRange(const QJsonObject &range, QDate *from, QDate *to);   // what is wrong with it, or empty
    QString suggestedFolder() const;
    QJsonObject filmPage(qint64 film) const;     // a film's facts, and when the player shot down and was shot down in it
    void restartViewer(const QString &why, std::function<void(bool)> done);
};
