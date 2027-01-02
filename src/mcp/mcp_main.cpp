// ahdb-mcp: the AH Film Database's MCP server, so a player can ask their AI ("about 3 months ago I did a sortie in a
// Hurricane and got a few kills: find that film and play it") and it searches the library and plays the film.
// Claude Desktop / Claude Code start it and talk MCP (JSON-RPC 2.0, one message a line) on its stdin and stdout.
// It holds no data of its own: every tool is one call to the running AH Film Database over its private pipe
// (local_api.h), and it starts the app if it isn't running. Nothing goes over the network.
//   AHDB_PIPE  the pipe name (default AHDB-api; tests use their own)    AHDB_ARGS  extra arguments for a started app
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QThread>
#include <cstdio>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
const char *Version = "0.6.0";

QString pipeName() { const QString n = qEnvironmentVariable("AHDB_PIPE"); return n.isEmpty() ? "AHDB-api" : n; }

void send(const QJsonObject &o) {
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n";
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

// One call to the app. It is started (minimised to nothing: its own window) if its pipe doesn't answer.
QJsonObject callApp(const QString &method, const QJsonObject &params, QString *error, int timeoutMs = 120000) {
    static QLocalSocket sock;
    if (sock.state() != QLocalSocket::ConnectedState) {
        sock.connectToServer(pipeName());
        if (!sock.waitForConnected(1500)) {
            const QString exe = QDir(QCoreApplication::applicationDirPath()).filePath("AHDB.exe");
            QStringList args{"--pipe", pipeName()};
            args += QProcess::splitCommand(qEnvironmentVariable("AHDB_ARGS"));
            if (!QProcess::startDetached(exe, args)) { *error = "AH Film Database isn't running and couldn't be started (" + exe + ")"; return {}; }
            QElapsedTimer t; t.start();
            while (t.elapsed() < 30000) {
                QThread::msleep(500);
                sock.connectToServer(pipeName());
                if (sock.waitForConnected(1000)) break;
            }
            if (sock.state() != QLocalSocket::ConnectedState) { *error = "AH Film Database was started but didn't answer"; return {}; }
        }
    }
    sock.write(QJsonDocument(QJsonObject{{"method", method}, {"params", params}}).toJson(QJsonDocument::Compact) + "\n");
    sock.flush();
    QElapsedTimer t; t.start();
    while (!sock.canReadLine()) {
        if (sock.state() != QLocalSocket::ConnectedState || t.elapsed() > timeoutMs || !sock.waitForReadyRead(int(qMax<qint64>(1, timeoutMs - t.elapsed())))) {
            if (!sock.canReadLine()) { sock.abort(); *error = "no answer from AH Film Database"; return {}; }
        }
    }
    const QJsonObject r = QJsonDocument::fromJson(sock.readLine()).object();
    if (!r["ok"].toBool()) { *error = r["error"].toString("AH Film Database didn't say why"); return {}; }
    return r["result"].toObject();
}

QString clock(double t) {
    const int s = int(t), h = s / 3600, m = s / 60 % 60, r = s % 60;
    return h ? QString("%1:%2:%3").arg(h).arg(m, 2, 10, QChar('0')).arg(r, 2, 10, QChar('0')) : QString("%1:%2").arg(m).arg(r, 2, 10, QChar('0'));
}

QJsonObject prop(const char *type, const char *description) { return {{"type", type}, {"description", description}}; }

const char *DatesNote = "Dates and times are the player's local ones: when the film was recorded. date_is says otherwise where it "
                        "isn't that: cut = a clip, and this is when it was cut (the fight is older); file = only the file's own date "
                        "is known, which for a copied film may be when it was copied.";
const char *MapNote = "Only films on this map, by its name in library_status's maps (any case)";
const char *ArenaNote = "Only films recorded in this arena, by its name in library_status's arenas (any case; Offline = offline practice). "
                        "Only films recorded with game 3.08 Patch 2 or later say their arena: others never match";
// date, date_is (unless it is simply when it was recorded) and map, the same for every result.
void place(QJsonObject &o, const QJsonObject &from) {
    o["date"] = from["date"];
    if (from["dateIs"].toString() != "recorded") o["date_is"] = from["dateIs"];
    if (!from["map"].toString().isEmpty()) o["map"] = from["map"];
    if (!from["arena"].toString().isEmpty()) o["arena"] = from["arena"];
}

QJsonArray tools() {
    auto tool = [](const char *name, const QString &description, const QJsonObject &props, const QJsonArray &required = {}) {
        return QJsonObject{{"name", name}, {"description", description},
                           {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}, {"required", required}}}};
    };
    QJsonObject kinds{{"type", "array"}, {"items", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"kill", "land", "assist", "crash", "bail", "collision", "capture", "chat", "system", "drop"}}}},
                      {"description", "Only these kinds of event (default: all). assist, crash and bail: whoever recorded the film (a matched special event: everyone's assists). collision: detail is both, own (only the recorder's PC saw it: the film doesn't say who the other was) or other (only the other pilot's PC did). capture: a base taken, detail is the country. system: every host message, these included"}};
    return {
        tool("library_status", "The player's Aces High film library: how many films and kills are indexed, the film folders, the "
             "player's own pilot names (my_names), today's date, and whether indexing is running. The film viewer needs no looking after: play_film and start_indexing start it, and it is left alone the rest of the time. "
             "Call it first: if my_names is empty, ask the player for their pilot name(s) and save them with set_my_names.", {}),
        tool("find_sorties", QString("Find sorties in the player's Aces High films. A sortie here is one that ended in a landing message "
             "(\"landed 3 victories in a Hurricane Mk II\"): it names the aircraft and the victories, and lists that pilot's kills "
             "before it in the film (counted from his previous landing or death, so a long recording with several sorties in "
             "different aircraft is split into each). The player's own sorties that ended in being shot down (or with the "
             "film) are listed too, outcome \"shot down\", \"crashed\", \"bailed\", \"film ended\" or \"didn't land\" (crashed, nobody credited); their aircraft comes from the film's roster, and is "
             "unknown only where the roster doesn't cover that moment. Defaults to the player's own names. Each result has the film's path and start "
             "(seconds into the film, just before the first kill): pass both to play_film. Newest films first. ") + DatesNote,
             QJsonObject{{"aircraft", prop("string", "Part of the aircraft name, any case: hurricane, 109, spit, P-51, Ki-84 ...")},
                         {"min_kills", prop("integer", "At least this many kills: the victories landed, or his kill messages in the film where those are more")},
                         {"from", prop("string", "From this date, YYYY-MM-DD")},
                         {"to", prop("string", "Up to and including this date, YYYY-MM-DD")},
                         {"map", prop("string", MapNote)}, {"arena", prop("string", ArenaNote)},
                         {"pilot", prop("string", "Another pilot's name instead of the player's own")},
                         {"everyone", prop("boolean", "Every pilot's sorties, not just the player's")},
                         {"sort", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"date", "kills", "damage", "aircraft", "map"}},
                                              {"description", "Order: date (default, newest first), kills (most first: \"my best Hurricane sortie\"), damage (most bombing damage first), aircraft or map (A to Z)"}}},
                         {"reverse", prop("boolean", "The other way round, e.g. with date: oldest first")},
                         {"limit", prop("integer", "Most results (default 25)")}}),
        tool("search_events", QString("Search the events of every indexed film: kills (who shot down whom), landings, chat, host messages, "
             "bombs and rockets dropped. text: words that must all appear in a name or message, any case. Newest films first. ") + DatesNote,
             QJsonObject{{"text", prop("string", "Words: a name, an aircraft, words from chat or a host message")},
                         {"pilot", prop("string", "A pilot on either side of a kill, landing or chat sender")},
                         {"mine", prop("boolean", "Only the player's own: kills by or of any of his names, his landings, his chat")},
                         {"kinds", kinds},
                         {"from", prop("string", "From this date, YYYY-MM-DD")},
                         {"to", prop("string", "Up to and including this date, YYYY-MM-DD")},
                         {"map", prop("string", MapNote)}, {"arena", prop("string", ArenaNote)},
                         {"near_only", prop("boolean", "Only kills that were in the recorder's film within max_distance_ft of him "
                                                       "(films that have had the deep pass); other kinds as they are")},
                         {"max_distance_ft", prop("number", "With near_only: within this many feet (default 10000)")},
                         {"limit", prop("integer", "Most results (default 50)")}}),
        tool("best_shots", QString("The player's best shooting: his kills by how hard the shot was, hardest first (\"show me my best kill, the hardest angle where I still "
             "got him\"). Measured from the film with the viewer's own commands, at the moment his hits landed: difficulty (a number made of all "
             "the rest; about 5 = sitting behind a level target, 30 = a good turning shot, 60 and over = exceptional), lead_deg (how far ahead of the target "
             "he had to aim: the deflection), range_yards, crossing_mph (the target's speed across his line of sight), shot_from_deg (0 = behind the "
             "target, 90 = from the side, 180 = head on), my_g and target_g, climb angles (minus = diving), hits, weapon, guns (pilot, gunner, or ground = "
             "a vehicle). Only kills by whoever recorded the film, and only those where the film has his hits: a kill missing here wasn't "
             "measured, not easy. If not_measured_films is over 0, start_indexing measures them. films_needing_a_map: films whose kills can't be measured until their maps are downloaded; ask the player, then start_indexing with update_maps. Tell the player what made the shot hard, then play_film with its path and t. ") + DatesNote,
             QJsonObject{{"sort", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"hardest", "lead", "range", "crossing"}},
                                              {"description", "hardest (default), lead (most deflection), range (longest shot) or crossing (fastest crossing target)"}}},
                         {"guns", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"pilot", "gunner", "ground"}},
                                              {"description", "Only shots with a pilot's fixed guns, from a gunner's turret, or from a vehicle (default: all)"}}},
                         {"victim", prop("string", "Only kills of this pilot")},
                         {"from", prop("string", "From this date, YYYY-MM-DD")},
                         {"to", prop("string", "Up to and including this date, YYYY-MM-DD")},
                         {"map", prop("string", MapNote)}, {"arena", prop("string", ArenaNote)},
                         {"limit", prop("integer", "Most results (default 10)")}}),
        tool("film_timeline", "One film's events in order (what happened, and when, in seconds into the film), to check a sortie "
             "or pick the moment to play. view mine (default): only what the recorder's film shows of him: his kills, who shot him "
             "down, his landings, assists, crashes, collisions and bailouts (by the player's names). view near: also every kill "
             "that was in the film within max_distance_ft of him, with the distance (needs the film's deep pass: deep is false "
             "until it has had one; run deep_pass for it). view arena: every kill message of the arena, most of them far away "
             "and not in the film.",
             QJsonObject{{"path", prop("string", "The film's path, as given by find_sorties or search_events")},
                         {"kinds", kinds},
                         {"from_t", prop("number", "From this many seconds into the film")},
                         {"to_t", prop("number", "Up to this many seconds into the film")},
                         {"pilot", prop("string", "Whose events (default: the player's own names)")},
                         {"view", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"mine", "near", "arena"}}, {"description", "mine (default), near or arena"}}},
                         {"max_distance_ft", prop("number", "near: within this many feet of the recorder (default 10000)")},
                         {"limit", prop("integer", "Most events (default 300)")}}, {"path"}),
        tool("play_film", "Open a film in the player's Aces High film viewer (ahfilm), a few seconds before a moment, bring it to the "
             "front and play. Starts the viewer if it isn't running. The viewer may ask the player about a terrain download: they "
             "answer it in the viewer.",
             QJsonObject{{"path", prop("string", "The film's path")},
                         {"t", prop("number", "Seconds into the film (a sortie's start, or an event's t)")},
                         {"lead", prop("number", "Start this many seconds earlier (default 10)")}}, {"path", "t"}),
        tool("list_films", QString("The indexed films, newest first: path, date, map, arena (where the film says it), length, who recorded it and the aircraft he flew, the "
             "game version, whether it is a full recording or a cut clip, how many pilots are in it, kill messages, copies; with the "
             "deep pass, the kills that were in the film. Find films by name (words in the file name or folder), map, pilot, "
             "aircraft or squad. For everyone in one film, film_roster. ") + DatesNote,
             QJsonObject{{"name", prop("string", "Words in the film's file name or folder, any case (e.g. squad night, FSO_MAR24)")},
                         {"recorder", prop("string", "Films recorded by this pilot")},
                         {"map", prop("string", MapNote)}, {"arena", prop("string", ArenaNote)},
                         {"pilot", prop("string", "Films this pilot is in (near the camera at some point)")},
                         {"aircraft", prop("string", "Part of an aircraft or vehicle name: flown by pilot if given, else by whoever recorded the film")},
                         {"everyone", prop("boolean", "With aircraft and no pilot: flown by anyone in the film")},
                         {"squad", prop("string", "Part of a squad's name: films with someone of that squad in them")},
                         {"type", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"full", "cut"}}, {"description", "Only full recordings, or only cut clips"}}},
                         {"from", prop("string", "From this date, YYYY-MM-DD")},
                         {"to", prop("string", "Up to and including this date, YYYY-MM-DD")},
                         {"unidentified_event_films", prop("boolean", "Only special event films (kill feed off: FSO, scenarios, "
                                                           "CC...) not yet matched to their aceshigh.events frame")},
                         {"sort", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"date", "kills", "best", "sorties", "length", "pilots", "map", "arena", "recorder", "aircraft", "type", "version", "file"}},
                                              {"description", "Order: date (default, newest first), kills (the player's own, most first), best (his best single sortie), sorties (his), length (longest), pilots (most in it), or A to Z by the rest"}}},
                         {"reverse", prop("boolean", "The other way round, e.g. with date: oldest first")},
                         {"limit", prop("integer", "Most films (default 100)")}}),
        tool("film_roster", "Everyone in one film: pilot, country, squad, aircraft or vehicle, and from when to when he was near "
             "enough to be in it (seconds into the film; give first to play_film to see him). Whoever recorded it comes first. A "
             "pilot who leaves and returns, or changes aircraft, has a line for each. \"Gun Ship or Field\" is a manned gun.",
             QJsonObject{{"path", prop("string", "The film's path")},
                         {"pilot", prop("string", "Only this pilot")}}, {"path"}),
        tool("identify_event_film", "Which special event frame (FSO, scenario, CC... on aceshigh.events) a film was recorded in. "
             "Special event arenas hide who shot whom, so their films have no kill credits; the frame's public log has them. "
             "AHDB matches full films by itself when one event surely fits; this is for the others. The "
             "app SUGGESTS frames, best first: it checks the film's own deaths and landings against each frame's log (agree: how "
             "many line up at one clock offset) and whether the recorder (or the player's names) flew that frame. A main-arena "
             "film is refused: its kill feed was on. starts_together: the log also puts the film's start where the "
             "film's own clock does, two independent signs it is the one. Frames between from and to are looked at (default: a day "
             "either side of when it was recorded; if list_films gives the film a date_is of cut or file, ask the player roughly "
             "when they flew it). ALWAYS show the player the suggestions and let them choose; never confirm one yourself.",
             QJsonObject{{"path", prop("string", "The film's path")},
                         {"from", prop("string", "Frames from this date, YYYY-MM-DD (US Central, the event's own date)")},
                         {"to", prop("string", "Frames up to and including this date, YYYY-MM-DD")}}, {"path"}),
        tool("confirm_event_film", "Only after the player chose a frame from identify_event_film: imports that frame's log into "
             "the film on its clock (kills with who shot whom, takeoffs with the aircraft, landings), so find_sorties, "
             "search_events and film_timeline show them, and dates the film by its real start. event 0 = the player says it is "
             "none of them (remembered, not asked again).",
             QJsonObject{{"path", prop("string", "The film's path")},
                         {"event", prop("integer", "The frame's event id from identify_event_film, or 0 for none")}}, {"path", "event"}),
        tool("clear_event_film", "Undo confirm_event_film: the film goes back to what its own messages say.",
             QJsonObject{{"path", prop("string", "The film's path")}}, {"path"}),
        tool("add_folder", "Add a folder of Aces High films to the library (its subfolders are included). Then start_indexing.",
             QJsonObject{{"path", prop("string", "The folder, e.g. C:\\Games\\Aces High III\\films")}}, {"path"}),
        tool("remove_folder", "Take a folder off the library's list (its films stay indexed until the next indexing run).",
             QJsonObject{{"path", prop("string", "The folder, as library_status lists it")}}, {"path"}),
        tool("start_indexing", "Index the library's folders: find the films (subfolders too), skip the ones already known, and add "
             "the new ones (the film viewer reads each, about 4 seconds a film, minimised), then measure the player's kills in them for best_shots (a few seconds a kill). It runs in the app; follow it with "
             "indexing_progress. The film viewer is started if it isn't running; Aces High itself must be closed. deep: then also the deep pass for every film "
             "not done yet (see deep_pass). Newest files first. The player may have chosen to add only films from some dates (add_range in the app's setup); from and to do it for this run only. "
             "Films left out are counted as left in indexing_progress.",
             QJsonObject{{"from", prop("string", "Add only films whose file is from this date or later, YYYY-MM-DD")}, {"to", prop("string", "Up to and including this date, YYYY-MM-DD")},
                         {"deep", prop("boolean", "Also the deep pass (about 30 s a film, 2 minutes for a 3-hour one)")},
                         {"update_maps", prop("boolean", "Also let the film viewer download the maps that films_needing_a_map wait for, so their kills "
                                                         "can be measured. Only after the player has agreed to the downloads")}}),
        tool("deep_pass", "The deep pass: which of a film's kills happened in the recorder's film, and how far from him. An arena's "
             "kill messages reach everyone, but most kills are far away and not in the film (a 3 h squad night: 20 of 796). "
             "Reads every aircraft's track with the film viewer: seconds for a short film, about 2 minutes for a 3-hour one. Also "
             "learns who recorded the film. One film (path) or every film not done yet. Runs in the app; follow with "
             "indexing_progress.",
             QJsonObject{{"path", prop("string", "Just this film (default: every film not done yet). If its map is missing, the film viewer asks the player whether to download it")}}),
        tool("indexing_progress", "How indexing is going: phase (finding, checking, reading, shots = measuring how hard his kills were, deep), films found and checked, new films "
             "added of how many, seconds left, failures.", {}),
        tool("stop_indexing", "Stop indexing (after the current film). Starting again carries on where it stopped.", {}),
        tool("find_viewer", "The Aces High film viewers installed on this PC (ahfilm.exe), 64-bit first.", {}),
        tool("start_viewer", "Start the film viewer (minimised), check it answers, and remember its path. Not needed before play_film or start_indexing, "
             "which start it themselves: use it to choose another viewer, or to see whether it is too old to index with (tooOldToIndex).",
             QJsonObject{{"path", prop("string", "ahfilm.exe to use (default: the one set, or the first found)")}}),
        tool("set_my_names", "Save the player's own pilot names (all they have flown under), so find_sorties finds their sorties.",
             QJsonObject{{"names", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}}}, {"names"}),
    };
}

