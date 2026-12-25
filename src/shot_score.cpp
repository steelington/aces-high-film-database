#include "shot_score.h"
#include <QHash>
#include <QRegularExpression>
#include <array>
#include <cmath>

namespace {
constexpr double G = 32.174, Muzzle = 2750.0, Mph = 0.6818, Deg = 57.29577951308232;
using V = std::array<double, 3>;                 // x, altitude, z in feet
V operator-(const V &a, const V &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V operator*(const V &a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const V &a, const V &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double len(const V &a) { return std::sqrt(dot(a, a)); }
double angle(const V &a, const V &b) {
    const double n = len(a) * len(b);
    return n > 1e-6 ? std::acos(qBound(-1.0, dot(a, b) / n, 1.0)) * Deg : 0;
}
double climb(const V &v) { return std::atan2(v[1], std::hypot(v[0], v[2])) * Deg; }

struct Sample { double t; V p; };
struct State { bool ok = false; V pos{}, vel{}; double g = 1; };

// Where an aircraft was at t, its velocity and the g it pulled: a curve (least squares) through the 0.6 s either side.
State at(const QVector<Sample> &track, double t) {
    State s;
    double n = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0; V b0{}, b1{}, b2{};
    for (const Sample &x : track) {
        const double d = x.t - t;
        if (std::abs(d) > 0.61) continue;
        n += 1; s1 += d; s2 += d * d; s3 += d * d * d; s4 += d * d * d * d;
        for (int i = 0; i < 3; ++i) { b0[i] += x.p[i]; b1[i] += d * x.p[i]; b2[i] += d * d * x.p[i]; }
    }
    if (n < 5) return s;
    const double det = n * (s2 * s4 - s3 * s3) - s1 * (s1 * s4 - s3 * s2) + s2 * (s1 * s3 - s2 * s2);
    if (std::abs(det) < 1e-12) return s;
    V acc{};
    for (int i = 0; i < 3; ++i) {
        s.pos[i] = (b0[i] * (s2 * s4 - s3 * s3) - s1 * (b1[i] * s4 - s3 * b2[i]) + s2 * (b1[i] * s3 - s2 * b2[i])) / det;
        s.vel[i] = (n * (b1[i] * s4 - b2[i] * s3) - b0[i] * (s1 * s4 - s3 * s2) + s2 * (s1 * b2[i] - b1[i] * s2)) / det;
        acc[i] = 2 * (n * (s2 * b2[i] - s3 * b1[i]) - s1 * (s1 * b2[i] - b1[i] * s2) + b0[i] * (s1 * s3 - s2 * s2)) / det;
    }
    acc[1] += G;
    s.g = len(acc) / G;
    // Nothing flies at 12 g or 1,000 mph: he changed aircraft or came back into the film within the stretch.
    s.ok = s.g < 12 && len(s.vel) * Mph < 1000;
    return s;
}
}

QVector<Impact> parseImpacts(const QStringList &lines) {
    static const QRegularExpression re(R"re(^event ([\d.]+) impact (\d+) (\d+) "(.*)" (\d+)$)re");
    QVector<Impact> out;
    for (const QString &l : lines)
        if (const auto m = re.match(l); m.hasMatch() && m.captured(2) != m.captured(3))   // a plane's own bits hitting it
            out << Impact{m.captured(1).toDouble(), m.captured(2).toInt(), m.captured(3).toInt(), m.captured(5).toInt(), m.captured(4)};
    return out;
}

QVector<ShotWindow> shotWindows(const QVector<ShotKill> &kills, const QVector<Impact> &impacts, double length) {
    QVector<ShotWindow> out; QVector<bool> used(impacts.size(), false);   // a run of hits counts for one kill: the first it explains
    for (const ShotKill &k : kills) {
        ShotWindow w; w.kill = k;
        for (int i = 0; i < impacts.size(); ++i) {
            const Impact &h = impacts[i];
            if (used[i] || h.target != k.victimId || h.t < k.t - 60 || h.t > k.t + (k.fromLog ? 5 : 1)) continue;
            used[i] = true; w.hits << h;
        }
        if (w.hits.isEmpty()) continue;
        w.from = qMax(0.0, w.hits.first().t - 3.5); w.to = qMin(length, w.hits.last().t + 1.0);
        if (w.to - w.from > 1) out << w;
    }
    return out;
}

Shot measureShot(const ShotWindow &w, const QStringList &tracks) {
    QHash<int, QVector<Sample>> by;
    for (const QString &line : tracks) {
        const QStringList f = line.split(' ', Qt::SkipEmptyParts);
        if (f.size() >= 6 && f[0] == "track") by[f[2].toInt()] << Sample{f[1].toDouble(), V{f[3].toDouble(), f[4].toDouble(), f[5].toDouble()}};
    }
    Shot best; best.eventId = w.kill.eventId;
    int hits = 0; for (const Impact &h : w.hits) hits += h.hits;
    for (const Impact &h : w.hits) {
        double fired = h.t; State me, him;
        for (int i = 0; i < 3; ++i) {            // back from the hit by the rounds' time in the air
            me = at(by[h.shooter], fired); him = at(by[h.target], fired);
            if (!me.ok || !him.ok) break;
            fired = h.t - len(him.pos - me.pos) / Muzzle;
        }
        const V los = him.pos - me.pos; const double feet = len(los);
        if (!me.ok || !him.ok || feet < 1) continue;
        const V u = los * (1 / feet), rel = him.vel - me.vel;
        const double across = len(rel - u * dot(rel, u));
        Shot s; s.eventId = w.kill.eventId; s.ok = true; s.t = h.t; s.weapon = h.weapon; s.hits = hits;
        s.yards = feet / 3; s.crossing = across * Mph; s.lead = std::asin(qMin(1.0, across / Muzzle)) * Deg;
        s.angle = angle(him.vel, los); s.myG = me.g; s.targetG = him.g; s.myClimb = climb(me.vel); s.targetClimb = climb(him.vel);
        s.role = len(me.vel) < 117 ? "ground" : angle(me.vel, los) > 35 ? "gunner" : "pilot";
        const bool pilot = s.role == "pilot";    // a gunner isn't the one pulling g or diving
        s.score = 3.0 * qMin(s.lead, 40.0) + qBound(0.0, (s.yards - 150) / 10, 40.0) + 3.0 * qBound(0.0, s.targetG - 1, 6.0)
                  + qMin(s.crossing, 400.0) / 20
                  + (pilot ? 4.0 * qBound(0.0, s.myG - 1, 8.0) + std::abs(s.myClimb - s.targetClimb) / 5 : 0.0);
        if (!best.ok || s.score > best.score) best = s;
    }
    return best;
}
