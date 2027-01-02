// The pictures in help/, drawn from the real window with invented pilots and films (nobody's names or folders ship).
// Run again whenever the window changes:
//   QT_QPA_PLATFORM=offscreen QT_QUICK_CONTROLS_STYLE=Basic qmltestrunner -input tools/help_pictures.qml -o result.txt,txt
import QtQuick
import QtTest
import "../qml"

Item {
    id: root
    width: 10; height: 10
    property var startAt: ({})
    property QtObject core: QtObject {
        property var state: ({})
        property var replies: ({})
        signal message(string text)
        signal answered(string tag, var result, string error)
        function openHelp() {}
        function invoke(method, params, tag) { const r = replies[method]; if (r !== undefined) answered(tag || "", r, "") }
    }
    // How to read a film's strip: the window's own Strip, twice its size, with each kind of mark named.
    Component { id: strips
        Rectangle {
            id: pic; width: 1360; height: 560; color: "#0f1419"
            component Words: Text { color: "#d8dee9"; font.family: "Segoe UI"; font.pixelSize: 19 }
            component Big: Strip { width: 620; height: 40; scale: 2; transformOrigin: Item.TopLeft; length: 100 }
            component Note: Item { property string text; property bool up: true; property int reach: 0
                Rectangle { width: 1; height: parent.reach; color: "#a7afbc" }
                Words { text: parent.text; x: 8; y: parent.up ? -12 : parent.reach - 14; font.pixelSize: 18 } }
            Words { x: 60; y: 22; text: "A 3 hour film, from start to end"; font.pixelSize: 24; font.bold: true; color: "#f0f3f8" }
            Big { x: 60; y: 120; kills: [{t: 12}, {t: 35}, {t: 35}, {t: 35}, {t: 52}, {t: 83}]; deaths: [{t: 22}, {t: 61}, {t: 93}] }
            Note { x: 205; y: 96; reach: 46; text: "You shot someone down" }
            Note { x: 487; y: 96; reach: 24; text: "Three kills close together: one taller mark" }
            Note { x: 331; y: 181; reach: 34; up: false; text: "You were shot down" }
            Words { x: 60; y: 236; text: "0:00"; color: "#a7afbc"; font.pixelSize: 17 }
            Words { x: 1300 - width; y: 236; text: "3:00:00"; color: "#a7afbc"; font.pixelSize: 17 }
            Rectangle { x: 60; y: 286; width: 1240; height: 1; color: "#2e3440" }
            Words { x: 60; y: 306; text: "An FSO film"; font.pixelSize: 24; font.bold: true; color: "#f0f3f8" }
            Words { x: 60; y: 368; text: "Before: faint, your kills aren't known" }
            Big { x: 460; y: 340; width: 420; faint: true; deaths: [{t: 74}] }
            Words { x: 60; y: 470; text: "After matching it on aceshigh.events" }
            Big { x: 460; y: 442; width: 420; kills: [{t: 31}, {t: 33.5}, {t: 58}]; deaths: [{t: 74}] }
        }
    }
    TestCase {
        id: t
        name: "Pictures"; when: windowShown
        property var win: null
        readonly property string dir: "C:\\Games\\Aces High III\\films\\"
        function film(name, date, map, h, m, planes, kills, deaths, more) {
            const length = h * 3600 + m * 60, foes = ["Falcon7", "Rookie", "Tailgunr", "MadMax", "Skipper"]
            const f = {film: 1, path: dir + name, date: date, dateIs: "recorded", map: map, length: length, recorder: "Redbaron", aircraft: planes, cut: false, version: "3.08", facts: true, deep: true, pilots: 45, kills: 600,
                       mySorties: 6, myKills: kills.length, myBest: 3, marks: {kills: kills.map((x, i) => ({t: x * length, who: foes[i % 5]})), deaths: deaths.map((x, i) => ({t: x * length, who: foes[(i + 2) % 5]})),
                               assists: [0.22, 0.47, 0.83].map((x, i) => ({t: x * length, who: foes[(i + 1) % 5]})), crashes: [{t: 0.66 * length, who: "crash"}], collisions: [{t: 0.655 * length, who: foes[3]}]}}
            return Object.assign(f, more || {})
        }
        readonly property var busy: film("squad night.ahf", "2026-11-20 20:05", "fjordma", 3, 12, "Hurricane Mk II, Spitfire Mk V", [.06, .09, .1, .1, .3, .33, .52, .7, .71, .71, .72, .9], [.12, .35, .56, .74, .95])
        readonly property var films: [film("film212.ahf", "2026-12-18 21:14", "ndisles", 1, 40, "P-51D", [.2, .62, .63], [.7]),
            film("friday event.ahf", "2026-12-11 14:02", "finland", 2, 25, "I-16", [], [.4], {eventFilm: true, killersHidden: true, killsKnown: false}), film("film211.ahf", "2026-12-04 20:30", "bowlma", 0, 48, "Bf 109G-14", [.5], []),
            film("best of november.ahf", "2026-11-21", "fjordma", 0, 3, "Hurricane Mk II", [.5, .6], [], {dateIs: "cut", cut: true}), busy, film("bombers.ahf", "2026-11-13 19:50", "compello", 2, 5, "B-17G", [.55, .56], [.8]),
            film("film207.ahf", "2026-11-06 21:20", "craterma", 1, 15, "La-7, Yak-3", [.1, .11, .3, .82], [.35, .5, .9]), film("film206.ahf", "2026-10-30 20:41", "tunisia", 2, 2, "Fw 190A-8", [], [.3, .6])]
        function sortie(f, start, plane, kills, outcome, more) { return Object.assign({film: 1, path: f.path, date: f.date, dateIs: "recorded", map: f.map, start: start, pilot: "Redbaron", aircraft: plane, outcome: outcome, kills: kills.map(k => ({t: start, victim: k}))}, more || {}) }
        readonly property var sorties: [sortie(films[2], 1440, "Hurricane Mk II", [], "landed"), sortie(busy, 8064, "Hurricane Mk II", ["Skipper", "Falcon7", "Rookie"], "landed", {victories: 3}), sortie(busy, 691, "Hurricane Mk II", ["Falcon7", "Rookie", "Tailgunr"], "shot down", {shotDownBy: "MadMax"}),
            sortie(films[6], 2700, "Hurricane Mk II", ["MadMax", "MadMax"], "landed", {victories: 2}), sortie(films[6], 450, "Sea Hurricane Mk I", ["Tailgunr"], "landed")]
        readonly property var events: [{t: 691, kind: "kill", actor: "Redbaron", target: "Falcon7", number: 1}, {t: 1036, kind: "kill", actor: "Redbaron", target: "Rookie", number: 2}, {t: 1152, kind: "kill", actor: "Redbaron", target: "Tailgunr", number: 3},
            {t: 1382, kind: "kill", actor: "MadMax", target: "Redbaron", number: 2}, {t: 3456, kind: "kill", actor: "Redbaron", target: "Skipper", number: 1}, {t: 3900, kind: "land", actor: "Redbaron", text: "landed 2 victories in a Spitfire Mk V"}]

        function shot(f, t, foe, score, yards, angle, crossing, g, more) { return {film: 1, path: f.path, date: f.date, dateIs: "recorded", map: f.map, t: t, kind: "kill", actor: "Redbaron", target: foe, number: 1, distance: -1, deep: true,
            shot: Object.assign({score: score, role: "pilot", weapon: "20 mm", hits: 6, lead: 9, yards: yards, crossing: crossing, angle: angle, myG: g, targetG: 3, myClimb: 0, targetClimb: 0}, more || {})} }
        readonly property var shots: [shot(busy, 8064, "Skipper", 71, 318, 82, 264, 4.6), shot(films[6], 2700, "MadMax", 58, 273, 48, 217, 4.3), shot(films[0], 3720, "Falcon7", 44, 412, 40, 151, 3.1),
            shot(films[5], 4125, "Rookie", 36, 365, 165, 48, 1, {role: "gunner"}), shot(busy, 691, "Falcon7", 21, 226, 22, 74, 2.4), shot(films[2], 1440, "Tailgunr", 6, 198, 6, 12, 1.1)]

        function every(item, found) { found.push(item); for (const c of item.children || []) every(c, found); return found }
        function open(more, width, height) {
            if (win) win.destroy()
            root.core.replies = {films: {films: films}, sorties: {sorties: sorties}, search: {results: shots}, filmRoster: {roster: [], film: busy}, filmEvents: {events: events, deep: true, film: busy}}
            root.core.state = Object.assign({today: "2026-12-25", myNames: ["Redbaron"], folders: ["C:\\Games\\Aces High III\\films"], maps: ["bowlma", "fjordma"], viewerFound: true, viewerPath: "C:\\Games\\Aces High III\\ah64\\ahfilm.exe",
                                             busy: "", waiting: "", indexing: {running: false}, counts: {films: 212, files: 212, deep: 212, shots: 389}}, more || {})
            const c = Qt.createComponent("../qml/Main.qml"); compare(c.errorString(), "")
            win = c.createObject(root, {width: width || 1360, height: height || 620}); verify(win)
            Qt.createQmlObject('import QtQuick; Rectangle { anchors.fill: parent; z: -1 }', win.contentItem.parent).color = win.color   // a grab leaves the window's own colour out
            wait(250)
        }
        function save(name) {
            let done = false
            verify(win.contentItem.parent.grabToImage(r => { verify(r.saveToFile("../help/" + name + ".png") || r.saveToFile("help/" + name + ".png")); done = true }))
            tryVerify(() => done, 5000)
        }
        function test_strips() {
            const p = strips.createObject(root); let done = false; wait(100)
            verify(p.grabToImage(r => { verify(r.saveToFile("../help/strips.png") || r.saveToFile("help/strips.png")); done = true })); tryVerify(() => done, 5000); p.destroy()
        }
        function test_pictures() {
            open({folders: ["C:\\Games\\Aces High III\\films"], counts: {films: 0}}, 900, 850); save("setup")
            root.startAt = {aircraft: "hurricane"}; open({}, 1360, 442); save("sorties")
            root.startAt = {page: "films"}; open({}, 1360, 516); save("films")
            root.startAt = {page: "films", film: busy.path, view: "mine"}; open({}, 1360, 618); save("film")
            root.startAt = {page: "moments"}; open({}, 1360, 500)
            const show = every(win.contentItem, []).filter(k => k.currentText === "My kills and deaths")[0]; show.currentIndex = 1; show.activated(1); wait(100); save("shots"); root.startAt = ({})
            root.startAt = {page: "films"}; open({fsoStats: {path: "C:\\Games\\FSOStats\\fsostats.db", logs: 549, latest: "2026-10-16"}}, 1360, 516)
            const b = every(win.contentItem, []).filter(k => k.text === "Options" && k.clicked !== undefined)[0]; b.clicked(); wait(400); save("options"); root.startAt = ({})
        }
    }
}