// reverse: against each order's natural way round (words A to Z, everything else most or newest first).
void order(QJsonObject &p, const QJsonObject &a) {
    if (!a["reverse"].toBool()) return;
    static const QStringList words{"map", "arena", "aircraft", "recorder", "type", "version", "file"};
    p["desc"] = words.contains(a["sort"].toString());
}

QJsonObject runTool(const QString &name, const QJsonObject &a, QString *error) {
    if (name == "library_status") {
        const QJsonObject s = callApp("status", {}, error);
        if (!error->isEmpty()) return {};
        const QJsonObject c = s["counts"].toObject(), ix = s["indexing"].toObject();
        return {{"films", c["films"]}, {"kills", c["kills"]}, {"events", c["events"]}, {"films_that_failed", c["failed"]},
                {"films_with_deep_pass", c["deep"]}, {"unidentified_event_films", c["eventsUnmatched"]},
                {"folders", s["folders"]}, {"my_names", s["myNames"]}, {"today", s["today"]}, {"ahdb_version", s["version"]}, {"update_available", s["update"].toString().isEmpty() ? QJsonValue(false) : s["update"]},
                {"indexing", ix["running"].toBool() ? QJsonValue(ix) : QJsonValue(false)}, {"viewer", s["viewerPath"]}, {"viewer_doing", s["busy"]}, {"maps", s["maps"]}, {"arenas", s["arenas"]},
                {"films_without_date_and_map_yet", c["needFacts"]}, {"films_needing_a_map", c["needMaps"]}, {"viewer_too_old_to_index", s["viewerTooOld"]}};
    }
    if (name == "find_sorties") {
        QJsonObject p{{"limit", a["limit"].toInt(25)}};
        for (const char *k : {"aircraft", "from", "to", "pilot", "everyone", "map", "arena", "sort"}) if (a.contains(k)) p[k] = a[k];
        order(p, a);
        if (a.contains("min_kills")) p["minKills"] = a["min_kills"];
        const QJsonObject r = callApp("sorties", p, error);
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["sorties"].toArray()) {
            const QJsonObject s = v.toObject();
            QJsonArray kills;
            for (const QJsonValue &k : s["kills"].toArray())
                kills.append(clock(k["t"].toDouble()) + " " + k["victim"].toString());
            QJsonObject o{{"path", s["path"]}, {"pilot", s["pilot"]},
                          {"aircraft", s["aircraft"]}, {"outcome", s["outcome"]}, {"landed_at", clock(s["landedAt"].toDouble())},
                          {"start", s["start"]}, {"start_clock", clock(s["start"].toDouble())}, {"kills", kills},
                          {"film_length", clock(s["length"].toDouble())}};
            if (s["outcome"].toString() != "landed") { o.remove("landed_at"); o["ended_at"] = clock(s["end"].toDouble()); }
            place(o, s);
            if (o["aircraft"].toString().isEmpty()) o["aircraft"] = "unknown";
            if (s.contains("shotDownBy")) o["shot_down_by"] = s["shotDownBy"];
            if (s.contains("victories")) o["victories"] = s["victories"];
            if (s.contains("killsKnown")) o["kills_unknown"] = "a special event film, or possibly one, not matched to its event: identify_event_film";
            if (s.contains("damage")) o["damage"] = s["damage"];
            if (s.contains("assists")) o["assists"] = s["assists"];
            if (!s["squad"].toString().isEmpty()) o["squad"] = s["squad"];
            out.append(o);
        }
        return {{"pilots_searched", r["pilots"]}, {"sorties", out}, {"count", out.size()}};
    }
    if (name == "search_events") {
        QJsonObject p{{"limit", a["limit"].toInt(50)}};
        for (const char *k : {"text", "pilot", "mine", "kinds", "from", "to", "map", "arena"}) if (a.contains(k)) p[k] = a[k];
        if (a["near_only"].toBool()) { p["nearOnly"] = true; p["maxDistance"] = a["max_distance_ft"].toDouble(10000); }
        const QJsonObject r = callApp("search", p, error);
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["results"].toArray()) {
            QJsonObject e = v.toObject(), o{{"path", e["path"]}, {"t", e["t"]},
                                            {"clock", clock(e["t"].toDouble())}, {"kind", e["kind"]}};
            place(o, e);
            if (e["distance"].toDouble() >= 0 && e["kind"] == "kill") o["distance_ft"] = qRound(e["distance"].toDouble());
            for (const char *k : {"actor", "target", "text", "detail"}) if (!e[k].toString().isEmpty()) o[k] = e[k];
            out.append(o);
        }
        return {{"events", out}, {"count", out.size()}};
    }
    if (name == "best_shots") {
        QJsonObject p{{"limit", a["limit"].toInt(10)}, {"shots", true}, {"mine", true}, {"kinds", QJsonArray{"kill"}}};
        for (const char *k : {"from", "to", "map", "arena", "sort", "guns"}) if (a.contains(k)) p[k] = a[k];
        if (a.contains("victim")) p["pilot"] = a["victim"];
        const QJsonObject r = callApp("search", p, error);
        if (!error->isEmpty()) return {};
        const QJsonObject c = callApp("status", {}, error)["counts"].toObject();
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["results"].toArray()) {
            const QJsonObject e = v.toObject(), s = e["shot"].toObject();
            QJsonObject o{{"path", e["path"]}, {"t", e["t"]}, {"clock", clock(e["t"].toDouble())}, {"victim", e["target"]}, {"difficulty", s["score"]},
                          {"lead_deg", s["lead"]}, {"range_yards", s["yards"]}, {"crossing_mph", s["crossing"]}, {"shot_from_deg", s["angle"]},
                          {"target_g", s["targetG"]}, {"target_climb_deg", s["targetClimb"]}, {"hits", s["hits"]}, {"weapon", s["weapon"]}, {"guns", s["role"]}};
            if (s["role"] == "pilot") { o["my_g"] = s["myG"]; o["my_climb_deg"] = s["myClimb"]; }
            place(o, e);
            out.append(o);
        }
        return {{"shots", out}, {"count", out.size()}, {"measured_kills", c["shots"]}, {"not_measured_films", c["needShots"]}, {"films_needing_a_map", c["needMaps"]}};
    }
    if (name == "film_timeline") {
        QJsonObject p{{"path", a["path"]}, {"limit", a["limit"].toInt(300)},
                      {"view", a["whole_arena"].toBool() ? QString("arena") : a["view"].toString("mine")}};
        if (a.contains("max_distance_ft")) p["maxDistance"] = a["max_distance_ft"];
        if (!a["pilot"].toString().isEmpty()) p["pilots"] = QJsonArray{a["pilot"]};
        if (a.contains("kinds")) p["kinds"] = a["kinds"];
        if (a.contains("from_t")) p["fromT"] = a["from_t"];
        if (a.contains("to_t")) p["toT"] = a["to_t"];
        const QJsonObject r = callApp("filmEvents", p, error);
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["events"].toArray()) {
            QJsonObject e = v.toObject(); e["clock"] = clock(e["t"].toDouble());
            if (e.contains("distance")) { e["distance_ft"] = qRound(e["distance"].toDouble()); e.remove("distance"); }
            out.append(e);
        }
        return {{"events", out}, {"count", out.size()}, {"view", r["view"]}, {"deep_pass_done", r["deep"]}};
    }
    if (name == "play_film") {
        QJsonObject p{{"path", a["path"]}, {"t", a["t"]}};
        if (a.contains("lead")) p["lead"] = a["lead"];
        const QJsonObject r = callApp("play", p, error, 15 * 60000);   // the viewer may wait on its user (a terrain question)
        if (!error->isEmpty()) return {};
        return {{"playing", a["path"]}, {"from", r["at"]}, {"from_clock", clock(r["at"].toDouble())}};
    }
    if (name == "list_films") {
        QJsonObject p{{"limit", a["limit"].toInt(100)}};
        for (const char *k : {"name", "recorder", "from", "to", "map", "arena", "pilot", "aircraft", "everyone", "squad", "type", "sort"}) if (a.contains(k)) p[k] = a[k];
        order(p, a);
        if (a["unidentified_event_films"].toBool()) p["eventFilms"] = "unknown";
        const QJsonObject r = callApp("films", p, error);
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["films"].toArray()) {
            const QJsonObject f = v.toObject();
            QJsonObject o{{"path", f["path"]}, {"length", clock(f["length"].toDouble())},
                          {"kill_messages", f["kills"]}, {"events", f["events"]}, {"copies", f["copies"]}, {"deep_pass_done", f["deep"]}};
            place(o, f);
            if (f["facts"].toBool()) {
                o["type"] = f["cut"].toBool() ? "cut" : "full"; o["game_version"] = f["version"]; o["pilots_in_film"] = f["pilots"];
                if (!f["aircraft"].toString().isEmpty()) o["recorder_flew"] = f["aircraft"];
            }
            if (f.contains("myKills")) { o["my_kills"] = f["myKills"]; o["my_best_sortie"] = f["myBest"]; }
            if (f.contains("killsKnown")) o["my_kills"] = "unknown: a special event film, or possibly one, not matched to its event";
            if (f.contains("mySorties")) o["my_sorties"] = f["mySorties"];
            if (f["deep"].toBool()) o["kills_in_film"] = f["killsInFilm"];
            if (!f["recorder"].toString().isEmpty()) o["recorder"] = f["recorder"];
            o["special_event_film"] = f["killersHidden"].toBool() ? QJsonValue(true) : f["eventFilm"].toBool() ? QJsonValue("possibly: a special events arena, or no kill messages") : QJsonValue(false);
            if (f.contains("event")) { o["event"] = f["event"]; if (f.contains("eventTitle")) o["event_title"] = f["eventTitle"]; if (f["eventAuto"].toBool()) o["event_matched_by"] = "AHDB itself"; }
            if (f.contains("recordedAt")) { o["recorded_at_utc"] = f["recordedAt"]; }
            out.append(o);
        }
        return {{"films", out}, {"count", out.size()}};
    }
    if (name == "film_roster") {
        const QJsonObject r = callApp("filmRoster", {{"path", a["path"]}}, error);
        if (!error->isEmpty()) return {};
        QJsonArray out;
        for (const QJsonValue &v : r["roster"].toArray()) {
            QJsonObject p = v.toObject();
            if (const QString who = a["pilot"].toString().trimmed(); !who.isEmpty() && p["pilot"].toString().compare(who, Qt::CaseInsensitive)) continue;
            p["first_clock"] = clock(p["first"].toDouble()); p["last_clock"] = clock(p["last"].toDouble());
            if (!p["recorder"].toBool()) p.remove("recorder");
            out.append(p);
        }
        return {{"roster", out}, {"count", out.size()}};
    }
    if (name == "identify_event_film") {
        QJsonObject p{{"path", a["path"]}};
        for (const char *k : {"from", "to"}) if (a.contains(k)) p[k] = a[k];
        const QJsonObject r = callApp("eventSuggest", p, error, 10 * 60000);   // fetching new frames: 0.6 s each
        if (!error->isEmpty()) return {};
        QJsonArray frames;
        for (const QJsonValue &v : r["frames"].toArray()) {
            const QJsonObject f = v.toObject();
            QJsonObject o{{"event", f["event"]}, {"title", f["title"]}, {"type", f["type"]}, {"date", f["date"]},
                          {"recorder_flew_it", f["recorderFlew"]}, {"moments_that_line_up", f["agree"]}};
            if (f.contains("startsWith")) o["starts_together"] = f["startsWith"];
            if (f.contains("recordedAt")) o["film_would_start_utc"] = f["recordedAt"];
            frames.append(o);
        }
        return {{"frames", frames}, {"looked_from", r["from"]}, {"looked_to", r["to"]}, {"names_checked", r["names"]},
                {"film_moments", r["moments"]},
                {"note", "Suggestions only: show them to the player and let them choose (confirm_event_film), or say none."}};
    }
    if (name == "confirm_event_film") {
        const QJsonObject r = callApp("eventConfirm", {{"path", a["path"]}, {"event", a["event"]}}, error, 5 * 60000);
        if (!error->isEmpty()) return {};
        const QJsonObject f = r["film"].toObject();
        return {{"event", f["event"]}, {"event_title", f["eventTitle"]}, {"recorded_at_utc", f["recordedAt"]},
                {"events_imported", r["imported"]}, {"kills_imported", r["kills"]}};
    }
    if (name == "clear_event_film") { callApp("eventClear", {{"path", a["path"]}}, error); return {{"cleared", a["path"]}}; }
    if (name == "add_folder") return callApp("addFolder", {{"path", a["path"]}}, error);
    if (name == "remove_folder") return callApp("removeFolder", {{"path", a["path"]}}, error);
    if (name == "start_indexing") {
        QJsonObject p{{"deep", a["deep"].toBool()}, {"maps", a["update_maps"].toBool()}};
        for (const char *k : {"from", "to"}) if (!a[QLatin1String(k)].toString().isEmpty()) p[QLatin1String(k)] = a[QLatin1String(k)];
        return callApp("index", p, error);
    }   // answers once the viewer is up (up to a minute)
    if (name == "deep_pass") {
        QJsonObject p; if (!a["path"].toString().isEmpty()) p["paths"] = QJsonArray{a["path"]};
        return callApp("deepPass", p, error);
    }
    if (name == "stop_indexing") return callApp("stopIndex", {}, error);
    if (name == "indexing_progress") {
        const QJsonObject s = callApp("status", {}, error);
        if (!error->isEmpty()) return {};
        QJsonObject ix = s["indexing"].toObject(); ix["films_in_library"] = s["counts"].toObject()["films"];
        return ix;
    }
    if (name == "find_viewer") return callApp("findViewer", {}, error);
    if (name == "start_viewer") { QJsonObject p; if (a.contains("path")) p["path"] = a["path"]; return callApp("startViewer", p, error, 90000); }
    if (name == "set_my_names") return callApp("setMyNames", {{"names", a["names"]}}, error);
    *error = "no tool " + name;
    return {};
}
}

