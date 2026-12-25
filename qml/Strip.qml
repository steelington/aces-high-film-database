import QtQuick
import QtQuick.Controls

// One film from start to end: a green tick up for each of the player's kills, a red one down for each time he was shot
// down (up and down as well as the colours, for players who can't tell red from green). Ticks too close to tell apart
// are one, taller for each it holds. faint: his kills aren't known (a special event). play: a click plays the nearest tick.
Item {
    id: strip
    property real length: 0
    property var kills: []                  // [{t, who}]
    property var deaths: []
    property bool faint: false
    property bool clicks: false
    signal play(real t)
    readonly property int step: 3
    function clock(t) { const s = Math.floor(t), h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : m) + ":" + String(s % 60).padStart(2, "0") }
    function at(t) { return Math.min(1, t / Math.max(1, length)) * (width - step) }
    // [{x, up, n}]: the ticks, those within one step of each other put together
    function ticks(marks, up) {
        const bins = {}
        for (const m of marks || []) { const b = Math.floor(at(m.t) / step); bins[b] = (bins[b] || 0) + 1 }
        return Object.keys(bins).map(b => ({x: b * step, up: up, n: bins[b]}))
    }
    readonly property var all: length > 0 && width > 0 ? ticks(kills, true).concat(ticks(deaths, false)) : []
    function nearest(x) {
        let best = null, away = 12          // pixels a click may be off
        for (const [list, up] of [[kills, true], [deaths, false]]) for (const m of list || []) {
            const d = Math.abs(at(m.t) + 1 - x); if (d < away) { away = d; best = {t: m.t, who: m.who, up: up} } }
        return best
    }
    opacity: faint ? 0.45 : 1
    Rectangle { width: parent.width; height: 1; anchors.verticalCenter: parent.verticalCenter; color: "#5b6675" }
    Repeater {
        model: strip.all
        Rectangle {
            readonly property real tall: (strip.height / 2 - 1) * Math.min(1, 0.4 + 0.3 * (modelData.n - 1))
            x: modelData.x; width: strip.step - 1; height: tall; y: modelData.up ? strip.height / 2 - tall : strip.height / 2 + 1
            color: modelData.up ? "#10b981" : "#e5484d"
        }
    }
    MouseArea {
        id: mouse
        enabled: strip.clicks; visible: strip.clicks; anchors.fill: parent; hoverEnabled: true
        readonly property var on: containsMouse ? strip.nearest(mouseX) : null
        cursorShape: on ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: mouse => { const m = strip.nearest(mouse.x); if (m) strip.play(m.t) }
        ToolTip.visible: !!on
        ToolTip.text: on ? clock(on.t) + "  " + (on.up ? "you shot down " + (on.who || "?") : "you were shot down" + (on.who && on.who !== "-" ? " by " + on.who : "")) + ". Click to play it." : ""
    }
}
