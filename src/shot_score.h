#pragma once
// How hard was each kill's shooting? For kills by whoever recorded the film, from the viewer's own commands:
//   event <t> impact <shooter id> <target id> "<weapon>" <hits>    (his rounds hitting: one line per run of hits)
//   track <t> <id> <x> <alt> <z> <yaw> <pitch> <roll>              (both aircraft every 0.1 s around the hits)
// Sitting level 200 yards behind a plane at the same speed is an easy shot; a 90 degree crossing shot at high speed, one
// diving and one climbing, scores high. The weights are in shot_score.cpp.
// The rounds themselves aren't in the replies: when he fired is worked back from the range at a typical 2,750 ft/s.
#include "deep_pass.h"
#include <QString>

struct Impact { double t = 0; int shooter = -1, target = -1, hits = 0; QString weapon; };
struct ShotKill { qint64 eventId = 0; double t = 0; int victimId = -1; bool fromLog = false; };   // fromLog: timed by an event's log
struct ShotWindow { ShotKill kill; QVector<Impact> hits; double from = 0, to = 0; };

struct Shot {
    qint64 eventId = 0; bool ok = false;
    QString role;                        // pilot (fixed guns), gunner (a turret, away from his nose), ground (a vehicle's gun)
    QString weapon; int hits = 0;
    double t = 0;                        // when the hardest of his hits landed
    double score = 0, lead = 0;          // the difficulty; degrees ahead of the target he had to aim
    double yards = 0, crossing = 0;      // range; the target's speed across his line of sight, mph
    double angle = 0;                    // where he shot from: 0 behind the target, 90 from the side, 180 head on
    double myG = 0, targetG = 0, myClimb = 0, targetClimb = 0;   // climb in degrees, minus = diving
};

QVector<Impact> parseImpacts(const QStringList &lines);
// The kills he hit the victim for (in the minute before the kill message), and the stretch of film each needs.
QVector<ShotWindow> shotWindows(const QVector<ShotKill> &kills, const QVector<Impact> &impacts, double length);
Shot measureShot(const ShotWindow &w, const QStringList &tracks);