int main(int argc, char *argv[]) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    std::string line;
    while (std::getline(std::cin, line)) {
        const QJsonObject msg = QJsonDocument::fromJson(QByteArray::fromStdString(line).trimmed()).object();
        if (msg.isEmpty()) continue;
        const QString method = msg["method"].toString();
        if (!msg.contains("id")) continue;   // notifications (initialized, cancelled): nothing to answer
        const QJsonValue id = msg["id"];
        auto result = [&id](const QJsonObject &r) { send({{"jsonrpc", "2.0"}, {"id", id}, {"result", r}}); };
        if (method == "initialize") {
            const QString version = msg["params"].toObject()["protocolVersion"].toString("2025-06-18");
            result({{"protocolVersion", version}, {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                    {"serverInfo", QJsonObject{{"name", "ahdb"}, {"title", "AH Film Database"}, {"version", Version}}},
                    {"instructions", "Search the player's Aces High films (the AH Film Database app indexes them) and play a "
                                     "moment in the film viewer. Start with library_status. Dates are when "
                                     "a film was recorded, unless its date_is says otherwise. To find a sortie: find_sorties (aircraft, kills, dates), then play_film "
                                     "with its path and start. For his best or hardest kill: best_shots."}});
        } else if (method == "ping") {
            result({});
        } else if (method == "tools/list") {
            result({{"tools", tools()}});
        } else if (method == "tools/call") {
            const QJsonObject p = msg["params"].toObject();
            QString error;
            const QJsonObject r = runTool(p["name"].toString(), p["arguments"].toObject(), &error);
            const QString text = error.isEmpty() ? QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Indented)) : error;
            result({{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}, {"isError", !error.isEmpty()}});
        } else {
            send({{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", -32601}, {"message", "no method " + method}}}});
        }
    }
    return 0;
}
