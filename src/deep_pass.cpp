#include "deep_pass.h"
#include <QHash>
#include <QStringView>
#include <algorithm>
#include <cmath>

namespace {
struct P { double x = 0, alt = 0, z = 0; };
struct Sample { double t; P p; };
double dist(const P &a, const P &b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.alt - b.alt) * (a.alt - b.alt) + (a.z - b.z) * (a.z - b.z)); }
qint64 key(double t) { return qint64(std::llround(t * 100)); }
}

DeepResult analyseTracks(const QStringList &lines, const QVector<KillRef> &kills) {
    DeepResult out;
    QHash<int, QVector<Sample>> byId;                 // every aircraft's places, in time order
    QHash<qint64, QVector<QPair<int, P>>> atStep;     // the aircraft at each step
    QHash<qint64, P> eye;                             // the cockpit eye at steps with an internal view
    QVector<double> steps;
    for (const QString &line : lines) {
        const QStringList f = line.split(' ', Qt::SkipEmptyParts);
        if (f.size() >= 6 && f[0] == "track") {
            const double t = f[1].toDouble(); const int id = f[2].toInt();
            const P p{f[3].toDouble(), f[4].toDouble(), f[5].toDouble()};
            byId[id].append({t, p});
            auto &v = atStep[key(t)];
            if (v.isEmpty() && (steps.isEmpty() || steps.last() != t)) steps << t;
            v.append({id, p});
        } else if (f.size() >= 6 && f[0] == "view" && f[2] == "internal" && f[3] != "rel") {
            eye[key(f[1].toDouble())] = P{f[3].toDouble(), f[4].toDouble(), f[5].toDouble()};
        }
    }
    out.steps = int(steps.size());
    // The recorder at each step: the aircraft at the cockpit eye; through other views, the last one found while it
    // is still in the film (and for at most 5 minutes, as ids are reused).
    QHash<qint64, int> recId; QHash<qint64, P> recPos;
    int last = -1; double lastSeen = -1e9;
    for (double t : steps) {
        const qint64 k = key(t);
        const auto &here = atStep[k];
        int found = -1;
        if (eye.contains(k)) {
            double best = 60;
            for (const auto &a : here) { const double d = dist(a.second, eye[k]); if (d < best) { best = d; found = a.first; } }
            if (found >= 0) { last = found; lastSeen = t; }
        }
        if (found < 0 && last >= 0 && t - lastSeen < 300)
            for (const auto &a : here) if (a.first == last) { found = last; break; }
        if (found >= 0) {
            recId[k] = found;
            for (const auto &a : here) if (a.first == found) recPos[k] = a.second;
            ++out.recorderSteps;
        }
    }
    auto near = [&](int id, double t, double *feet, bool *isRec) {
        *feet = -1; *isRec = false;
        if (id < 0 || !byId.contains(id)) return false;
        const auto &v = byId[id];
        auto it = std::lower_bound(v.begin(), v.end(), t - 15, [](const Sample &s, double x) { return s.t < x; });
        bool present = false;
        for (; it != v.end() && it->t <= t + 2; ++it) {
            present = true;
            const qint64 k = key(it->t);
            if (recId.value(k, -1) == id) { *isRec = true; *feet = 0; continue; }
            if (recPos.contains(k)) { const double d = dist(it->p, recPos[k]); if (*feet < 0 || d < *feet) *feet = d; }
        }
        return present;
    };
    for (const KillRef &k : kills) {
        KillNear n; n.eventId = k.eventId;
        const bool a = near(k.killerId, k.t, &n.killerFeet, &n.killerIsRecorder);
        const bool b = near(k.victimId, k.t, &n.victimFeet, &n.victimIsRecorder);
        n.inFilm = a || b;
        out.kills << n;
    }
    return out;
}
