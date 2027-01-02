#pragma once
// Special events (FSO and the like) from aceshigh.events. Their arenas hide who shot whom: a film gets
// "- shot down Steely" with no killer, and no kill credits. The frame's public log (aceshigh.events/logs/api/event/<id>,
// US Central time of day) has them. The film can't say which frame it is, so the app SUGGESTS frames and the player confirms one (a full
// film is matched without asking when exactly one frame surely fits: Core::matchEvents):
//   - only films from a special events arena or with the kill feed off, which a film says from 3.08 Patch 2 on; an older one, only if no kill message
//     names the killer (the main arena always names him: a main-arena film flown at FSO time is never a candidate);
//   - the recorder must be on the frame's roster (participants);
//   - the film's own timed moments (deaths, landings, ditchings, bails) must line up with the frame's log at one
//     clock offset; that offset is also the film's real start time.
// Then the frame's log becomes events on the film's clock: kills (with who shot whom), takeoffs (with the aircraft)
// and landings.
#include <QDate>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QVector>

struct Anchor { QString pilot; QString action; double t = 0; };   // pilot in lower case; death, landed, ditched, bailed

struct FrameLine { QString pilot, action, text; double secs = 0; };   // secs: seconds from the frame day's midnight (Central)

struct Frame {
    qint64 id = 0;
    QString title;
    QDate date;                 // the frame's day (Central)
    double startSecs = 0;       // its listed start, seconds from midnight
    QSet<QString> roster;       // pilots, lower case
    QVector<FrameLine> lines;
    bool ok = false;
};
Frame parseFrame(const QJsonObject &apiReply);

struct MatchScore {
    int agree = 0;              // film moments that line up at the best offset
    int pilots = 0;             // how many pilots those moments belong to
    double offset = 0;          // frame-day seconds at film time 0
};
MatchScore matchFrame(const QVector<Anchor> &anchors, const Frame &frame);

struct Imported { double t = 0; QString kind, actor, target, text, detail, aircraft; };   // aircraft: a landing's (from his takeoff)
// The frame's log on the film's clock (film time = secs - offset), within the film: kills (killer, victim, the victim's
// aircraft in detail), takeoffs (aircraft in text), assists (who he helped in detail) and landings, ditchings and bails (the log's own words in text).
QVector<Imported> frameEvents(const Frame &frame, double offset, double filmLength);
