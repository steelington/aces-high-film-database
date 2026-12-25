#pragma once
// The deep pass: what happened NEAR the recorder. An arena's kill messages reach everyone, but most of those kills
// happened far away and are not in the film. The viewer's `tracks <start> <end> <step>` (socket replies, no file)
// gives every aircraft the film holds at each step, and the filmer's recorded view:
//   track <t> <id> <x> <alt> <z> <yaw> <pitch> <roll>
//   view <t> internal <x> <alt> <z> <yaw> <pitch> <roll> rel ...      (the eye in the world, from the cockpit)
//   view <t> external|chase|fixed|bomb rel ...                         (relative to the filmer's aircraft)
// A kill message carries the killer's and victim's aircraft ids, the same ids tracks uses. So for each kill: is the
// killer or the victim in the film around that moment, and how far from the recorder. The recorder is the aircraft
// whose track is at the cockpit eye (within a few feet), kept through external views while it is still there.
// Measured 21 Dec 2026: a 2.4 h FSO film at 2 s steps is 31,569 lines (2.2 MB) in 27 s.
#include <QStringList>
#include <QVector>

struct KillRef { qint64 eventId = 0; double t = 0; int killerId = -1, victimId = -1; };

struct KillNear {
    qint64 eventId = 0;
    bool inFilm = false;                 // the killer or the victim is in the film's aircraft around the kill
    double killerFeet = -1, victimFeet = -1;   // nearest distance to the recorder in the moments before; -1 unknown
    bool killerIsRecorder = false, victimIsRecorder = false;
    double nearest() const {
        if (killerFeet < 0) return victimFeet;
        if (victimFeet < 0) return killerFeet;
        return qMin(killerFeet, victimFeet);
    }
};

struct DeepResult { QVector<KillNear> kills; int steps = 0, recorderSteps = 0; };

// Step: the tracks step in seconds (the window around a kill is from 15 s before its message to 2 s after).
DeepResult analyseTracks(const QStringList &lines, const QVector<KillRef> &kills);
