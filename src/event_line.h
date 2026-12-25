#pragma once
// One line of the viewer's `events` reply, taken apart. The formats are the viewer's own (its socket help, protocol 12):
//   event <t> kill "<killer>" "<victim>" <kill number> <killer id> <victim id>
//   event <t> land "<pilot>" "<host text>"
//   event <t> system "<host text>"
//   event <t> chat <channel> "<sender>" "<text>"
//   event <t> drop <id> bomb|rocket|torpedo "<weapon>" <country>
// Anything else (or a line that doesn't fit) still comes back with its kind and the whole line in raw, so nothing is lost.
#include <QString>

struct EventLine {
    bool ok = false;
    double t = 0;
    QString kind;       // kill, land, system, chat, drop, ...
    QString actor;      // killer, landing pilot, chat sender
    QString target;     // victim; for a drop, the dropper's country
    QString text;       // host text, chat text, weapon name
    QString detail;     // chat channel; drop: bomb, rocket or torpedo
    int number = -1;    // a kill's number (the host's #n); -1 when none
    int actorId = -1, targetId = -1;   // aircraft ids (kill: killer and victim; drop: the dropper); -1 when unknown
    QString raw;
};

EventLine parseEventLine(const QString &line);

// A landing's host text, taken apart (the forms seen in 737 films, 21 Dec 2026):
//   landed <n> victories in a <aircraft>[ of <squad>]     a fighter's sortie that ended on a field
//   landed <n> damage in a <aircraft>[ of <squad>]        a bomber's or attacker's (damage points, not kills)
//   landed successfully | ditched | been captured         no aircraft named
// outcome: landed, ditched or captured. victories and damage are -1 when the text doesn't give them.
struct Landing {
    QString outcome, aircraft, squad;
    int victories = -1, damage = -1;
};
Landing parseLanding(const QString &text);
