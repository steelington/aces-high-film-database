import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

// The library's window: find the film you want and play it; the rest is done in the film viewer. Every button is one core
// method (core.invoke), the same ones the local API and the AI side call. Three tabs (My sorties, Films, Moments), one
// film's own page, and Setup.qml, which a new player sees first.
ApplicationWindow {
    id: win
    width: 1360; height: 800
    minimumWidth: 980; minimumHeight: 600
    visible: true
    title: "AH Film Database"
    // Dark panels, olive highlight, blue accents, red for kills.
    readonly property QtObject theme: QtObject {
        readonly property color background: "#0f1419"
        readonly property color panel: "#1a1f26"
        readonly property color alternate: "#242b33"
        readonly property color border: "#2e3440"
        readonly property color olive: "#4a5a42"
        readonly property color cream: "#e5e9f0"
        readonly property color text: "#d8dee9"
        readonly property color muted: "#a7afbc"
        readonly property color green: "#10b981"
        readonly property color blue: "#5b8def"
        readonly property color red: "#e5484d"
        readonly property color amber: "#e0a030"
    }
    color: theme.background
    font.family: "Segoe UI"
    font.pixelSize: 15
    palette.window: theme.panel
    palette.base: theme.alternate
    palette.button: "#333c48"
    palette.text: theme.text
    palette.buttonText: theme.text
    palette.windowText: theme.text
    palette.placeholderText: theme.muted
    palette.highlight: theme.olive
    palette.highlightedText: theme.cream
    palette.mid: theme.border
    palette.light: theme.alternate
    palette.dark: theme.muted

    readonly property var st: core.state
    readonly property var ix: st.indexing || ({})
    readonly property var counts: st.counts || ({})
    readonly property var myNames: st.myNames || []
    readonly property bool noFilms: (counts.films || 0) === 0
    readonly property string mapKey: (st.maps || []).join("\n")   // a new list only when the maps change, not at every progress step
    readonly property var maps: mapKey ? mapKey.split("\n") : []
    readonly property string arenaKey: (st.arenas || []).join("\n")
    readonly property var arenas: arenaKey ? arenaKey.split("\n") : []   // none until a film from 3.08 Patch 2 on is in the library
    readonly property var matched: st.matched || []                          // films AHDB matched to their event by itself, since it started
    readonly property int matchedCount: matched.length
    property int matchedSeen: 0
    onMatchedCountChanged: if (matchedCount > 0 && page !== "setup") { if (oneFilm) timeline(timelineOf); else search() }
    property string status: ""              // what the core is doing (the event window shows it)
    property string problem: st.dbError || ""
    property string page: "sorties"         // sorties, films, moments or setup
    property var boxes: ({})                // what was typed on the other tabs: each keeps its own
    property var results: []
    property bool searched: false
    property string mode: "sorties"         // what results holds: sorties, films, events, or one film: timeline (its events), roster (who was in it)
    property string timelineOf: ""
    property string filmView: "mine"        // one film: mine, near, arena or roster
    property var film: ({})                 // that film's facts
    property int maxFeet: 10000             // "near you" is within this
    readonly property bool oneFilm: mode === "timeline" || mode === "roster"
    readonly property var moment: show.model[show.currentIndex]
    // The films table: what a click on a heading sorts by.
    property string sortKey: "date"
    property bool sortDown: true
    readonly property var allFilmColumns: [{key: "date", label: "Date", width: 138}, {key: "map", label: "Map", width: 84}].concat(arenas.length ? [{key: "arena", label: "Arena", width: 96}] : [], [{key: "length", label: "Length", width: 58},
        {key: "recorder", label: "Recorded by", width: 92}, {key: "aircraft", label: "Recorder's aircraft", width: 0},
        countColumn, {key: "strip", label: "Kills and deaths", width: 150}, {key: "type", label: "Type", width: 38}, {key: "file", label: "File", width: 0}])
    // What the fixed columns, the gaps and the buttons leave, shared by Aircraft and File: headings and rows use the same.
    readonly property real fillWidth: Math.max(60, fillFor(filmColumns))
    function fillFor(columns) { return (win.width - 48 - 26 - filmButtons - 10 * columns.length - columns.reduce((a, c) => a + c.width, 0)) / 2 }
    // A narrow window leaves out the columns missed least, so that Play is always in it.
    readonly property var filmColumns: {
        let c = allFilmColumns
        for (const key of ["type", "recorder", "arena", "length"]) if (fillFor(c) < 70) c = c.filter(k => k.key !== key)
        return fillFor(c) < 60 ? c.map(k => k.key === "strip" ? Object.assign({}, k, {width: 110}) : k) : c
    }
    function mapName(m) { return m ? m.charAt(0).toUpperCase() + m.slice(1) : "" }
    function niceDate(d) { const m = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][parseInt(d.slice(5, 7)) - 1]
        return parseInt(d.slice(8, 10)) + " " + m + " " + d.slice(0, 4) + d.slice(10) }
    function dateOf(r) { return !r.date ? "" : r.dateIs === "recorded" ? niceDate(r.date) : niceDate(r.date.slice(0, 10)) + (r.dateIs === "cut" ? " (cut)" : " (file)") }
    function cell(r, key) {
        if (key === "date") return dateOf(r)
        if (key === "map") return mapName(r.map)
        if (key === "length") return clock(r.length)
        if (key === "type") return r.cut === undefined ? "" : r.cut ? "Clip" : "Full"
        if (key === "file") return fileName(r.path)
        if (key === "sorties") return r.mySorties === undefined ? "" : count(r.mySorties)
        if (key === "kills" || key === "best") return r.killsKnown === false ? "not known" : r.myKills === undefined ? "" : count(key === "best" ? r.myBest : r.myKills)
        return r[key] || ""
    }
    // Under Sort by: a film's own column follows what it is sorted by, so the reason a film is on top can be seen.
    readonly property var filmSorts: [{label: "Date (newest first)", key: "date", down: true}, {label: "Date (oldest first)", key: "date", down: false},
        {label: "My kills (most first)", key: "kills", down: true}, {label: "My best sortie (most kills)", key: "best", down: true}, {label: "My sorties (most first)", key: "sorties", down: true},
        {label: "Length (longest first)", key: "length", down: true}, {label: "Pilots in it (most first)", key: "pilots", down: true}, {label: "Map (A to Z)", key: "map", down: false}]
    readonly property var sortieSorts: [{label: "Date (newest first)", key: "date", down: true}, {label: "Date (oldest first)", key: "date", down: false}, {label: "Kills (most first)", key: "kills", down: true},
        {label: "Bombing damage (most first)", key: "damage", down: true}, {label: "Aircraft (A to Z)", key: "aircraft", down: false}, {label: "Map (A to Z)", key: "map", down: false}]
    readonly property var countColumn: ({best: {key: "best", label: "Best sortie", width: 84}, sorties: {key: "sorties", label: "My sorties", width: 84},
                                         pilots: {key: "pilots", label: "Pilots", width: 84}})[sortKey] || {key: "kills", label: "My kills", width: 84}
    function sortFilms(key, down) { sortKey = key; sortDown = down; filmSort.currentIndex = filmSorts.findIndex(s => s.key === key && s.down === down); search() }
    // His kills in it aren't known: a special event, or maybe one, not matched yet (as the library's killsKnown).
    function killsHidden(f) { return !((f.marks || {}).kills || []).length && !!f.eventFilm && (f.event === undefined || f.event === 0 && !!f.killersHidden) }
    // Why it may be an event, when it isn't sure that it hides who shot whom.
    function maybeEvent(f) { return (f.arena || "").indexOf("Special Events") === 0 ? "This film is from a special events arena." : "This film has no kill messages." }
    function filmFacts(f) {
        const p = [dateOf(f) ? (f.dateIs === "cut" ? "Cut " : f.dateIs === "file" ? "File dated " : "Recorded ") + niceDate(f.date) : ""]
        if (f.map) p.push(mapName(f.map))
        if (f.arena) p.push(f.arena === "Offline" ? "offline" : "in " + f.arena)
        if (f.length) p.push(clock(f.length) + " long")
        if (f.recorder) p.push("by " + f.recorder)
        if (f.version) p.push("game " + f.version)
        if (f.cut) p.push("a cut clip")
        if (f.eventTitle) p.push(f.eventTitle)
        return p.filter(x => x).join("  -  ")
    }
    property var before: null               // the results one film's page replaced (Back to results)
    property bool timelineDeep: true        // the kills near him have been worked out for the film shown
    property bool wasRunning: false
    property bool startedEmpty: false
    onIxChanged: {
        if (!wasRunning && ix.running) startedEmpty = !((st.counts || {}).films > 0)
        if (wasRunning && !ix.running) {    // films were added, or a film's near kills worked out: show it
            if (mode === "timeline") timeline(timelineOf)
            else if (page === "setup") { if (startedEmpty && (st.counts || {}).films > 0) showPage("sorties") }
            else search()
        }
        wasRunning = ix.running === true
    }
    function feet(d) { return d === undefined || d < 0 ? "" : d < 1 ? "" : "  (" + count(d) + " ft away)" }
    function count(n) { return Math.round(n || 0).toLocaleString(Qt.locale("en_US"), "f", 0) }

    function clock(t) { const s = Math.floor(t), h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, r = s % 60;
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : m) + ":" + String(r).padStart(2, "0") }
    function fileName(p) { return p ? p.split(/[\\\/]/).pop() : "(no copy found)" }
    function nth(n) { const u = n % 10, teen = n % 100 > 10 && n % 100 < 14; return n + (teen ? "th" : u === 1 ? "st" : u === 2 ? "nd" : u === 3 ? "rd" : "th") }
    function describe(r) {
        if (r.kind === "kill") {   // "-": the film doesn't say who (an FSO's kill messages are often off)
            const n = r.number > 1 ? "  (" + (r.actor && r.actor !== "-" ? r.actor + "'s " : "") + nth(r.number) + " kill in a row)" : ""
            if (r.shot) return r.actor + " shot down " + r.target + "  -  " + hardness(r.shot)
            return (r.actor && r.actor !== "-" ? r.actor + " shot down " + (r.target || "?") + n : (r.target || "?") + " was shot down" + n) + feet(r.distance)
        }
        if (r.kind === "land") return (r.actor ? r.actor + ": " : "") + r.text
        if (r.kind === "takeoff") return r.actor + " took off in a " + r.text
        if (r.kind === "chat") return "[" + r.detail + "] " + r.actor + ": " + r.text
        if (r.kind === "drop") return "dropped " + r.detail + " (" + r.text + ")"
        if (r.kind === "assist" && r.actor) return r.actor + " helped " + (r.detail ? r.detail + " " : "") + "shoot down " + r.target
        if (r.kind === "crash" && r.actor) return r.actor + " crashed"
        if (r.kind === "bail" && r.actor) return r.actor + " bailed out"
        if (r.kind === "collision" && r.actor)   // each PC judges for itself
            return r.detail === "own" ? r.actor + " collided (the film doesn't say with whom)" : r.target ? r.actor + " collided with " + r.target + (r.detail === "other" ? " (on " + r.actor + "'s PC only)" : "") : r.text
        return r.text
    }
    function minutes(s) { const m = Math.round(s / 60); return m >= 60 ? Math.floor(m / 60) + " h " + (m % 60) + " min" : m + " min" }
    function sortieLine(r) {
        const names = []                    // each victim once, "x2" for a pilot shot down twice
        for (const k of r.kills || []) { const v = names.find(x => x.name === k.victim); if (v) ++v.n; else names.push({name: k.victim, n: 1}) }
        const n = Math.max(r.victories || 0, (r.kills || []).length)
        const mine = myNames.length && r.pilot.toLowerCase() === myNames[0].toLowerCase()
        const how = r.outcome === "shot down" ? "shot down" + (r.shotDownBy && r.shotDownBy !== "-" ? " by " + r.shotDownBy : "")
                  : r.outcome === "film ended" ? "still flying when the film ended" : r.outcome
        return [(mine ? "" : r.pilot + ", ") + (r.aircraft || "aircraft not known"),
                r.killsKnown === false ? "kills not known" : n ? n + (n === 1 ? " kill" : " kills") + (names.length ? " (" + names.map(v => v.name + (v.n > 1 ? " x" + v.n : "")).join(", ") + ")" : "") : "",
                r.assists ? r.assists + (r.assists === 1 ? " assist" : " assists") : "",
                how + (r.damage ? " with " + count(r.damage) + " bombing damage" : "")].filter(x => x).join("  -  ")
    }
    readonly property int filmButtons: 300
    function rosterLine(r) {
        return (r.aircraft === "Gun Ship or Field" ? "manning a gun" : r.aircraft === "Chute" ? "in a parachute" : r.aircraft || "aircraft unknown") + (r.country ? ", " + r.country : "")
               + (r.squad ? ", " + r.squad : "") + (r.recorder ? "  (recorded this film)" : "")
    }
    function filmLine(r) {
        return (r.version ? "Game version " + r.version + "\n" : "") + (r.eventTitle ? r.eventTitle + ": " : "") + (r.facts ? r.pilots + " pilots in it, " : "") + count(r.kills) + " kill messages from the arena"
               + (r.deep ? ", " + r.killsInFilm + " of them near enough to be in the film" : "") + (r.copies > 1 ? ", " + r.copies + " copies" : "")
    }
    // From a choice of "When": the first day, YYYY-MM-DD, counted back from today.
    function daysFrom() {
        const w = when.currentIndex, d = new Date((st.today || "2026-01-01") + "T12:00:00Z")
        if (w === 0) return ""
        if (w === when.count - 2) return d.getUTCFullYear() + "-01-01"
        d.setUTCMonth(d.getUTCMonth() - [0, 1, 3, 6, 12, 24][w])
        return d.toISOString().slice(0, 10)
    }
    // A typed day, "1 Mar 2024" or 2024-03-01, as YYYY-MM-DD; "" if left empty, undefined if it isn't a date.
    function day(text) {
        const s = text.trim()
        if (!s) return ""
        let m = s.match(/^(\d{4})-(\d{1,2})-(\d{1,2})$/), y, mo, d
        if (m) { y = +m[1]; mo = +m[2]; d = +m[3] }
        else { m = s.match(/^(\d{1,2})\s+([a-z]{3})[a-z]*\.?\s+(\d{4})$/i); if (!m) return undefined
               y = +m[3]; mo = "janfebmaraprmayjunjulaugsepoctnovdec".indexOf(m[2].toLowerCase()) / 3 + 1; d = +m[1] }
        const t = new Date(Date.UTC(y, mo - 1, d))
        return mo % 1 === 0 && t.getUTCMonth() === mo - 1 && t.getUTCDate() === d ? t.toISOString().slice(0, 10) : undefined
    }
    // Both days as YYYY-MM-DD, or bad: what to say about the one that can't be read.
    function days(from, to) {
        for (const x of [from, to]) if (day(x) === undefined) return {bad: "\"" + x.trim() + "\" isn't a date AHDB can read. Type it like 1 Mar 2024."}
        return {from: day(from), to: day(to)}
    }
    function search() {
        problem = ""
        const typed = when.currentIndex === when.count - 1 ? days(fromDate.text, toDate.text) : {from: daysFrom(), to: ""}
        if (typed.bad) { problem = typed.bad; return }
        const who = pilot.text.trim()
        const f = {from: typed.from, to: typed.to, map: mapBox.currentIndex > 0 ? maps[mapBox.currentIndex - 1] : "",
                   arena: arenaBox.currentIndex > 0 ? arenas[arenaBox.currentIndex - 1] : ""}
        if (page === "films") {
            if (!myNames.length && ["kills", "best", "sorties"].indexOf(sortKey) >= 0) problem = "To sort by your own kills or sorties, AHDB needs your pilot name: press My films and names and fill it in."
            core.invoke("films", Object.assign(f, {name: words.text, pilot: who, aircraft: aircraft.text, squad: squad.text, sort: sortKey, desc: sortDown,
                                                   type: ["", "full", "cut"][filmType.currentIndex], limit: 5000}), "films")
        } else if (page === "sorties") {
            if (!who && !myNames.length) { fill([], "sorties"); return }      // whose? nothingFound says what to do
            if (who) f.pilot = who
            if (minKills.text.trim()) f.minKills = parseInt(minKills.text)
            core.invoke("sorties", Object.assign(f, {aircraft: aircraft.text, sort: sortieSorts[sortieSort.currentIndex].key, desc: sortieSorts[sortieSort.currentIndex].down, limit: 2000}), "sorties")
        } else if (page === "moments") {
            if (moment.mine && !who && !myNames.length) { fill([], "events"); return }
            core.invoke("search", Object.assign(f, {text: words.text, pilot: who, kinds: moment.kinds, mine: !!moment.mine && (!who || !!moment.shots), shots: !!moment.shots,
                                                    nearOnly: !!moment.near, maxDistance: maxFeet, limit: 1000}), "search")
        }
    }
    function clearBoxes() { for (const b of [words, pilot, aircraft, squad, minKills, fromDate, toDate]) b.text = ""
                            for (const c of [mapBox, arenaBox, when, filmType]) c.currentIndex = 0 }
    function showPage(p) {
        problem = ""
        if (page !== "setup") boxes[page] = {pilot: pilot.text, aircraft: aircraft.text, words: words.text, map: mapBox.currentIndex, arena: arenaBox.currentIndex, when: when.currentIndex, from: fromDate.text, to: toDate.text}
        page = p
        if (p === "setup") { if (oneFilm) back(); return }
        const b = boxes[p] || {}
        pilot.text = b.pilot || ""; aircraft.text = b.aircraft || ""; words.text = b.words || ""; fromDate.text = b.from || ""; toDate.text = b.to || ""
        mapBox.currentIndex = b.map || 0; arenaBox.currentIndex = b.arena || 0; when.currentIndex = b.when || 0
        results = []; searched = false
        search()
    }
    property real goTo: -1                  // the moment to show in the film's page, once its list is there
    function timeline(path, view, t) {
        goTo = t === undefined ? -1 : t
        if (!oneFilm) before = {results: results, mode: mode, at: list.contentY}
        problem = ""
        timelineOf = path; filmView = view || filmView
        // Yours by default: the rest of the arena's kill messages are mostly far away and not in the film.
        if (filmView === "roster") { core.invoke("filmRoster", {path: path}, "roster"); return }
        core.invoke("filmEvents", filmView === "arena" ? {path: path, view: filmView, kinds: ["kill", "land", "system", "drop"]}
                                                       : {path: path, view: filmView, maxDistance: maxFeet}, "timeline")
    }
    // The rows are drawn by mode: none while it changes, or the new rows would be drawn the old way for a moment.
    function fill(rows, how) { results = []; mode = how; results = rows; searched = true }
    function back() { fill(before.results, before.mode); list.contentY = before.at }
    function play(path, t) { problem = ""; core.invoke("play", {path: path, t: t}, "play") }
    function hiddenKills() { const n = counts.eventsUnmatched; return count(n) + (n === 1 ? " special event film hides" : " special event films hide")
        + " who shot whom, so your kills in " + (n === 1 ? "it" : "them") + " aren't known yet.\nOn the Films tab, press Match event... beside " + (n === 1 ? "it." : "each one.") }
    // A measured shot in words: how hard, then what made it so.
    function hardness(s) {
        const from = s.angle < 30 ? "from behind" : s.angle > 150 ? "head on" : s.angle > 60 && s.angle < 120 ? "from the side" : s.angle <= 60 ? "from behind and to the side" : "from ahead and to the side"
        return "difficulty " + s.score + ": " + s.yards + " yards, " + from + ", crossing at " + s.crossing + " mph"
               + (s.role === "gunner" ? ", from a gunner's seat" : s.role === "ground" ? ", from a vehicle" : s.myG >= 2 ? ", pulling " + s.myG + " g" : "")
    }
    // Why a list is empty, and what to do about it.
    function nothingFound() {
        if (page === "sorties" && !pilot.text.trim() && !myNames.length || page === "moments" && moment.mine && !pilot.text.trim() && !myNames.length)
            return "AHDB doesn't know your pilot name yet.\nPress My films and names and fill it in, or type a pilot's name above."
        if (mode === "timeline" && filmView === "mine") return myNames.length ? "Nothing of yours in this film: no kills, deaths, landings, assists, crashes or collisions (" + myNames.join(", ") + ")." : "AHDB doesn't know your pilot name yet. Press My films and names and fill it in."
        if (mode === "timeline") return "Nothing here."
        if (mode === "roster") return "The film viewer hasn't been asked who was in this film yet: press Add new films."
        if (page === "moments" && moment.shots && !(counts.shots > 0)) return "How hard your shots were hasn't been measured yet.\nPress Add new films: it takes a few seconds for each of your kills."
        if (page === "moments" && moment.near && !(counts.deep > 0)) return "Which kills were near you hasn't been worked out yet.\nPress My films and names, tick it under step 3, and press Add new films."
        return "Nothing found.\nTry fewer words, a part of the name (hurri), Any map" + (page === "sorties" && minKills.text ? ", fewer kills" : "") + ", or Any time."
               + (page !== "films" && counts.eventsUnmatched > 0 ? "\n\n" + hiddenKills() : "")
    }

    Connections {
        target: core
        function onMessage(text) { win.status = text }
        function onAnswered(tag, result, error) {
            if (tag === "fsoStats") { options.note = error; return }
            if (error && ["eventSuggest", "eventConfirm", "find"].indexOf(tag) < 0) { win.problem = error; return }
            if (tag === "search" && page === "moments") win.fill(result.results, "events")
            if (tag === "films" && page === "films") win.fill(result.films, "films")
            if (tag === "sorties" && page === "sorties") win.fill(result.sorties, "sorties")
            if (tag === "timeline") { win.timelineDeep = result.deep; win.film = result.film; win.fill(result.events, "timeline")
                                     const at = goTo < 0 ? -1 : result.events.findIndex(e => e.t >= goTo - 1); if (at > 0) Qt.callLater(() => list.positionViewAtIndex(at, ListView.Beginning)) }
            if (tag === "roster") { win.film = result.film; win.fill(result.roster, "roster") }
            if (tag === "setup") win.problem = ""
            if (tag === "eventSuggest") { eventDialog.busy = false; eventDialog.frames = error ? [] : result.frames; eventDialog.note = error || (result.frames.length
                    ? result.frames.length + " frames from " + niceDate(result.from) + " to " + niceDate(result.to) + ", best first. " + result.moments + " moments in the film to line up."
                    : "No events between " + niceDate(result.from) + " and " + niceDate(result.to) + " with a log on aceshigh.events. If you flew it in the last few days, its log may not be there yet: press Look again later. Otherwise try other dates.\nNot every event's log is added to aceshigh.events. If yours doesn't appear after a few days, ask the CM who ran it.") }
            if ((tag === "eventConfirm" || tag === "eventClear") && !error) { eventDialog.close(); if (oneFilm) timeline(timelineOf); else search() }
            if (tag === "eventConfirm" && error) { eventDialog.busy = false; eventDialog.note = error }
        }
    }

    // Your latest sorties; with no name set, your films; with no films yet, the three steps.
    // --page films|sorties|moments|setup, --aircraft <text>, --film <path> [--view mine|near|arena|roster]: where it opens
    // instead (pictures, tests).
    Component.onCompleted: {
        if (noFilms) { page = "setup"; return }
        boxes[startAt.page || "sorties"] = {aircraft: startAt.aircraft}
        page = "setup"; showPage(startAt.page || (myNames.length ? "sorties" : "films"))
        if (startAt.film) timeline(startAt.film, startAt.view || "mine")
    }

    // Which aceshigh.events frame a special event film is (core_events.cpp): the app suggests, the player chooses.
    Dialog {
        id: eventDialog
        property var film: ({})
        property var frames: []
        property string note: ""
        property bool busy: false
        title: "Which event is " + fileName(film.path || "") + "?"
        anchors.centerIn: parent; width: Math.min(parent.width - 40, 760); height: Math.min(parent.height - 40, 520); modal: true
        standardButtons: Dialog.Close
        function ask(f) {
            film = f; frames = []; busy = false
            const own = f.recordedAt || (f.cut ? "" : f.filmTime)      // when it was recorded, if the film knows
            const d = new Date((own || f.fileTime || "").slice(0, 10) + "T12:00:00Z")
            const near = n => new Date(d.getTime() + n * 86400000).toISOString().slice(0, 10)
            evFrom.text = isNaN(d) ? "" : niceDate(near(-1)); evTo.text = isNaN(d) ? "" : niceDate(near(1))
            note = f.event !== undefined ? (f.event ? (f.eventAuto ? "AHDB matched this to " : "Matched to ") + (f.eventTitle || f.event) + "." + (f.eventAuto ? " If that's wrong, press Undo match." : "") : "You said it's none of the event frames.")
                 : own ? "These are the days around when it was recorded: press Look."
                 : f.cut ? "A clip only knows when it was cut: give roughly when you flew it, then Look."
                 : "This film has no recording date: give roughly when you flew it, then Look."
            open()
        }
        function look() { const r = days(evFrom.text, evTo.text); if (r.bad) { note = r.bad; return } busy = true; note = "Looking on aceshigh.events..."; core.invoke("eventSuggest", {film: film.film, from: r.from, to: r.to}, "eventSuggest") }
        ColumnLayout {
            anchors.fill: parent; spacing: 8
            Label { text: "Special events hide who shot whom. Pick the event this film is from, and AHDB fills in the kills from the event's public log."; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            RowLayout {
                Label { text: "Flown between" }
                TextField { id: evFrom; placeholderText: "1 Mar 2024"; Layout.preferredWidth: 110 }
                Label { text: "and" }
                TextField { id: evTo; placeholderText: "1 Mar 2024"; Layout.preferredWidth: 110 }
                Button { text: "Look"; highlighted: true; enabled: !eventDialog.busy; onClicked: eventDialog.look() }
                Item { Layout.fillWidth: true }
                Button { text: "Undo match"; visible: eventDialog.film.event !== undefined; onClicked: core.invoke("eventClear", {film: eventDialog.film.film}, "eventClear") }
            }
            Label { text: eventDialog.note + (eventDialog.busy && win.status ? "\n" + win.status : ""); color: theme.muted; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 2
                model: eventDialog.frames
                delegate: Rectangle {
                    width: ListView.view.width; height: 40; radius: 4; color: index % 2 ? theme.alternate : "transparent"
                    RowLayout {
                        anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 6
                        Label { text: modelData.date.slice(0, 10) + "  " + modelData.type; color: theme.muted; Layout.preferredWidth: 130 }
                        Label { text: modelData.title; color: theme.text; elide: Text.ElideRight; Layout.fillWidth: true }
                        Label { text: (modelData.recorderFlew ? "you flew it" : "you're not on its roster") + ", "
                                      + modelData.agree + (modelData.agree === 1 ? " moment lines up" : " moments line up")
                                      + (modelData.startsWith ? ", same start time" : "")
                                color: modelData.recorderFlew && modelData.agree >= 2 ? theme.cream : theme.muted }
                        Button { text: "This one"; enabled: !eventDialog.busy && modelData.agree > 0
                                 onClicked: { eventDialog.busy = true; eventDialog.note = "Importing its log...";
                                              core.invoke("eventConfirm", {film: eventDialog.film.film, event: modelData.event}, "eventConfirm") } }
                    }
                }
            }
            Button { text: "None of these"; visible: eventDialog.film.event === undefined
                     onClicked: core.invoke("eventConfirm", {film: eventDialog.film.film, event: 0}, "eventConfirm") }
        }
    }

    // Where FSO logs may come from besides the site: the FSOStats app's database (core_events.cpp readFsoStats).
    Dialog {
        id: options
        property string note: ""
        readonly property var fso: st.fsoStats || ({})
        readonly property bool connected: !!fso.path && !fso.error
        title: "Options"; anchors.centerIn: parent; width: Math.min(parent.width - 40, 720); modal: true
        standardButtons: Dialog.Close
        function show() { note = ""; core.invoke("fsoStats", {}, "fsoStats"); open() }
        ColumnLayout {
            anchors.fill: parent; spacing: 10
            Label { text: "FSOStats database"; color: theme.cream; font.pixelSize: 18; font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: theme.text
                    text: "If you have the FSOStats app, AHDB can use the FSO logs it already keeps on your PC, so they aren't downloaded again. AHDB only reads that file and never changes it." }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: options.fso.error ? theme.amber : options.connected ? theme.cream : theme.muted
                    text: options.fso.error || (options.connected ? "Connected: " + count(options.fso.logs) + " FSO logs, the latest from " + niceDate(options.fso.latest) + "." : "Not connected.") }
            Label { visible: options.connected; Layout.fillWidth: true; elide: Text.ElideMiddle; color: theme.muted; font.pixelSize: 14; text: options.fso.path || "" }
            Label { visible: text !== ""; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: theme.amber; text: options.note }
            RowLayout {
                spacing: 8
                Button { text: options.fso.path ? "Choose another..." : "Connect..."; highlighted: !options.connected; onClicked: fsoDialog.open() }
                Button { text: "Disconnect"; visible: !!options.fso.path; onClicked: core.invoke("setFsoStats", {}, "fsoStats") }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: theme.muted; font.pixelSize: 14
                    text: "FSO logs it doesn't have, and all other events, come from aceshigh.events as usual." }
        }
    }
    FileDialog { id: fsoDialog; title: "Choose the FSOStats database, fsostats.db"; nameFilters: ["FSOStats database (*.db)"]; currentFolder: options.fso.folder || ""
                 onAccepted: core.invoke("setFsoStats", {path: selectedFile.toString()}, "fsoStats") }

    FolderDialog {
        id: folderDialog
        title: "Choose a folder with Aces High films"
        onAccepted: core.invoke("addFolder", {path: selectedFolder.toString()}, "setup")
    }

    component Panel: Rectangle { color: theme.panel; border.color: theme.border; radius: 6 }
    component Small: Label { color: theme.muted; font.pixelSize: 14 }
    // A box with its name above it: the name stays when something is typed.
    component Field: Column { property alias label: caption.text; spacing: 3; Small { id: caption } }
    component Tab: Button {
        property bool on: false
        implicitHeight: 42; leftPadding: win.width < 1150 ? 11 : 20; rightPadding: leftPadding; font.pixelSize: 16; font.bold: on
        background: Rectangle { radius: 5; color: parent.on ? theme.olive : parent.hovered ? theme.border : theme.alternate }
    }
    // Something to know or do, where the player is looking.
    component Banner: Rectangle {
        id: banner
        property alias text: said.text
        property color tint: theme.amber
        property bool closes: false
        property string action: ""              // a button for what to do about it, and one to leave it
        property string later: ""
        signal closed(); signal act(); signal postponed()
        Layout.fillWidth: true; visible: said.text !== ""; implicitHeight: Math.max(banner.action ? 52 : 40, said.implicitHeight + 18); radius: 5
        color: Qt.rgba(tint.r, tint.g, tint.b, 0.14); border.color: tint
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 12; anchors.rightMargin: banner.closes || banner.action ? 6 : 12; spacing: 8
            Label { id: said; Layout.fillWidth: true; color: theme.cream; wrapMode: Text.WordWrap }
            Go { visible: banner.action !== ""; text: banner.action; onClicked: banner.act() }
            Button { visible: banner.later !== ""; text: banner.later; onClicked: banner.postponed() }
            ToolButton { visible: banner.closes; text: "\u2715"; onClicked: banner.closed() }
        }
    }

    Shortcut { sequence: "F1"; onActivated: core.openHelp() }

    ColumnLayout {
        anchors.fill: parent; anchors.margins: 12; spacing: 10

        RowLayout {
            visible: !noFilms; Layout.fillWidth: true; spacing: 6
            Tab { text: "My sorties"; on: page === "sorties"; onClicked: showPage("sorties")
                  ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "Each flight, from take-off to landing or being shot down: what you flew and who you shot down" }
            Tab { text: "Films"; on: page === "films"; onClicked: showPage("films")
                  ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "Every film: when, which map, and who was in it" }
            Tab { text: "Moments"; on: page === "moments"; onClicked: showPage("moments")
                  ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "Single kills, landings, chat, bombs" }
            Item { Layout.fillWidth: true }
            Go { visible: !!st.update; text: "Update available: " + st.update; implicitHeight: 42; onClicked: core.invoke("openUpdate", {}, "update")
                 ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "You have " + st.version + ". This opens the download page in your browser." }
            Label { text: count(counts.films) + " films"; visible: win.width >= 1150 || !st.update; color: theme.muted; Layout.rightMargin: 6 }
            Button { text: "Add new films"; visible: !ix.running; enabled: !st.busy; implicitHeight: 42; onClicked: { problem = ""; core.invoke("index", {deep: false}, "add") }
                     ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "Look in your films folders for films recorded since last time" }
            Tab { text: "My films and names"; on: page === "setup"; onClicked: showPage("setup") }
            Tab { text: "Options"; onClicked: options.show() }
            Tab { text: "Help"; onClicked: core.openHelp() }
        }

        Banner { text: win.problem; closes: true; onClosed: win.problem = "" }
        Banner { text: st.waiting ? "The film viewer is asking you something: " + st.waiting + "\nAnswer it in the film viewer's window (it's on the taskbar)." : "" }
        Banner { text: st.busy && !st.waiting ? st.busy : ""; tint: theme.blue }
        Banner { tint: theme.blue; text: page !== "setup" && (st.matching || 0) > 3 ? "Matching your event films to their events: " + (st.matchingDone || 0) + " of " + st.matching + ". You can carry on using AHDB." : "" }
        Banner { tint: theme.blue; closes: true; onClosed: matchedSeen = matchedCount
                 text: matchedCount <= matchedSeen ? "" : matchedCount - matchedSeen === 1 ? "Matched to its event, with your kills filled in: " + matched[matchedCount - 1]
                       : (matchedCount - matchedSeen) + " films matched to their events, with your kills filled in. The latest: " + matched[matchedCount - 1] }
        Banner { text: page !== "setup" && (counts.needFacts || 0) > 0 && !ix.running ? count(counts.needFacts) + " films have no date, map or pilots yet. Press Add new films to fill them in." : "" }
        Banner { text: (ix.unreachable || []).length ? "Can't reach " + ix.unreachable.join(", ") + ". If it's a network drive, check that it's switched on, then press Add new films. The films from there stay in your list." : "" }
        // Films recorded since, but after the last date chosen for adding: he would wonder where they are.
        Banner { tint: theme.blue; action: "Change the dates"; onAct: showPage("setup")
                 text: !ix.running && page !== "setup" && (ix.leftNewer || 0) > 0 ? count(ix.leftNewer) + (ix.leftNewer === 1 ? " newer film wasn't" : " newer films weren't") + " added: AHDB is set to add only films up to " + niceDate((st.addRange || {}).to || "") + "." : "" }
        // Kills that wait for a map: asked once, then only where they are missed (My hardest shots) or when more films need one.
        Banner {
            tint: theme.blue; action: "Download the maps"; later: page === "moments" && !!moment.shots ? "" : "Not now"
            text: !ix.running && !st.busy && page !== "setup" && (counts.needMaps || 0) > 0 && (counts.needMaps > (st.mapsLater || 0) || page === "moments" && !!moment.shots)
                  ? count(counts.needMaps) + (counts.needMaps === 1 ? " film" : " films") + " can't be fully read yet: " + (counts.mapsToGet === 1 ? "a map needs" : count(counts.mapsToGet) + " maps need")
                    + " updating first. The film viewer gets them from HiTech Creations, usually in under a minute each." : ""
            onAct: { problem = ""; core.invoke("index", {deep: false, maps: true}, "add") }
            onPostponed: core.invoke("mapsLater", {}, "")
        }
        // Films being added, on every page but the one that shows it in full.
        RowLayout {
            visible: ix.running === true && page !== "setup"; Layout.fillWidth: true; spacing: 10
            Label { color: theme.text
                    text: ix.phase === "finding" ? "Finding your films..." : ix.phase === "checking" ? "Checking which films are new..."
                          : ix.phase === "deep" ? "Working out the kills near you: " + (ix.deepDone || 0) + " of " + (ix.deepTotal || 0) + " films" + ((ix.deepSecondsLeft || 0) > 60 ? ", about " + minutes(ix.deepSecondsLeft) + " left" : "")
                          : ix.phase === "shots" ? (ix.maps ? "Updating maps and measuring your shots: " : "Measuring your shots: ") + (ix.shotsDone || 0) + " of " + (ix.shotsTotal || 0) + " films" + ((ix.shotsSecondsLeft || 0) > 60 ? ", about " + minutes(ix.shotsSecondsLeft) + " left" : "")
                          : "Adding films: " + (ix.read || 0) + " of " + (ix.toRead || 0) + ((ix.secondsLeft || 0) > 60 ? ", about " + minutes(ix.secondsLeft) + " left" : "") }
            ProgressBar { Layout.fillWidth: true; palette.dark: theme.green; indeterminate: ix.phase === "finding"
                          from: 0; to: Math.max(1, ix.phase === "deep" ? ix.deepTotal : ix.phase === "shots" ? ix.shotsTotal : ix.phase === "checking" ? ix.found : ix.toRead || 0)
                          value: (ix.phase === "deep" ? ix.deepDone : ix.phase === "shots" ? ix.shotsDone : ix.phase === "checking" ? ix.checked : ix.read) || 0 }
            Button { text: "Stop"; implicitHeight: 32; onClicked: core.invoke("stopIndex", {}, "add") }
        }

        Panel {
            Layout.fillWidth: true; Layout.fillHeight: true
            Setup { days: win.days; niceDate: win.niceDate; visible: page === "setup"; anchors.fill: parent; anchors.margins: 12; theme: win.theme; st: win.st; first: noFilms && !ix.running || startedEmpty && ix.running === true
                    onAskFolder: folderDialog.open(); onSee: showPage(myNames.length ? "sorties" : "films") }

            ColumnLayout {
                visible: page !== "setup"; anchors.fill: parent; anchors.margins: 12; spacing: 8

                // What to look for: each tab shows only the boxes it uses.
                Flow {
                    visible: !oneFilm; Layout.fillWidth: true; spacing: 8
                    Field { label: "Show"; visible: page === "moments"
                        ComboBox { id: show; width: 250; textRole: "label"; onActivated: search()
                            model: [{label: "My kills and deaths", kinds: ["kill"], mine: true}, {label: "My hardest shots", kinds: ["kill"], mine: true, shots: true}, {label: "My landings", kinds: ["land"], mine: true},
                                    {label: "My assists", kinds: ["assist"], mine: true}, {label: "My crashes and bailouts", kinds: ["crash", "bail"], mine: true}, {label: "My collisions", kinds: ["collision"], mine: true},
                                    {label: "Kills near me", kinds: ["kill"], near: true}, {label: "Everyone's kills", kinds: ["kill"]}, {label: "Everyone's landings", kinds: ["land"]}, {label: "Bases captured", kinds: ["capture"]},
                                    {label: "Chat", kinds: ["chat"]}, {label: "Host messages", kinds: ["system"]}, {label: "Bombs and rockets", kinds: ["drop"]}, {label: "Everything", kinds: []}] } }
                    Field { label: "Aircraft"; visible: page !== "moments"
                        TextField { id: aircraft; width: 160; placeholderText: "hurricane, 109, spit"; onAccepted: search()
                                    ToolTip.visible: hovered && page === "films"; ToolTip.delay: 600; ToolTip.text: "Flown by the pilot you typed, or by whoever recorded the film" } }
                    Field { label: "Kills, at least"; visible: page === "sorties"
                        TextField { id: minKills; width: 90; validator: IntValidator { bottom: 0 } onAccepted: search() } }
                    Field { label: page === "films" ? "Someone in the film" : "Pilot"
                        TextField { id: pilot; width: 130; onAccepted: search(); placeholderText: page === "sorties" || page === "moments" && !!moment.mine && !moment.shots ? "you" : "anyone" } }
                    Field { label: "Squad in the film"; visible: page === "films"; TextField { id: squad; width: 120; placeholderText: "any"; onAccepted: search() } }
                    Field { label: "Map"; ComboBox { id: mapBox; width: 125; model: ["Any map"].concat(maps.map(mapName)); onActivated: search() } }
                    Field { label: "Arena"; visible: arenas.length > 0
                        ComboBox { id: arenaBox; width: 150; model: ["Any arena"].concat(arenas); onActivated: search()
                                   ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: "Films say their arena since game version 3.08 Patch 2. Older ones aren't found by it." } }
                    Field { label: "When"
                        ComboBox { id: when; width: 150; model: ["Any time", "Last month", "Last 3 months", "Last 6 months", "Last 12 months", "Last 2 years", "This year", "Choose dates..."]
                                   onActivated: if (currentIndex < count - 1) search(); else fromDate.forceActiveFocus() } }
                    Field { label: "From"; visible: when.currentIndex === when.count - 1; TextField { id: fromDate; width: 120; placeholderText: "1 Mar 2024"; onAccepted: search() } }
                    Field { label: "To"; visible: when.currentIndex === when.count - 1; TextField { id: toDate; width: 120; placeholderText: "31 Mar 2024"; onAccepted: search() } }
                    Field { label: "Full film or clip"; visible: page === "films"; ComboBox { id: filmType; width: 105; model: ["Both", "Full films", "Clips"]; onActivated: search() } }
                    Field { label: page === "films" ? "File name or folder" : "Words"; visible: page !== "sorties"
                        TextField { id: words; width: page === "films" ? 135 : 200; onAccepted: search(); placeholderText: page === "films" ? "squad night" : "a name, a message" } }
                    Field { label: "Within (feet)"; visible: page === "moments" && !!moment.near
                        TextField { width: 90; text: maxFeet; validator: IntValidator { bottom: 1 } onEditingFinished: { maxFeet = parseInt(text) || 10000; search() } } }
                    Field { label: "Sort by"; visible: page === "films"
                        ComboBox { id: filmSort; width: 230; model: filmSorts; textRole: "label"; onActivated: sortFilms(filmSorts[currentIndex].key, filmSorts[currentIndex].down)
                                   displayText: currentIndex >= 0 ? currentText : (filmColumns.find(c => c.key === sortKey) || {label: ""}).label + (["length", "kills", "best", "sorties", "pilots"].indexOf(sortKey) >= 0 ? " (least first)" : sortDown ? " (Z to A)" : " (A to Z)") } }
                    Field { label: "Sort by"; visible: page === "sorties"; ComboBox { id: sortieSort; width: 250; model: sortieSorts; textRole: "label"; onActivated: search() } }
                    Field { label: " "; Go { text: "Search"; onClicked: search() } }
                }

                // One film: its name, its facts, and what to see of it.
                RowLayout {
                    visible: oneFilm; Layout.fillWidth: true; spacing: 12
                    Button { text: "Back to results"; implicitHeight: 38; onClicked: back() }
                    Label { text: fileName(timelineOf); color: theme.cream; font.pixelSize: 22; font.bold: true; elide: Text.ElideMiddle; Layout.fillWidth: true }
                    Go { text: "Play from the start"; onClicked: play(timelineOf, 0) }
                }
                Label { visible: oneFilm; Layout.fillWidth: true; color: theme.text; elide: Text.ElideRight; text: filmFacts(film) }
                // The whole film at a glance; a click on a tick plays it.
                RowLayout {
                    id: whole
                    readonly property var marks: film.marks || {}
                    visible: oneFilm && ["kills", "deaths", "assists", "crashes", "collisions"].some(k => (marks[k] || []).length > 0); Layout.fillWidth: true; spacing: 10
                    Small { text: "0:00" }
                    Strip { objectName: "strip"; Layout.fillWidth: true; Layout.preferredHeight: 44; length: film.length || 0; kills: whole.marks.kills || []; deaths: whole.marks.deaths || []
                            assists: whole.marks.assists || []; crashes: whole.marks.crashes || []; collisions: whole.marks.collisions || []
                            faint: killsHidden(film); clicks: true; onPlay: t => win.play(timelineOf, t) }
                    Small { text: clock(film.length || 0) }
                }
                Row { visible: whole.visible; spacing: 18; Legend { all: false } Small { text: "Click one to play it."; anchors.verticalCenter: parent.verticalCenter } }
                RowLayout {
                    visible: oneFilm; spacing: 6
                    Repeater {
                        model: [{label: "My kills, deaths and landings", view: "mine"}, {label: "Kills near me too", view: "near"}, {label: "Everything in the arena", view: "arena"}, {label: "Who was in it", view: "roster"}]
                        Tab { text: modelData.label; on: filmView === modelData.view; implicitHeight: 36; font.pixelSize: 15; leftPadding: 14; rightPadding: 14; onClicked: timeline(timelineOf, modelData.view) }
                    }
                    Small { visible: filmView === "near" && timelineDeep; text: "within"; Layout.leftMargin: 8 }
                    TextField { visible: filmView === "near" && timelineDeep; Layout.preferredWidth: 80; text: maxFeet; validator: IntValidator { bottom: 1 }
                                onEditingFinished: { maxFeet = parseInt(text) || 10000; timeline(timelineOf) } }
                    Small { visible: filmView === "near" && timelineDeep; text: "feet" }
                }
                RowLayout {
                    visible: mode === "timeline" && filmView === "near" && !timelineDeep; spacing: 10
                    Label { color: theme.amber; text: "Which kills were near you hasn't been worked out for this film yet." }
                    Go { text: ix.running ? "Working..." : "Work it out now"; enabled: !ix.running && !st.busy; onClicked: { problem = ""; core.invoke("deepPass", {paths: [timelineOf]}, "add") }
                         ToolTip.visible: hovered; ToolTip.text: "The film viewer reads it: seconds for a short film, about 2 minutes for a 3-hour one" }
                }
                // An event film's page, before it is matched: why no kills of his are here, and the way to them.
                RowLayout {
                    visible: mode === "timeline" && !!film.eventFilm && film.event === undefined; spacing: 10
                    Label { color: theme.amber; text: film.killersHidden ? "A special event: it hides who shot whom, so your kills aren't shown yet." : maybeEvent(film) + " If it was a special event, match it to fill in the kills." }
                    Go { text: "Match event..."; onClicked: eventDialog.ask(film) }
                }
                RowLayout {
                    Layout.fillWidth: true; spacing: 12
                Small {
                    Layout.fillWidth: true; elide: Text.ElideRight
                    visible: oneFilm || searched && results.length > 0
                    text: mode === "roster" ? results.length + " lines: one for each time a pilot was in the film in an aircraft. Play goes to when they came into it."
                        : mode === "timeline" ? count(results.length) + (results.length === 1 ? " moment" : " moments") + (filmView === "arena" ? ". These are the whole arena's messages: most of these fights are far away and not in your film." : "")
                        : mode === "films" ? count(results.length) + (results.length === 1 ? " film" : " films")
                        : mode === "sorties" ? (results.length >= 2000 ? "The first 2,000 sorties" : count(results.length) + (results.length === 1 ? " sortie" : " sorties"))
                        : moment.shots ? count(results.length) + (results.length === 1 ? " kill" : " kills") + ", hardest shot first: lead, range, crossing speed, g and dive angles together." + (counts.needShots > 0 ? " " + count(counts.needShots) + (counts.needShots === 1 ? " film" : " films") + " still to measure: press Add new films." : "")
                        : (results.length >= 1000 ? "The newest 1,000: narrow the search to see older ones" : count(results.length) + " found, newest first")
                          + (moment.near ? ". Worked out for " + count(counts.deep) + " of your " + count(counts.films) + " films." : moment.label === "Everyone's kills" || moment.label === "Everything" ? ". Most of these fights are far away and not in your film." : "")
                }
                    Legend { visible: mode === "films" && results.length > 0 && myNames.length > 0 }
                }
                // The films table's headings: a click sorts, a second click turns it round.
                RowLayout {
                    visible: mode === "films"; Layout.fillWidth: true; Layout.leftMargin: 8; Layout.rightMargin: 18; spacing: 10
                    Repeater {
                        model: filmColumns
                        Label {
                            Layout.preferredWidth: modelData.width || fillWidth; Layout.maximumWidth: modelData.width || fillWidth
                            text: modelData.label + (sortKey === modelData.key ? (sortDown ? " \u25BE" : " \u25B4") : ""); elide: Text.ElideRight
                            color: sortKey === modelData.key ? theme.cream : theme.muted; font.pixelSize: 13; font.bold: true
                            TapHandler { enabled: modelData.key !== "strip"; onTapped: sortFilms(modelData.key, sortKey === modelData.key ? !sortDown : ["date", "length", "kills", "best", "sorties", "pilots"].indexOf(modelData.key) >= 0) }
                            HoverHandler { id: head; cursorShape: modelData.key === "strip" ? Qt.ArrowCursor : Qt.PointingHandCursor }
                            ToolTip.visible: head.hovered && modelData.key === "strip"; ToolTip.delay: 400
                            ToolTip.text: "The film from start to end. Green, up: you shot someone down. Red, down: you were shot down.\nTaller: several close together. Faint: your kills aren't known (a special event)."
                        }
                    }
                    Item { Layout.preferredWidth: filmButtons }
                }
                ListView {
                    id: list
                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                    model: results
                    ScrollBar.vertical: ScrollBar {}
                    Column {
                        anchors.centerIn: parent; spacing: 14; visible: results.length === 0 && (searched || oneFilm) && !(mode === "timeline" && filmView === "near" && !timelineDeep)
                        Label { anchors.horizontalCenter: parent.horizontalCenter; horizontalAlignment: Text.AlignHCenter; color: theme.text; font.pixelSize: 17; text: parent.visible ? nothingFound() : "" }
                        Button { anchors.horizontalCenter: parent.horizontalCenter; visible: !oneFilm; text: "Clear the search"; onClicked: { clearBoxes(); search() } }
                    }
                    delegate: Rectangle {
                        width: list.width - 12; height: mode === "films" ? 38 : 50
                        color: index % 2 ? theme.alternate : "transparent"; radius: 4
                        // One film a row.
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 6; spacing: 10; visible: mode === "films"
                            readonly property var row: modelData
                            Repeater {
                                model: mode === "films" ? filmColumns : []
                                Label {
                                    readonly property var row: parent.row
                                    Layout.preferredWidth: modelData.width || fillWidth; Layout.maximumWidth: modelData.width || fillWidth
                                    text: cell(row, modelData.key); Layout.preferredHeight: 28; verticalAlignment: Text.AlignVCenter; elide: modelData.key === "file" ? Text.ElideMiddle : Text.ElideRight; font.pixelSize: 14
                                    color: modelData.key === "date" || modelData.key === "aircraft" ? theme.cream : theme.text
                                    Loader { active: modelData.key === "strip"; anchors.fill: parent
                                        sourceComponent: Strip { length: row.length; kills: (row.marks || {}).kills || []; deaths: (row.marks || {}).deaths || []; faint: killsHidden(row) } }
                                    HoverHandler { id: over }
                                    ToolTip.visible: over.hovered && (truncated || text === "not known" || modelData.key === "file" || (modelData.key === "date" && row.dateIs !== "recorded")); ToolTip.delay: 400
                                    ToolTip.text: modelData.key === "file" ? row.path + "\n" + filmLine(row)
                                        : modelData.key === "date" && row.dateIs === "cut" ? "When this clip was cut. The fight is older."
                                        : text === "not known" ? (row.killersHidden ? "A special event hides who shot whom." : maybeEvent(row) + " It may be a special event.") + " Press Match event... to fill in your kills."
                                        : modelData.key === "date" && row.dateIs === "file" ? "The file's own date: a copied film may show when it was copied." : text
                                }
                            }
                            RowLayout {
                                Layout.preferredWidth: filmButtons; Layout.minimumWidth: filmButtons; spacing: 4
                                Item { Layout.fillWidth: true }
                                Button { text: modelData.event === undefined ? "Match event..." : modelData.event ? "Event matched" : "No event"; visible: mode === "films" && !!modelData.eventFilm; implicitHeight: 30; font.pixelSize: 14; leftPadding: 8; rightPadding: 8
                                         ToolTip.visible: hovered; ToolTip.text: modelData.eventTitle || modelData.killersHidden ? "A special event hides who shot whom. Match this film to its event on aceshigh.events to fill in the kills."
                                                     : maybeEvent(modelData) + " If it was a special event, match it to its event on aceshigh.events to fill in the kills."
                                         onClicked: eventDialog.ask(modelData) }
                                Button { text: "What happened"; implicitHeight: 30; font.pixelSize: 14; leftPadding: 8; rightPadding: 8; enabled: !!modelData.path; onClicked: timeline(modelData.path, pilot.text.trim() || squad.text.trim() ? "roster" : "mine") }
                                Button { text: "Play"; implicitHeight: 30; implicitWidth: 56; font.pixelSize: 14; font.bold: true; enabled: !!modelData.path; onClicked: play(modelData.path, 0) }
                            }
                        }
                        RowLayout {
                            visible: mode !== "films"
                            anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 6; spacing: 10
                            ColumnLayout {
                                Layout.preferredWidth: 250; Layout.maximumWidth: 250; spacing: 0
                                readonly property string path: oneFilm ? timelineOf : modelData.path || ""
                                readonly property real at: mode === "sorties" ? modelData.start : mode === "roster" ? modelData.first : modelData.t || 0
                                Label { text: mode === "roster" ? modelData.pilot : mode === "timeline" ? clock(parent.at) + " into the film" : mode === "films" ? "" : dateOf(modelData) + (modelData.map ? "  " + mapName(modelData.map) : ""); elide: Text.ElideRight; Layout.fillWidth: true; color: theme.text }
                                Small { visible: mode !== "timeline"; elide: Text.ElideMiddle; Layout.fillWidth: true
                                        text: mode === "roster" ? clock(modelData.first) + " to " + clock(modelData.last || 0) : clock(parent.at) + " into " + fileName(parent.path) }
                            }
                            Label { Layout.fillWidth: true; text: mode === "sorties" ? sortieLine(modelData) : mode === "films" ? "" : mode === "roster" ? rosterLine(modelData) : describe(modelData); elide: Text.ElideRight
                                    wrapMode: Text.WordWrap; maximumLineCount: 2; font.pixelSize: 15
                                    color: mode === "sorties" || modelData.kind === "kill" ? theme.cream : theme.text }
                            Button { text: "What happened"; visible: !oneFilm && mode !== "films"; implicitHeight: 34; enabled: !!modelData.path; onClicked: timeline(modelData.path, "mine", mode === "sorties" ? modelData.start : modelData.t) }
                            Button { text: "Play"; implicitHeight: 34; implicitWidth: 72; font.bold: true; enabled: !!(oneFilm ? timelineOf : modelData.path)
                                     onClicked: play(oneFilm ? timelineOf : modelData.path, mode === "sorties" ? modelData.start : mode === "roster" ? modelData.first + 10 : modelData.t) }
                        }
                    }
                }
            }
        }
    }
}
