import QtQuick
import QtQuick.Controls

// One film from start to end: a green tick up for each of the player's kills, a red one down for each time he was shot
// down (up and down as well as the colours, for players who can't tell red from green). Ticks too close to tell apart
// are one, taller for each it holds. A film's own page also has his assists (short, pale, up), his crashes and bailouts (orange,
// down) and his collisions (a yellow square on the line). faint: his kills aren't known (a special event). play: a click plays the nearest tick.
Item {
    id: strip
    property real length: 0
    property var kills: []                  // [{t, who}]
    property var deaths: []
    property var assists: []
    property var crashes: []                // who: crash or bail
    property var collisions: []
    property bool faint: false
    property bool clicks: false
    signal play(real t)
    readonly property int step: 3
    function clock(t) { const s = Math.floor(t), h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : m) + ":" + String(s % 60).padStart(2, "0") }
    function at(t) { return Math.min(1, t / Math.max(1, length)) * (width - step) }
    readonly property var series: [{marks: assists, up: 1, color: "#8fd9bd", low: 0.3, say: m => "you helped shoot down " + (m.who || "?")},
        {marks: kills, up: 1, color: "#10b981", low: 0.4, say: m => "you shot down " + (m.who || "?")},
        {marks: crashes, up: -1, color: "#f0883e", low: 0.4, say: m => m.who === "bail" ? "you bailed out" : "you crashed"},
        {marks: deaths, up: -1, color: "#e5484d", low: 0.4, say: m => "you were shot down" + (m.who && m.who !== "-" ? " by " + m.who : "")},
        {marks: collisions, up: 0, color: "#f5d90a", low: 0, say: m => "you collided" + (m.who ? " with " + m.who : "")}]
    // [{x, up, n, color, low}]: the ticks, those of a kind within one step of each other put together
    function ticks(one) {
        const bins = {}
        for (const m of one.marks || []) { const b = Math.floor(at(m.t) / step); bins[b] = (bins[b] || 0) + 1 }
        return Object.keys(bins).map(b => ({x: b * step, up: one.up, n: bins[b], color: one.color, low: one.low}))
    }
    readonly property var all: length > 0 && width > 0 ? [].concat(...series.map(ticks)) : []
    function nearest(x) {
        let best = null, away = 12          // pixels a click may be off
        for (const one of series) for (const m of one.marks || []) {
            const d = Math.abs(at(m.t) + 1 - x); if (d < away) { away = d; best = {t: m.t, say: one.say(m)} } }
        return best
    }
    opacity: faint ? 0.45 : 1
    Rectangle { width: parent.width; height: 1; anchors.verticalCenter: parent.verticalCenter; color: "#5b6675" }
    Repeater {
        model: strip.all
        Rectangle {
            readonly property real tall: modelData.up ? (strip.height / 2 - 1) * Math.min(1, modelData.low + 0.3 * (modelData.n - 1)) : 6
            x: modelData.up ? modelData.x : modelData.x - 2; width: modelData.up ? strip.step - 1 : 6; height: tall
            y: modelData.up > 0 ? strip.height / 2 - tall : modelData.up < 0 ? strip.height / 2 + 1 : strip.height / 2 - 2.5
            color: modelData.color
        }
    }
    MouseArea {
        id: mouse
        enabled: strip.clicks; visible: strip.clicks; anchors.fill: parent; hoverEnabled: true
        readonly property var on: containsMouse ? strip.nearest(mouseX) : null
        cursorShape: on ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: mouse => { const m = strip.nearest(mouse.x); if (m) strip.play(m.t) }
        ToolTip.visible: !!on
        ToolTip.text: on ? clock(on.t) + "  " + on.say + ". Click to play it." : ""
    }
}
