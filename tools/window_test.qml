// The window, clicked through as a player would, against a stand-in core (no viewer, no library, nothing on screen).
//   QT_QPA_PLATFORM=offscreen QT_QUICK_CONTROLS_STYLE=Basic qmltestrunner -input tools/window_test.qml -o result.txt,txt
import QtQuick
import QtTest

Item {
    id: root
    width: 10; height: 10
    property var startAt: ({})
    property QtObject core: QtObject {
        property var state: ({})
        property var calls: []
        property var replies: ({})          // method -> result, or a text for an error
        signal message(string text)
        signal answered(string tag, var result, string error)
        property int helped: 0
        function openHelp() { ++helped }
        function invoke(method, params, tag) {
            calls = calls.concat([{method: method, params: params || {}, tag: tag || ""}])
            const r = replies[method]
            if (r !== undefined) answered(tag || "", typeof r === "string" ? {} : r, typeof r === "string" ? r : "")
        }
        function last(method) { return calls.filter(c => c.method === method).pop() }
    }

    TestCase {
        id: t
        name: "Window"; when: windowShown
        property var win: null
        readonly property var film: ({film: 1, path: "D:\\films\\DD.ahf", date: "2024-03-30 11:23", dateIs: "recorded", map: "bowlma", length: 11000, recorder: "Steely", aircraft: "Hurricane Mk II", cut: false, version: "3.06.4", kills: 700, pilots: 40, facts: true})
        readonly property var sortie: ({film: 1, path: film.path, date: film.date, dateIs: "recorded", map: "bowlma", start: 600, pilot: "Steely", aircraft: "Hurricane Mk II", outcome: "landed", victories: 3, kills: [{t: 600, victim: "A"}, {t: 700, victim: "A"}, {t: 800, victim: "B"}]})

        function state(more) { core.state = Object.assign({}, core.state, more) }
        function open(more) {
            if (win) win.destroy()
            root.core.calls = []
            root.core.replies = {films: {films: [film]}, sorties: {sorties: [sortie]}, search: {results: []}, filmRoster: {roster: [], film: film},
                                 filmEvents: {events: [{t: 600, kind: "kill", actor: "Steely", target: "A", number: 1}], deep: false, film: film}, play: {at: 590}}
            root.core.state = Object.assign({today: "2026-12-25", myNames: ["Steely"], folders: ["D:\\films"], maps: ["bowlma"], viewerFound: true, viewerPath: "D:\\ah\\ahfilm.exe",
                                             busy: "", waiting: "", indexing: {running: false}, counts: {films: 1, files: 1, deep: 0}}, more || {})
            const c = Qt.createComponent("../qml/Main.qml"); compare(c.errorString(), "")
            win = c.createObject(root); verify(win); wait(50)
        }
        function every(item, list) { for (const k of item.children) { if (k.visible) { list.push(k); every(k, list) } } return list }
        function withText(text) { return every(win.contentItem, []).filter(k => k.text !== undefined && String(k.text).indexOf(text) >= 0) }
        function shows(text) { return withText(text).length > 0 }
        function press(text) {
            wait(30)
            const b = every(win.contentItem, []).filter(k => k.text === text && k.clicked !== undefined)[0]
            verify(b, "a button that says " + text); verify(b.enabled, text + " can be pressed"); mouseClick(b); wait(30)
        }

        function test_0_update() {
            open({update: "", version: "0.3.0"}); verify(!shows("Update available"), "no button when there is nothing newer")
            state({update: "0.4.0"}); win.width = win.minimumWidth; wait(50)
            const b = withText("Update available: 0.4.0")[0], help = withText("Help")[0]; verify(b)
            verify(help.mapToItem(win.contentItem, help.width, 0).x <= win.width, "the row still fits the narrowest window")
            press("Update available: 0.4.0"); verify(root.core.last("openUpdate"))
        }
        function test_1_new_player() {
            open({myNames: [], folders: [], counts: {films: 0}, suggestedFolder: "D:\\ah\\films"})
            verify(shows("Three steps")); verify(!shows("My sorties"), "no tabs before there are films")
            verify(shows("First choose where your films are"), "says why Add my films can't be pressed")
            press("Use D:\\ah\\films"); compare(root.core.last("addFolder").params.path, "D:\\ah\\films")
            state({folders: ["D:\\ah\\films"], suggestedFolder: ""})
            verify(shows("Without your name"), "asks for the name")
            press("Add my films"); compare(root.core.last("index").params.deep, false)
            state({busy: "Starting the film viewer..."}); verify(shows("Starting the film viewer..."))
            state({busy: "", indexing: {running: true, phase: "reading", found: 9, checked: 9, read: 3, toRead: 9, secondsLeft: 120}})
            verify(shows("Adding the new ones: 3 of 9, about 2 min left")); press("Stop"); verify(root.core.last("stopIndex"))
            state({myNames: ["Steely"], counts: {films: 9, files: 9}, indexing: {running: false}})
            compare(win.page, "sorties", "the films are in: shows the sorties")
        }
        function test_2_find_and_play() {
            open()
            verify(shows("Hurricane Mk II  -  3 kills (A x2, B)  -  landed")); verify(shows("30 Mar 2024 11:23  Bowlma")); verify(shows("10:00 into DD.ahf"))
            press("Play"); compare(root.core.last("play").params, {path: film.path, t: 600})
            press("What happened"); verify(shows("Back to results")); verify(shows("Steely shot down A")); verify(!shows("Kills, at least"), "the search boxes are put away")
            press("Kills near me too"); verify(shows("hasn't been worked out for this film")); press("Work it out now"); compare(root.core.last("deepPass").params.paths, [film.path])
            press("Who was in it"); compare(root.core.last("filmRoster").params.path, film.path)
            press("Back to results"); compare(win.mode, "sorties"); verify(shows("Kills, at least"))
        }
        function test_3_tabs_keep_their_boxes() {
            open()
            press("Films"); verify(shows("DD.ahf")); verify(shows("Squad in the film")); compare(root.core.last("films").params.from, "")
            press("Moments"); compare(root.core.last("search").params.mine, true, "opens on your own"); verify(shows("Nothing found"), "says so when nothing is found")
            press("My sorties"); compare(win.page, "sorties"); compare(root.core.last("sorties").params.from, "")
            win.boxes = Object.assign({}, win.boxes, {films: {aircraft: "109", when: 2}})
            press("Films"); compare(root.core.last("films").params.aircraft, "109"); compare(root.core.last("films").params.from, "2026-09-25", "last 3 months")
            press("My sorties"); compare(root.core.last("sorties").params.aircraft, "", "what was typed under Films stays there")
        }
        function test_4_problems_are_said_where_you_look() {
            open()
            root.core.replies = Object.assign({}, root.core.replies, {play: "AHDB is still adding films."})
            press("Play"); verify(shows("AHDB is still adding films.")); press("\u2715"); verify(!shows("AHDB is still adding films."))
            state({waiting: "download terrain?"}); verify(shows("Answer it in the film viewer's window"))
            state({waiting: "", indexing: {running: true, phase: "reading", read: 1, toRead: 5, secondsLeft: 300}}); verify(shows("Adding films: 1 of 5, about 5 min left"))
            open({myNames: []}); compare(win.page, "films", "no name set: opens on the films")
            press("My sorties"); verify(shows("doesn't know your pilot name yet")); press("My films and names"); verify(shows("Your pilot name in the game"))
        }
        function test_5_event_films() {
            const ev = Object.assign({eventFilm: true, killersHidden: true, fileTime: film.date}, film)
            open({counts: {films: 1, eventsUnmatched: 97}})
            root.core.replies = Object.assign({}, root.core.replies, {films: {films: [ev]}, sorties: {sorties: []}, filmEvents: {events: [], deep: false, film: ev}})
            press("Films"); press("What happened"); verify(shows("it hides who shot whom"), "says why his kills are missing"); press("Match event..."); wait(300)
            verify(every(win.contentItem.parent, []).filter(k => k.text !== undefined && String(k.text).indexOf("Pick the event this film is from") >= 0).length, "the event window says what it is for")
            compare(root.core.calls.filter(c => c.method === "eventConfirm").length, 0, "nothing is matched without him")
            root.core.answered("eventSuggest", {frames: [], from: "2026-12-30", to: "2027-01-01", moments: 3}, "")
            verify(every(win.contentItem.parent, []).filter(k => k.text !== undefined && String(k.text).indexOf("press Look again later") >= 0).length, "no log yet: says to look again later")
            verify(every(win.contentItem.parent, []).filter(k => k.text !== undefined && String(k.text).indexOf("ask the CM who ran it") >= 0).length, "and whom to ask if it never comes")
            open({counts: {films: 1, eventsUnmatched: 97}}); root.core.replies = Object.assign({}, root.core.replies, {sorties: {sorties: []}})
            press("Search"); verify(shows("97 special event films hide who shot whom"), "nothing found: says the kills may be in those")
        }
        function test_5a_matched_by_itself() {
            open(); press("Films"); const n = root.core.calls.filter(c => c.method === "films").length
            state({matched: ["FSO.ahf: Karelia 1944 - Frame 1"]}); verify(shows("Matched to its event, with your kills filled in: FSO.ahf: Karelia 1944 - Frame 1"))
            compare(root.core.calls.filter(c => c.method === "films").length, n + 1, "the list is read again, once")
            press("\u2715"); verify(!shows("Matched to its event")); state({matched: ["FSO.ahf: Karelia 1944 - Frame 1", "a.ahf: A", "b.ahf: B"]}); verify(shows("2 films matched to their events"))
        }
        function test_5c_matching_progress() {
            open(); press("Films"); state({matching: 97, matchingDone: 12}); verify(shows("Matching your event films to their events: 12 of 97"))
            state({matching: 1, matchingDone: 0}); verify(!shows("Matching your event films"), "a film or two: no line for it"); state({matching: 0})
        }
        function test_5d_options() {
            open(); press("Options"); wait(300); const box = win.contentItem.parent, all = () => every(box, []), has = x => all().some(k => k.text !== undefined && String(k.text).indexOf(x) >= 0); verify(root.core.last("fsoStats"), "looked at again each time"); verify(has("Not connected.")); verify(!has("Disconnect"))
            state({fsoStats: {path: "C:\\x\\fsostats.db", logs: 1549, latest: "2026-10-16"}}); verify(has("Connected: 1,549 FSO logs, the latest from 16 Oct 2026.")); verify(has("C:\\x\\fsostats.db"))
            mouseClick(all().filter(k => k.text === "Disconnect" && k.clicked !== undefined)[0]); compare(root.core.last("setFsoStats").params.path, undefined)
            root.core.answered("fsoStats", {}, "That isn't an FSOStats database."); verify(has("That isn't an FSOStats database.")); compare(win.problem, "", "said in the box, not behind it")
            state({fsoStats: {path: "C:\\x\\fsostats.db", error: "The FSOStats database isn't there"}}); verify(has("isn't there")); verify(!has("Connected:"))
        }
        function test_5e_narrowest_window() {
            open({arenas: ["Open Melee"]}); win.width = win.minimumWidth
            for (const p of ["Films", "My sorties", "Moments", "Films"]) {
                press(p); wait(60)
                for (const k of every(win.contentItem, [])) if ((k.clicked !== undefined || k.accepted !== undefined) && k.width > 0)
                    verify(k.mapToItem(win.contentItem, k.width, 0).x <= win.width + 1, p + ": in the window: " + k.text)
            }
            verify(shows("Aircraft") && !shows("Type")); win.width = 1360; wait(60); verify(shows("Type") && shows("Recorded by"), "all of them when there is room")
        }
        function test_5f_which_films() {
            open(); press("My films and names")
            const pick = (label) => { const b = every(win.contentItem, []).filter(k => k.model && k.textRole === "label" && k.model[0] && k.model[0].label === "All my films")[0]
                                      b.currentIndex = b.model.findIndex(m => m.label === label); b.activated(b.currentIndex); wait(30) }
            pick("The last 12 months"); compare(root.core.last("setAddRange").params.months, 12); state({addRange: {months: 12}})
            pick("Between two dates...")
            const boxes = every(win.contentItem, []).filter(k => k.placeholderText === "1 Mar 2024" || k.placeholderText === "today"); compare(boxes.length, 2)
            boxes[0].text = "1 foo 2025"; const n = root.core.calls.filter(c => c.method === "index").length
            const add = () => { const b = every(win.contentItem, []).filter(k => k.text === "Add new films" && k.clicked !== undefined); mouseClick(b[b.length - 1]); wait(30) }
            add(); verify(shows("isn't a date AHDB can read")); compare(root.core.calls.filter(c => c.method === "index").length, n, "nothing is added with a date it can't read")
            boxes[0].text = "1 Jan 2025"; boxes[1].text = "30 Jun 2025"; add()
            compare(root.core.last("setAddRange").params.from, "2025-01-01"); compare(root.core.last("setAddRange").params.to, "2025-06-30"); compare(root.core.calls.filter(c => c.method === "index").length, n + 1)
            state({addRange: {from: "2025-01-01", to: "2025-06-30"}, indexing: {running: false, left: 41, leftNewer: 2}}); verify(shows("41 films were left out"))
            press("Films"); verify(shows("2 newer films weren't added: AHDB is set to add only films up to 30 Jun 2025.")); press("Change the dates"); compare(win.page, "setup")
        }
        function test_5b_arenas() {
            open(); press("Films"); verify(!shows("Arena"), "no arena box or column until a film says its arena")
            const f = Object.assign({}, film, {arena: "Late War"}); open({arenas: ["Late War", "Offline"]})
            root.core.replies = Object.assign({}, root.core.replies, {films: {films: [f]}, filmEvents: {events: [], deep: true, film: f}})
            press("Films"); verify(shows("Arena")); verify(shows("Late War")); compare(root.core.last("films").params.arena, "")
            win.boxes = Object.assign({}, win.boxes, {sorties: {arena: 1}}); press("My sorties"); compare(root.core.last("sorties").params.arena, "Late War")
            press("Films"); press("What happened"); verify(shows("in Late War"), "the film's page says it too")
        }
        function test_6_typed_dates() {
            open()
            compare(win.day("1 Mar 2024"), "2024-03-01"); compare(win.day("31 march 2024"), "2024-03-31"); compare(win.day("2024-3-1"), "2024-03-01"); compare(win.day(" "), "")
            for (const bad of ["31 Feb 2024", "yesterday", "1 xyz 2024", "1 anf 2024", "2024-13-01"]) compare(win.day(bad), undefined, bad)
            win.boxes = {films: {when: 7, from: "yesterday"}}
            press("Films"); verify(shows("\"yesterday\" isn't a date AHDB can read")); verify(!root.core.last("films"))
        }
        function pick(sorts, index) { sorts.currentIndex = index; sorts.activated(index); wait(30) }
        function sortBox() { return every(win.contentItem, []).filter(k => k.displayText !== undefined && k.count !== undefined && k.currentText !== undefined && k.currentText.indexOf("(newest first)") > 0)[0] }
        function test_8_sort_by() {
            open()
            pick(sortBox(), 2); let p = root.core.last("sorties").params; compare([p.sort, p.desc], ["kills", true])
            root.core.replies = Object.assign({}, root.core.replies, {films: {films: [Object.assign({myKills: 12, myBest: 5, mySorties: 9}, film), Object.assign({}, film, {path: "D:\\films\\FSO.ahf", killsKnown: false, eventFilm: true, killersHidden: true})]}})
            press("Films"); verify(shows("My kills")); verify(shows("12")); verify(shows("not known"), "an event film's kills aren't shown as none")
            const box = sortBox(); pick(box, 3); p = root.core.last("films").params; compare([p.sort, p.desc], ["best", true]); verify(shows("Best sortie")); verify(shows("5"))
            win.sortFilms("map", false); compare(box.currentIndex, 7, "a click on a heading moves the box too")
            win.sortFilms("file", true); compare(box.displayText, "File (Z to A)")
            press("My sorties"); compare(root.core.last("sorties").params.sort, "kills", "each tab keeps its own order")
            open({myNames: []}); pick(sortBox(), 2); verify(shows("AHDB needs your pilot name"))
        }
        function test_9_strip() {
            open()
            const marked = Object.assign({}, film, {marks: {kills: [{t: 5500, who: "A"}, {t: 5505, who: "B"}, {t: 9000, who: "C"}], deaths: [{t: 1000, who: "Z"}]}, myKills: 3})
            root.core.replies = Object.assign({}, root.core.replies, {films: {films: [marked]}, filmEvents: {events: [], deep: true, film: marked}})
            press("Help"); compare(root.core.helped, 1); press("Films"); verify(shows("several close together"), "the legend"); verify(shows("Kills and deaths")); verify(!shows("Version"))
            const small = every(win.contentItem, []).filter(k => k.nearest !== undefined)[0]; verify(small); compare(small.all.length, 3, "two kills close together are one tick")
            compare(small.all.filter(k => k.up > 0 && k.n === 2).length, 1, "a taller one"); verify(!small.faint)
            press("What happened")
            const big = every(win.contentItem, []).filter(k => k.objectName === "strip")[0]; verify(big); compare(big.all.filter(k => k.up < 0).length, 1)
            mouseClick(big, big.at(1000) + 3, 10); compare(root.core.last("play").params, {path: film.path, t: 1000}, "a click near a tick plays it")
            const n = root.core.calls.length; mouseClick(big, big.at(3000), 10); compare(root.core.calls.length, n, "a click on an empty stretch does nothing")
            press("Who was in it"); verify(shows("Back to results"))
            const more = Object.assign({}, film, {marks: {assists: [{t: 2000, who: "D"}], crashes: [{t: 3000, who: "crash"}, {t: 4000, who: "bail"}], collisions: [{t: 6000, who: "E"}, {t: 7000, who: ""}]}})
            open(); root.core.replies = Object.assign({}, root.core.replies, {films: {films: [more]}, filmEvents: {deep: true, film: more, events: [{t: 6000, kind: "collision", actor: "Steely", target: "E", detail: "both"},
                {t: 6500, kind: "collision", actor: "E", target: "Steely", detail: "other"}, {t: 7000, kind: "collision", actor: "Steely", detail: "own", text: "You have collided."}, {t: 2000, kind: "assist", actor: "Steely", target: "D"}, {t: 4000, kind: "bail", actor: "Steely"}]}})
            press("Films"); press("What happened"); const wide = every(win.contentItem, []).filter(k => k.objectName === "strip")[0]
            verify(wide && wide.visible, "a strip without a kill or a death"); compare(wide.all.filter(k => k.up > 0).length, 1); compare(wide.all.filter(k => k.up < 0).length, 2); compare(wide.all.filter(k => k.up === 0).length, 2)
            compare(wide.nearest(wide.at(6000)).say, "you collided with E"); compare(wide.nearest(wide.at(7000)).say, "you collided"); compare(wide.nearest(wide.at(4000)).say, "you bailed out")
            for (const t of ["a collision", "your assist", "you crashed or bailed", "Steely collided with E", "E collided with Steely (on E's PC only)", "Steely collided (the film doesn't say with whom)", "Steely helped shoot down D", "Steely bailed out"]) verify(shows(t), t)
            open(); const ev = Object.assign({}, marked, {eventFilm: true, killersHidden: true, marks: {kills: [], deaths: [{t: 1000, who: "-"}]}})
            root.core.replies = Object.assign({}, root.core.replies, {films: {films: [ev]}}); press("Films"); verify(every(win.contentItem, []).filter(k => k.nearest !== undefined)[0].faint, "faint where his kills aren't known")
        }
        function test_10_hardest_shots() {
            open({counts: {films: 1, shots: 0}}); press("Moments")
            const show = every(win.contentItem, []).filter(k => k.model !== undefined && k.textRole === "label" && k.model[0].label === "My kills and deaths")[0]; verify(show)
            show.currentIndex = 1; compare(show.currentText, "My hardest shots"); show.activated(1); wait(50)
            compare(root.core.last("search").params.shots, true); compare(root.core.last("search").params.mine, true); verify(shows("hasn't been measured yet"), "says what to do")
            root.core.replies = Object.assign({}, root.core.replies, {search: {results: [{t: 770, kind: "kill", actor: "Steely", target: "Ratdog", path: film.path, date: "2019-12-30", distance: -1,
                shot: {score: 65, role: "pilot", yards: 273, crossing: 217, angle: 59, myG: 4.3}}]}})
            show.activated(1); wait(50); verify(shows("difficulty 65: 273 yards, from behind and to the side, crossing at 217 mph, pulling 4.3 g")); verify(shows("1 kill, hardest shot first"))
        }
        function test_11_maps_are_asked_once() {
            open({counts: {films: 9, shots: 3, needMaps: 4, mapsToGet: 2}, mapsLater: 0}); verify(shows("4 films can't be fully read yet: 2 maps need updating first"))
            press("Not now"); verify(root.core.last("mapsLater")); press("Download the maps"); compare(root.core.last("index").params.maps, true)
            open({counts: {films: 9, shots: 3, needMaps: 4, mapsToGet: 2}, mapsLater: 4}); verify(!shows("can't be fully read yet"), "not asked twice")
            press("Moments"); const show = every(win.contentItem, []).filter(k => k.textRole === "label" && k.model[0].label === "My kills and deaths")[0]
            show.currentIndex = 1; show.activated(1); wait(50); verify(shows("can't be fully read yet"), "but said where the kills are missed")
        }
        function test_7_opens_where_he_was() {
            open()
            const many = []; for (let i = 0; i < 60; ++i) many.push({t: i * 20, kind: "kill", actor: "Steely", target: "P" + i, number: 11})
            root.core.replies = Object.assign({}, root.core.replies, {filmEvents: {events: many, deep: true, film: film}})
            press("What happened"); wait(100); verify(shows("Steely shot down P30  (Steely's 11th kill in a row)"), "the film's page opens at that sortie"); verify(!shows("Steely shot down P1 "))
        }
    }
}
